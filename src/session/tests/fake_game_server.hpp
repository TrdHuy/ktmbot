#pragma once
// SDK giả (HTTP cục bộ) và gói server game giả, đủ để một kết nối đăng nhập mà không cần server thật.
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

// Mỗi test là một file thực thi, nên để trong namespace ẩn danh.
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
