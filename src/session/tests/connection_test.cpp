// Vòng đời kết nối qua contract, không cần server: SDK không trả lời thì phiên kết thúc (ended, cause network) và không
// đăng nhập lại; hook on_ended báo không có socket; dừng khi không còn quyền theo stop_cause (operator_stop hoặc lease_lost); trace không chứa mật khẩu.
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
    cfg.sdk_port=closed_port();cfg.lease_epoch=1;
    Recorder tracer;cfg.tracer=&tracer;
    cfg.owns_lease=[]{return true;};
    std::vector<std::pair<contracts::SessionIdentity,contracts::SessionEnd>> ends;

    auto c=pool->open(cfg);
    c->set_hooks({.on_ended=[&](const auto& old,const auto& end){ends.push_back({old,end});}});
    expect(c->phase()==ConnectionPhase::offline&&pool->pending_auth()==0,"open() không tự kết nối");
    c->poll(now_ms(),[](const auto&,const auto&){});
    expect(c->phase()==ConnectionPhase::connecting&&pool->pending_auth()==1,"poll() đầu tiên bắt đầu đăng nhập SDK");
    expect(c->metrics().auth_attempts==1,"đếm lượt đăng nhập");

    // Contract luôn ở trong game: SDK lỗi thì phiên kết thúc, không hẹn đăng nhập lại.
    expect(run_until(*pool,*c,ConnectionPhase::ended),"SDK lỗi thì ended");
    expect(!c->metrics().error.empty()&&c->ended()&&c->ended()->cause==contracts::SessionEndCause::network,"lỗi mạng: cause network");
    expect(ends.size()==1&&ends[0].first.connection_generation==0&&ends[0].first.role_id==0,
           "on_ended báo không có socket (thế hệ 0)");
    expect(!c->identity().valid()&&!c->view().fresh_for(c->identity()),"chưa online thì identity/view không hợp lệ");
    expect(tracer.faults==1,"lỗi khi còn lease ghi fault");
    for(int i=0;i<20;++i){pool->wait(10);c->poll(now_ms(),[](const auto&,const auto&){});}
    expect(c->phase()==ConnectionPhase::ended&&c->metrics().auth_attempts==1&&ends.size()==1,"ended thì không đăng nhập lại");

    // Dừng khi owns_lease false: không phải lỗi; không đặt stop_cause thì operator_stop.
    auto stopped=cfg;stopped.bot_id="b2";bool owns=true;stopped.owns_lease=[&]{return owns;};
    Recorder quiet;stopped.tracer=&quiet;
    auto s=pool->open(stopped);
    s->poll(now_ms(),[](const auto&,const auto&){});
    owns=false;s->end({contracts::SessionEndCause::bot_fault,"bị dừng",0});
    expect(quiet.faults==0,"mất lease thì ghi interrupted by stop, không ghi fault");
    expect(s->ended()&&s->ended()->cause==contracts::SessionEndCause::operator_stop,"không có stop_cause: operator_stop");
    s->close();
    expect(s->phase()==ConnectionPhase::ended,"close() sau end vẫn ended");
    s->poll(now_ms(),[](const auto&,const auto&){});
    expect(s->phase()==ConnectionPhase::ended,"đã kết thúc thì poll() không đăng nhập lại");
    // Worker khác đã nhận bot (#261): stop_cause cho lease_lost, cũng không phải lỗi.
    for(const bool direct:{false,true}){
        auto taken=stopped;taken.bot_id="b3";taken.stop_cause=[]{return contracts::SessionEndCause::lease_lost;};
        owns=true;auto t=pool->open(taken);t->poll(now_ms(),[](const auto&,const auto&){});
        owns=false;t->end({direct?contracts::SessionEndCause::lease_lost:contracts::SessionEndCause::bot_fault,"bị dừng",0});
        expect(t->ended()&&t->ended()->cause==contracts::SessionEndCause::lease_lost&&quiet.faults==0,"worker khác nhận: lease_lost");
        t->close();
        expect(t->ended()->cause==contracts::SessionEndCause::lease_lost,"close() sau đó không đổi nguyên nhân");
    }

    for(const auto* rec:{&tracer,&quiet})for(const auto& line:rec->lines)
        expect(line.find(secret)==std::string::npos,"trace không chứa mật khẩu");
    c.reset();s.reset();
    pool->wait(0);
    if(failures)return 1;
    std::cout<<"session-connection=PASS\n";
    return 0;
}
