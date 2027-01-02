// Gói thêm đồ (130) server gửi lúc đăng nhập (Lua OnLogin tặng ngựa, KiemTheMobile#73, #304): tới trước 104, giữa 104 và 105, hay
// giữa 105 và 106 đều phải có trong túi khi vào chơi, đúng một lần, và bộ não nhận được từng gói trước on_online.
#include "fake_game_server.hpp"

using I=std::int64_t;
int main(){
    int sdk_port=0,game_port=0;
    const int sdk=listen_local(sdk_port),game=listen_local(game_port);
    std::atomic<bool> stop{false};
    std::thread sdk_thread(serve_sdk,sdk,std::ref(stop));
    auto schema=std::make_shared<ser::Schema>(*role_schema());
    const auto goods=ser::build_schema({{"add_goods_data","int int int int int int int int text int int %text int text int",{{13,{I{-1}}}}}});
    schema->insert(goods->begin(),goods->end());
    ktmcore::session::install_world_layouts(*schema);
    const auto add=[&](I db,I item){
        const auto body=ser::encode_message(*schema,"add_goods_data",{{1,{I{5}}},{2,{db}},{3,{item}},{4,{I{0}}},{5,{I{1}}},{6,{I{1}}},{7,{I{0}}},
            {8,{I{1}}},{9,{std::string("2027-01-25 10$00$00")}},{10,{I{100}}},{11,{db}},{12,{ser::Object{}}},{13,{I{-1}}},{14,{std::string{}}},{15,{I{0}}}});
        if(!body)std::abort();
        return server_frame(130,*body);
    };
    // Thiên Võ Đường (KiemTheMobile#517): 50155 tới trước 106.
    schema->insert({"dojo_state",ser::build_schema({{"dojo_state","int int int text text int int int int int int - - int text",{}}})->at("dojo_state")});
    const auto dojo=[&](I stage){return server_frame(50155,*ser::encode_message(*schema,"dojo_state",{{1,{stage}}}));};
    const auto pool=session::make_connection_pool(2);
    contracts::ConnectionConfig cfg;
    cfg.bot_id="b1";cfg.world_id="qa";cfg.user="ktt001";
    cfg.password="s"+std::to_string(now_ms());    // dựng lúc chạy
    cfg.sdk_port=sdk_port;cfg.game_port=game_port;cfg.expected_role=5;cfg.lease_epoch=1;
    cfg.owns_lease=[]{return true;};
    cfg.observe_gameplay=true;cfg.catalog=schema;

    std::vector<int> sent;std::size_t added=0,added_before_online=0;bool online=false;
    auto c=pool->open(cfg);
    c->set_hooks({.on_role_loaded=[](const contracts::SessionIdentity&){return true;},
                  .on_online=[&](const contracts::SessionIdentity&){online=true;added_before_online=added;},
                  .on_sent=[&](int cmd,std::span<const std::uint8_t>){sent.push_back(cmd);}});
    std::vector<ser::Bytes> beats;
    const contracts::GameConnection::OnFrame on_frame=[&](const ser::Frame& f,const auto& event){
        if(f.command==23)beats.push_back(f.body);
        if(f.command==130&&event.handled)++added;
    };
    std::size_t answered=0;int peer=-1;
    const auto deadline=now_ms()+10000;
    while(now_ms()<deadline&&!online){
        pool->wait(10);
        c->poll(now_ms(),on_frame);
        if(readable(game,0)){if(peer>=0)::close(peer);peer=::accept(game,nullptr,nullptr);}
        if(peer>=0&&readable(peer,0)){char buf[4096];(void)::recv(peer,buf,sizeof buf,MSG_DONTWAIT);}
        for(;answered<sent.size()&&peer>=0;++answered){
            switch(sent[answered]){
            case 20: send_all(peer,server_frame(20,text(uid+":acc:ticket:1")));break;
            case 100:send_all(peer,server_frame(100,text("42:extra")));break;
            case 101:send_all(peer,server_frame(101,text("1:5$0$2$Pt001$12$5$1_2_3_4_5")));break;
            case 104:send_all(peer,add(40,900));send_all(peer,server_frame(104,role_data()));send_all(peer,add(50,901));break;
            case 105:send_all(peer,server_frame(105,text("5:1")));send_all(peer,dojo(6));send_all(peer,add(60,902));send_all(peer,add(50,901));break;   // 50 lặp lại
            case 106:send_all(peer,server_frame(106,text("5")));break;
            default:break;
            }
        }
    }
    if(!online)std::cerr<<"error="<<c->metrics().error<<"\n";
    expect(online,"vào chơi (106)");
    expect(added_before_online==4,"bộ não nhận đủ gói 130 tới sớm, trước on_online");
    const auto view=c->view();
    expect(view.trying()&&view.dojo->stage==6,"50155 tới trước 106 không bị mất");
    std::vector<I> bag;bool until=false;
    if(view.server_state)for(const auto& row:view.server_state->goods.storage.rows(0))for(const auto& [tag,value]:row){
        if(tag==1)bag.push_back(std::get<I>(value.data));
        if(tag==6)until=std::get<std::string>(value.data)=="2027-01-25 10:00:00";
    }
    expect(bag==std::vector<I>({40,50,60}),"vừa vào game túi có đủ đồ tới sớm, mỗi món một dòng");
    expect(until,"giữ hạn dùng");
    // Nhịp tim (SCClientHeart) mang giờ máy chủ: đã online thì cũng tới on_frame, đủ body (KiemTheMobile#331).
    const auto beat_schema=ser::build_schema({{"heart","int int long",{}}});
    const auto beat=ser::encode_message(*beat_schema,"heart",{{1,{I{5}}},{2,{I{1}}},{3,{I{63900000000000}}}});
    if(online&&beat)send_all(peer,server_frame(23,*beat));
    for(const auto until=now_ms()+3000;beats.empty()&&now_ms()<until;){pool->wait(10);c->poll(now_ms(),on_frame);}
    expect(beat&&beats.size()==1&&beats[0]==*beat,"nhịp tim tới on_frame đúng một lần, nguyên body");
    c->close();if(peer>=0)::close(peer);
    stop=true;sdk_thread.join();::close(sdk);::close(game);
    if(failures)return 1;
    std::cout<<"session-connection-early-goods=PASS\n";
    return 0;
}
