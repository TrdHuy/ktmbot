#include "../src/protocol/async_network.hpp"
#include <thread>
#include <chrono>
#include <stdexcept>
#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
#include <cstring>
using namespace std::chrono_literals;
static void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
struct Listener{
    int fd=-1,port=0;
    Listener(){
        fd=::socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0);check(fd>=0,"listen socket");
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=0;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        check(bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr)==0,"listen bind");
        socklen_t len=sizeof addr;check(getsockname(fd,reinterpret_cast<sockaddr*>(&addr),&len)==0,"socket name");
        port=ntohs(addr.sin_port);check(listen(fd,5)==0,"listen");
    }
    ~Listener(){if(fd>=0)close(fd);}
};
std::vector<std::uint8_t> server_frame(int cmd,std::string data){
    int len=data.size()+2;
    std::vector<std::uint8_t> f{static_cast<std::uint8_t>(len&255),static_cast<std::uint8_t>((len>>8)&255),0,0,
      static_cast<std::uint8_t>(cmd&255),static_cast<std::uint8_t>((cmd>>8)&255)};
    f.insert(f.end(),data.begin(),data.end());return f;
}
int main(){
 try{
    Listener slow,fast;
    std::jthread a([&]{int fd=accept(slow.fd,nullptr,nullptr);if(fd>=0){std::this_thread::sleep_for(400ms);auto f=server_frame(141,"1:2");(void)send(fd,f.data(),f.size(),MSG_NOSIGNAL);std::this_thread::sleep_for(300ms);close(fd);}});
    std::jthread b([&]{int fd=accept(fast.fd,nullptr,nullptr);if(fd>=0){std::this_thread::sleep_for(20ms);auto f=server_frame(166,"ok");(void)send(fd,f.data(),f.size(),MSG_NOSIGNAL);std::this_thread::sleep_for(650ms);close(fd);}});
    ktmbot::protocol::AsyncPeer peer_slow("127.0.0.1",slow.port),peer_fast("127.0.0.1",fast.port,64);
    auto t0=std::chrono::steady_clock::now();
    bool got_fast=false,got_slow=false;
    for(int n=0;n<200 && !got_fast;++n){
        pollfd fds[2]{{peer_slow.fd(),peer_slow.events(),0},{peer_fast.fd(),peer_fast.events(),0}};
        int rc=poll(fds,2,5);check(rc>=0,"poll");
        if(fds[0].revents)peer_slow.ready_events(fds[0].revents,[&](const auto& f){if(f.command==141)got_slow=true;});
        if(fds[1].revents)peer_fast.ready_events(fds[1].revents,[&](const auto& f){if(f.command==166)got_fast=true;});
    }
    auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-t0).count();
    check(got_fast && !got_slow && elapsed<250,"slow TCP peer must not block fast peer");
    check(!peer_fast.send({106,std::vector<std::uint8_t>(100,1)}),"bounded write queue rejects oversized packet");
    std::cout<<"async-network-test=PASS faster-peer-before-slow=PASS elapsed_ms="<<elapsed<<" backpressure=PASS\n";
    return 0;
 }catch(const std::exception& e){std::cerr<<"async-network-test=FAIL "<<e.what()<<"\n";return 1;}
}
