// Vòng đời kết nối qua contract, không cần server: SDK không trả lời thì backoff rồi quarantine;
// reload không tính vào ngân sách lỗi; hook on_disconnect báo không có socket; trace không chứa mật khẩu.
#include "../contract/session.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace ktmbot;
using contracts::ConnectionPhase;

namespace {
int failures=0;
void expect(bool ok,const char* what){if(!ok){++failures;std::cerr<<"FAIL "<<what<<"\n";}}

struct Recorder final : contracts::BotTracer {
    std::vector<std::string> lines;int faults=0;
    bool enabled()const override{return true;}
    void enable(bool)override{}
    void add(std::string_view kind,std::string_view text)override{lines.push_back(std::string(kind)+" "+std::string(text));}
    void fault(std::string_view)override{++faults;}
    void flush()override{}
};

int closed_port(){
    int fd=::socket(AF_INET,SOCK_STREAM,0);
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    socklen_t len=sizeof addr;
    if(fd<0||::bind(fd,reinterpret_cast<sockaddr*>(&addr),len)!=0||
       ::getsockname(fd,reinterpret_cast<sockaddr*>(&addr),&len)!=0)std::abort();
    ::close(fd);
    return ntohs(addr.sin_port);
}

std::uint64_t now_ms(){
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// Chạy vòng worker tới khi đạt pha mong muốn hoặc hết 10 giây.
bool run_until(contracts::ConnectionPool& pool,contracts::GameConnection& c,ConnectionPhase want){
    const contracts::GameConnection::OnFrame ignore=[](const auto&,const auto&){};
    const auto deadline=now_ms()+10000;
    while(now_ms()<deadline){
        pool.wait(10);
        c.poll(now_ms(),ignore);
        if(c.phase()==want)return true;
    }
    return false;
}
} // namespace

int main(){
    const auto pool=session::make_connection_pool(2);
    contracts::ConnectionConfig cfg;
    // Chuỗi bí mật dựng lúc chạy, không có trong mã nguồn.
    const std::string secret="s"+std::to_string(now_ms())+"-"+std::to_string(::getpid());
    cfg.bot_id="b1";cfg.world_id="qa";cfg.user="ktt001";cfg.password=secret;
    cfg.sdk_port=closed_port();cfg.reconnect_budget=1;cfg.retry_backoff_ms=200;cfg.lease_epoch=1;
    Recorder tracer;cfg.tracer=&tracer;
    cfg.owns_lease=[]{return true;};
    std::vector<std::pair<contracts::SessionIdentity,std::string>> drops;

    auto c=pool->open(cfg);
    c->set_hooks({.on_disconnect=[&](const auto& old,const auto& reason){drops.push_back({old,reason});}});
    expect(c->phase()==ConnectionPhase::offline&&pool->pending_auth()==0,"open() không tự kết nối");
    c->poll(now_ms(),[](const auto&,const auto&){});
    expect(c->phase()==ConnectionPhase::connecting&&pool->pending_auth()==1,"poll() đầu tiên bắt đầu đăng nhập SDK");
    expect(c->metrics().auth_attempts==1,"đếm lượt đăng nhập");

    expect(run_until(*pool,*c,ConnectionPhase::backoff),"SDK lỗi thì backoff");
    expect(c->metrics().reconnects==1&&!c->metrics().error.empty(),"lỗi mạng tính vào ngân sách");
    expect(drops.size()==1&&drops[0].first.connection_generation==0&&drops[0].first.role_id==0,
           "on_disconnect báo không có socket (thế hệ 0)");
    expect(!c->identity().valid()&&!c->view().fresh_for(c->identity()),"chưa online thì identity/view không hợp lệ");
    expect(tracer.faults==1,"lỗi khi còn lease ghi fault");

    c->reload("main-quest-reload");
    expect(c->phase()==ConnectionPhase::backoff&&c->metrics().state=="main-quest-reload"&&c->metrics().reconnects==1,
           "reload không tính vào ngân sách lỗi mạng");
    expect(drops.size()==2&&drops[1].second=="main-quest-reload","reload báo on_disconnect trước khi hủy");

    expect(run_until(*pool,*c,ConnectionPhase::failed),"hết ngân sách thì quarantine");
    expect(c->metrics().state=="quarantined"&&c->metrics().reconnects==1,"quarantine giữ số lần thử");

    // Dừng khi đã mất lease: không phải lỗi.
    auto stopped=cfg;stopped.bot_id="b2";bool owns=true;stopped.owns_lease=[&]{return owns;};
    Recorder quiet;stopped.tracer=&quiet;
    auto s=pool->open(stopped);
    s->poll(now_ms(),[](const auto&,const auto&){});
    owns=false;s->suspend("bị dừng");
    expect(quiet.faults==0,"mất lease thì ghi interrupted by stop, không ghi fault");
    s->close();
    expect(s->phase()==ConnectionPhase::offline,"close() về offline");
    s->poll(now_ms(),[](const auto&,const auto&){});
    expect(s->phase()==ConnectionPhase::offline,"đã close thì poll() không đăng nhập lại");

    for(const auto* rec:{&tracer,&quiet})for(const auto& line:rec->lines)
        expect(line.find(secret)==std::string::npos,"trace không chứa mật khẩu");
    c.reset();s.reset();
    pool->wait(0);
    if(failures)return 1;
    std::cout<<"session-connection=PASS\n";
    return 0;
}
