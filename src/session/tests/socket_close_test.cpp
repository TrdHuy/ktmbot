// Đóng socket không gây TCP reset (lỗi đã gặp ở PR #27: server ghi client_reset:true).
// Dựng cặp socket cục bộ: server đẩy dữ liệu mà bot chưa đọc, rồi bot đóng.
//  - close() thẳng: server nhận RST (ECONNRESET). Đây là đối chứng, chứng minh test bắt được lỗi.
//  - begin_graceful_close + drain_socket: server nhận FIN (recv trả 0), vẫn gửi tiếp được, không lỗi.
#include "../socket_close.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

namespace {
int failures=0;
void expect(bool ok,const char* what){if(!ok){++failures;std::cerr<<"FAIL "<<what<<"\n";}}
void settle(){std::this_thread::sleep_for(std::chrono::milliseconds(50));}

struct Pair {int server=-1,client=-1;};
Pair connect_pair(){
    int listener=::socket(AF_INET,SOCK_STREAM,0);
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    socklen_t len=sizeof addr;
    if(listener<0||::bind(listener,reinterpret_cast<sockaddr*>(&addr),len)!=0||::listen(listener,1)!=0||
       ::getsockname(listener,reinterpret_cast<sockaddr*>(&addr),&len)!=0)std::abort();
    Pair p;
    p.client=::socket(AF_INET,SOCK_STREAM,0);
    if(p.client<0||::connect(p.client,reinterpret_cast<sockaddr*>(&addr),len)!=0)std::abort();
    p.server=::accept(listener,nullptr,nullptr);
    if(p.server<0)std::abort();
    ::close(listener);
    return p;
}
bool push(int fd,std::size_t n){
    const std::vector<char> data(n,'x');
    return ::send(fd,data.data(),data.size(),MSG_NOSIGNAL)==static_cast<ssize_t>(n);
}
// Kết quả server đọc thấy: 0 = FIN, -errno = lỗi (ECONNRESET là RST), 1 = còn dữ liệu/chưa có gì.
int server_sees(int fd){
    char buf[256];
    const ssize_t n=::recv(fd,buf,sizeof buf,MSG_DONTWAIT);
    if(n==0)return 0;
    if(n<0)return errno==EAGAIN||errno==EWOULDBLOCK?1:-errno;
    return 1;
}
} // namespace

int main(){
    using namespace ktmbot::session;
    {   // Đối chứng: close() khi còn dữ liệu chưa đọc thì gửi RST.
        auto p=connect_pair();
        expect(push(p.server,4096),"server gửi được");
        settle();
        ::close(p.client);
        settle();
        expect(server_sees(p.server)==-ECONNRESET,"đối chứng: close() thẳng gây RST");
        ::close(p.server);
    }
    {   // Đóng bằng FIN: server thấy EOF, vẫn đẩy tiếp gói (nhịp tim) mà không bị reset.
        auto p=connect_pair();
        expect(push(p.server,4096),"server gửi được");
        settle();
        expect(begin_graceful_close(p.client),"còn chờ server đóng");
        settle();
        expect(server_sees(p.server)==0,"server nhận FIN, không phải RST");
        expect(push(p.server,4096),"server gửi tiếp sau FIN");
        settle();
        expect(!drain_socket(p.client),"chưa EOF thì chưa đóng");
        expect(push(p.server,1024),"không có RST sau khi bot đọc bỏ");
        int err=0;socklen_t len=sizeof err;
        expect(::getsockopt(p.server,SOL_SOCKET,SO_ERROR,&err,&len)==0&&err==0,"server không có lỗi socket");
        ::close(p.server);
        settle();
        expect(drain_socket(p.client),"server đóng thì drain trả EOF");
        ::close(p.client);
    }
    {   // Server đã đóng trước: close() được ngay.
        auto p=connect_pair();
        ::close(p.server);
        settle();
        expect(!begin_graceful_close(p.client),"server đã đóng thì không phải chờ");
        ::close(p.client);
    }
    expect(!begin_graceful_close(-1)&&drain_socket(-1),"fd không hợp lệ");
    if(failures)return 1;
    std::cout<<"session-socket-close=PASS\n";
    return 0;
}
