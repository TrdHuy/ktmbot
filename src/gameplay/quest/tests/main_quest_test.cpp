// make_main_quest với cổng giả: săn quái giao cho Hunter, đi tới NPC giao cho Mover, mua giao cho Buyer, chế đồ giao
// cho Crafter (B4), dùng vật phẩm theo dịch vụ consume của GameData (B4, không còn file luật duyệt tay).
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
using namespace t;
namespace g=ktmbot::gameplay;
// Config hành vi của test: mặc định của repo với nhịp và sai số như các ca chạy nhanh (không có file npc-probe
// nên không dò NPC), cộng ghi đè từng ca.
static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"move_wait_ms":10000,"reply_ms":3000,"search_limit":2000,)"
        R"("max_waypoints":64,"origin_tolerance":20,"arrival_tolerance":10,"npc_probe_attempts":0)"+
        (extra.empty()?"":","+extra)+"}");
}

struct MockHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;unsigned stops=0;bool accept=true;
    bool hunt(const g::HuntGoal& h)override{goals.push_back(h);return accept;}
    void stop()override{++stops;}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,accept?"":"đánh không lại quái 2201"};}
};
struct MockBuyer final : g::Buyer {
    std::vector<g::PurchaseGoal> goals;
    bool buy(const g::PurchaseGoal& p)override{goals.push_back(p);return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockBuilder final : g::Builder {
    bool points_pending(const c::GameIo&)const override{return false;}
    std::vector<g::FactionGoal> goals;bool accept=true;int joined=0;std::string reason;
    bool join_faction(const g::FactionGoal& f)override{goals.push_back(f);return accept;}
    int faction()const override{return joined;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,reason};}
};
struct MockCrafter final : g::Crafter {
    std::vector<g::CraftGoal> goals;bool accept=true;c::TickResult result=c::TickResult::working;
    bool craft(const g::CraftGoal& goal)override{if(accept)goals.push_back(goal);return accept;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return result;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {result==c::TickResult::working,accept?"":"thiếu nguyên liệu"};}
};
static std::shared_ptr<Data> data(c::QuestTarget target){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(35);
    d->npc_spots.push_back({35,3583,{150,100}});
    d->gate_list.push_back({6,7,{300,100},60,35,{100,100}});
    d->monsters.push_back({35,2201,5,"Quái",true,{{{300,300},100,5}}});
    c::QuestDef q;q.id=117;q.kind=0;q.min_level=1;q.accept_npc=3583;q.finish_npc=3583;q.accept_map=q.finish_map=35;
    q.target=target;q.target_map=35;q.target_id=2201;q.target_count=2;
    if(target==c::QuestTarget::monster_drop)q.target_item=900;
    d->quests[117]=q;d->chain={117};return d;
}
struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockCrafter crafter;World w;
    std::unique_ptr<g::Activity> quest;
    explicit Rig(std::shared_ptr<Data> d,const std::string& extra="",bool with_crafter=true,bool configured=true){
        quest=g::quest::make_main_quest(std::move(d),{mover,hunter,buyer,builder,clicks,with_crafter?&crafter:nullptr});
        if(configured)quest->set_behavior_config(cfg(extra));
    }
};
static s::List active(I progress){return s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{progress}}}}};}

int main(){try{
    check(g::quest::supported(c::QuestTarget::kill_monster)&&g::quest::supported(c::QuestTarget::talk)&&
          g::quest::supported(c::QuestTarget::join_faction)&&g::quest::supported(c::QuestTarget::crafting)&&
          g::quest::supported(c::QuestTarget::collect),"TaskType có handler");
    ktmcore::session::WorldEvent joined;joined.task=std::vector<std::int32_t>{33,117,1,0,0};
    {   // Vào phái: giao Builder đúng một lần, không gửi gói khi chờ; có phái và tiến độ 139 thì về NPC trả.
        Rig r(data(c::QuestTarget::join_faction));r.w.bind(35,400,400,active(0));
        for(int i=0;i<4;++i)r.w.tick(*r.quest);
        check(r.builder.goals.size()==1&&r.builder.goals[0].faction==0&&r.builder.goals[0].branch==0&&
              r.builder.goals[0].why=="nhiệm vụ 117","gọi Builder đúng một lần, phái ngẫu nhiên");
        check(r.w.sent.empty()&&r.mover.goals.empty()&&!r.quest->status().busy,"chờ Builder, không gửi gói, không đi");
        auto f=r.quest->focus();check(f&&f->task==117&&f->target==c::QuestTarget::join_faction&&!f->ready,"focus: đang vào phái");
        r.builder.joined=4;r.w.tick(*r.quest);
        check(r.mover.goals.empty(),"có phái nhưng chưa có tiến độ thì chờ");
        r.w.observe(*r.quest,139,joined);r.w.tick(*r.quest);
        check(r.builder.goals.size()==1&&r.mover.goals.size()==1&&r.mover.goals[0].at.x==150&&
              r.mover.goals[0].why=="task=117 npc=3583","đủ tiến độ thì về NPC trả");
    }
    {   // Đã có phái: không gọi Builder, tiến độ đủ thì trả như thường.
        Rig r(data(c::QuestTarget::join_faction));r.builder.joined=4;r.w.bind(35,400,400,active(0),5,4);r.w.tick(*r.quest);
        check(r.builder.goals.empty()&&r.mover.goals.empty()&&r.w.sent.empty(),"đã có phái: chỉ chờ tiến độ");
        r.w.observe(*r.quest,139,joined);r.w.tick(*r.quest);
        check(r.builder.goals.empty()&&r.mover.goals.size()==1,"đã có phái: trả nhiệm vụ");
    }
    {   // Builder từ chối thì chặn với lý do của Builder.
        Rig r(data(c::QuestTarget::join_faction));r.builder.accept=false;r.builder.reason="túi cần 3 ô trống";
        r.w.bind(35,400,400,active(0));r.w.tick(*r.quest);
        check(r.quest->status().reason=="túi cần 3 ô trống"&&r.w.sent.empty(),"chặn theo lý do của Builder");
    }
    {   // Mất kết nối khi đang chờ vào phái: phiên sau chưa có phái thì giao lại.
        Rig r(data(c::QuestTarget::join_faction));r.w.bind(35,400,400,active(0));r.w.tick(*r.quest);
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        r.quest->interrupted(finish);++r.w.id.connection_generation;r.w.tick(*r.quest);
        check(r.builder.goals.size()==2,"giao lại sau khi mất kết nối");
    }
    {   // Đang làm nhiệm vụ săn quái: giao cho Hunter đúng quái, số lượng, map; xong thì dừng Hunter và về NPC.
        Rig r(data(c::QuestTarget::kill_monster));r.w.bind(35,400,400,active(0));
        check(r.quest->id()=="main_quest"&&r.w.with([&](c::GameIo& io){return r.quest->ready(io);}),"hoạt động main_quest sẵn sàng");
        r.w.tick(*r.quest);
        check(r.hunter.goals.size()==1&&r.hunter.goals[0].monster==2201&&r.hunter.goals[0].kills==2&&
              r.hunter.goals[0].map==35&&r.hunter.goals[0].why=="117","Hunter nhận đúng mục tiêu");
        auto f=r.quest->focus();
        check(f&&f->task==117&&f->target==c::QuestTarget::kill_monster&&f->progress==0&&!f->ready&&f->db_id==33,"focus: đang săn nhiệm vụ 117");
        ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,117,2,0,0};
        r.w.observe(*r.quest,139,ev);
        f=r.quest->focus();check(f&&f->progress==2&&f->ready,"focus: đủ tiến độ");
        r.w.tick(*r.quest);
        check(r.hunter.stops==1,"đủ tiến độ thì dừng Hunter");
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==35&&r.mover.goals[0].at.x==150&&
              r.mover.goals[0].why=="task=117 npc=3583","về NPC trả nhiệm vụ qua Mover");
        check(r.w.sent.empty(),"quest không tự gửi gói di chuyển");
    }
    {   // monster_drop: mục tiêu là vật phẩm rơi.
        Rig r(data(c::QuestTarget::monster_drop));r.w.bind(35,400,400,active(0));r.w.tick(*r.quest);
        check(r.hunter.goals.size()==1&&r.hunter.goals[0].drop_item==900&&r.hunter.goals[0].drop_count==2&&r.hunter.goals[0].kills==0,"rơi đồ");
    }
    {   // Chưa nhận, NPC ở map khác: Mover đi sang map của NPC.
        Rig r(data(c::QuestTarget::kill_monster));r.w.bind(6,100,100);r.w.tick(*r.quest);
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==35,"NPC ở map khác: giao Mover đi map đó");
        r.mover.accept=false;Rig x(data(c::QuestTarget::kill_monster));x.mover.accept=false;x.w.bind(6,100,100);x.w.tick(*x.quest);
        check(x.w.sent.empty()&&x.quest->status().reason.find("not reachable")!=std::string::npos,"Mover từ chối thì báo chặn rõ");
    }
    {   // Cùng mã NPC ở nhiều map (DestMapCode âm): đi tới chỗ ít chặng cổng nhất, không theo thứ tự config.
        // Config liệt kê chỗ ở map 90 (3 chặng 6→28→91→90) trước chỗ ở map 35 (1 chặng 6→35).
        auto d=data(c::QuestTarget::kill_monster);d->add_map(28);d->add_map(91);d->add_map(90);
        d->npc_spots.insert(d->npc_spots.begin(),c::NpcSpot{90,3583,{150,100}});
        d->gate_list.push_back({6,8,{100,300},60,28,{100,100}});
        d->gate_list.push_back({28,9,{300,100},60,91,{100,100}});
        d->gate_list.push_back({91,10,{300,100},60,90,{100,100}});
        Rig r(d);r.w.bind(6,100,100);r.w.tick(*r.quest);
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==35,"NPC nhiều map: chọn map ít chặng nhất");
        // Map gần hơn vượt cấp bot thì không tính đường đó.
        auto e=data(c::QuestTarget::kill_monster);e->maps[35].level=99;e->add_map(90);
        e->npc_spots.push_back(c::NpcSpot{90,3583,{150,100}});
        e->gate_list.push_back({6,8,{100,300},60,90,{100,100}});
        Rig x(e);x.w.bind(6,100,100);x.w.tick(*x.quest);
        check(x.mover.goals.size()==1&&x.mover.goals[0].map==90,"map vượt cấp thì đi chỗ khác đủ cấp");
    }
    {   // Mua: vật phẩm mục tiêu lấy từ QuestDef::target_items (PropsName), giao cho Buyer.
        auto d=data(c::QuestTarget::buy);d->quests[117].target_items={{128,2}};
        Rig r(d);r.w.bind(35,400,400,active(0));r.w.tick(*r.quest);
        check(r.buyer.goals.size()==1&&r.buyer.goals[0].offer.item==128&&r.buyer.goals[0].count==2&&
              r.buyer.goals[0].offer.npc==2201&&r.buyer.goals[0].why=="task=117","mua đúng vật phẩm mục tiêu");
        Rig none(data(c::QuestTarget::buy));none.w.bind(35,400,400,active(0));none.w.tick(*none.quest);
        check(none.buyer.goals.empty()&&none.quest->status().reason.find("target item")!=std::string::npos,"thiếu vật phẩm mục tiêu thì chặn");
    }
    {   // B4. Nhiệm vụ chế (TaskType 10): giao Crafter đúng vật phẩm và số lượng một lần; đủ tiến độ thì về NPC trả.
        auto d=data(c::QuestTarget::crafting);d->quests[117].target_items={{1500,3}};d->quests[117].target_count=3;
        Rig r(d);r.w.bind(35,400,400,active(0));
        r.w.tick(*r.quest);
        check(r.crafter.goals.size()==1&&r.crafter.goals[0].item==1500&&r.crafter.goals[0].count==3&&
              r.crafter.goals[0].why=="nhiệm vụ 117","Crafter nhận đúng vật phẩm, số lượng");
        r.w.tick(*r.quest);
        check(r.crafter.goals.size()==1&&r.quest->status().busy,"đang chế thì không giao lại");
        r.crafter.result=c::TickResult::done;r.w.tick(*r.quest);r.w.tick(*r.quest);
        check(r.crafter.goals.size()==1&&r.quest->status().reason.find("crafting progress")!=std::string::npos,"chế xong chờ server báo tiến độ");
        ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,117,3,0,0};
        r.w.observe(*r.quest,139,ev);
        r.w.tick(*r.quest);
        check(r.mover.goals.size()==1&&r.mover.goals[0].why=="task=117 npc=3583","đủ tiến độ thì về NPC trả");
        Rig none(d,"",false);none.w.bind(35,400,400,active(0));none.w.tick(*none.quest);
        check(none.quest->status().reason=="chưa có Crafter"&&none.w.sent.empty(),"không có Crafter thì chặn");
        Rig refused(d);refused.crafter.accept=false;refused.w.bind(35,400,400,active(0));refused.w.tick(*refused.quest);
        check(refused.quest->status().reason=="craft refused: thiếu nguyên liệu","Crafter từ chối thì chặn kèm lý do");
    }
    {   // B4. Dùng vật phẩm có script (TaskType 4): lựa chọn lấy từ dịch vụ consume của GameData.
        auto make=[](bool service,bool banned){
            auto d=data(c::QuestTarget::use_item);d->quests[117].target_items={{296,1}};d->quests[117].target_count=1;
            d->maps[35].allow_use_item=true;if(banned)d->maps[35].banned_items={296};
            if(service){c::NpcService u;u.kind=c::NpcServiceKind::consume;u.script=200030;u.item=296;u.selections={1};d->service_list={u};}
            return d;
        };
        auto bag=[](Rig& r){
            auto schema=s::build_schema({{"cs_spr_use_goods","int *int",{}}});check(bool(schema),"schema thử");r.w.schema=*schema;
            check(r.w.receiver.world.goods.storage.replace(0,{s::Object{{1,{I(7001)}},{2,{I(296)}},{3,{I(-1)}},{4,{I(0)}},
                {7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"túi có vật phẩm nhiệm vụ");
        };
        Rig r(make(true,false));r.w.bind(35,150,100,active(0));bag(r);
        for(int i=0;i<4&&r.w.sent.empty();++i)r.w.tick(*r.quest);
        check(r.w.sent==std::vector<int>{160},"có dịch vụ consume thì dùng vật phẩm (gửi 160)");
        Rig none(make(false,false));none.w.bind(35,150,100,active(0));bag(none);none.w.tick(*none.quest);
        check(none.w.sent.empty()&&none.quest->status().reason=="no consume service for item 296","không có dịch vụ thì chặn");
        Rig ban(make(true,true));ban.w.bind(35,150,100,active(0));bag(ban);ban.w.tick(*ban.quest);
        check(ban.w.sent.empty()&&ban.quest->status().reason=="item 296 not usable on map 35","map cấm vật phẩm thì chặn");
    }
    {   // Điều kiện nhận từ QuestDef: cấp tối đa, nhiệm vụ trước.
        auto d=data(c::QuestTarget::kill_monster);d->quests[117].max_level=4;
        Rig r(d);r.w.bind(35,150,100);r.w.tick(*r.quest);
        check(r.mover.goals.empty()&&r.w.sent.empty()&&!r.quest->focus(),"vượt cấp tối đa thì không nhận");
        auto e=data(c::QuestTarget::kill_monster);e->quests[117].prev=116;
        Rig x(e);x.w.bind(35,150,100);x.w.tick(*x.quest);
        check(x.w.sent.empty(),"chưa xong nhiệm vụ trước thì không nhận");
    }
    {   // Tắt hoạt động: không bắt đầu việc mới.
        Rig r(data(c::QuestTarget::kill_monster));r.w.bind(35,400,400,active(0));r.quest->set_active(false);r.w.tick(*r.quest);
        check(r.hunter.goals.empty()&&r.quest->status().reason=="activity switched off","tắt thì không săn");
    }
    {   // KiemTheMobile#298: Hunter đánh không lại thì nghỉ chính tuyến để bộ não chọn việc khác, hết hạn hoặc lên cấp thì thử lại.
        Rig r(data(c::QuestTarget::kill_monster));r.w.bind(35,400,400,active(0));
        const auto ready=[&]{return r.w.with([&](c::GameIo& io){return r.quest->ready(io);});};
        r.hunter.accept=false;r.w.tick(*r.quest);
        check(r.hunter.goals.size()==1&&!ready()&&r.quest->status().reason=="đánh không lại quái 2201","nghỉ, nói rõ lý do");
        for(int i=0;i<5;++i)r.w.tick(*r.quest);
        check(r.hunter.goals.size()==1,"đang nghỉ thì không quay lại đánh");
        r.w.receiver.world.character.role.set(5,I(6));check(ready(),"lên cấp: thử lại ngay");
        r.w.receiver.world.character.role.set(5,I(5));check(!ready(),"chưa lên cấp: còn nghỉ");
        r.w.now+=20*3000;check(ready(),"hết hạn thì thử lại");
        r.quest->set_active(true);r.w.tick(*r.quest);check(r.hunter.goals.size()==2&&!ready(),"vẫn không lại");
        r.w.now+=20*3000;check(!ready(),"lần sau nghỉ lâu gấp đôi");
        // Không có hoạt động nào khác: bộ não vẫn gọi chính tuyến ở trạng thái tắt. Chờ một reply_ms rồi săn tiếp, không đứng im.
        r.quest->set_active(false);const auto from=r.w.now;
        for(int i=0;i<40&&!ready();++i)r.w.tick(*r.quest);
        check(ready()&&r.w.now-from<=3000+2*600,"không có việc khác: đứng chờ nhiều nhất một reply_ms");
    }
    {   // Chưa nhận config hành vi và thiếu GameData: dừng hẳn.
        Rig r(data(c::QuestTarget::kill_monster),"",true,false);r.w.bind(35,1,1);
        check(r.w.tick(*r.quest)==c::TickResult::failed&&!r.quest->status().reason.empty(),"chưa nhận config hành vi");
        Rig n(nullptr);n.w.bind(35,1,1);check(n.w.tick(*n.quest)==c::TickResult::failed,"thiếu GameData");
    }
    {   // npc_probe_attempts: đứng ở vị trí NPC trong config mà không thấy NPC. 0 thì không dò; 4 thì hết reply_ms đi
        // tới điểm dò cách npc_probe_radius.
        auto probes=[](const std::string& extra){
            Rig r(data(c::QuestTarget::kill_monster),extra);r.w.bind(35,150,100);
            for(int i=0;i<10&&r.mover.goals.empty();++i)r.w.tick(*r.quest);
            return r.mover.goals;
        };
        check(probes("").empty(),"npc_probe_attempts = 0: không dò");
        const auto goals=probes(R"("npc_probe_attempts":4,"npc_probe_radius":200)");
        check(goals.size()==1&&goals[0].map==35&&std::hypot(goals[0].at.x-150.0,goals[0].at.y-100.0)>190,
              "npc_probe_attempts = 4: đi tới điểm dò cách npc_probe_radius");
    }
    std::cout<<"gameplay-quest=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest=FAIL "<<e.what()<<"\n";return 1;}}
