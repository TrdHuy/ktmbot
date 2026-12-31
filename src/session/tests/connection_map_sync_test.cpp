// Đổi map mà server không gửi gói đồng bộ (KiemTheMobile#455): báo lại 124; server im hẳn thì kết thúc đúng hạn.
#include "fake_game_server.hpp"

static std::shared_ptr<const ser::Schema> map_schema(){
    auto s=ser::build_schema({{"role_data","long text int int int int int int int int int int int int",{}},
        {"scmap_change","int int int int int int int uint",{}},{"g2_c_move_speed_changed","int int",{}}});
    if(!s)std::abort();
    return std::make_shared<const ser::Schema>(std::move(*s));
}
// answer_at: server trả gói đồng bộ ở lần 124 thứ mấy kể từ lúc đổi map; 0 là không bao giờ.
static void change_map(int answer_at){
    constexpr int timeout=1500;
    int sdk_port=0,game_port=0;
    const int sdk=listen_local(sdk_port),game=listen_local(game_port);
    std::atomic<bool> stop{false};
    std::thread sdk_thread(serve_sdk,sdk,std::ref(stop));
    const auto pool=session::make_connection_pool(2);
    contracts::ConnectionConfig cfg;
    cfg.bot_id="b1";cfg.world_id="qa";cfg.user="ktt001";
    cfg.password="s"+std::to_string(now_ms());
    cfg.sdk_port=sdk_port;cfg.game_port=game_port;cfg.expected_role=5;cfg.lease_epoch=1;
    cfg.owns_lease=[]{return true;};
    cfg.observe_gameplay=true;cfg.catalog=map_schema();cfg.connect_timeout_ms=timeout;cfg.region_enter_delay_ms=100;
    std::vector<int> sent;bool online=false,entered=false,ended=false;
    contracts::SessionEndCause cause{};std::string reason;std::uint64_t ended_at=0,first_enter=0;
    auto c=pool->open(cfg);
    c->set_hooks({.on_role_loaded=[](const contracts::SessionIdentity&){return true;},
                  .on_online=[&](const contracts::SessionIdentity&){online=true;},
                  .on_region_entered=[&](const contracts::SessionIdentity&){entered=true;},
                  .on_ended=[&](const contracts::SessionIdentity&,const contracts::SessionEnd& e){ended=true;cause=e.cause;reason=e.reason;ended_at=now_ms();},
                  .on_sent=[&](int cmd,std::span<const std::uint8_t>){sent.push_back(cmd);}});
    const auto message=[&](int command,const char* name,ser::Object row){
        auto body=ser::encode_message(*cfg.catalog,name,row);if(!body)std::abort();return server_frame(command,*body);};
    using I=std::int64_t;
    std::size_t answered=0;int peer=-1,enters=0;bool moved=false;
    const auto limit=now_ms()+8000;
    while(now_ms()<limit&&!entered&&!ended){
        pool->wait(10);
        c->poll(now_ms(),[](const ser::Frame&,const auto&){});
        if(readable(game,0)){if(peer>=0)::close(peer);peer=::accept(game,nullptr,nullptr);}
        if(peer>=0&&readable(peer,0)){char buf[4096];(void)::recv(peer,buf,sizeof buf,MSG_DONTWAIT);}
        for(;answered<sent.size()&&peer>=0;++answered){
            switch(sent[answered]){
            case 20: send_all(peer,server_frame(20,text(uid+":acc:ticket:1")));break;
            case 100:send_all(peer,server_frame(100,text("42:extra")));break;
            case 101:send_all(peer,server_frame(101,text("1:5$0$2$Pt001$12$5$1_2_3_4_5")));break;
            case 104:send_all(peer,server_frame(104,role_data()));break;
            case 105:send_all(peer,server_frame(105,text("5:1:1")));break;
            case 106:send_all(peer,server_frame(106,text("5")));break;
            case 124:
                if(!moved)break;
                if(++enters==1)first_enter=now_ms();
                if(enters==answer_at)send_all(peer,message(45019,"g2_c_move_speed_changed",{{1,{I{5}}},{2,{I{12}}}}));
                break;
            default:break;
            }
        }
        if(online&&!moved&&peer>=0){
            moved=true;
            send_all(peer,message(123,"scmap_change",{{1,{I{5}}},{3,{I{23}}},{4,{I{4041}}},{5,{I{2443}}},{6,{I{3}}},{7,{I{-1}}}}));
        }
    }
    expect(online&&moved,"vào game rồi server đổi map");
    if(answer_at){
        if(!entered)std::cerr<<"reason="<<reason<<" enters="<<enters<<"\n";
        expect(entered&&!ended,"có gói đồng bộ thì vào map, không rớt");
        expect(enters==answer_at,"báo vào map đúng số lần cần");
    }else{
        expect(ended&&!entered&&cause==contracts::SessionEndCause::network,"server im hẳn: kết thúc phiên vì mạng");
        expect(enters>=2&&enters<=4,"có báo lại, không dồn dập");
        const auto waited=ended_at-first_enter;
        expect(waited+300>=std::uint64_t(timeout)&&waited<std::uint64_t(timeout)+1000,"đúng hạn cũ, báo lại không kéo dài hạn");
    }
    c->close();if(peer>=0)::close(peer);
    stop=true;sdk_thread.join();::close(sdk);::close(game);
}
int main(){
    change_map(1);change_map(2);change_map(0);
    if(failures)return 1;
    std::cout<<"session-connection-map-sync=PASS\n";
    return 0;
}
