// Gói 104 lúc bắt tay tới on_frame, không cần server thật (issue kênh xem #228).
// SDK giả (HTTP cục bộ) và server game giả trả lời đủ bắt tay tới 104:
//  - on_frame nhận 104 đúng một lần, body là bản gốc trên dây, sau on_role_loaded;
//  - các gói đăng nhập khác (20, 100–103, 105, 106) không qua on_frame.
#include "fake_game_server.hpp"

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
