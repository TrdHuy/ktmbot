#include <ktmcore/version.hpp>
#include <ktmcore/network/connection.hpp>
#include <ktmcore/serialization/framing.hpp>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/access.hpp>
#include <ktmcore/session/sdk.hpp>
#include <ktmcore/session/world_login.hpp>
#include <ktmcore/session/roles.hpp>
#include <ktmcore/session/batch.hpp>
#include "session_monitor.hpp"
#include <poll.h>
#include <map>

#include <curl/curl.h>
#include <openssl/evp.h>
#include <zlib.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <optional>
#include <random>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace net=ktmcore::network;
namespace ser=ktmcore::serialization;
namespace sess=ktmcore::session;

static void check(bool value, std::string text) { if (!value) throw std::runtime_error(text); }
static std::string env(const char* k,const char* fallback) {
    if(const char* v=std::getenv(k)) return v;
    return fallback;
}
static std::string md5(const std::string& s){
    unsigned char digest[EVP_MAX_MD_SIZE]; unsigned int len=0;
    auto* context=EVP_MD_CTX_new();
    check(context!=nullptr,"EVP allocation failed");
    const bool ok=EVP_DigestInit_ex(context,EVP_md5(),nullptr)==1 &&
                  EVP_DigestUpdate(context,s.data(),s.size())==1 &&
                  EVP_DigestFinal_ex(context,digest,&len)==1;
    EVP_MD_CTX_free(context);
    check(ok,"MD5 digest failed");
    std::ostringstream output;
    for(unsigned i=0;i<len;i++) output << std::hex << std::setfill('0') << std::setw(2) << unsigned(digest[i]);
    return output.str();
}
static size_t curl_write(char* ptr,size_t size,size_t count,void* target){
    auto* bytes=static_cast<ser::Bytes*>(target);
    bytes->insert(bytes->end(),reinterpret_cast<std::uint8_t*>(ptr),reinterpret_cast<std::uint8_t*>(ptr)+size*count);
    return size*count;
}
static ser::Bytes post(const std::string& url,const ser::Bytes& body,const char* type){
    CURL* curl=curl_easy_init();
    check(curl!=nullptr,"curl setup failed");
    ser::Bytes response;
    struct curl_slist* headers=nullptr;
    headers=curl_slist_append(headers,type);
    curl_easy_setopt(curl,CURLOPT_URL,url.c_str());
    curl_easy_setopt(curl,CURLOPT_POST,1L);
    curl_easy_setopt(curl,CURLOPT_POSTFIELDS,reinterpret_cast<const char*>(body.data()));
    curl_easy_setopt(curl,CURLOPT_POSTFIELDSIZE_LARGE,static_cast<curl_off_t>(body.size()));
    curl_easy_setopt(curl,CURLOPT_HTTPHEADER,headers);
    curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,&curl_write);
    curl_easy_setopt(curl,CURLOPT_WRITEDATA,&response);
    curl_easy_setopt(curl,CURLOPT_TIMEOUT,20L);
    curl_easy_setopt(curl,CURLOPT_NOPROXY,"*");
    CURLcode result=curl_easy_perform(curl);
    long status=0;curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    check(result==CURLE_OK && status==200,"SDK HTTP failed: status="+std::to_string(status)+" curl="+std::to_string(result));
    return response;
}
static ser::Bytes bytes(std::string_view s){ return {s.begin(),s.end()}; }
static std::optional<ser::Object> fields(const ser::Bytes& buffer){ return ser::decode_fields(buffer); }
static const ser::Value* get(const ser::Object& fields,int tag){
    for(const auto& [id,value]:fields) if(id==tag)return &value;
    return nullptr;
}
static std::optional<std::int64_t> num(const ser::Object& fields,int tag){
    auto* v=get(fields,tag);
    if(!v)return {};
    if(auto* i=std::get_if<std::int64_t>(&v->data))return *i;
    return {};
}
static std::optional<std::string> str(const ser::Object& fields,int tag){
    auto* v=get(fields,tag);
    if(!v)return {};
    if(auto* b=std::get_if<ser::Bytes>(&v->data)) return std::string(b->begin(),b->end());
    return {};
}
static std::string form(std::initializer_list<std::pair<std::string,std::string>> kv){
    std::string output;
    for(auto& [k,v]:kv){
        if(!output.empty())output+='&';
        // QA username/password/phone values are restricted to RFC3986-safe chars.
        output+=k+"="+v;
    }
    return output;
}
static sess::Identity authenticate(const std::string& base,const std::string& user,const std::string& password,bool should_register){
    if(should_register){
        const auto data=post(base+"RegisterSDK.aspx",bytes(form({
            {"UserName",user},{"Password",password},{"Email",user+"@example.invalid"},
            {"PhoneNumber","0900000066"}})),"Content-Type: application/x-www-form-urlencoded");
        auto reply=fields(data);
        check(reply && num(*reply,1).value_or(0)==0,"sdk registration rejected");
        std::cout<<"sdk-register=PASS\n";
    }
    auto login_form=sess::SdkLogin::form(user,password,md5(user+"KTM"+password));
    auto login_blob=post(base+"LoginSDK.aspx",login_form,"Content-Type: application/x-www-form-urlencoded");
    auto login_obj=fields(login_blob);
    check(login_obj.has_value(),"SDK login response not protobuf");
    auto login=sess::login(*login_obj,false);
    check(login.error==sess::AccessError::none,"sdk login rejected: "+std::to_string(int(login.error)));
    std::cout<<"sdk-login=PASS\n";
    auto seconds=std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    auto schema=ser::build_schema({{"client_verify_siddata","text long text",{}}});
    check(bool(schema),"SDK verify schema invalid");
    auto request=ser::encode_message(*schema,"client_verify_siddata",{
        {1,{login.access}},{2,{std::int64_t(seconds)}},{3,{md5("tmsk_mu_06"+std::to_string(seconds))}}
    });
    check(bool(request),"SDK verify encode failed");
    auto verify_blob=post(base+"VerifyAccount.aspx",*request,"Content-Type: application/octet-stream");
    auto verify_obj=fields(verify_blob);
    check(verify_obj.has_value(),"SDK verify reply not protobuf");
    auto result=sess::verify(*verify_obj);
    check(result.error==sess::AccessError::none && bool(result.identity),"SDK verify rejected: "+std::to_string(int(result.error)));
    std::cout<<"sdk-verify=PASS\n";
    return std::move(*result.identity);
}

static std::int64_t wall_ms(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
static std::uint64_t ms(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static std::int64_t dotnet_ticks(){
    auto epoch_ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return epoch_ms*10000 + 621355968000000000LL;
}
class GamePeer{
    int fd=-1;
    net::Connection state;
    ser::ServerFrameReader reader;
    std::vector<ser::Frame> held;
public:
    GamePeer(const std::string& host,int port){
        fd=::socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0);
        check(fd>=0,"socket() failed");
        sockaddr_in address{};address.sin_family=AF_INET;address.sin_port=htons(port);
        check(inet_pton(AF_INET,host.c_str(),&address.sin_addr)==1,"QA host must be IPv4");
        timeval tv{};tv.tv_sec=20;
        setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);
        setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
        bool accepted=(::connect(fd,reinterpret_cast<const sockaddr*>(&address),sizeof address)==0);
        check(accepted,"GameServer TCP connect failed: "+std::string(std::strerror(errno)));
        check(state.open(port,ms(),true),"ktmcore connection open failed");
        check(state.poll(ms(),net::Peer::connected,false),"ktmcore connection transition failed");
    }
    GamePeer(const GamePeer&)=delete;
    GamePeer& operator=(const GamePeer&)=delete;
    ~GamePeer(){ if(fd>=0) ::close(fd); }
    void send_packet(const ser::Frame& packet){
        check(packet.command>=0 && packet.command<=65535,"command out of range");
        auto wire=ser::encode_client_frame(static_cast<std::uint16_t>(packet.command),packet.body,
                static_cast<std::uint32_t>(ms()),0x8c);
        check(!wire.empty(),"ktmcore encode_client_frame failed");
        auto put=[this](std::span<const std::uint8_t> data)->std::optional<std::size_t>{
            ssize_t n=::send(fd,data.data(),data.size(),MSG_NOSIGNAL);
            if(n<0){if(errno==EINTR || errno==EAGAIN)return std::size_t{0};return {};}return std::size_t(n);
        };
        check(state.send(wire,ms(),put),"ktmcore send failed");
        while(!state.pending().empty())check(state.poll(ms(),net::Peer::connected,false,put),"ktmcore flush failed");
    }
    ser::Frame receive(int expected){
        // Unlike old QA Wire.Read(wanted), unrelated commands stay buffered.
        auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);
        while(std::chrono::steady_clock::now()<until){
            for(auto it=held.begin();it!=held.end();++it){
                if(it->command==32767)throw std::runtime_error("GameServer rejected command");
                if(it->command==expected){auto out=std::move(*it);held.erase(it);return out;}
            }
            std::uint8_t buf[32768];
            ssize_t n=::recv(fd,buf,sizeof buf,0);
            check(n>0,"GameServer receive failed/timeout cmd="+std::to_string(expected));
            state.received(static_cast<std::size_t>(n));
            auto parsed=reader.feed(std::span<const std::uint8_t>(buf,static_cast<std::size_t>(n)));
            check(!reader.failed(),"ktmcore ServerFrameReader failed");
            for(auto& f:parsed){
                if(held.size()>=512)throw std::runtime_error("unsolicited packet queue full");
                held.emplace_back(std::move(f));
            }
        }
        throw std::runtime_error("GameServer response timeout");
    }
    ser::Frame request(int command,std::string text){
        send_packet({command,bytes(text)});
        return receive(command);
    }
    // Process all unsolicited frames after PLAY; this never drops an
    // unexpected command merely because a different reply was awaited.
    void stay_online(SessionMonitor& monitor,int seconds){
        check(seconds>=0 && seconds<=600,"KTM_BOT_ONLINE_SECONDS outside 0..600");
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
        auto consume=[&]{
            for(const auto& frame:held) monitor.observe(frame,ms(),wall_ms());
            held.clear();
        };
        consume();
        auto emit=[&](int command,std::span<const std::uint8_t> data){
            send_packet({command,ser::Bytes{data.begin(),data.end()}});
            return true;
        };
        while(std::chrono::steady_clock::now()<until){
            check(monitor.tick(ms(),wall_ms(),emit),"heartbeat send failed");
            pollfd pfd{fd,POLLIN,0};
            const int ready=::poll(&pfd,1,200);
            if(ready<0){ if(errno==EINTR)continue; throw std::runtime_error("poll failed"); }
            if(ready==0)continue;
            if(pfd.revents & (POLLHUP|POLLERR|POLLNVAL))
                throw std::runtime_error("server disconnected while bot online");
            if(!(pfd.revents & POLLIN))continue;
            std::uint8_t buf[32768];
            const ssize_t n=::recv(fd,buf,sizeof(buf),0);
            check(n>0,"GameServer disconnected during online session");
            state.received(static_cast<std::size_t>(n));
            auto frames=reader.feed(std::span(buf,static_cast<std::size_t>(n)));
            check(!reader.failed(),"protocol error during online session");
            for(const auto& frame:frames)monitor.observe(frame,ms(),wall_ms());
        }
        std::cout<<"online-session=PASS seconds="<<seconds
                 <<" heartbeats-sent="<<monitor.heartbeats_sent()
                 <<" heartbeats-received="<<monitor.heartbeats_received()
                 <<" observed-frames="<<monitor.frames_observed()<<" commands=";
        bool first=true;
        for(const auto& [cmd,count]:monitor.commands()){
            if(!first)std::cout<<",";
            std::cout<<cmd<<":"<<count;
            first=false;
        }
        std::cout<<"\n";
    }
};
static std::string text(const ser::Frame& f){return std::string(f.body.begin(),f.body.end());}
static ser::Bytes inflate(const ser::Bytes& data){
    if(data.size()<2 || data[0]!=0x78)return data;
    z_stream stream{};
    check(inflateInit(&stream)==Z_OK,"zlib inflateInit failed");
    stream.next_in=const_cast<Bytef*>(data.data());stream.avail_in=static_cast<uInt>(data.size());
    ser::Bytes out;out.reserve(data.size()*3);
    std::uint8_t buffer[65536];int r=Z_OK;
    while(r==Z_OK){
        stream.next_out=buffer;stream.avail_out=sizeof buffer;
        r=::inflate(&stream,Z_NO_FLUSH);
        out.insert(out.end(),buffer,buffer+(sizeof buffer-stream.avail_out));
        check(out.size()<=4*1024*1024,"decompress exceeded 4MiB");
    }
    inflateEnd(&stream);
    check(r==Z_STREAM_END,"invalid zlib role payload");
    return out;
}
int main(){
    try{
        curl_global_init(CURL_GLOBAL_DEFAULT);
        const std::string host=env("KTM_BOT_HOST","127.0.0.1");
        const int sdk=std::stoi(env("KTM_BOT_SDK_PORT","23870")), gs=std::stoi(env("KTM_BOT_GS_PORT","23011"));
        const bool new_account=env("KTM_BOT_REGISTER","1")=="1";
        std::string user=env("KTM_BOT_USER","");
        if(user.empty()){
            std::mt19937_64 rng(std::random_device{}());
            std::ostringstream oss;oss<<"kt"<<std::hex<<std::setw(8)<<std::setfill('0')<<(rng()&0xffffffffUL);
            user=oss.str();
        }
        const std::string password=env("KTM_BOT_PASSWORD","");
        check(!password.empty(),"KTM_BOT_PASSWORD is required");
        const std::string roleName="P"+user.substr(2);
        check(roleName.size()>=6 && roleName.size()<=12,"QA bot role name must be 6-12 chars");
        std::cout<<"core-api="<<ktmcore::api_version()<<"\n";
        auto identity=authenticate("http://"+host+":"+std::to_string(sdk)+"/",user,password,new_account);
        sess::WorldLogin login;
        sess::Receiver receiver;
        auto command=login.authorize(identity,1,20140624,"LinuxFixture66");
        check(bool(command) && command->command==20,"ktmcore token request unavailable");
        auto revision=login.revision();
        {
            GamePeer exchange(host,gs);
            auto response=exchange.request(command->command,text(*command));
            auto step=login.receive(receiver,revision,20,text(response),ms());
            check(step.packet && step.packet->command==100,"ktmcore token exchange failed");
            command=std::move(step.packet);
            std::cout<<"gs-token=PASS\n";
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        GamePeer play(host,gs);
        auto response=play.request(command->command,text(*command));
        auto step=login.receive(receiver,revision,100,text(response),ms());
        check(step.packet && step.packet->command==101,"ktmcore game login rejected");
        command=std::move(step.packet);
        std::cout<<"gs-login=PASS\n";
        response=play.request(command->command,text(*command));
        auto listing=text(response);
        int role_id=0;
        if(listing.rfind("0:",0)==0){
            std::cout<<"role-list-empty=PASS\n";
            check(new_account,"existing user has no role; register not requested");
            auto create=sess::create_role(identity.uid+":"+identity.user,0,roleName,1,6);
            auto created=text(play.request(102,create));
            check(created.rfind("1:",0)==0,"role create failed: "+created);
            auto colon=created.find(':');auto dollar=created.find('$',colon+1);
            check(colon!=std::string::npos&&dollar!=std::string::npos,"role ID parse failed");
            role_id=std::stoi(created.substr(colon+1,dollar-colon-1));
            std::cout<<"role-create=PASS role="<<role_id<<"\n";
        }else{
            auto roster=sess::Roster::parse(listing);
            check(!roster.rows().empty(),"role list invalid: "+listing);
            role_id=roster.rows().front().id;
            std::cout<<"role-resume=PASS role="<<role_id<<"\n";
        }
        response=play.request(104,identity.uid+":"+std::to_string(role_id)+":LinuxFixture66:LinuxHarness");
        auto raw=inflate(response.body);
        auto role=fields(raw);
        check(bool(role) && num(*role,1)==role_id,"role data invalid or wrong identity");
        const auto name=str(*role,2);const auto level=num(*role,5);
        const auto map=num(*role,12);const auto x=num(*role,13),y=num(*role,14);
        check(name && level && map && x && y,"missing role snapshot fields");
        check(*name==roleName,"role name mismatch");
        check(*level>=1,"invalid role level");
        if(new_account)check(*level==1,"new bot must start level 1");
        std::cout<<"role-load=PASS level="<<*level<<" map="<<*map<<" position="<<*x<<","<<*y<<"\n";
        auto synced=text(play.request(105,std::to_string(role_id)+":"+std::to_string(dotnet_ticks())));
        check(synced.rfind(std::to_string(role_id),0)==0,"time sync mismatch");
        std::cout<<"time-sync=PASS\n";
        auto played=text(play.request(106,std::to_string(role_id)));
        check(played==std::to_string(role_id),"play ack rejected: "+played);
        std::cout<<"play=PASS\n";
        const int online_seconds=std::stoi(env("KTM_BOT_ONLINE_SECONDS","2"));
        SessionMonitor online(receiver,role_id,*map,*x,*y,ms());
        play.stay_online(online,online_seconds);
        const int required_heartbeats=std::stoi(env("KTM_BOT_MIN_HEARTBEATS","0"));
        check(required_heartbeats>=0 && required_heartbeats<=10,"KTM_BOT_MIN_HEARTBEATS outside 0..10");
        check(online.heartbeats_sent()>=static_cast<std::uint64_t>(required_heartbeats) &&
              online.heartbeats_received()>=static_cast<std::uint64_t>(required_heartbeats),
              "online heartbeat exchange below required threshold");
        std::cout<<"ktmcore-bot-login=PASS role="<<role_id<<" level="<<*level<<" map="<<*map<<"\n";
        curl_global_cleanup();return 0;
    }catch(const std::exception& e){
        std::cerr<<"ktmcore-bot-login=FAIL error="<<e.what()<<"\n";
        curl_global_cleanup();return 1;
    }
}
