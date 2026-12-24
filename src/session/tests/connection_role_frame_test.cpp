// Gói 104 lúc bắt tay tới on_frame, không cần server thật (issue kênh xem #228).
// SDK giả (HTTP cục bộ) và server game giả trả lời đủ bắt tay tới 104:
//  - on_frame nhận 104 đúng một lần, body là bản gốc trên dây, sau on_role_loaded;
//  - các gói đăng nhập khác (20, 100–103, 105, 106) không qua on_frame.
#include "../contract/session.hpp"
#include <zlib.h>
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/serialization/message.hpp>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace ktmbot;
namespace ser=ktmcore::serialization;

namespace {
int failures=0;
void expect(bool ok,const char* what){if(!ok){++failures;std::cerr<<"FAIL "<<what<<"\n";}}
std::uint64_t now_ms(){
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
int listen_local(int& port){
    int fd=::socket(AF_INET,SOCK_STREAM,0);
    int one=1;::setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    socklen_t len=sizeof addr;
    if(fd<0||::bind(fd,reinterpret_cast<sockaddr*>(&addr),len)!=0||::listen(fd,8)!=0||
       ::getsockname(fd,reinterpret_cast<sockaddr*>(&addr),&len)!=0)std::abort();
    port=ntohs(addr.sin_port);
    return fd;
}
bool readable(int fd,int timeout_ms){pollfd p{fd,POLLIN,0};return ::poll(&p,1,timeout_ms)>0;}

const std::string uid="7001";

ser::Bytes sdk_reply(const std::string& path){
    using T=std::string;
    if(path.find("VerifyAccount")!=std::string::npos){
        auto schema=ser::build_schema({{"reply","text text long text text",{}}});
        return *ser::encode_message(*schema,"reply",{{1,{uid}},{2,{T("ktt001")}},{3,{std::int64_t{1}}},
            {4,{T("1")}},{5,{T("tk")}}});
    }
    auto schema=ser::build_schema({{"login","int text text text text int",{}}});
    return *ser::encode_message(*schema,"login",{{1,{std::int64_t{0}}},{2,{T()}},{3,{T("acc")}},
        {4,{T("t")}},{5,{T("i")}},{6,{std::int64_t{0}}}});
}

// SDK giả: mỗi kết nối một yêu cầu POST, trả lời theo đường dẫn.
void serve_sdk(int listener,std::atomic<bool>& stop){
    while(!stop){
        if(!readable(listener,50))continue;
        int c=::accept(listener,nullptr,nullptr);if(c<0)continue;
        std::string req;char buf[4096];
        while(readable(c,2000)){
            ssize_t n=::recv(c,buf,sizeof buf,0);if(n<=0)break;req.append(buf,std::size_t(n));
            auto end=req.find("\r\n\r\n");if(end==std::string::npos)continue;
            auto cl=req.find("Content-Length: ");
            std::size_t body=cl==std::string::npos?0:std::stoul(req.substr(cl+16));
            if(req.size()>=end+4+body)break;
        }
        const auto line=req.substr(0,req.find("\r\n"));
        const auto reply=sdk_reply(line);
        std::string head="HTTP/1.1 200 OK\r\nContent-Length: "+std::to_string(reply.size())+"\r\nConnection: close\r\n\r\n";
        head.append(reply.begin(),reply.end());
        (void)::send(c,head.data(),head.size(),MSG_NOSIGNAL);
        ::close(c);
    }
}

// Server game giả: mỗi lần đọc đủ gói của client thì trả lời theo bước bắt tay.
// Gói server trên dây: [u32 LE độ dài = body + 2][u16 LE lệnh][body].
ser::Bytes server_frame(int command,const ser::Bytes& body){
    const std::uint32_t n=std::uint32_t(body.size()+2);
    ser::Bytes out{std::uint8_t(n),std::uint8_t(n>>8),std::uint8_t(n>>16),std::uint8_t(n>>24),
                   std::uint8_t(command),std::uint8_t(command>>8)};
    out.insert(out.end(),body.begin(),body.end());
    return out;
}
ser::Bytes text(const std::string& s){return {s.begin(),s.end()};}
ser::Bytes deflate(const ser::Bytes& raw){
    uLongf size=compressBound(uLong(raw.size()));ser::Bytes out(size);
    if(compress(out.data(),&size,raw.data(),uLong(raw.size()))!=Z_OK)std::abort();
    out.resize(size);return out;
}
std::shared_ptr<const ser::Schema> role_schema(){
    auto s=ser::build_schema({{"role_data","long text int int int int int int int int int int int int",{}}});
    if(!s)std::abort();
    return std::make_shared<const ser::Schema>(std::move(*s));
}
// Body 104 như server thật: bảng trường (role, tên, cấp, map, x, y) đã nén zlib.
ser::Bytes role_data(){
    using T=std::string;using I=std::int64_t;
    auto schema=role_schema();
    auto raw=ser::encode_message(*schema,"role_data",{{1,{I{5}}},{2,{T("Pt001")}},{5,{I{12}}},{12,{I{38}}},{13,{I{4254}}},{14,{I{4307}}}});
    if(!raw)std::abort();
    return deflate(*raw);
}
void send_all(int fd,const ser::Bytes& b){(void)::send(fd,b.data(),b.size(),MSG_NOSIGNAL);}
} // namespace

int main(){
    int sdk_port=0,game_port=0;
    const int sdk=listen_local(sdk_port),game=listen_local(game_port);
    std::atomic<bool> stop{false};
    std::thread sdk_thread(serve_sdk,sdk,std::ref(stop));
    const auto pool=session::make_connection_pool(2);
    contracts::ConnectionConfig cfg;
    cfg.bot_id="b1";cfg.world_id="qa";cfg.user="ktt001";
    cfg.password="s"+std::to_string(now_ms());    // dựng lúc chạy
    cfg.sdk_port=sdk_port;cfg.game_port=game_port;cfg.expected_role=5;cfg.lease_epoch=1;
    cfg.reconnect_budget=0;cfg.retry_backoff_ms=60000;
    cfg.owns_lease=[]{return true;};
    cfg.observe_gameplay=true;cfg.catalog=role_schema();   // có catalog thì session gọi on_role_loaded

    std::vector<int> sent,seen;bool loaded_before_frame=false,role_loaded=false;
    const ser::Bytes body104=role_data();ser::Bytes seen104;
    auto c=pool->open(cfg);
    c->set_hooks({.on_role_loaded=[&](const contracts::SessionIdentity&){role_loaded=true;return true;},
                  .on_sent=[&](int cmd,std::span<const std::uint8_t>){sent.push_back(cmd);}});
    const contracts::GameConnection::OnFrame on_frame=[&](const ser::Frame& f,const auto&){
        seen.push_back(f.command);
        if(f.command==104){seen104=f.body;loaded_before_frame=role_loaded;}
    };
    // Trả lời đúng một lần cho mỗi gói client: 20 -> token, 100 -> đăng nhập, 101 -> danh sách role, 104 -> role.
    std::size_t answered=0;int peer=-1;
    const auto deadline=now_ms()+10000;
    while(now_ms()<deadline&&std::find(sent.begin(),sent.end(),105)==sent.end()){
        pool->wait(10);
        c->poll(now_ms(),on_frame);
        if(readable(game,0)){if(peer>=0)::close(peer);peer=::accept(game,nullptr,nullptr);}
        if(peer>=0&&readable(peer,0)){char buf[4096];(void)::recv(peer,buf,sizeof buf,MSG_DONTWAIT);}
        for(;answered<sent.size()&&peer>=0;++answered){
            switch(sent[answered]){
            case 20: send_all(peer,server_frame(20,text(uid+":acc:ticket:1")));break;
            case 100:send_all(peer,server_frame(100,text("42:extra")));break;
            case 101:send_all(peer,server_frame(101,text("1:5$0$2$Pt001$12$5$1_2_3_4_5")));break;
            case 104:send_all(peer,server_frame(104,body104));break;
            default:break;
            }
        }
    }
    if(std::find(sent.begin(),sent.end(),105)==sent.end())std::cerr<<"error="<<c->metrics().error<<"\n";
    expect(std::find(sent.begin(),sent.end(),105)!=sent.end(),"bắt tay tới bước đồng bộ giờ (105)");
    expect(std::count(seen.begin(),seen.end(),104)==1,"on_frame nhận gói 104 lúc bắt tay đúng một lần");
    expect(seen104==body104,"body 104 qua on_frame là bản gốc trên dây (chưa giải nén)");
    expect(loaded_before_frame,"on_role_loaded chạy trước khi 104 tới on_frame");
    for(int login:{20,100,101,102,103,105,106})
        expect(std::find(seen.begin(),seen.end(),login)==seen.end(),"gói đăng nhập khác không qua on_frame");
    c->close();if(peer>=0)::close(peer);
    stop=true;sdk_thread.join();::close(sdk);::close(game);
    if(failures)return 1;
    std::cout<<"session-connection-role-frame=PASS\n";
    return 0;
}
