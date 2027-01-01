// make_looter (B4): nhặt mọi món rơi của mình mà GameData biết, không cần file luật duyệt tay map x vật phẩm.
#include "../contract/loot.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
using namespace t;
namespace g=ktmbot::gameplay;
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    // Món rơi ở map 38 không nằm trong luật nhặt đồ cũ (chỉ có 501 ở map 35).
    c::ItemDef stuff;stuff.id=2950;stuff.genre=18;stuff.stack=10;d->item_list[2950]=stuff;
    return d;
}
static void pack(World& w,I owner,I item,I auto_id,I team=-1,I x=110){
    auto raw=s::encode_message(w.schema,"new_goods_pack_data",{{1,{owner}},{2,{auto_id}},{3,{x}},{4,{I(100)}},
        {5,{item}},{6,{I(12345)}},{7,{team}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
    check(bool(raw),"gói rơi đồ 147");
    (void)w.receiver.world.receive({147,*raw},w.schema,true,I(w.now));
}
int main(){try{
    {
        MockMover m;World w;w.bind(6,1,1);
        auto l=g::loot::make_looter({m});l->set_behavior_config(fixture::behavior());
        check(w.tick(*l)==c::TickResult::idle&&!l->has_pending_drop()&&w.sent.empty(),"không có GameData thì nghỉ");
        auto none=g::loot::make_looter({m,data()});
        check(w.tick(*none)==c::TickResult::failed&&!none->status().reason.empty(),
              "chưa nhận config hành vi thì dừng, không có giá trị dự phòng");
    }
    {   // Món rơi của mình ở map 38, có ItemDef: nhặt (gửi 150).
        MockMover m;World w;
        auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        w.bind(38,100,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));   // sức chứa túi
        check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
        auto l=g::loot::make_looter({m,data()});l->set_behavior_config(fixture::behavior());
        check(w.tick(*l)==c::TickResult::idle,"chưa có đồ rơi thì nghỉ");
        check(w.receiver.world.items.contains(2950),"danh mục vật phẩm của core nạp từ GameData");
        pack(w,99,2950,300);   // của người khác: không nhặt
        w.receiver.world.items.insert(4444);
        pack(w,17,4444,302);   // GameData không biết: không nhặt
        pack(w,17,2950,301);
        for(int i=0;i<10&&std::count(w.sent.begin(),w.sent.end(),150)==0;++i)w.tick(*l);
        check(std::count(w.sent.begin(),w.sent.end(),150)==1,"nhặt món GameData biết, không cần luật map x vật phẩm");
        check(l->has_pending_drop(),"đang chờ server xác nhận nhặt");
    }
    {   // Ca chạy thật nhiệm vụ 139: Mover không tới được đồ rơi (không có đường) thì bỏ món đó, không đòi đi mãi.
        MockMover m;World w;
        auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        w.bind(38,600,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));
        check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
        auto l=g::loot::make_looter({m,data()});l->set_behavior_config(fixture::behavior());
        (void)w.tick(*l);
        pack(w,17,2950,301);   // ở (110, 100), cách bot 490: phải đi tới
        c::TickResult last=c::TickResult::working;
        for(int i=0;i<10;++i)last=w.tick(*l);
        check(m.goals.size()==1&&m.goals[0].at.x==110&&m.goals[0].at.y==100,"đi tới đồ rơi đúng một lần");
        check(last==c::TickResult::idle&&!l->has_pending_drop()&&w.sent.empty(),"Mover không tới được: bỏ món, nhường bộ não");
    }
    {   // Khóa loot = false: không nhặt dù có món rơi của mình; bật lại (config mới, không dựng lại Looter) thì nhặt.
        MockMover m;World w;
        auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        w.bind(38,100,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));
        check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
        auto l=g::loot::make_looter({m,data()});l->set_behavior_config(fixture::behavior(R"({"loot":false})"));
        (void)w.tick(*l);
        pack(w,17,2950,301);
        for(int i=0;i<10;++i)check(w.tick(*l)==c::TickResult::idle,"loot = false: nghỉ");
        check(w.sent.empty()&&m.goals.empty()&&!l->has_pending_drop(),"loot = false: không gửi 150, không đi tới đồ rơi");
        l->set_behavior_config(fixture::behavior(R"({"loot":true})"));
        for(int i=0;i<10&&std::count(w.sent.begin(),w.sent.end(),150)==0;++i)w.tick(*l);
        check(std::count(w.sent.begin(),w.sent.end(),150)==1,"bật lại loot ở quyết định kế tiếp thì nhặt");
    }
    {   // loot_radius từ config: đồ rơi cách 490 nằm ngoài bán kính 300 thì không đi tới; bán kính 1200 thì đi.
        auto run=[](const std::string& cfg){
            MockMover m;World w;
            auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
            check(bool(schema),"schema thử");w.schema=*schema;
            w.bind(38,600,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));
            check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
            auto l=g::loot::make_looter({m,data()});l->set_behavior_config(fixture::behavior(cfg));
            (void)w.tick(*l);
            pack(w,17,2950,301);
            for(int i=0;i<6;++i)(void)w.tick(*l);
            return m.goals.size();
        };
        check(run(R"({"loot_radius":300})")==0,"đồ rơi ngoài loot_radius: không đi tới");
        check(run(R"({"loot_radius":1200})")==1,"đồ rơi trong loot_radius: đi tới");
    }
    // 175, 30/12/2026 00:32, ktt3132d03: đã gửi 150 thì món rơi hết giờ (148 "<gói>:-1") hoặc người khác nhặt trước (148 "<gói>:<mã họ>").
    // Server xóa gói mà không trao món cho mình: đóng lần nhặt là bị từ chối, bỏ món đó, chơi tiếp; không dừng bot.
    for(const std::string to:{"-1","99"}){
        MockMover m;World w;
        auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        w.bind(38,100,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));
        check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
        auto l=g::loot::make_looter({m,data()});l->set_behavior_config(fixture::behavior());
        (void)w.tick(*l);
        pack(w,17,2950,301);
        const auto takes=[&]{return std::count(w.sent.begin(),w.sent.end(),150);};
        for(int i=0;i<10&&!takes();++i)w.tick(*l);
        check(takes()==1&&l->status().busy,"đã gửi nhặt, đang chờ (148 "+to+")");
        const auto text="301:"+to;
        w.with([&](c::GameIo& io){l->observe({148,s::Bytes(text.begin(),text.end())},{},io);return 0;});
        check(w.tick(*l)!=c::TickResult::failed&&!l->status().busy,"món rơi mất: không dừng, không treo (148 "+to+")");
        check(w.finished==std::vector{c::RequestPhase::rejected},"ý định nhặt đóng một lần, bị từ chối (148 "+to+")");
        for(int i=0;i<10;++i)check(w.tick(*l)!=c::TickResult::failed,"chạy tiếp");
        check(takes()==1,"không nhặt lại món đã mất (148 "+to+")");
        pack(w,17,2950,302);
        for(int i=0;i<30&&takes()<2;++i)w.tick(*l);
        check(takes()==2,"món rơi sau vẫn nhặt (148 "+to+")");
    }
    {   // Looter::dropped (#331): đếm món server ghi bot là chủ, mỗi món một lần, kể cả khi tắt nhặt.
        MockMover m;World w;
        auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;w.bind(38,100,100);
        auto l=g::loot::make_looter({m,data()});l->set_behavior_config(fixture::behavior(R"({"loot":false})"));
        const auto drop=[&](I owner,I item,I auto_id){
            const auto raw=s::encode_message(w.schema,"new_goods_pack_data",{{1,{owner}},{2,{auto_id}},{3,{I(110)}},{4,{I(100)}},
                {5,{item}},{6,{I(12345)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
            check(bool(raw),"gói rơi đồ 147");
            w.with([&](c::GameIo& io){l->observe({147,*raw},{},io);return 0;});
        };
        check(l->dropped(2950)==0,"chưa rơi gì");
        drop(17,2950,301);drop(17,2950,301);
        check(l->dropped(2950)==1,"gửi lại cùng một món rơi (vào lại tầm nhìn): đếm một lần");
        drop(17,2950,302);drop(99,2950,303);drop(17,4444,304);
        check(l->dropped(2950)==2,"món của người khác không tính");
        check(l->dropped(4444)==1&&l->dropped(1)==0,"đếm riêng từng vật phẩm, kể cả món GameData không biết");
        check(w.sent.empty(),"chỉ đếm, không nhặt");
    }
    {   // Nhặt theo chỉ định (KiemTheMobile#466): món của đội cũng nhặt, đúng món được chỉ, thôi giữa đường thì không gửi gì.
        struct Field {
            MockMover m;World w;std::unique_ptr<g::Looter> l;
            Field(){
                auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
                check(bool(schema),"schema thử");w.schema=*schema;
                w.bind(38,100,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));
                check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
                l=g::loot::make_looter({m,data()});l->set_behavior_config(fixture::behavior(R"({"loot":false})"));
                w.observe(*l,1,{});   // vào thẳng trận, chưa tick lần nào: vẫn phải biết danh mục món
            }
            std::vector<I> ours(){std::vector<I> o;w.with([&](c::GameIo& io){for(const auto& d:l->ours(io))o.push_back(d.id);return 0;});return o;}
            std::ptrdiff_t takes()const{return std::count(w.sent.begin(),w.sent.end(),150);}
        };
        Field f;f.w.receiver.world.character.role.set(34,I(1));
        pack(f.w,17,2950,301,-1,300);pack(f.w,99,2950,302,7,110);pack(f.w,99,2950,303,8,110);pack(f.w,99,2950,304,-1,110);
        check(f.ours()==std::vector<I>{301},"không ở đội nào: chỉ món của mình");
        f.w.receiver.world.team.bind(7,99);
        check(f.ours()==std::vector<I>({302,301}),"món của đội mình, gần trước; của đội khác thì không");
        check(!f.l->take(303)&&f.l->take(301)&&!f.l->take(302),"món lạ, hoặc đang bận: không nhận");
        for(int i=0;i<6&&f.m.goals.empty();++i)(void)f.w.tick(*f.l);
        check(f.m.goals.size()==1&&f.m.goals[0].at.x==300&&f.takes()==0,"đi tới đúng món được chỉ, không đụng món ở gần");
        Field n;n.w.receiver.world.team.bind(7,99);pack(n.w,99,2950,302,7,110);(void)n.ours();check(n.l->take(302),"nhận");
        for(int i=0;i<10&&!n.takes();++i)(void)n.w.tick(*n.l);
        check(n.takes()==1&&n.l->has_pending_drop(),"nhặt món của đồng đội");
        for(int i=0;i<5;++i)(void)n.w.tick(*n.l);check(n.takes()==1,"một lần thôi");
        Field q;pack(q.w,17,2950,301,-1,110);(void)q.ours();check(q.l->take(301),"nhận");q.l->stop_take();
        for(int i=0;i<10;++i)(void)q.w.tick(*q.l);
        check(q.takes()==0&&!q.l->has_pending_drop(),"thôi trước khi gửi: không có gói nhặt");
        Field full;full.w.receiver.world.character.role.set(25,I(0));pack(full.w,17,2950,301);check(full.ours().size()==1&&!full.l->take(301),"túi đầy: thấy món nhưng không nhận");
    }
    std::cout<<"gameplay-loot=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-loot=FAIL "<<e.what()<<"\n";return 1;}}
