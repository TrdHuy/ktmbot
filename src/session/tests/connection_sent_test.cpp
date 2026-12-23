// Hook on_sent và catalog mặc định, không cần server thật.
// SDK giả (HTTP cục bộ) trả đăng nhập và xác thực hợp lệ, server game giả nhận gói token (20).
//  - on_sent nhận đúng gói đã gửi: lệnh 20, body bản rõ (chứa uid), trên dây là bản đã XOR.
//  - Hàng đợi gửi quá nhỏ thì gửi thất bại và on_sent không được gọi.
//  - observe_gameplay mà không có catalog thì dùng catalog gameplay mặc định của session.
#include "../contract/session.hpp"
#include "../protocol/gameplay_catalog.hpp"
#include <ktmcore/serialization/message.hpp>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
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

struct Sent {int command;ser::Bytes body;};

// Chạy tới khi pred đúng hoặc hết 10 giây; server game giả đọc bỏ những gì nhận được vào wire.
template<class Pred>
bool run_until(contracts::ConnectionPool& pool,contracts::GameConnection& c,int game_listener,
               int& game_peer,std::string& wire,Pred pred){
    const contracts::GameConnection::OnFrame ignore=[](const auto&,const auto&){};
    const auto deadline=now_ms()+10000;
    while(now_ms()<deadline){
        pool.wait(10);
        c.poll(now_ms(),ignore);
        if(game_peer<0&&readable(game_listener,0))game_peer=::accept(game_listener,nullptr,nullptr);
        if(game_peer>=0&&readable(game_peer,0)){
            char buf[4096];ssize_t n=::recv(game_peer,buf,sizeof buf,MSG_DONTWAIT);
            if(n>0)wire.append(buf,std::size_t(n));
        }
        if(pred())return true;
    }
    return false;
}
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

    {   // Gửi thành công: on_sent nhận gói token đúng thứ tự, body bản rõ.
        std::vector<Sent> sent;
        auto c=pool->open(cfg);
        c->set_hooks({.on_sent=[&](int cmd,std::span<const std::uint8_t> body){sent.push_back({cmd,{body.begin(),body.end()}});}});
        int peer=-1;std::string wire;
        expect(run_until(*pool,*c,game,peer,wire,[&]{return !sent.empty()&&wire.size()>=sent[0].body.size();}),
               "gói token tới server game giả");
        if(sent.empty())std::cerr<<"error="<<c->metrics().error<<"\n";
        expect(!sent.empty()&&sent[0].command==20,"gói đầu tiên báo qua on_sent là lệnh 20");
        if(!sent.empty()){
            const std::string plain(sent[0].body.begin(),sent[0].body.end());
            expect(plain.find(uid)!=std::string::npos,"body là bản rõ (chứa uid)");
            expect(wire.find(plain)==std::string::npos,"trên dây là bản đã XOR, khác body báo qua hook");
        }
        expect(sent.size()==1,"chỉ báo gói đã gửi");
        c->close();
        if(peer>=0)::close(peer);
    }
    {   // Hàng đợi quá nhỏ: gửi thất bại, không gọi on_sent.
        auto tiny=cfg;tiny.bot_id="b2";tiny.max_queued_bytes=4;
        int calls=0;
        auto c=pool->open(tiny);
        c->set_hooks({.on_sent=[&](int,std::span<const std::uint8_t>){++calls;}});
        int peer=-1;std::string wire;
        expect(run_until(*pool,*c,game,peer,wire,[&]{return c->phase()==contracts::ConnectionPhase::failed;}),
               "gửi thất bại thì kết nối hỏng");
        expect(calls==0,"gửi thất bại thì không gọi on_sent");
        expect(c->metrics().error.find("queue")!=std::string::npos,"lỗi là hàng đợi gửi");
        c->close();
        if(peer>=0)::close(peer);
    }
    {   // Catalog: mặc định của session khi observe_gameplay mà không truyền catalog.
        const auto reference=protocol::gameplay_reference_catalog();
        auto observe=cfg;observe.observe_gameplay=true;
        auto a=pool->open(observe);
        expect(&a->schema()==reference.get(),"không truyền catalog thì dùng catalog mặc định");
        auto own=std::make_shared<const ser::Schema>();
        observe.catalog=own;
        auto b=pool->open(observe);
        expect(&b->schema()==own.get(),"truyền catalog thì dùng catalog đó");
        auto off=cfg;off.catalog=own;
        auto d=pool->open(off);
        expect(&d->schema()!=own.get()&&&d->schema()!=reference.get(),"không quan sát gameplay thì không dùng catalog");
    }
    stop=true;sdk_thread.join();::close(sdk);::close(game);
    if(failures)return 1;
    std::cout<<"session-connection-sent=PASS\n";
    return 0;
}
