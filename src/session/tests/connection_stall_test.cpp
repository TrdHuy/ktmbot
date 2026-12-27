// Worker đứng lâu rồi chạy lại (KiemTheMobile#278), không cần server thật. "Đứng" là test không gọi poll().
//  - Gói dồn trong socket nhiều gấp nhiều lần hàng đợi: bot vẫn online, nhận đủ, đúng thứ tự, log ghi lượt dồn.
//  - Server đóng kết nối sau khi gửi: các gói tới trước vẫn được xử lý rồi phiên mới kết thúc server_closed.
//  - Phiên kết thúc giữa lượt dồn: số gói chưa xử lý có trong log.
//  - Vượt giới hạn thật (lúc đăng nhập phải giữ gói lại): lý do có số gói chờ, giới hạn, thời gian đứng; cause bot_fault.
//  - Hạn chờ một bước rơi vào lúc đứng thì chờ tiếp; server im thật thì vẫn kết thúc network.
#include "fake_game_server.hpp"
#include <functional>
#include <optional>
#include <sstream>
#include <memory>

namespace {
constexpr int echo=150;   // core không xử lý gói này mà chuyển nguyên cho bên nghe

struct Capture {
    std::ostringstream text;std::streambuf* old;
    Capture():old(std::cout.rdbuf(text.rdbuf())){}
    ~Capture(){std::cout.rdbuf(old);}
    [[nodiscard]] bool has(const std::string& s)const{return text.str().find(s)!=std::string::npos;}
};

struct Session {
    int sdk_port=0,game_port=0,sdk,game,peer=-1;
    std::atomic<bool> stop{false};
    std::thread sdk_thread;
    std::unique_ptr<contracts::ConnectionPool> pool=session::make_connection_pool(1);
    std::unique_ptr<contracts::GameConnection> connection;
    std::vector<int> sent;std::size_t answered=0;
    std::vector<std::string> bodies;          // body gói echo theo thứ tự on_frame
    int silent_from=0;                        // server thôi trả lời từ lệnh này
    explicit Session(int timeout_ms=15000){
        sdk=listen_local(sdk_port);game=listen_local(game_port);
        sdk_thread=std::thread(serve_sdk,sdk,std::ref(stop));
        contracts::ConnectionConfig cfg;
        cfg.bot_id="b1";cfg.world_id="qa";cfg.user="ktt001";cfg.password="s"+std::to_string(now_ms());
        cfg.sdk_port=sdk_port;cfg.game_port=game_port;cfg.expected_role=5;cfg.lease_epoch=1;
        cfg.connect_timeout_ms=timeout_ms;
        cfg.owns_lease=[]{return true;};cfg.observe_gameplay=true;cfg.gameplay=true;
        connection=pool->open(cfg);
        connection->set_hooks({.on_sent=[this](int cmd,std::span<const std::uint8_t>){sent.push_back(cmd);}});
    }
    ~Session(){connection->close();if(peer>=0)::close(peer);stop=true;sdk_thread.join();::close(sdk);::close(game);}
    void poll(){
        pool->wait(5);
        connection->poll(now_ms(),[&](const ser::Frame& f,const auto&){
            if(f.command!=echo)return;
            bodies.emplace_back(f.body.begin(),f.body.end());
        });
    }
    void answer(){
        if(readable(game,0)){if(peer>=0)::close(peer);peer=::accept(game,nullptr,nullptr);}
        for(;answered<sent.size()&&peer>=0;++answered){
            const int cmd=sent[answered];
            if(silent_from&&cmd>=silent_from)return;
            switch(cmd){
            case 20: reply(20,uid+":acc:ticket:1");break;
            case 100:reply(100,"42:extra");break;
            case 101:reply(101,"1:5$0$2$Pt001$12$5$1_2_3_4_5");break;
            case 104:send_all(peer,server_frame(104,role_data()));break;
            case 105:reply(105,"5:1:2");break;
            case 106:reply(106,"5");break;
            default:break;
            }
        }
    }
    void reply(int cmd,const std::string& s){send_all(peer,server_frame(cmd,text(s)));}
    bool until(const std::function<bool()>& done,int limit_ms=10000){
        for(const auto end=now_ms()+std::uint64_t(limit_ms);now_ms()<end;){poll();answer();if(done())return true;}
        return false;
    }
    bool sent_command(int cmd)const{return std::find(sent.begin(),sent.end(),cmd)!=sent.end();}
    [[nodiscard]] bool online()const{return connection->phase()==contracts::ConnectionPhase::online;}
    // Dồn n gói vào socket của bot trong lúc bot đứng; gói thứ refuse_at (từ 0) là 32767.
    void flood(int n,int refuse_at=-1){
        ser::Bytes all;
        for(int i=0;i<n;++i){const auto f=server_frame(i==refuse_at?32767:echo,text(std::to_string(i)));all.insert(all.end(),f.begin(),f.end());}
        send_all(peer,all);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    [[nodiscard]] bool in_order(std::size_t n)const{
        if(bodies.size()!=n)return false;
        for(std::size_t i=0;i<n;++i)if(bodies[i]!=std::to_string(i))return false;
        return true;
    }
};

void backlog_is_processed(){
    Session s;
    expect(s.until([&]{return s.online();}),"vào game");
    if(!s.online()){std::cerr<<"error="<<s.connection->metrics().error<<"\n";return;}
    // 30 giây ở 43 gói/giây (cao nhất đo trong #278) là 1290 gói; thử gấp khoảng bốn lần.
    constexpr int frames=5000;
    s.flood(frames);
    Capture log;
    s.poll();
    expect(s.online(),"đứng lâu rồi chạy lại thì bot vẫn trong game");
    expect(s.in_order(frames),"một lần poll xử lý đủ gói đã tới, đúng thứ tự");
    expect(log.has("inbound-backlog=b1 frames=5000")&&log.has("queue-limit=512")&&log.has("stalled-ms="),"log ghi lượt dồn");
    expect(!log.has("inbound-dropped"),"không bỏ gói nào");
    s.poll();
    expect(s.online()&&!s.connection->ended(),"chơi tiếp ở nhịp sau");
}

void frames_before_close_are_processed(){
    Session s;
    expect(s.until([&]{return s.online();}),"vào game");
    s.flood(1000);
    ::shutdown(s.peer,SHUT_WR);
    expect(s.until([&]{return s.connection->ended().has_value();},3000),"server đóng thì phiên kết thúc");
    expect(s.connection->ended()&&s.connection->ended()->cause==contracts::SessionEndCause::server_closed,"cause server_closed");
    expect(s.in_order(1000),"gói tới trước khi server đóng vẫn được xử lý");
}

void session_ending_midway_logs_the_rest(){
    Session s;
    expect(s.until([&]{return s.online();}),"vào game");
    s.flood(1000,10);   // gói thứ 11 là 32767: server từ chối, phiên kết thúc giữa lượt dồn
    Capture log;
    s.poll();
    expect(s.bodies.size()==10,"phiên kết thúc thì thôi xử lý");
    expect(log.has("inbound-dropped=b1 frames=989"),"số gói chưa xử lý có trong log");
}

void real_overflow_is_explained(){
    Session s;s.silent_from=106;
    expect(s.until([&]{return s.sent_command(106);}),"tới bước PLAY");
    s.flood(600);
    s.poll();
    const auto end=s.connection->ended();
    expect(end&&end->cause==contracts::SessionEndCause::bot_fault,"hàng đợi của bot đầy là bot_fault");
    const auto why=end?end->reason:std::string{};
    expect(why.find("waiting=512")!=std::string::npos&&why.find("limit-frames=512")!=std::string::npos,"lý do có số gói chờ và giới hạn");
    const auto at=why.find("stalled-ms=");
    expect(at!=std::string::npos&&std::stoi(why.substr(at+11))>=300,"lý do có thời gian worker đứng");
}

void deadline_during_stall(){
    Session s(500);s.silent_from=105;
    expect(s.until([&]{return s.sent_command(105);}),"tới bước đồng bộ giờ");
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    s.poll();
    expect(!s.connection->ended(),"hạn chờ rơi vào lúc đứng: chưa kết thúc phiên");
    s.silent_from=0;
    expect(s.until([&]{return s.online();}),"server trả lời sau đó thì vào game");

    Session quiet(500);quiet.silent_from=105;
    expect(quiet.until([&]{return quiet.connection->ended().has_value();},4000),"server im thật thì vẫn hết hạn");
    expect(quiet.connection->ended()&&quiet.connection->ended()->cause==contracts::SessionEndCause::network,"hết hạn là network");
}
} // namespace

int main(){
    backlog_is_processed();
    frames_before_close_are_processed();
    session_ending_midway_logs_the_rest();
    real_overflow_is_explained();
    deadline_during_stall();
    if(failures)return 1;
    std::cout<<"session-connection-stall=PASS\n";
    return 0;
}
