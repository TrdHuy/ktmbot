#include "contract/manager.hpp"
#include "behavior_api.hpp"
#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <fcntl.h>
#include <cstring>
#include <cerrno>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <map>
#include <vector>
#include <optional>
#include <cctype>
#include <charconv>
#include <chrono>
#include <stdexcept>

namespace ktmbot::manager {
namespace {
namespace contracts=ktmbot::contracts;
volatile sig_atomic_t alive=1;
void handler(int){alive=0;}
void require(bool v,const std::string& reason){if(!v)throw std::runtime_error(reason);}
std::int64_t current_ms(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
std::string escape(const std::string& s){
    std::string out="\"";
    for(unsigned char c:s){switch(c){
        case '"':out+="\\\"";break;case '\\':out+="\\\\";break;
        case '\n':out+="\\n";break;case '\r':out+="\\r";break;
        case '\t':out+="\\t";break;
        default:if(c<32){char tmp[8];snprintf(tmp,sizeof tmp,"\\u%04x",c);out+=tmp;}else out+=char(c);
    }}return out+"\"";
}
std::string decode(std::string_view s){
    std::string out;
    for(size_t i=0;i<s.size();++i){
        char c=s[i];if(c=='+')out+=' ';
        else if(c=='%' && i+2<s.size()){
            auto from_hex=[](char h)->int{
                if(h>='0'&&h<='9')return h-'0';
                if(h>='a'&&h<='f')return h-'a'+10;
                if(h>='A'&&h<='F')return h-'A'+10;
                return -1;
            };
            int a=from_hex(s[i+1]),b=from_hex(s[i+2]);
            require(a>=0&&b>=0,"Malformed percent encoding");
            out+=char(a*16+b);i+=2;
        }else out+=c;
    }return out;
}
std::map<std::string,std::string> query(std::string_view input){
    std::map<std::string,std::string> out;
    size_t pos=0;
    while(pos<input.size()){
        auto end=input.find('&',pos);if(end==std::string_view::npos)end=input.size();
        auto part=input.substr(pos,end-pos);auto eq=part.find('=');
        if(eq!=std::string_view::npos){auto k=decode(part.substr(0,eq)); auto v=decode(part.substr(eq+1));
            require(k.size()<=64&&v.size()<=8192,"Request parameter too large");out[k]=v;}
        pos=end+1;
    }return out;
}
std::string val(const std::map<std::string,std::string>& q,std::string_view key,const std::string& fallback=""){
    auto it=q.find(std::string(key));return it==q.end()?fallback:it->second;
}
std::string json_bot(const contracts::BotRecord& b){return "{\"id\":"+escape(b.id)+",\"world\":"+escape(b.world)+",\"group\":"+escape(b.group)+",\"account\":"+escape(b.account)+",\"role\":"+std::to_string(b.role)+",\"profile\":"+escape(b.profile)+",\"desired\":"+escape(b.desired)+",\"status\":"+escape(b.status)+"}";}
std::string json_effective(contracts::Store& store,const contracts::BotRecord& bot){
    std::string out="{\"bot\":"+escape(bot.id)+",\"effective\":{";
    bool first=true;
    for(auto& [key,v]:store.effective(bot)){
        if(!first)out+=',';first=false;
        out+=escape(key)+":{\"value\":"+escape(v.value)+",\"origin\":"+escape(v.origin)+"}";
    }return out+"}}";
}
using Result=Response;
// Contract config-hanh-vi: khóa có trong schema hành vi chỉ sửa qua /behavior (config/README.md, mục "API manager").
std::optional<Result> behavior_key(contracts::BehaviorFiles* behavior,const std::string& key){
    if(!behavior||!behavior->schema().find(key))return std::nullopt;
    return Result{422,behavior::problems_json({{"settings",key,"khóa hành vi sửa qua /behavior"}})};
}
// Contract thao tác treo (AGENTS.md, "API thao tác treo").
Result intents(contracts::Store& store,const std::string& method,const std::string& path,const std::map<std::string,std::string>& q){
    if(method!=(path=="/intents/release"?"POST":"GET"))return Result{404,"{\"error\":\"unknown endpoint\"}"};
    const auto id=val(q,"id");
    const auto bot=store.bot(id);
    if(!bot)return Result{404,"{\"error\":\"bot not found\"}"};
    std::string out="{\"id\":"+escape(id);
    if(path=="/intents"){
        out+=std::string(",\"stopped\":")+(bot->desired=="online"?"false":"true")+",\"intents\":[";
        bool first=true;
        for(const auto& o:store.open_intents(id)){
            if(!first)out+=',';first=false;
            out+="{\"intent\":"+escape(o.request.intent_id)+",\"operation\":"+escape(o.request.capability_id)+",\"status\":"+
                (o.phase==contracts::RequestPhase::pending?"\"pending\"":"\"indeterminate\"")+",\"at_ms\":"+std::to_string(o.at_ms)+
                ",\"before\":"+escape(o.before_state)+",\"receipt\":"+escape(o.receipt)+"}";
        }
        return Result{200,out+"]}"};
    }
    if(path=="/intents/history"){
        const auto text=val(q,"limit","50");
        std::size_t limit=0;
        const auto [end,error]=std::from_chars(text.data(),text.data()+text.size(),limit);
        if(error!=std::errc{}||end!=text.data()+text.size()||limit<1||limit>200)
            return Result{422,"{\"error\":\"limit phải từ 1 đến 200\"}"};
        auto rows=store.audits("quarantined",id,limit);
        for(auto& row:store.audits("intent_released",id,limit))rows.push_back(std::move(row));
        std::sort(rows.begin(),rows.end(),[](const auto& a,const auto& b){return a.id>b.id;});
        if(rows.size()>limit)rows.resize(limit);
        out+=",\"rows\":[";
        for(std::size_t i=0;i<rows.size();++i)
            out+=(i?",":"")+std::string("{\"at_ms\":")+std::to_string(rows[i].at_ms)+",\"action\":"+escape(rows[i].action)+",\"detail\":"+rows[i].detail+"}";
        return Result{200,out+"]}"};
    }
    const auto intent=val(q,"intent");
    switch(store.release_intent({id,intent,val(q,"actor"),val(q,"note")})){
    case contracts::ReleaseOutcome::released:return Result{200,"{\"released\":"+escape(intent)+"}"};
    case contracts::ReleaseOutcome::running:return Result{409,"{\"error\":\"bot chưa dừng\"}"};
    case contracts::ReleaseOutcome::invalid:return Result{422,"{\"error\":\"thiếu hoặc sai người gỡ, ghi chú\"}"};
    case contracts::ReleaseOutcome::not_found:break;
    }
    return Result{404,"{\"error\":\"không có thao tác treo này\"}"};
}
Result route(contracts::Store& store,contracts::BehaviorFiles* behavior,const std::string& method,const std::string& path,
             const std::map<std::string,std::string>& q,const std::string& body){
    if(behavior)if(auto r=behavior::route(store,*behavior,method,path,q,body))return *r;
    auto id=val(q,"id");
    if(method=="GET" && path=="/health")return Result{200,"{\"status\":\"ok\",\"db\":\"open\"}"};
    if(method=="GET" && path=="/metrics")return Result{200,"{\"bots\":"+std::to_string(store.bots().size())+",\"audited_actions\":"+std::to_string(store.audit_count())+"}"};
    if(method=="GET" && path=="/bots"){
        std::string out="[";bool first=true;
        for(const auto& bot:store.bots(val(q,"world"))){if(!first)out+=',';first=false;out+=json_bot(bot);}return Result{200,out+"]"};
    }
    if(method=="GET" && path=="/bot"){
        auto bot=store.bot(id);if(!bot)return Result{404,"{\"error\":\"bot not found\"}"};return Result{200,json_bot(*bot)};
    }
    if(method=="GET" && path=="/effective"){
        auto bot=store.bot(id);if(!bot)return Result{404,"{\"error\":\"bot not found\"}"};return Result{200,json_effective(store,*bot)};
    }
    if(method=="POST" && path=="/bot"){
        store.register_bot(contracts::BotRecord{id,val(q,"world","qa"),val(q,"group","default"),val(q,"account"),val(q,"profile","eco"),"offline","offline",0});
        return Result{201,"{\"created\":"+escape(id)+"}"};
    }
    if(method=="POST" && (path=="/start"||path=="/pause"||path=="/resume"||path=="/drain"||path=="/stop")){
        auto desired=path=="/start"||path=="/resume"?"online":path=="/pause"?"paused":path=="/drain"?"draining":"offline";
        store.desired(id,desired);return Result{200,"{\"id\":"+escape(id)+",\"desired\":"+escape(desired)+"}"};
    }
    if(path=="/intents"||path=="/intents/history"||path=="/intents/release")return intents(store,method,path,q);
    if(method=="POST" && path=="/config"){
        if(auto r=behavior_key(behavior,val(q,"key")))return *r;
        store.config_set(val(q,"scope"),val(q,"subject"),val(q,"key"),val(q,"value"),val(q,"actor","operator"),val(q,"dry_run")=="1");
        return Result{200,std::string("{\"status\":\"validated\",\"dry_run\":")+(val(q,"dry_run")=="1"?"true":"false")+"}"};
    }
    if(method=="POST" && path=="/config-reset"){
        if(auto r=behavior_key(behavior,val(q,"key")))return *r;
        store.config_unset(val(q,"scope"),val(q,"subject"),val(q,"key"),val(q,"actor","operator"));
        return Result{200,"{\"status\":\"reset\"}"};
    }
    if(method=="POST" && path=="/rollback"){
        store.config_rollback(std::stoll(val(q,"revision")));return Result{200,"{\"status\":\"rolled_back\"}"};
    }
    return Result{404,"{\"error\":\"unknown endpoint\"}"};
}
std::string respond(int code,const std::string& body){
    auto label=code==200?"OK":code==201?"Created":code==400?"Bad Request":code==401?"Unauthorized":code==404?"Not Found":
        code==409?"Conflict":code==422?"Unprocessable Entity":code==503?"Service Unavailable":"Internal Server Error";
    return "HTTP/1.1 "+std::to_string(code)+" "+label+"\r\nContent-Type: application/json\r\nContent-Length: "+std::to_string(body.size())+"\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n"+body;
}
bool equals_secret(const std::string& actual,const std::string& expected){
    if(expected.empty())return false;
    unsigned char d=static_cast<unsigned char>(actual.size()^expected.size());
    size_t maxlen=std::max(actual.size(),expected.size());
    for(size_t i=0;i<maxlen;++i)d |= (i<actual.size()?actual[i]:0)^(i<expected.size()?expected[i]:0);
    return d==0;
}
constexpr std::size_t kMaxBody=65536;
constexpr std::size_t kMaxRequest=16384+kMaxBody;
// Độ dài thân theo Content-Length (0 nếu không có); -1 nếu sai.
long long content_length(std::string_view headers){
    long long n=0;std::size_t pos=0;
    while(pos<headers.size()){
        auto end=headers.find("\r\n",pos);if(end==std::string_view::npos)end=headers.size();
        auto line=headers.substr(pos,end-pos);
        constexpr std::string_view name="content-length:";
        if(line.size()>name.size()){
            std::string lower(line.substr(0,name.size()));
            std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return char(std::tolower(c));});
            if(lower==name){
                auto v=line.substr(name.size());while(!v.empty()&&v.front()==' ')v.remove_prefix(1);
                auto [p,ec]=std::from_chars(v.data(),v.data()+v.size(),n);
                if(ec!=std::errc{}||p!=v.data()+v.size()||n<0)return -1;
            }
        }
        pos=end+2;
    }
    return n;
}
Response handle(contracts::Store& store,contracts::BehaviorFiles* behavior,const std::string& request,const std::string& secret){
    try{
        if(secret.empty())return Result{401,"{\"error\":\"unauthorized\"}"};
        const auto end=request.find("\r\n\r\n");if(end==std::string::npos)return Result{400,"{\"error\":\"incomplete headers\"}"};
        std::istringstream stream(request.substr(0,end));std::string first,method,path,version;
        std::getline(stream,first);std::istringstream req(first);req>>method>>path>>version;
        if((method!="GET"&&method!="POST")||version.rfind("HTTP/1.",0)!=0||path.size()>4096)
            return Result{400,"{\"error\":\"invalid request\"}"};
        std::string auth="",line;
        while(std::getline(stream,line)){
            if(!line.empty()&&line.back()=='\r')line.pop_back();
            if(line.starts_with("Authorization: "))auth=line.substr(15);
        }
        // Every endpoint, including /health, is protected by the admin secret.
        if(!equals_secret(auth,"Bearer "+secret))return Result{401,"{\"error\":\"unauthorized\"}"};
        const auto length=content_length(std::string_view(request).substr(0,end+2));
        if(length<0||static_cast<std::size_t>(length)>kMaxBody)return Result{400,"{\"error\":\"invalid body length\"}"};
        if(request.size()<end+4+static_cast<std::size_t>(length))return Result{400,"{\"error\":\"incomplete body\"}"};
        const auto body=request.substr(end+4,static_cast<std::size_t>(length));
        auto qm=path.find('?');auto uri=path.substr(0,qm);
        auto args=qm==std::string::npos?std::map<std::string,std::string>{}:query(std::string_view(path).substr(qm+1));
        return patient([&]{return route(store,behavior,method,uri,args,body);});
    }catch(const contracts::StoreBusy&){return Result{503,"{\"error\":\"kho đang bận, thử lại\"}"};
    }catch(const std::exception& e){return Result{400,"{\"error\":"+escape(e.what())+"}"};}
}
// Đọc đủ header và thân (Content-Length) trong hạn 1 giây.
std::string receive(int client){
    std::string request;char buf[4096];const auto deadline=current_ms()+1000;
    std::size_t want=0;
    while(request.size()<kMaxRequest&&current_ms()<deadline){
        ssize_t n=recv(client,buf,sizeof buf,MSG_DONTWAIT);
        if(n>0){
            request.append(buf,n);
            if(!want){
                const auto end=request.find("\r\n\r\n");
                if(end!=std::string::npos){
                    const auto length=content_length(std::string_view(request).substr(0,end+2));
                    if(length<0||static_cast<std::size_t>(length)>kMaxBody)break;
                    want=end+4+static_cast<std::size_t>(length);
                }
            }
            if(want&&request.size()>=want)break;
        }
        else if(n==0)break;
        else if(errno==EAGAIN||errno==EINTR){pollfd p{client,POLLIN,0};poll(&p,1,40);}
        else break;
    }
    return request;
}
// Gửi đủ phản hồi trong hạn 1 giây: client chậm không giữ được manager.
void transmit(int client,const std::string& data){
    std::size_t sent=0;const auto deadline=current_ms()+1000;
    while(sent<data.size()&&current_ms()<deadline){
        pollfd p{client,POLLOUT,0};if(poll(&p,1,100)<=0)continue;
        ssize_t n=send(client,data.data()+sent,data.size()-sent,MSG_NOSIGNAL|MSG_DONTWAIT);
        if(n>0)sent+=static_cast<std::size_t>(n);
        else if(n<0&&errno!=EAGAIN&&errno!=EINTR)break;
    }
}
int serve_loop(contracts::Store& store,contracts::BehaviorFiles* behavior,int port,const std::string& secret){
    try{
        signal(SIGINT,handler);signal(SIGTERM,handler);
        int fd=::socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0);require(fd>=0,"socket failed");
        int reuse=1;setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof reuse);
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(port);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        require(bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr)==0,"bind failed");
        require(listen(fd,32)==0,"listen failed");
        std::cout<<"manager-ready=PASS addr=127.0.0.1:"<<port<<"\n"<<std::flush;
        while(alive){
            pollfd pfd{fd,POLLIN,0};int ready=poll(&pfd,1,200);
            if(ready<0){if(errno==EINTR)continue;throw std::runtime_error("manager poll failed");}
            if(ready==0||!(pfd.revents&POLLIN))continue;
            int client=accept4(fd,nullptr,nullptr,SOCK_CLOEXEC|SOCK_NONBLOCK);
            if(client<0)continue;
            auto request=receive(client);
            auto response=handle(store,behavior,request,secret);
            transmit(client,respond(response.status,response.body));
            close(client);
        }
        close(fd);std::cout<<"manager-stop=PASS\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"manager-error="<<e.what()<<"\n";return 1;}
}
} // namespace

Response handle_request(contracts::Store& store,const std::string& request,const std::string& secret){
    return handle(store,nullptr,request,secret);
}
Response handle_request(contracts::Store& store,contracts::BehaviorFiles& behavior,const std::string& request,
                        const std::string& secret){
    return handle(store,&behavior,request,secret);
}
int serve(contracts::Store& store,int port,const std::string& secret){return serve_loop(store,nullptr,port,secret);}
int serve(contracts::Store& store,contracts::BehaviorFiles& behavior,int port,const std::string& secret){
    return serve_loop(store,&behavior,port,secret);
}
} // namespace ktmbot::manager
