// Tiêu chí xong của contract B5 (Nghĩa Quân, AGENTS.md mục "Nghĩa Quân (contract B5)"). Tắt mặc định sau cờ
// KTMBOT_B5_CRITERIA; PR cài đặt quest bỏ điều kiện. GameData, Mover, Hunter, Crafter giả; World của ktmcore nhận hội
// thoại 50005 thật (mã hóa bằng layout như server), gói nhiệm vụ 125/139 đưa thẳng vào WorldEvent như main_quest_test.
// Mã nhiệm vụ, NPC, quái, map ở đây chỉ là dữ liệu test (lấy hình từ SystemTasks.xml thật), không phải danh sách duyệt tay.
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace c=ktmbot::contracts;
namespace s=ktmcore::serialization;
namespace g=ktmbot::gameplay;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}

struct Data final : c::GameData {
    std::string sha=std::string(64,'d');
    std::map<int,c::MapInfo> maps;std::vector<c::NpcSpot> npc_spots;std::vector<c::Gate> gate_list;
    std::vector<c::MonsterSpawn> monsters;c::AttackSkill attack{1,200,0};
    std::map<int,c::QuestDef> quests;std::vector<int> chain;
    c::MapInfo& add_map(int id,int level=0){
        auto& m=maps[id];m.id=id;m.level=level;m.allow_attack=true;m.width=m.height=640;m.cols=m.rows=32;
        m.walkable.assign(32*32,1);m.type="city";return m;
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{std::vector<c::NpcSpot> o;for(auto& n:npc_spots)if(n.npc==npc)o.push_back(n);return o;}
    const std::vector<c::Gate>& gates()const override{return gate_list;}
    std::vector<c::MonsterSpawn> spawns(int m)const override{std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.monster==m)o.push_back(x);return o;}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return chain;}
    std::vector<int> quests_of_kind(int kind)const override{
        std::vector<int> o;for(const auto& [id,q]:quests)if(q.kind==kind)o.push_back(id);return o;
    }
};
// Như SystemTasks.xml thật: 7000 giết 24 quái 2222 ở map 47, 7378 nộp 2 vật phẩm 265 (chế đồ); NPC 3573 ở map 8.
// 117 là một nhiệm vụ chính tuyến để kiểm chính tuyến không làm nhiệm vụ Nghĩa Quân.
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(6);d->add_map(8);d->add_map(47,20);d->add_map(35);
    d->npc_spots={{8,3573,{200,200}},{35,3583,{150,100}}};
    d->gate_list={{6,1,{300,100},60,8,{100,100}},{8,2,{20,20},60,6,{300,150}}};
    d->monsters={{47,2222,25,"Thợ Xếp Đá",true,{{{300,300},100,10}}}};
    c::QuestDef kill;kill.id=7000;kill.kind=int(c::QuestKind::army);kill.min_level=20;kill.max_level=29;
    kill.accept_npc=kill.finish_npc=3573;kill.accept_map=kill.finish_map=-5;kill.target=c::QuestTarget::kill_monster;
    kill.target_map=47;kill.target_id=2222;kill.target_count=24;kill.reward.exp=16000;kill.reward.bound_silver=550;
    c::QuestDef craft=kill;craft.id=7378;craft.max_level=150;craft.accept_map=craft.finish_map=0;
    craft.target=c::QuestTarget::crafting;craft.target_map=54;craft.target_id=2047;craft.target_count=2;
    craft.target_items={{265,2}};craft.reward.exp=30000;
    c::QuestDef main;main.id=117;main.kind=int(c::QuestKind::main);main.min_level=1;main.accept_npc=main.finish_npc=3583;
    main.accept_map=main.finish_map=35;main.target=c::QuestTarget::kill_monster;main.target_map=35;main.target_id=2201;
    main.target_count=2;
    d->quests={{7000,kill},{7378,craft},{117,main}};d->chain={117};
    return d;
}
static s::Schema schema(){
    auto out=s::build_schema({{"gift","int int int",{}},
        {"g2_c_lua_npcdialog","int int text %text *gift bool %text",{}},
        {"c2_g_lua_npcdialog","int int int gift %text",{}}});
    if(!out)throw std::runtime_error("schema");
    return *out;
}
struct MockMover final : g::Mover {
    std::vector<g::MoveGoal> goals;
    bool go(const g::MoveGoal& goal)override{goals.push_back(goal);return true;}
    void cancel()override{}
    bool arrived()const override{return false;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;unsigned stops=0;bool accept=true;
    std::optional<g::TooStrong> strong;   // quá sức (KiemTheMobile#298); đánh thử thì nhận lại
    bool hunt(const g::HuntGoal& h)override{if(h.trial||(strong&&(strong->party>1||strong->monster!=h.monster)))strong.reset();if(accept&&!strong)goals.push_back(h);return accept&&!strong;}
    std::optional<g::TooStrong> too_strong()const override{return strong;}
    void stop()override{++stops;}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,accept?"":"không có bãi quái"};}
};
struct MockBuyer final : g::Buyer {
    bool buy(const g::PurchaseGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockBuilder final : g::Builder {
    bool points_pending(const c::GameIo&)const override{return false;}
    bool join_faction(const g::FactionGoal&)override{return false;}
    int faction()const override{return 3;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockCrafter final : g::Crafter {
    std::vector<g::CraftGoal> goals;
    c::TickResult next=c::TickResult::working;bool busy=false;int ticks=0;std::string reason;
    bool craft(const g::CraftGoal& goal)override{check(!busy,"không giao việc khi Crafter đang bận");goals.push_back(goal);return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{++ticks;return next;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{c::CapabilityStatus st;st.busy=busy;st.reason=reason;return st;}
};
struct MockClicks final : g::ClickClock {
    bool ready(std::uint64_t)const override{return true;}
    void note(std::uint64_t)override{}
};
static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"npc_probe_attempts":0,)"
        R"("army_recheck_ms":60000)"+(extra.empty()?"":","+extra)+"}");
}
// Chữ hội thoại đúng mẫu server (TaskDailyArmyManager.cs:290-296).
static std::string text(int done,int cancels){
    return "Hôm nay ngươi liên tục hoàn thành 0 nhiệm vụ<br><br>Tổng nhiệm vụ đã hoàn thành : "+std::to_string(done)+
           "/50<br><br>Số lần hủy còn lại :"+std::to_string(cancels)+"/5<br><br>Nhiệm Vụ :Thợ Xếp Đá";
}
static s::List active(I db,I task,I progress){return s::List{s::Value{s::Object{{1,{db}},{2,{task}},{3,{progress}}}}};}

struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockCrafter crafter;
    ktmcore::session::Receiver receiver;s::Schema sch=schema();
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<int> sent;std::vector<s::Bytes> bodies;std::vector<std::string> intents;
    std::uint64_t now=1000;
    std::unique_ptr<g::Activity> army;
    // Bot cấp level, phái faction, đứng ở (map, x, y), nhiệm vụ đang làm trong RoleData 26.
    Rig(std::shared_ptr<Data> d,const std::string& extra="",int map=8,int x=205,int y=200,s::List tasks={},I level=25,
        I faction=3,bool configured=true){
        receiver.context.active=true;
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{4,{faction}},{5,{level}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(tasks)}},{28,{std::move(skills)}}});
        receiver.world.population.residents[900]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{I(900)}},{2,{I(3573)}},{5,{I(200)}},{6,{I(200)}}});
        army=g::quest::make_army(std::move(d),{mover,hunter,buyer,builder,clicks,&crafter});
        if(configured)army->set_behavior_config(cfg(extra));
        army->set_active(true);
        feed_event(104,{});   // phiên mới: hoạt động gắn với role server báo
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){intents.push_back(r.capability_id);return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){sent.push_back(command);bodies.emplace_back(body.begin(),body.end());return true;};
        c::GameIo io{view,budget,receiver,sch,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(){now+=600;return with([&](c::GameIo& io){return army->tick(io);});}
    bool ready(){return with([&](c::GameIo& io){return army->ready(io);});}
    // Tick tới khi gửi thêm một gói (tối đa n nhịp).
    bool tick_until_sent(std::size_t before,int n=12){for(int i=0;i<n&&sent.size()==before;++i)(void)tick();return sent.size()>before;}
    void feed_event(int command,const ktmcore::session::WorldEvent& ev){with([&](c::GameIo& io){army->observe({command,{}},ev,io);return 0;});}
    void feed(int command,const s::Bytes& body){
        auto ev=receiver.world.receive({command,body},sch,true,I(now));
        with([&](c::GameIo& io){army->observe({command,body},ev,io);return 0;});
    }
    void dialog(I conversation,std::vector<I> choices,const std::string& words){
        s::Object options;for(auto ch:choices)options.push_back({int(ch),{std::string("lựa chọn")}});
        auto body=s::encode_message(sch,"g2_c_lua_npcdialog",{{1,{conversation}},{2,{I(900)}},{3,{words}},{4,{options}}});
        check(body.has_value(),"mã hóa 50005");feed(50005,*body);
    }
    void task_new(I db,I task){ktmcore::session::WorldEvent ev;ev.task=s::Object{{1,{db}},{2,{task}},{3,{I(0)}}};feed_event(125,ev);}
    void task_progress(I db,I task,I progress){
        ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{std::int32_t(db),std::int32_t(task),std::int32_t(progress),0,0};
        feed_event(139,ev);
    }
    I last_choice(){
        auto row=s::decode_message(sch,"c2_g_lua_npcdialog",bodies.back());
        check(row.has_value(),"giải mã trả lời hội thoại");
        for(auto& [k,v]:*row)if(k==3)if(auto n=std::get_if<I>(&v.data))return *n;
        return 0;
    }
    bool replied(I choice){
        for(std::size_t i=0;i<sent.size();++i)if(sent[i]==50006){
            auto row=s::decode_message(sch,"c2_g_lua_npcdialog",bodies[i]);
            if(row)for(auto& [k,v]:*row)if(k==3)if(auto n=std::get_if<I>(&v.data);n&&*n==choice)return true;
        }
        return false;
    }
};

int main(){try{
    // Loại mục tiêu có handler.
    check(g::quest::army_supported(c::QuestTarget::kill_monster)&&g::quest::army_supported(c::QuestTarget::monster_drop)&&
          g::quest::army_supported(c::QuestTarget::crafting),"giết quái, rơi đồ, chế đồ có handler");
    check(!g::quest::army_supported(c::QuestTarget::answer)&&!g::quest::army_supported(c::QuestTarget::none),
          "loại chưa hỗ trợ là nhiệm vụ không làm được");
    {   // Chưa có config: dừng hẳn với lý do; id là army.
        Rig r(data(),"",8,205,200,{},25,3,false);
        check(r.army->id()=="army","id army");
        check(r.tick()==c::TickResult::failed&&!r.army->status().reason.empty(),"chưa có config hành vi thì failed");
    }
    {   // Điều kiện tham gia từ GameData và RoleData: cấp trong khoảng nhiệm vụ Nghĩa Quân, đã vào phái.
        check(Rig(data()).ready(),"cấp 25, có phái: sẵn sàng");
        check(!Rig(data(),"",8,205,200,{},10,3).ready(),"cấp dưới MinLevel nhỏ nhất: chưa sẵn sàng");
        check(!Rig(data(),"",8,205,200,{},25,0).ready(),"chưa vào phái: chưa sẵn sàng (luật server)");
        auto none=data();none->quests.erase(7000);none->quests.erase(7378);
        check(!Rig(none).ready(),"GameData không có nhiệm vụ Nghĩa Quân: chưa sẵn sàng");
        Rig off(data());off.army->set_active(false);
        check(off.with([&](c::GameIo& io){return off.army->ready(io);}),"bộ não tắt để làm việc khác thì vẫn sẵn sàng, để được chọn lại");
        (void)off.tick();(void)off.tick();
        check(off.sent.empty()&&off.mover.goals.empty(),"tắt hoạt động thì không bắt đầu việc mới");
    }
    {   // Lệnh bài cho Thương Hội (KiemTheMobile#388): một cái mỗi ngày, tới khi túi vừa thêm một cái.
        Rig r(data());const auto asks=[&](int item){return r.with([&](c::GameIo& io){return r.army->gives(item,io);});};
        const auto bag=[&](I n){std::vector<s::Object> rows;if(n)rows.push_back({{1,{I(7001)}},{2,{I(343)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{n}}});
            check(r.receiver.world.goods.storage.replace(0,std::move(rows)),"túi thử");r.feed_event(130,{});};
        const auto heart=[&](I ms){const s::Schema one{{"heart",{{"int","int","long","long"},{}}}};
            const auto body=s::encode_message(one,"heart",{{1,{I(17)}},{2,{I(1)}},{3,{ms}},{4,{I(0)}}});check(body.has_value(),"gói nhịp tim");
            r.with([&](c::GameIo& io){r.army->observe({23,*body},{},io);return 0;});};
        heart(100*86400000LL);bag(1);check(asks(343)=="Nghĩa Quân"&&asks(342).empty(),"hôm nay còn");
        bag(2);check(asks(343).empty(),"hôm nay đã nhận");heart(101*86400000LL);check(!asks(343).empty(),"hôm sau lại có");
        bag(1);check(!asks(343).empty(),"nộp đi thì không phải là nhận");
        Rig few(data(),R"("army_max_per_day":9)");check(few.with([&](c::GameIo& io){return few.army->gives(343,io);}).empty(),"làm không tới 10 nhiệm vụ thì không có");
    }
    {   // NPC ở map khác: Mover đi tới chỗ đặt NPC (tra npcs(SourceNPC)).
        Rig r(data(),"",6,100,100);(void)r.tick();(void)r.tick();
        check(!r.mover.goals.empty()&&r.mover.goals.back().map==8&&r.mover.goals.back().at.x==200,"đi tới NPC Nghĩa Quân ở map 8");
        check(r.sent.empty(),"đang đi thì không gửi gói");
    }
    {   // Đang săn dở lúc vào game hoặc lúc nhận lại nhân vật: báo focus trước, nhịp quyết định sau mới giao Hunter (Sống sót kịp mua thức ăn).
        Rig r(data(),"",8,205,200,active(77,7000,3));
        (void)r.tick();
        const auto f=r.army->focus();
        check(r.hunter.goals.empty()&&f&&f->task==7000&&!f->ready,"nhịp đầu: chỉ báo đang săn, chưa đi");
        (void)r.tick();
        check(r.hunter.goals.size()==1&&r.hunter.goals[0].monster==2222,"nhịp sau: giao Hunter");
    }
    {   // Nhận, săn, trả, rồi nhận tiếp.
        Rig r(data());
        check(r.tick_until_sent(0)&&r.sent.back()==50004&&r.intents.back()=="army.talk","đứng cạnh NPC: bấm NPC (50004)");
        r.dialog(11,{1,4},text(3,0));
        check(r.tick_until_sent(1)&&r.sent.back()==50006&&r.last_choice()==1&&r.intents.back()=="army.accept",
              "server đưa Tiếp nhận: chọn 1");
        r.task_new(77,7000);
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        check(r.hunter.goals.size()==1&&r.hunter.goals[0].map==47&&r.hunter.goals[0].monster==2222&&
              r.hunter.goals[0].kills==24&&r.hunter.goals[0].why=="army 7000","giao Hunter đúng quái, map, số lượng");
        auto f=r.army->focus();
        check(f&&f->task==7000&&f->target==c::QuestTarget::kill_monster&&!f->ready&&f->db_id==77,"focus: đang săn 7000");
        r.task_progress(77,7000,24);
        const auto before=r.sent.size();
        check(r.tick_until_sent(before)&&r.sent.back()==50004&&r.hunter.stops>=1,"đủ tiến độ: dừng Hunter, về NPC bấm");
        r.dialog(12,{2,31,4},text(3,0));
        check(r.tick_until_sent(before+1)&&r.sent.back()==50006&&r.last_choice()==2&&r.intents.back()=="army.turnin",
              "trả bằng lựa chọn 2");
        check(!r.replied(31),"không bao giờ chọn Hoàn Thành Nhanh (31)");
        r.task_progress(77,7000,-2);
        const auto after=r.sent.size();
        check(r.tick_until_sent(after)&&r.sent.back()==50004,"trả xong thì về NPC nhận nhiệm vụ tiếp");
    }
    {   // army_max_per_day đạt: không nhận, tạm thôi tới army_recheck_ms.
        Rig r(data(),R"("army_max_per_day":3)");
        check(r.tick_until_sent(0)&&r.sent.back()==50004,"bấm NPC để đọc số lượt");
        r.dialog(11,{1,4},text(3,0));
        for(int i=0;i<6;++i)(void)r.tick();
        check(!r.replied(1)&&!r.ready(),"đã làm 3/3 hôm nay: không nhận, chưa sẵn sàng");
        r.now+=60000;
        check(r.ready(),"hết army_recheck_ms thì sẵn sàng xét lại");
    }
    {   // Server không đưa Tiếp nhận (hết lượt, bảng thông tin): tạm thôi.
        Rig r(data());
        check(r.tick_until_sent(0),"bấm NPC");
        r.dialog(11,{},text(50,0));
        for(int i=0;i<6;++i)(void)r.tick();
        check(r.sent.size()==1&&!r.ready(),"không có lựa chọn 1: không gửi gì thêm, tạm thôi");
    }
    {   // Nhiệm vụ chế đồ khi army_craft tắt: hủy (lựa chọn 3) rồi nhận nhiệm vụ mới.
        Rig r(data(),"",8,205,200,active(78,7378,0));
        check(r.tick_until_sent(0)&&r.sent.back()==50004&&r.crafter.goals.empty(),"không giao Crafter, về NPC");
        r.dialog(11,{31,3,4},text(3,0));
        check(r.tick_until_sent(1)&&r.sent.back()==50006&&r.last_choice()==3&&r.intents.back()=="army.cancel","hủy bằng lựa chọn 3");
        r.task_progress(78,7378,-1);
        const auto n=r.sent.size();
        check(r.tick_until_sent(n)&&r.sent.back()==50004,"hủy xong thì về NPC nhận nhiệm vụ khác");
    }
    {   // Nhận nhiệm vụ cấp 20-29 rồi lên cấp 55: server không tính quái nữa, không săn mà hủy để nhận nhiệm vụ đúng cấp (#308).
        Rig r(data(),"",8,205,200,active(79,7000,3),55);
        check(r.tick_until_sent(0)&&r.sent.back()==50004&&r.hunter.goals.empty(),"lệch cấp: không săn, về NPC");
        r.dialog(11,{31,3,4},text(3,0));
        check(r.tick_until_sent(1)&&r.last_choice()==3&&r.intents.back()=="army.cancel","lệch cấp: hủy bằng lựa chọn 3");
    }
    {   // Cấp 29, đúng mép trên của khoảng: vẫn săn.
        Rig r(data(),"",8,205,200,active(79,7000,3),29);
        for(int i=0;i<4&&r.hunter.goals.empty();++i)(void)r.tick();
        check(r.hunter.goals.size()>=1&&!r.replied(3),"cấp 29: vẫn săn");
    }
    {   // Hủy xong server mở hội thoại báo tin không có lựa chọn, tới trước 139: không phải menu, bấm lại NPC rồi nhận (#316).
        Rig r(data(),"",8,205,200,active(79,7000,3),55);
        check(r.tick_until_sent(0),"bấm NPC");
        r.dialog(11,{31,3,4},text(3,0));
        check(r.tick_until_sent(1)&&r.last_choice()==3,"hủy");
        r.dialog(12,{},"Hủy nhiệm vụ thành công");
        r.task_progress(79,7000,-1);
        const auto n=r.sent.size();
        check(r.tick_until_sent(n)&&r.sent.back()==50004&&r.ready(),"hội thoại báo tin: bấm lại NPC, không tạm thôi");
        r.dialog(13,{1,4},text(3,1));
        const auto m=r.sent.size();
        check(r.tick_until_sent(m)&&r.last_choice()==1,"menu mới: nhận nhiệm vụ");
    }
    {   // Server bỏ qua lệnh hủy (bấm quá nhanh): nhiệm vụ vẫn còn thì mở lại hội thoại và hủy lại; trượt hai lần liền mới tạm thôi (#316).
        Rig r(data(),"",8,205,200,active(79,7000,3),55);
        check(r.tick_until_sent(0)&&r.sent.back()==50004,"bấm NPC");
        for(int lan=1;lan<=2;++lan){
            r.dialog(10+lan,{31,3,4},text(3,0));
            auto n=r.sent.size();
            check(r.tick_until_sent(n)&&r.last_choice()==3,"hủy");
            n=r.sent.size();
            const bool again=r.tick_until_sent(n,8);   // quá reply_ms 3000, server không đổi gì
            if(lan==1)check(again&&r.sent.back()==50004&&r.ready(),"trượt một lần: mở lại hội thoại");
            else check(!again&&!r.ready(),"trượt hai lần liền: tạm thôi");
        }
    }
    {   // Mốc 600 ms tính từ lúc server xác nhận lần bấm trước, không phải từ lúc gửi (#316).
        Rig r(data(),"",8,205,200,{},55);
        check(r.tick_until_sent(0),"bấm NPC");
        r.dialog(11,{1,4},text(3,0));
        check(r.tick_until_sent(1)&&r.last_choice()==1,"nhận");
        r.now+=550;r.task_new(79,7378);   // server xác nhận muộn; nhiệm vụ chế đồ nên hủy ngay
        auto step=[&](std::uint64_t ms){r.now+=ms;return r.with([&](c::GameIo& io){return r.army->tick(io);});};
        const auto n=r.sent.size();
        (void)step(1);const auto seen=r.now;
        for(int i=0;i<5&&r.sent.size()==n;++i)(void)step(10);
        check(r.sent.size()>n&&r.sent.back()==50004,"bấm lại NPC");
        r.dialog(12,{31,3,4},text(3,0));
        const auto m=r.sent.size();
        while(r.sent.size()==m&&r.now<seen+3000)(void)step(10);
        check(r.sent.size()>m&&r.last_choice()==3&&r.now>=seen+600,"hủy sau ít nhất 600 ms từ lúc thấy đã nhận");
    }
    {   // army_unfit = cancel, đã hủy 5/5 hôm nay với army_cancel_max 5: không hủy nữa, tạm thôi.
        Rig r(data(),R"("army_unfit":"cancel")",8,205,200,active(78,7378,0));
        check(r.tick_until_sent(0),"bấm NPC");
        r.dialog(11,{31,3,4},text(3,5));
        for(int i=0;i<6;++i)(void)r.tick();
        check(!r.replied(3)&&!r.ready(),"hết lượt hủy: giữ nhiệm vụ, tạm thôi");
    }
    {   // army_unfit = skip: không hủy, tạm thôi.
        Rig r(data(),R"("army_unfit":"skip")",8,205,200,active(78,7378,0));
        for(int i=0;i<6;++i)(void)r.tick();
        check(!r.replied(3)&&r.crafter.goals.empty()&&!r.ready(),"skip: giữ nhiệm vụ, tạm thôi");
    }
    // Contract KiemTheMobile#327: army_unfit = cancel_any là mặc định, không giới hạn số lần hủy trong ngày.
    // Hủy nhiệm vụ chế đồ đang giữ, words là chữ của NPC. Trả false khi bot không chọn 3.
    const auto cancel_craft=[](Rig& r,I db,const std::string& words){
        auto n=r.sent.size();
        if(!r.tick_until_sent(n)||r.sent.back()!=50004)return false;
        r.dialog(100+db,{31,3,4},words);n=r.sent.size();
        if(!r.tick_until_sent(n)||r.sent.back()!=50006||r.last_choice()!=3||r.intents.back()!="army.cancel")return false;
        r.task_progress(db,7378,-1);return true;
    };
    // Về NPC nhận nhiệm vụ mà server giao.
    const auto accept=[](Rig& r,I db,I task){
        auto n=r.sent.size();
        check(r.tick_until_sent(n)&&r.sent.back()==50004,"về NPC nhận nhiệm vụ mới");
        r.dialog(100+db,{1,4},text(3,5));n=r.sent.size();
        check(r.tick_until_sent(n)&&r.last_choice()==1,"chọn Tiếp nhận");
        r.task_new(db,task);
    };
    {   // Đã hủy 5/5: vẫn hủy, rồi nhận và săn nhiệm vụ mới.
        Rig r(data(),"",8,205,200,active(78,7378,0));
        check(cancel_craft(r,78,text(3,5)),"đã hủy 5/5: vẫn hủy bằng lựa chọn 3");
        accept(r,79,7000);
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        check(r.hunter.goals.size()==1&&!r.replied(31),"nhận nhiệm vụ săn và làm tiếp, không dùng đồng");
    }
    {   // army_cancel_max không có tác dụng với cancel_any; chữ không có số lần hủy cũng vẫn hủy.
        Rig r(data(),R"("army_cancel_max":0)",8,205,200,active(78,7378,0));
        check(cancel_craft(r,78,"Nhiệm Vụ :Thu Thập 2 Ma Đao Thạch Cấp 1"),"không đọc được số lần hủy: vẫn hủy");
    }
    {   // Hủy liền army_cancel_row_max lần: giữ nhiệm vụ, tạm thôi; hết army_recheck_ms thì thử tiếp.
        Rig r(data(),R"("army_cancel_row_max":2)",8,205,200,active(78,7378,0));
        check(cancel_craft(r,78,text(3,5)),"hủy lần 1");accept(r,79,7378);
        check(cancel_craft(r,79,text(3,5)),"hủy lần 2");accept(r,80,7378);
        const auto n=r.sent.size();
        check(!cancel_craft(r,80,text(3,5)),"đã hủy liền 2 lần: không hủy lần 3");
        check(!r.ready()&&r.sent.size()<=n+1&&!r.army->status().reason.empty(),"tạm thôi, có lý do");
        r.now+=60000;
        check(r.ready()&&cancel_craft(r,80,text(3,5)),"hết army_recheck_ms: đếm lại từ đầu, hủy tiếp");
    }
    {   // Cách cũ (cancel): còn lượt thì hủy, không xét số lần hủy liền; đủ 5/5 thì giữ nhiệm vụ để giữ chuỗi, nói rõ lý do.
        Rig r(data(),R"("army_unfit":"cancel","army_cancel_row_max":1)",8,205,200,active(78,7378,0));
        check(cancel_craft(r,78,text(3,3)),"cách cũ, 3/5: hủy");accept(r,79,7378);
        check(cancel_craft(r,79,text(3,4)),"cách cũ, 4/5: hủy, không vướng army_cancel_row_max");accept(r,80,7378);
        std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
        const bool more=cancel_craft(r,80,text(3,5));std::cout.rdbuf(old);
        check(!more&&!r.ready()&&!r.replied(31),"cách cũ, 5/5: dừng, giữ nhiệm vụ");
        check(log.str().find("đã hủy 5/5 lần hôm nay (army_cancel_max)")!=std::string::npos,"cách cũ, lý do: "+log.str());
    }
    {   // Mặc định army_cancel_row_max là 10: hủy liền đúng 10 lần rồi nghỉ, nói rõ lý do; hết giờ nghỉ thì hủy tiếp.
        Rig r(data(),"",8,205,200,active(78,7378,0));
        for(I i=0;i<10;++i){check(cancel_craft(r,78+i,text(3,5)),"mặc định: hủy lần "+std::to_string(i+1));accept(r,79+i,7378);}
        std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
        const bool more=cancel_craft(r,88,text(3,5));std::cout.rdbuf(old);
        check(!more&&!r.ready(),"mặc định: không hủy lần 11, nghỉ");
        check(log.str().find("army=PAUSE reason=nhiệm vụ 7378 không làm được")!=std::string::npos&&
              log.str().find("đã hủy liền 10 nhiệm vụ mà chưa làm xong cái nào (army_cancel_row_max)")!=std::string::npos,"lý do nghỉ: "+log.str());
        r.now+=60000;
        check(r.ready()&&cancel_craft(r,88,text(3,5))&&!r.replied(31),"hết giờ nghỉ: thử tiếp, không dùng đồng");
    }
    {   // Trả xong một nhiệm vụ thì đếm lại từ đầu.
        Rig r(data(),R"("army_cancel_row_max":1)",8,205,200,active(78,7378,0));
        check(cancel_craft(r,78,text(3,5)),"hủy lần 1");accept(r,79,7000);
        r.task_progress(79,7000,24);
        auto n=r.sent.size();
        check(r.tick_until_sent(n)&&r.sent.back()==50004,"đủ tiến độ: về NPC");
        r.dialog(300,{2,31,4},text(3,5));n=r.sent.size();
        check(r.tick_until_sent(n)&&r.last_choice()==2,"trả nhiệm vụ");
        r.task_progress(79,7000,-2);accept(r,80,7378);
        check(cancel_craft(r,80,text(4,5)),"vừa trả xong: lại được hủy");
        check(!r.replied(31),"không bao giờ chọn Hoàn Thành Nhanh (31)");
    }
    {   // Server không đưa lựa chọn hủy: giữ nhiệm vụ, tạm thôi.
        Rig r(data(),"",8,205,200,active(78,7378,0));
        check(r.tick_until_sent(0),"bấm NPC");
        r.dialog(11,{31,4},text(3,5));
        for(int i=0;i<6;++i)(void)r.tick();
        check(!r.replied(3)&&!r.replied(31)&&!r.ready(),"không có lựa chọn 3: tạm thôi, không chọn 31");
    }
    {   // Config mới đưa số đếm hủy liền về 0 ngay, không chờ army_recheck_ms.
        const std::string one=R"("army_cancel_row_max":1)";
        Rig r(data(),one,8,205,200,active(78,7378,0));
        check(cancel_craft(r,78,text(3,5)),"hủy lần 1");accept(r,79,7378);
        check(!cancel_craft(r,79,text(3,5))&&!r.ready(),"đủ số lần hủy liền: tạm thôi");
        r.army->set_behavior_config(cfg(one));
        check(r.ready()&&cancel_craft(r,79,text(3,5)),"config mới: đếm lại từ 0, hủy tiếp");
    }
    {   // Số đếm chỉ có trong phiên: mất kết nối thì đếm lại.
        Rig r(data(),R"("army_cancel_row_max":1)",8,205,200,active(78,7378,0));
        check(cancel_craft(r,78,text(3,5)),"hủy lần 1");accept(r,79,7378);
        r.army->interrupted({});
        check(cancel_craft(r,79,text(3,5)),"phiên sau: đếm lại từ 0");
    }
    {   // Nhật ký hủy: C sau khi hủy (tối đa 5), số lần hủy liền, chuỗi vừa mất.
        const auto words=[](int streak,int cancels){return "Hôm nay ngươi liên tục hoàn thành "+std::to_string(streak)+
            " nhiệm vụ<br><br>Tổng nhiệm vụ đã hoàn thành : 9/50<br><br>Số lần hủy còn lại :"+std::to_string(cancels)+"/5<br><br>Nhiệm Vụ :";};
        std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
        bool ok=true;
        try{
            Rig r(data(),"",8,205,200,active(78,7378,0));
            ok=cancel_craft(r,78,words(8,4));accept(r,79,7378);
            ok=ok&&cancel_craft(r,79,words(8,5));accept(r,80,7378);
            ok=ok&&cancel_craft(r,80,"Nhiệm Vụ :Thu Thập");
            const auto n=r.sent.size();(void)r.tick_until_sent(n);
            Rig unknown(data(),"",8,205,200,active(78,7378,0));
            ok=ok&&cancel_craft(unknown,78,"Nhiệm Vụ :Thu Thập");(void)unknown.tick();
        }catch(...){std::cout.rdbuf(old);throw;}
        std::cout.rdbuf(old);const auto out=log.str();
        const auto has=[&](const char* s){return out.find(s)!=std::string::npos;};
        check(ok&&has("army=CANCEL task=7378 cancels=5 row=1 lost-streak=0 reason="),"hủy lần thứ 5: chuỗi còn nguyên");
        check(has("army=CANCEL task=7378 cancels=5 row=2 lost-streak=8 reason="),"hủy khi đã 5/5: mất chuỗi 8, C vẫn 5");
        check(has("army=CANCEL task=7378 cancels=5 row=3 lost-streak=? reason="),"chưa đọc được chuỗi: ghi ?");
        check(has("army=CANCEL task=7378 cancels=? row=1 lost-streak=? reason="),"chưa đọc được gì: ghi ?");
    }
    {   // army_craft bật: giao Crafter đúng vật phẩm, số lượng.
        Rig r(data(),R"("army_craft":true)",8,205,200,active(78,7378,0));
        for(int i=0;i<4&&r.crafter.goals.empty();++i)(void)r.tick();
        check(r.crafter.goals.size()==1&&r.crafter.goals[0].item==265&&r.crafter.goals[0].count==2&&
              r.crafter.goals[0].why=="army 7378","Crafter nhận đúng vật phẩm 265 x2");
    }
    {   // Crafter bỏ dở (hết điểm, server từ chối): nhiệm vụ không làm được, hủy theo army_unfit kèm lý do; hoạt động không dừng (KiemTheMobile#331).
        Rig r(data(),R"("army_craft":true)",8,205,200,active(78,7378,0));
        for(int i=0;i<4&&r.crafter.goals.empty();++i)(void)r.tick();
        r.crafter.next=c::TickResult::failed;r.crafter.reason="thiếu hoạt lực: cần 40, có 12";
        for(int i=0;i<10&&r.sent.empty();++i)check(r.tick()!=c::TickResult::failed,"Crafter hỏng không làm hỏng hoạt động");
        r.dialog(11,{31,3,4},text(0,0));
        check(r.tick_until_sent(1)&&r.last_choice()==3&&r.crafter.goals.size()==1,"hủy, không giao lại Crafter");
    }
    {   // Crafter còn việc từ lúc rảnh (đang uống, đang chế sẵn): làm nốt rồi mới giao, không hủy nhiệm vụ.
        Rig r(data(),R"("army_craft":true)",8,205,200,active(78,7378,0));r.crafter.busy=true;
        for(int i=0;i<4;++i)(void)r.tick();
        check(r.crafter.goals.empty()&&r.sent.empty()&&r.crafter.ticks>0,"chờ Crafter xong việc đang dở");
        r.crafter.busy=false;r.crafter.next=c::TickResult::idle;
        for(int i=0;i<6&&r.crafter.goals.empty();++i)(void)r.tick();
        check(r.crafter.goals.size()==1&&r.sent.empty(),"xong thì giao nhiệm vụ chế");
    }
    {   // Hunter từ chối (không có bãi quái hợp lệ): nhiệm vụ không làm được, hủy theo army_unfit.
        Rig r(data(),"",8,205,200,active(77,7000,0));r.hunter.accept=false;
        check(r.tick_until_sent(0)&&r.sent.back()==50004,"Hunter từ chối: về NPC");
        r.dialog(11,{31,3,4},text(0,0));
        check(r.tick_until_sent(1)&&r.last_choice()==3,"hủy nhiệm vụ không săn được");
    }
    {   // Đang săn thì mọi bãi bị chắn đòn (KiemTheMobile#276): lần đầu tạm thôi, giữ nhiệm vụ; thử lại vẫn không thêm con nào mới hủy.
        Rig r(data(),R"("army_recheck_ms":60000)",8,205,200,active(77,7000,0));
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        check(r.hunter.goals.size()==1,"đang săn");
        r.hunter.accept=false;for(int i=0;i<6;++i)(void)r.tick();
        check(r.sent.empty()&&!r.ready()&&!r.army->power_need(),"bị chắn lần đầu: tạm thôi, không về NPC hủy");
        r.now+=60000;check(r.ready(),"hết hạn thì thử lại");
        check(r.tick_until_sent(0)&&r.sent.back()==50004,"vẫn bị chắn: theo army_unfit");
    }
    // Quái quá sức (KiemTheMobile#298): nâng sức mạnh trước; nâng hết cỡ vẫn quá thì như nhiệm vụ không làm được (army_unfit).
    const auto strong=[](Rig& r,int count){g::TooStrong t;t.map=47;t.monster=2222;t.why=g::PowerWhy::slow;t.hp=100000;t.rate=300;t.need_ms=333334;
        t.limit_ms=120000;t.fought_ms=20000;t.count=count;t.usual=300;r.hunter.strong=t;};
    const auto power=[](int level,bool maxed,double rate=0){g::PowerState p;p.mark.level=level;p.maxed=maxed;p.rate=rate;p.can_measure=true;return p;};
    {
        Rig r(data(),"",8,205,200,active(77,7000,0));r.army->set_power(power(25,false));
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        check(r.hunter.goals.size()==1&&!r.army->power_need(),"đang săn, chưa có gì quá sức");
        strong(r,1);for(int i=0;i<4;++i)(void)r.tick();
        const auto need=r.army->power_need();
        check(need&&need->monster==2222&&need->count==1&&!r.ready(),"Hunter dừng vì quá sức: báo bộ não, nhường lượt để nâng sức mạnh");
        check(r.sent.empty()&&r.army->status().reason.find("Đang nâng sức mạnh")!=std::string::npos,"chưa hủy nhiệm vụ, lý do nói rõ");
        r.army->set_power(power(25,true));
        check(r.ready()&&r.army->power_need()&&r.army->status().reason.starts_with("Để lại"),"nâng hết cỡ vẫn quá: để lại");
        check(r.tick_until_sent(0)&&r.sent.back()==50004,"về NPC như nhiệm vụ không làm được");
        r.dialog(11,{31,3,4},text(3,0));
        check(r.tick_until_sent(1)&&r.last_choice()==3&&r.intents.back()=="army.cancel","hủy theo army_unfit");
        r.task_progress(77,7000,-1);
        check(!r.army->power_need(),"nhiệm vụ không còn: thôi báo quá sức");
    }
    {   // Bot chết khi đang săn (KiemTheMobile#308): thua một lần là theo đường trên, biết ngay trong observe dù chưa được tick.
        Rig r(data(),"",8,205,200,active(77,7000,0));r.army->set_power(power(25,true));
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        strong(r,1);r.hunter.strong->why=g::PowerWhy::defeat;
        r.with([&](c::GameIo& io){r.army->observe({166,{}},{},io);return 0;});
        const auto need=r.army->power_need();check(need&&need->why==g::PowerWhy::defeat,"chết: báo bộ não ngay");
        r.army->set_power(power(25,true));
        check(r.army->status().reason.starts_with("Để lại")&&r.army->status().reason.find("hạ bot")!=std::string::npos,"câu cho người đọc: "+r.army->status().reason);
        check(r.tick_until_sent(0)&&r.sent.back()==50004&&r.hunter.goals.size()==1,"không đánh lại, về NPC theo army_unfit");
    }
    // Đang săn dở thì chính tuyến đi hạ trùm cùng đội rồi thua (KiemTheMobile#318, chạy thật 28/12): trùm đó không phải quái của nhiệm vụ này.
    for(const auto why:{g::PowerWhy::slow,g::PowerWhy::defeat}){
        Rig r(data(),"",8,205,200,active(77,7000,0));r.army->set_power(power(25,true));
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        strong(r,1);r.hunter.strong->monster=437;r.hunter.strong->party=5;r.hunter.strong->why=why;
        r.with([&](c::GameIo& io){r.army->observe({166,{}},{},io);return 0;});
        for(int i=0;i<6&&r.hunter.goals.size()<2;++i)(void)r.tick();
        check(!r.army->power_need()&&r.ready()&&r.sent.empty(),"đội thua trùm: không để lại, không hủy nhiệm vụ Nghĩa Quân");
        check(r.hunter.goals.size()==2&&r.hunter.goals[1].monster==2222,"săn tiếp quái của nhiệm vụ");
    }
    {   // Trận theo đội với đúng loại quái này cũng không nói gì về sức một mình.
        Rig r(data(),"",8,205,200,active(77,7000,0));r.army->set_power(power(25,true));
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        strong(r,1);r.hunter.strong->party=5;for(int i=0;i<6&&r.hunter.goals.size()<2;++i)(void)r.tick();
        check(!r.army->power_need()&&r.hunter.goals.size()==2,"trận theo đội: săn tiếp");
    }
    {   // army_unfit = skip: giữ nhiệm vụ; mạnh lên và tính ra vừa sức thì đánh lại ngay, không chờ army_recheck_ms.
        Rig r(data(),R"("army_unfit":"skip")",8,205,200,active(77,7000,0));r.army->set_power(power(25,false));
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        strong(r,1);for(int i=0;i<4;++i)(void)r.tick();
        r.army->set_power(power(25,true));for(int i=0;i<4;++i)(void)r.tick();
        check(!r.ready()&&r.sent.empty()&&r.army->power_need(),"skip: giữ nhiệm vụ, tạm thôi");
        r.army->set_power(power(26,true));check(!r.ready(),"lên cấp, chưa đo lại: chờ việc khác đo");
        r.army->set_power(power(26,true,1000));
        check(r.ready()&&!r.army->power_need(),"đo lại thấy vừa sức: sẵn sàng ngay");
        for(int i=0;i<4&&r.hunter.goals.size()<2;++i)(void)r.tick();
        check(r.hunter.goals.size()==2&&r.hunter.goals[1].trial,"giao Hunter đánh thử");
    }
    {   // Chính tuyến không làm nhiệm vụ Nghĩa Quân đang dở.
        MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockCrafter crafter;
        Rig r(data(),"",35,400,400,active(77,7000,0));
        auto main=g::quest::make_main_quest(data(),{mover,hunter,buyer,builder,clicks,&crafter});
        main->set_behavior_config(cfg());
        r.with([&](c::GameIo& io){main->observe({104,{}},{},io);return 0;});
        for(int i=0;i<4;++i){r.now+=600;(void)r.with([&](c::GameIo& io){return main->tick(io);});}
        bool army_hunt=false;for(const auto& h:hunter.goals)army_hunt=army_hunt||h.monster==2222;
        check(!army_hunt,"chính tuyến không săn quái của nhiệm vụ Nghĩa Quân");
        check(main->status().reason!="target capability not implemented","chính tuyến không bị chặn vì nhiệm vụ Nghĩa Quân");
    }
    std::cout<<"gameplay-quest-army=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-army=FAIL "<<e.what()<<"\n";return 1;}}
