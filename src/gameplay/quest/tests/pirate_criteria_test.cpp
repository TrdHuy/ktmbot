// Tiêu chí xong của contract Hải Tặc (AGENTS.md mục "Hải Tặc (contract Hải Tặc)").
// Khung thử như army_criteria_test. Mã nhiệm vụ, NPC, quái, map ở đây chỉ là
// dữ liệu test (lấy hình từ SystemTasks.xml thật), không phải danh sách duyệt tay.
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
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
        m.walkable.assign(32*32,1);m.type="city";m.team={true,true,true,true,true,true,true};return m;
    }
    // Tầm đuổi (KiemTheMobile#322): mặc định 600 như dữ liệu server; seeks đặt riêng từng mã, số âm là mã không có trong danh mục.
    std::map<int,int> seeks;
    std::optional<int> seek_range(int m)const override{
        const auto it=seeks.find(m);if(it==seeks.end())return 600;
        return it->second<0?std::nullopt:std::optional<int>(it->second);}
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
// Như SystemTasks.xml thật: 6000 hạ 1 hải tặc 3003 (MonsterType 4, không phải quái thường) ở map 88; NPC 2994 ở map 8.
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(8);d->add_map(88,55);
    d->npc_spots={{8,2994,{200,200}}};
    d->gate_list={{8,1,{300,100},60,88,{100,100}},{88,2,{20,20},60,8,{300,150}}};
    d->monsters={{88,3003,55,"Giả Thiện Nhân",false,{{{300,300},1,1}},507800}};
    c::QuestDef kill;kill.id=6000;kill.kind=int(c::QuestKind::pirate);kill.min_level=50;kill.max_level=59;
    kill.accept_npc=kill.finish_npc=2994;kill.accept_map=kill.finish_map=-2;kill.target=c::QuestTarget::kill_monster;
    kill.target_map=88;kill.target_id=3003;kill.target_count=1;kill.reward.exp=100000;
    c::QuestDef odd=kill;odd.id=6500;odd.target=c::QuestTarget::answer;   // loại mục tiêu chưa hỗ trợ
    d->quests={{6000,kill},{6500,odd}};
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
    std::vector<g::HuntGoal> goals;unsigned stops=0;bool accept=true;std::string idle;   // idle: lý do đứng yên
    bool hunt(const g::HuntGoal& h)override{if(accept)goals.push_back(h);return accept;}
    void stop()override{++stops;}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,accept?idle:"không có bãi quái"};}
};
struct MockBuyer final : g::Buyer {
    bool busy=false;   // Sống sót đang dùng nó để đi mua
    bool buy(const g::PurchaseGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {busy,""};}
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
    bool craft(const g::CraftGoal& goal)override{goals.push_back(goal);return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
// Đội giả: test đặt view.
struct MockSquad final : g::Squad {
    std::vector<g::SquadGoal> goals;unsigned leaves=0;g::SquadView seen;std::vector<I> promoted;
    bool gather(const g::SquadGoal& x)override{goals.push_back(x);return true;}
    g::SquadView view(const c::GameIo&)const override{return seen;}
    void leave()override{++leaves;seen={};}
    bool promote(I role)override{promoted.push_back(role);return true;}
    unsigned started=0;void under_way()override{++started;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
    // Đội n người, bot là 17; mọi người ở map, cách chỗ hải tặc dist, máu hp.
    void team(int n,bool leader,int map,int dist,int hp=100){
        seen.in_team=seen.complete=true;seen.leader=leader;seen.members.clear();
        for(int i=0;i<n;++i)seen.members.push_back({17+i,52,map,{300+dist,300},hp,100});
    }
};
struct MockClicks final : g::ClickClock {
    bool ready(std::uint64_t)const override{return true;}
    void note(std::uint64_t)override{}
};
static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"npc_probe_attempts":0,)"
        R"("pirate_recheck_ms":60000,"pirate_wait_max_ms":120000)"+(extra.empty()?"":","+extra)+"}");
}
// Chữ hội thoại đúng mẫu server (PirateTaskManager.cs:1006-1019): số lượt CÒN LẠI.
static std::string text(int left){
    return "Tổng số lượt còn lại "+std::to_string(left)+" nhiệm vụ<br><br>Uy danh hiện tại : 21<br><br>Nhiệm Vụ :Truy Nã Hải Tặc";
}
static s::List active(I db,I task,I progress){return s::List{s::Value{s::Object{{1,{db}},{2,{task}},{3,{progress}}}}};}

struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockCrafter crafter;MockSquad squad;
    ktmcore::session::Receiver receiver;s::Schema sch=schema();
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<int> sent;std::vector<s::Bytes> bodies;std::vector<std::string> intents;
    std::uint64_t now=1000;
    std::unique_ptr<g::Activity> pirate;
    // Bot cấp level, phái faction, đứng ở (map, x, y), nhiệm vụ đang làm trong RoleData 26.
    Rig(std::shared_ptr<Data> d,const std::string& extra="",int map=8,int x=205,int y=200,s::List tasks={},I level=50,
        I faction=3,bool configured=true,I prestige=20){
        receiver.context.active=true;
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{4,{faction}},{5,{level}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{47,{prestige}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(tasks)}},{28,{std::move(skills)}}});
        receiver.world.population.residents[900]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{I(900)}},{2,{I(2994)}},{5,{I(200)}},{6,{I(200)}}});
        pirate=g::quest::make_pirate(std::move(d),{mover,hunter,buyer,builder,clicks,&crafter,nullptr,&squad});
        if(configured)pirate->set_behavior_config(cfg(extra));
        pirate->set_active(true);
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
    c::TickResult tick(){now+=600;return with([&](c::GameIo& io){return pirate->tick(io);});}
    bool ready(){return with([&](c::GameIo& io){return pirate->ready(io);});}
    bool unfinished(){return with([&](c::GameIo& io){return pirate->unfinished(io);});}
    // Bảng đội của server: đội trưởng là leader.
    void led_by(I leader){receiver.world.team.bind(5,leader);squad.seen.leader=leader==17;}
    bool meeting(){return with([&](c::GameIo& io){return pirate->meeting(io);});}
    // Tick tới khi gửi thêm một gói (tối đa n nhịp).
    bool tick_until_sent(std::size_t before,int n=12){for(int i=0;i<n&&sent.size()==before;++i)(void)tick();return sent.size()>before;}
    void feed_event(int command,const ktmcore::session::WorldEvent& ev){with([&](c::GameIo& io){pirate->observe({command,{}},ev,io);return 0;});}
    void feed(int command,const s::Bytes& body){
        auto ev=receiver.world.receive({command,body},sch,true,I(now));
        with([&](c::GameIo& io){pirate->observe({command,body},ev,io);return 0;});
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
    // Một đòn server báo (45014): nguồn, đích, sát thương, máu còn lại của đích.
    void hit(I source,I target,I amount,I hp){
        ktmcore::session::WorldEvent ev;
        ev.combat.hits.push_back({{source,target,4,amount,hp},target==17,false,target!=17,300,300});
        feed_event(45014,ev);
    }
    void boss(I hp){
        receiver.world.population.monsters[500]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(500)}},{6,{I(300)}},{7,{I(300)}},{9,{hp}},{11,{I(3003)}},{12,{I(2)}}});
    }
    void set(int tag,I value){receiver.world.character.role.set(tag,value);}
    // Farm quái thường 60 giây, 800 máu/giây: đủ để biết dps thường ngày (AGENTS.md "Tính sức theo trận đã thua").
    void practice(){for(int i=0;i<120;++i){now+=500;hit(17,501,400,9000);}}
    // Đánh hai đòn rồi chết giữa trận. Lúc chết Sống sót giữ nhịp nên hoạt động không được tick.
    void die(){
        boss(507800);(void)tick();
        hit(17,500,600,507200);(void)tick();
        hit(17,500,400,506800);hit(500,17,100,0);set(16,0);feed_event(106,{});
        now+=5000;set(16,100);(void)tick();
    }
    // Nhịp tim của server: giờ máy chủ (SCClientHeart thẻ 3).
    void heart(I server_ms){
        const s::Schema one{{"heart",{{"int","int","long","long"},{}}}};
        const auto body=s::encode_message(one,"heart",{{1,{I(17)}},{2,{I(1)}},{3,{server_ms}},{4,{I(0)}}});check(body.has_value(),"gói nhịp tim");
        with([&](c::GameIo& io){pirate->observe({23,*body},{},io);return 0;});
    }
    std::string log(auto&& f){
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        try{f();}catch(...){std::cout.rdbuf(old);throw;}
        std::cout.rdbuf(old);return out.str();
    }
};

static bool has(const std::string& all,const std::string& part){return all.find(part)!=std::string::npos;}

int main(){try{
    check(g::quest::pirate_supported(c::QuestTarget::kill_monster)&&!g::quest::pirate_supported(c::QuestTarget::monster_drop)&&
          !g::quest::pirate_supported(c::QuestTarget::crafting),"chỉ giết quái có handler");
    {   // Chưa có config: dừng hẳn với lý do; id là pirate.
        Rig r(data(),"",8,205,200,{},50,3,false);
        check(r.pirate->id()=="pirate","id pirate");
        check(r.tick()==c::TickResult::failed&&!r.pirate->status().reason.empty(),"chưa có config hành vi thì failed");
    }
    {   // Điều kiện nhận của server.
        check(Rig(data()).ready(),"cấp 50, có phái, uy danh 20: sẵn sàng");
        check(!Rig(data(),"",8,205,200,{},49).ready(),"cấp dưới MinLevel: chưa sẵn sàng");
        check(!Rig(data(),"",8,205,200,{},50,0).ready(),"chưa vào phái: chưa sẵn sàng");
        check(!Rig(data(),"",8,205,200,{},50,3,true,19).ready(),"uy danh 19: chưa sẵn sàng, không về NPC vô ích");
        check(Rig(data(),"",88,250,250,active(77,6000,0),50,3,true,0).ready(),"đang giữ nhiệm vụ: làm tiếp, không xét uy danh");
        auto none=data();none->quests.clear();
        check(!Rig(none).ready(),"GameData không có nhiệm vụ Hải Tặc: chưa sẵn sàng");
    }
    {   // Nhận, săn, trả. Có 2525 (trừ 300 đồng) trong hội thoại thì không bao giờ chọn.
        Rig r(data());
        check(r.tick_until_sent(0)&&r.sent.back()==50004&&r.intents.back()=="pirate.talk","bấm NPC (50004)");
        r.dialog(11,{1,5,4},text(6));
        check(r.tick_until_sent(1)&&r.sent.back()==50006&&r.last_choice()==1&&r.intents.back()=="pirate.accept","nhận bằng 1");
        r.task_new(77,6000);
        for(int i=0;i<6&&r.hunter.goals.empty();++i)(void)r.tick();
        check(r.hunter.goals.size()==1&&r.hunter.goals[0].map==88&&r.hunter.goals[0].monster==3003&&r.hunter.goals[0].kills==1&&
              r.hunter.goals[0].special&&r.hunter.goals[0].why=="pirate 6000","giao Hunter đúng hải tặc, special");
        r.task_progress(77,6000,1);
        const auto before=r.sent.size();
        check(r.tick_until_sent(before)&&r.sent.back()==50004&&r.hunter.stops>=1,"đủ tiến độ: dừng Hunter, về NPC");
        r.dialog(12,{2,5,4},text(6));
        check(r.tick_until_sent(before+1)&&r.last_choice()==2&&r.intents.back()=="pirate.turnin","trả bằng 2");
        r.task_progress(77,6000,-2);
        const auto after=r.sent.size();
        check(r.tick_until_sent(after)&&r.sent.back()==50004,"trả xong thì nhận tiếp");
        check(!r.replied(2525)&&!r.replied(5),"không chọn hoàn thành nhanh, không tự đổi thưởng");
    }
    {   // N là số lượt còn lại: đã dùng 6 - 4 = 2 lượt, đạt pirate_max_per_day.
        Rig r(data(),R"("pirate_max_per_day":2)");
        check(r.tick_until_sent(0),"bấm NPC");r.dialog(11,{1,5,4},text(4));
        for(int i=0;i<6;++i)(void)r.tick();
        check(!r.replied(1)&&!r.ready(),"đã dùng đủ lượt: không nhận, tạm thôi");
        r.now+=60000;check(r.ready(),"hết pirate_recheck_ms thì xét lại");
    }
    {   // Hết lượt: bảng thông tin không có 1.
        Rig r(data());check(r.tick_until_sent(0),"bấm NPC");r.dialog(11,{5,4},text(0));
        for(int i=0;i<6;++i)(void)r.tick();
        check(r.sent.size()==1&&!r.ready(),"không có lựa chọn 1: tạm thôi");
    }
    {   // Nhiệm vụ không làm được: hủy bằng 3, không bao giờ 2525.
        Rig r(data(),"",8,205,200,active(78,6500,0));
        check(r.tick_until_sent(0)&&r.sent.back()==50004,"về NPC");r.dialog(11,{2525,3,5,4},text(6));
        check(r.tick_until_sent(1)&&r.last_choice()==3&&r.intents.back()=="pirate.cancel"&&!r.replied(2525),"hủy bằng 3");
    }
    for(const char* off:{R"("pirate_unfit":"skip")",R"("pirate_cancel_max":0)"}){
        Rig r(data(),off,8,205,200,active(78,6500,0));
        for(int i=0;i<4;++i)(void)r.tick();
        if(!r.sent.empty())r.dialog(11,{2525,3,5,4},text(6));
        for(int i=0;i<6;++i)(void)r.tick();
        check(!r.replied(3)&&!r.replied(2525)&&!r.ready(),std::string("không hủy, tạm thôi: ")+off);
    }
    const auto fight=[](const std::string& extra){return Rig(data(),extra,88,250,250,active(77,6000,0));};
    {   // Thua một lần là đổi hướng: không đánh lại y như cũ. Chỉ đánh lại khi có thứ đã đổi VÀ mạnh hơn đủ 20%.
        auto r=fight(R"("pirate_stronger_percent":20,"pirate_weak_max_ms":600000)");
        r.practice();check(r.ready(),"chưa thua: đánh");
        auto out=r.log([&]{r.die();});
        for(const char* part:{"pirate=LOSE","task=6000","monster=3003","why=death","attempt=1","level=50","hp-max=100","gear=","strength=",
                              "dealt=1000","taken=100","taken-max=100","taken-other=0","boss-hp-left=506800","pirate=WEAK"})
            check(has(out,part),std::string("log thua thiếu ")+part+"\n"+out);
        check(!r.ready(),"thua một lần: không đánh lại y như cũ");
        r.now+=300000;check(!r.ready(),"chờ lâu không phải là mạnh hơn");
        r.set(5,51);check(!r.ready(),"lên cấp mà sức mạnh đo được chưa tăng đủ 20%: chưa đánh");
        r.set(17,115);check(!r.ready(),"mới hơn 15%: chưa đánh");
        r.set(17,125);check(r.ready(),"hơn 25%: đánh lại");
        out=r.log([&]{(void)r.tick();});
        check(has(out,"pirate=RETRY")&&has(out,"level:50>51")&&has(out,"hp-max:100>125"),"ghi lần này khác lần trước ở đâu\n"+out);
        out=r.log([&]{r.die();});
        check(has(out,"attempt=2")&&!r.ready(),"thua lần nữa: lại phải mạnh hơn lần này\n"+out);
        check(!r.replied(3),"thua không phải lý do để hủy");
        out=r.log([&]{r.now+=600000;r.feed_event(106,{});});   // WEAK thì bộ não không tick, chỉ còn observe
        check(has(out,"pirate=STOP reason=no-option")&&has(out,"losses=2")&&has(out,"pirate=LOSS-HISTORY"),"hết hướng: dừng, kèm số liệu\n"+out);
        r.set(17,1000);
        check(!r.ready()&&!r.pirate->status().reason.empty(),"đã dừng hẳn: chờ người vận hành, có lý do");
        r.pirate->set_behavior_config(cfg());check(r.ready(),"config mới: xét lại");
    }
    {   // Quá thời gian một trận: thua, dừng Hunter.
        auto r=fight(R"("pirate_fight_max_ms":60000)");
        r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);(void)r.tick();
        const auto stops=r.hunter.stops;
        const auto out=r.log([&]{r.now+=60000;(void)r.tick();});
        check(has(out,"why=timeout")&&r.hunter.stops>stops&&!r.ready(),"quá pirate_fight_max_ms: thua\n"+out);
    }
    {   // Người khác đánh đòn cuối: không tính thua.
        auto r=fight("");
        const auto out=r.log([&]{
            r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);(void)r.tick();
            r.hit(99,500,600,0);r.receiver.world.population.monsters.erase(500);
            for(int i=0;i<8;++i)(void)r.tick();
        });
        check(has(out,"pirate=STOLEN")&&!has(out,"pirate=LOSE")&&r.ready(),"mất công, không thua, chờ con sau\n"+out);
        const auto wait=r.log([&]{for(int i=0;i<220;++i)(void)r.tick();});
        check(has(wait,"pirate=PAUSE reason=no-target")&&!has(wait,"pirate=LOSE")&&!r.ready(),"chờ quá lâu: tạm thôi\n"+wait);
    }
    // ----- Ca dễ hỏng (PR cài đặt) -----
    {   // Bộ não tắt hoạt động để làm việc khác: dừng săn, không gửi gói, vẫn sẵn sàng để được chọn lại.
        auto r=fight("");(void)r.tick();const auto stops=r.hunter.stops;
        r.pirate->set_active(false);(void)r.tick();
        check(r.hunter.stops>stops&&r.sent.empty()&&r.ready(),"tắt giữa lúc săn: dừng Hunter, vẫn sẵn sàng");
    }
    {   // Lần bấm đầu có thể không mở hội thoại: bấm lại đúng một lần rồi tạm thôi.
        Rig r(data());const auto out=r.log([&]{for(int i=0;i<30;++i)(void)r.tick();});
        check(r.sent==std::vector<int>({50004,50004})&&has(out,"pirate=PAUSE")&&!r.ready(),"bấm lại một lần\n"+out);
    }
    {   // Server bỏ lựa chọn gửi trong 500 ms sau lần báo EXP: trả xong mở hội thoại mới thì chờ đủ rồi mới chọn.
        Rig r(data(),"",8,205,200,active(77,6000,1));
        check(r.tick_until_sent(0),"bấm NPC");r.dialog(12,{2,5,4},text(6));check(r.tick_until_sent(1)&&r.last_choice()==2,"trả");
        r.now+=2000;ktmcore::session::WorldEvent xp;xp.changes.gains.push_back({ktmcore::state::Gain::experience,100000});
        r.feed_event(141,xp);const auto at=r.now;r.task_progress(77,6000,-2);
        const auto step=[&]{r.now+=50;(void)r.with([&](c::GameIo& io){return r.pirate->tick(io);});};
        for(int i=0;i<40&&r.sent.size()==2;++i)step();
        check(r.sent.size()==3&&r.sent.back()==50004,"mở hội thoại mới");r.dialog(13,{1,5,4},text(5));
        for(int i=0;i<40&&r.sent.size()==3;++i)step();
        check(r.sent.size()==4&&r.last_choice()==1&&r.now>=at+500,"chọn sau hơn 500 ms kể từ lần báo EXP");
    }
    {   // Chết ngoài trận (trên đường, quái khác): không phải thua.
        auto r=fight("");const auto out=r.log([&]{
            r.boss(507800);(void)r.tick();r.hit(700,17,100,0);r.set(16,0);r.feed_event(106,{});r.now+=5000;r.set(16,100);(void)r.tick();});
        check(!has(out,"pirate=LOSE")&&r.ready(),"chết khi chưa đánh hải tặc: không thua\n"+out);
    }
    {   // Đồ đổi mà sức mạnh chưa đo thấy tăng: không đánh lại. Chỉ số đo tăng mà không có gì đổi: cũng không.
        auto r=fight("");(void)r.log([&]{r.practice();r.die();});
        check(r.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3727)}},{3,{I(3)}},{4,{I(8)}}}}),"mặc vũ khí mới");
        check(!r.ready(),"đồ mới, sức chưa tăng: chưa đánh");
        auto k=fight("");(void)k.log([&]{k.practice();k.die();});
        for(int i=0;i<200;++i){k.now+=500;k.hit(17,501,2000,9000);}
        check(!k.ready(),"số đo tăng nhưng cấp, máu, đồ y như cũ: chưa đánh");
        check(k.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3727)}},{3,{I(3)}},{4,{I(8)}}}}),"mặc vũ khí mới");
        const auto out=k.log([&]{(void)k.tick();});
        check(has(out,"pirate=RETRY")&&has(out,"changed=gear3:->3727+8"),"ghi món đã đổi\n"+out);
    }
    // Trạng thái tạm thời của bot: cưỡi ngựa (RoleData 54), buff (RoleData 36), kèm máu tối đa server gửi.
    const auto state=[](Rig& r,I hp_max,bool riding,std::vector<I> buffs={}){
        s::List list;for(const I id:buffs)list.push_back(s::Value{s::Object{{1,{id}},{2,{I(1)}},{3,{I(600000)}},{4,{I(1)}}}});
        auto& f=r.receiver.world.character.role.fields;std::erase_if(f,[](const auto& x){return x.first==54||x.first==36;});
        f.push_back({54,{riding}});f.push_back({36,{std::move(list)}});r.set(17,hp_max);r.feed_event(166,{});
    };
    const auto farm=[](Rig& r){for(int i=0;i<700;++i){r.now+=500;r.hit(17,501,2000,9000);}};   // số đo tăng nhiều lần, như lúc farm cả bầy
    {   // QA 175, 28/12/2026, bot kttcd55374: thua lúc đi bộ (1216 máu), farm xong lên ngựa (thêm 600 máu) thì tưởng đã mạnh lên, đánh lại
        // và thua y như cũ. Ngựa, buff không phải là mạnh lên.
        for(const bool buffed:{false,true}){
            auto r=fight("");state(r,1216,false);(void)r.log([&]{r.practice();r.die();});farm(r);
            state(r,1816,!buffed,buffed?std::vector<I>{8000}:std::vector<I>{});
            const auto out=r.log([&]{for(int i=0;i<4;++i)(void)r.tick();});
            check(!r.ready()&&!has(out,"pirate=RETRY"),std::string("máu tối đa chỉ tăng nhờ ")+(buffed?"buff":"ngựa")+": chưa đánh lại\n"+out);
            state(r,1216,false);check(!r.ready(),"hết phần cộng tạm: vẫn chưa đánh lại");
        }
        // Có thêm máu thật thì đánh lại, và vẫn nhớ điều đó khi lên ngựa.
        auto r=fight("");state(r,1216,false);(void)r.log([&]{r.practice();r.die();});farm(r);
        state(r,1300,false);check(r.ready(),"thêm máu thật khi đi bộ: đánh lại");
        state(r,1900,true);const auto out=r.log([&]{check(r.ready(),"đang cưỡi vẫn nhớ");(void)r.tick();});
        check(has(out,"changed=hp-max:1216>1300 "),"ghi số máu so được, không gồm phần của ngựa\n"+out);
    }
    {   // Lúc thua đang có buff thì so trong đúng tình trạng đó. Chết là mất buff: số lúc thua phải là số lúc đang đánh.
        auto r=fight("");state(r,1500,false,{8000});
        (void)r.log([&]{r.practice();r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);(void)r.tick();r.hit(17,500,400,506800);
            r.set(16,0);state(r,1200,false);r.now+=5000;r.set(16,100);(void)r.tick();});farm(r);
        state(r,1500,false,{8000});check(!r.ready(),"có lại đúng buff cũ: không phải mạnh lên");
        state(r,1500,false,{8000});state(r,1560,false,{8000});check(r.ready(),"cùng buff mà nhiều máu hơn: mạnh lên thật");
        // Lúc thua đang bị trừ máu: hết bị trừ không phải là mạnh lên.
        auto k=fight("");state(k,600,false,{8100});(void)k.log([&]{k.practice();k.die();});farm(k);
        state(k,1216,false);check(!k.ready(),"hết buff trừ máu: không phải mạnh lên");
        k.set(5,51);check(k.ready(),"lên cấp thì đánh lại");
    }
    {   // Sức mạnh tính bằng máu so được: lên cấp thật nhưng phần đủ 20% chỉ nhờ ngựa thì chưa đánh.
        auto r=fight(R"("pirate_stronger_percent":20)");state(r,1216,false);(void)r.log([&]{r.practice();r.die();});
        r.set(5,51);state(r,1816,true);check(!r.ready(),"cưỡi ngựa không làm strength tăng");
        state(r,1500,false);check(r.ready(),"thêm hơn 20% máu thật: đánh lại");
    }
    {   // Mặc hay tháo Mã bài không làm bot mạnh lên: ngựa chỉ cộng lúc cưỡi, mà cưỡi là tạm thời.
        auto r=fight("");state(r,1216,false);(void)r.log([&]{r.practice();r.die();});farm(r);
        check(r.receiver.world.goods.storage.replace(0,{{{1,{I(9002)}},{2,{I(34701)}},{3,{I(10)}},{4,{I(0)}}}}),"mặc Mã bài");
        state(r,1816,true);check(!r.ready(),"có ngựa: không phải mạnh lên");
    }
    {   // Theo đội cũng cùng cách so: thua một mình, lên ngựa thì vẫn cần thêm người.
        Rig r(data(),R"("pirate_party":true,"pirate_fight_goal_ms":3600000)",88,250,250,active(77,6000,0));state(r,1216,false);
        (void)r.log([&]{r.practice();r.die();farm(r);});state(r,1816,true);r.now=3600000+700000;
        check(!r.ready(),"ngoài giờ hẹn, chỉ thêm máu nhờ ngựa: không quay lại một mình");
        r.set(5,51);check(r.ready(),"lên cấp và đủ mạnh: được đánh một mình");
    }
    {   // Gói đủ tiến độ tới trước gói đòn cuối (QA 175, 21:25:42, ktb01d764f1): chỉ ghi thắng một lần.
        auto r=fight("");const auto out=r.log([&]{
            r.boss(1100);(void)r.tick();r.hit(17,500,608,492);r.task_progress(77,6000,1);r.hit(17,500,492,0);(void)r.tick();});
        const auto first=out.find("pirate=WIN");
        check(first!=std::string::npos&&out.find("pirate=WIN",first+1)==std::string::npos,"một con chỉ ghi thắng một lần\n"+out);
    }
    {   // Thắng: ghi số liệu, quên các lần thua khi trả xong.
        auto r=fight("");const auto out=r.log([&]{
            r.boss(600);(void)r.tick();r.hit(17,500,600,0);r.task_progress(77,6000,1);});
        check(has(out,"pirate=WIN task=6000")&&has(out,"dealt=600")&&has(out,"boss-hp-left=0"),"số liệu trận thắng\n"+out);
    }
    {   // Hunter đứng yên ngoài map đích vì không có đường: nhiệm vụ không làm được, về hủy.
        Rig r(data(),"",8,205,200,active(77,6000,0));r.hunter.idle="không có đường";
        check(r.tick_until_sent(0,40)&&r.sent.back()==50004,"về NPC");r.dialog(11,{2525,3,5,4},text(6));
        check(r.tick_until_sent(1)&&r.last_choice()==3,"hủy vì không tới được map");
    }
    {   // Đang ở đội không phải do bot lập: không nhận, để cả đội không kẹt.
        Rig r(data());r.receiver.world.team.bind(0,30);check(!r.ready(),"ở đội của người khác: chưa sẵn sàng");
    }
    // ----- Đi săn theo đội (contract đội Hải Tặc) -----
    const std::string on=R"("pirate_party":true)";
    const auto train=[](Rig& r,I amount){for(int i=0;i<120;++i){r.now+=500;r.hit(17,501,amount,9000);}};   // 60 giây giao tranh
    {   // Chưa đo được sức: không kết luận là yếu, đánh một mình.
        Rig r(data(),on,88,250,250,active(77,6000,0));for(int i=0;i<4;++i)(void)r.tick();
        check(r.squad.goals.empty()&&!r.hunter.goals.empty(),"chưa biết sức: thử một mình");
    }
    {   // 250 máu/giây: 507800/(250*600) = 3,4 nên cần 4 người. Hẹn ở NPC, trong mốc giờ.
        Rig r(data(),on);train(r,125);
        check(r.ready(),"trong giờ hẹn: sẵn sàng");
        check(r.tick_until_sent(0),"đọc số lượt trước");r.dialog(11,{1,5,4},text(6));
        for(int i=0;i<4;++i)(void)r.tick();
        check(!r.squad.goals.empty()&&r.squad.goals.back().need==2&&r.squad.goals.back().map==8&&r.squad.goals.back().min_level==50&&
              r.squad.goals.back().max_level==59&&r.squad.goals.back().until_ms==600000&&r.squad.goals.back().title=="Hải Tặc","gom ở chỗ hẹn tới hết giờ");
        check(!r.replied(1)&&r.hunter.goals.empty(),"chưa đủ người: chưa nhận, chưa đánh");
        const auto out=r.log([&]{r.now=600000;for(int i=0;i<4;++i)(void)r.tick();});
        check(has(out,"pirate=DISBAND")&&r.squad.leaves>=1&&!r.ready(),"hết giờ không đủ người: giải tán, làm việc khác\n"+out);
        r.now=3600000;check(r.ready(),"mốc hẹn sau: thử lại");
    }
    {   // Mới trên đường, chưa đánh hải tặc: đo được sức là cần 4 người thì tới chỗ hẹn. Đã đánh trúng thì đánh cho xong.
        // QA 175, 28/12/2026: 4 bot nhận nhiệm vụ lúc chưa có số đo rồi giữ việc đánh một mình suốt 5 giờ, không tới giờ hẹn nào.
        Rig r(data(),on,88,250,250,active(77,6000,0));for(int i=0;i<4;++i)(void)r.tick();
        check(!r.hunter.goals.empty()&&r.squad.goals.empty(),"chưa có số đo: đi một mình");
        const auto stops=r.hunter.stops;train(r,125);const auto out=r.log([&]{for(int i=0;i<4;++i)(void)r.tick();});
        check(has(out,"pirate=SEEK need=4")&&r.hunter.stops>stops,"chưa đánh hải tặc: thôi đi một mình, tìm đội\n"+out);
        r.now=600000;check(!r.ready(),"ngoài giờ hẹn: nhường việc khác, không quay lại một mình");
        Rig k(data(),on,88,250,250,active(77,6000,0));for(int i=0;i<4;++i)(void)k.tick();
        k.boss(507800);(void)k.tick();k.hit(17,500,600,507200);train(k,125);
        const auto solo=k.log([&]{for(int i=0;i<4;++i)(void)k.tick();});
        check(!has(solo,"pirate=SEEK")&&k.ready(),"đã đánh một mình: đánh cho xong\n"+solo);
    }
    {   // Hết giờ hẹn: ready sai nên bộ não tắt hoạt động trước nhịp quyết định. Lý do vẫn là thiếu người, kèm số người đang có.
        Rig r(data(),on);train(r,125);check(r.tick_until_sent(0),"đọc số lượt");r.dialog(11,{1,5,4},text(6));
        for(int i=0;i<4;++i)(void)r.tick();
        r.now=600000;check(!r.ready(),"hết giờ hẹn");r.pirate->set_active(false);
        auto out=r.log([&]{for(int i=0;i<3;++i)(void)r.tick();});
        check(has(out,"DISBAND reason=not-enough-people size=0 need=4")&&!has(out,"switched-off"),"hết giờ, không ai tới\n"+out);
        Rig k(data(),on);train(k,125);check(k.tick_until_sent(0),"đọc số lượt");k.dialog(11,{1,5,4},text(6));
        for(int i=0;i<4;++i)(void)k.tick();
        k.squad.team(2,true,8,0);k.squad.seen.complete=false;for(int i=0;i<3;++i)(void)k.tick();
        out=k.log([&]{k.now=600000;for(int i=0;i<3;++i)(void)k.tick();});
        check(has(out,"DISBAND reason=not-enough-people size=2 need=4"),"có 2 người, cần 4\n"+out);
    }
    {   // pirate_party tắt: không bao giờ gom đội.
        Rig r(data());train(r,125);for(int i=0;i<4;++i)(void)r.tick();
        check(r.squad.goals.empty(),"pirate_party tắt");
    }
    // QA 175, 29/12/2026: bot chết, độc còn trên người hải tặc trừ thêm máu. Đòn muộn đó, lúc còn nằm chết hay lúc vừa sống lại mà chưa
    // đổi map, không mở trận mới: chỉ một lần thua, và bot vẫn phải đổi hướng.
    for(const bool revived:{true,false}){
        Rig r(data(),on,8,205,200,active(77,6000,0));
        const auto out=r.log([&]{r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);(void)r.tick();
            r.hit(500,17,100,0);r.set(16,0);r.feed_event(106,{});r.now+=300;
            if(revived)r.set(16,100);
            r.hit(17,500,33,507167);r.now+=5000;r.set(16,100);(void)r.tick();});
        const auto first=out.find("pirate=LOSE");
        check(first!=std::string::npos&&out.find("pirate=LOSE",first+1)==std::string::npos&&has(out,"pirate=SEEK")&&!has(out,"pirate=RETRY"),
              "đòn muộn sau khi chết: thua một lần, tìm đội, không đánh lại y như cũ\n"+out);
    }
    {   // Thua một mình thì tìm đội; chỉ hủy nhiệm vụ cũ khi đội đã đủ người. Thành viên không bấm nhận.
        Rig r(data(),on,8,205,200,active(77,6000,0));(void)r.log([&]{r.die();});
        check(r.ready(),"thua một mình: tìm đội ngay trong giờ hẹn");
        const auto n=r.sent.size();
        if(r.tick_until_sent(n))r.dialog(11,{2525,3,5,4},text(6));
        for(int i=0;i<4;++i)(void)r.tick();
        check(!r.squad.goals.empty()&&r.squad.goals.back().need>=2&&!r.replied(3),"gom đội, chưa hủy");
        r.squad.team(2,false,8,0);r.squad.seen.complete=false;const auto idle=r.sent.size();
        for(int i=0;i<8;++i)(void)r.tick();
        check(r.sent.size()==idle,"đã vào đội nhưng chưa đủ người: chưa về NPC hủy");
        r.squad.team(4,false,8,0);r.led_by(18);
        for(int i=0;i<12&&!r.replied(3);++i){const auto k=r.sent.size();if(r.tick_until_sent(k)&&r.sent.back()==50004)r.dialog(20+i,{2525,3,5,4},text(6));}
        check(r.replied(3)&&!r.replied(2525),"đội đủ: hủy nhiệm vụ cũ để cả đội nhận chung");
        r.task_progress(77,6000,-1);
        for(int i=0;i<12;++i)(void)r.tick();
        check(!r.replied(1),"thành viên không bấm nhận");
        r.task_new(90,6000);for(int i=0;i<4;++i)(void)r.tick();
        check(r.pirate->focus()&&r.pirate->focus()->db_id==90,"nhận cùng đội qua gói 125");
    }
    {   // Chờ nhau rồi mới đánh; một người chết chưa phải thua; cả đội chết là thua, lần sau phải khác.
        Rig r(data(),on+R"(,"pirate_rally_ms":300000)",88,250,250);train(r,125);
        r.squad.team(4,true,88,900);r.squad.seen.members[3].map=8;r.task_new(77,6000);
        for(int i=0;i<4;++i)(void)r.tick();
        check(r.hunter.goals.empty(),"còn người chưa tới: chưa đánh");
        r.squad.team(4,true,88,900);for(int i=0;i<4;++i)(void)r.tick();
        check(!r.hunter.goals.empty()&&r.hunter.goals.back().special,"đủ người: đánh");
        auto out=r.log([&]{r.squad.team(4,true,88,100);r.die();});
        check(has(out,"pirate=DOWN")&&!has(out,"pirate=LOSE"),"một người chết, đội còn đánh: chưa thua\n"+out);
        out=r.log([&]{r.squad.team(4,true,88,100,0);for(int i=0;i<20;++i){(void)r.tick();r.feed_event(50023,{});}});
        check(has(out,"pirate=LOSE")&&has(out,"why=wipe")&&has(out,"size=4")&&r.squad.leaves>=1,"cả đội chết: thua, giải tán\n"+out);
    }
    // ----- Ca dễ hỏng khi đi theo đội -----
    // Đi hết đường hẹn: cần 4 người, đội n người đã đủ, cả đội vừa nhận nhiệm vụ 90. Bot đứng ở (map hiện tại).
    const auto outing=[&](Rig& r,int n,bool leader){
        train(r,125);check(r.tick_until_sent(0),"đọc số lượt");r.dialog(11,{1,5,4},text(6));
        for(int i=0;i<4;++i)(void)r.tick();
        check(!r.squad.goals.empty()&&r.squad.goals.back().need==2,"gom đội");
        r.squad.team(n,leader,8,0);(void)r.tick();
    };
    const auto arrive=[&](Rig& r,int n){   // tới bãi hải tặc, cả đội có mặt, bắt đầu đánh
        r.task_new(90,6000);r.set(12,88);r.set(13,250);r.set(14,250);r.squad.team(n,true,88,900);
        r.receiver.world.population.residents.clear();
        for(int i=0;i<4;++i)(void)r.tick();
        check(!r.hunter.goals.empty(),"cả đội có mặt: đánh");
    };
    {   // Đội trưởng bấm nhận sau reply_ms; server từ chối vì có người chưa đủ điều kiện thì thử lại, hết giờ chờ thì giải tán.
        Rig r(data(),on+R"(,"social_retry_ms":10000)");
        const auto out=r.log([&]{
            outing(r,4,true);const auto start=r.sent.size();
            for(int i=0;i<4;++i)(void)r.tick();check(r.sent.size()==start,"chưa hết reply_ms: chưa bấm");
            int id=20;unsigned tries=0;
            for(int i=0;i<1200&&r.squad.leaves==0;++i){const auto k=r.sent.size();(void)r.tick();
                if(r.sent.size()>k&&r.sent.back()==50004)r.dialog(id++,{1,5,4},text(6));
                if(r.sent.size()>k&&r.sent.back()==50006){++tries;check(r.last_choice()==1,"bấm nhận");}}
            check(tries>=2,"thử nhận lại");
        });
        check(has(out,"pirate=SQUAD size=4 leader=1")&&has(out,"pirate=DISBAND reason=no-quest")&&!r.ready(),"không nhận được: giải tán\n");
    }
    {   // Có hẹn với đội (Activity::meeting) từ lúc vào đội tới lúc xong chuyến, để việc đứng trước trong activity_order không kéo bot đi giữa trận.
        // QA 175, 28/12/2026: Nghĩa Quân hết giờ nghỉ, bốn bot lần lượt bỏ đội khi hải tặc còn 260.000 máu.
        Rig r(data(),on);check(!r.meeting(),"chưa có đội: theo activity_order");
        const auto out=r.log([&]{
            outing(r,4,true);r.receiver.world.team.bind(0,30);check(r.meeting()&&r.ready(),"đủ đội: có hẹn");
            r.task_new(90,6000);(void)r.tick();check(r.meeting(),"đang tới bãi");
            arrive(r,4);r.squad.team(4,true,88,100);r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);(void)r.tick();check(r.meeting(),"giữa trận");
            r.now=1800000;check(r.meeting(),"ngoài giờ hẹn mà còn trong trận: vẫn có hẹn");
            r.squad.team(3,true,88,100);(void)r.tick();check(r.meeting(),"thiếu người: đánh nốt trận");
            r.squad.team(4,true,88,100);r.task_progress(90,6000,1);(void)r.tick();check(r.meeting(),"còn về trả cùng đội");
        });
        check(!has(out,"pirate=DISBAND"),"không ai rời đội\n"+out);
        // Đã thôi thì hết hẹn ngay, dù server chưa đưa mình ra khỏi đội.
        const auto team=r.squad.seen;
        (void)r.log([&]{r.pirate->set_active(false);(void)r.tick();});r.squad.seen=team;check(!r.meeting(),"đã giải tán: hết hẹn");
        Rig g(data(),on);train(g,125);check(g.tick_until_sent(0),"đọc số lượt");g.dialog(11,{1,5,4},text(6));
        for(int i=0;i<4;++i)(void)g.tick();
        check(!g.squad.goals.empty()&&!g.meeting(),"đang chờ ở chỗ hẹn, chưa có đội: theo activity_order");
        g.squad.team(2,true,8,0);g.squad.seen.complete=false;check(g.meeting(),"vừa vào đội, còn chờ thêm người: đã có hẹn");
        Rig other(data(),on);other.receiver.world.team.bind(0,30);check(!other.meeting(),"đội không do Hải Tặc lập: không có hẹn");
    }
    {   // Đang gom mà bộ não chuyển sang việc khác: rời đội, còn bận tới lúc rời xong.
        Rig r(data(),on);(void)r.log([&]{outing(r,4,false);});
        r.pirate->set_active(false);check(r.pirate->status().busy,"bị tắt khi còn trong đội: bộ não còn phải tick");
        const auto out=r.log([&]{(void)r.tick();});
        check(has(out,"DISBAND reason=switched-off")&&r.squad.leaves==1&&!r.pirate->status().busy,"rời đội\n"+out);
    }
    {   // Đội tan hoặc bị đưa ra khỏi đội trước khi đánh; đội còn ít hơn số cần.
        Rig r(data(),on);auto out=r.log([&]{outing(r,4,false);r.squad.seen={};for(int i=0;i<3;++i)(void)r.tick();});
        check(has(out,"DISBAND reason=team-gone")&&!r.ready(),"mất đội: chờ mốc sau\n"+out);
    }
    {   // Vừa nhường chỗ cho người chơi xin vào (KiemTheMobile#467). Đã nhận nhiệm vụ chung thì báo Squad thôi đổi chỗ.
        Rig r(data(),on);auto out=r.log([&]{outing(r,4,false);r.squad.seen={};r.squad.seen.gave_seat=true;for(int i=0;i<3;++i)(void)r.tick();});
        check(has(out,"DISBAND reason=gave-seat")&&!has(out,"team-gone")&&!r.ready()&&r.squad.started==0,"nhường chỗ: chờ mốc sau\n"+out);
        Rig k(data(),on);(void)k.log([&]{outing(k,4,true);arrive(k,4);});check(k.squad.started>0,"đã nhận nhiệm vụ: thôi đổi chỗ");
    }
    {   // Đang trên đường qua cổng: đồng đội ở map khác báo máu -1. Không phải thua, chưa đánh. Người tụt lại: chờ có hạn.
        auto wide=data();auto& m=wide->maps[88];m.width=m.height=2560;m.cols=m.rows=128;m.walkable.assign(128*128,1);
        Rig r(wide,on+R"(,"pirate_rally_ms":60000)");
        const auto out=r.log([&]{
            outing(r,5,true);r.task_new(90,6000);r.squad.team(5,true,8,0,-1);for(int i=0;i<30;++i){(void)r.tick();r.feed_event(50023,{});}
            check(!r.mover.goals.empty()&&r.mover.goals.back().map==88&&std::hypot(r.mover.goals.back().at.x-300,r.mover.goals.back().at.y-300)>600,
                  "đi tới chỗ chờ ngoài tầm đuổi");
            r.set(12,88);r.set(13,250);r.set(14,250);r.squad.team(5,true,88,900);
            r.squad.seen.members[4]={21,52,8,{-1,-1},-1,-1};
            for(int i=0;i<20;++i)(void)r.tick();check(r.hunter.goals.empty(),"một người tụt lại: chờ");
            for(int i=0;i<100;++i)(void)r.tick();
        });
        check(!has(out,"pirate=LOSE")&&has(out,"pirate=RALLY present=4 size=5")&&!r.hunter.goals.empty(),"hết pirate_rally_ms, còn đủ 4: đánh\n"+out);
        Rig k(data(),on+R"(,"pirate_rally_ms":60000)");
        const auto few=k.log([&]{outing(k,4,true);k.task_new(90,6000);k.set(12,88);k.set(13,250);k.set(14,250);k.squad.team(4,true,88,900);
            k.squad.seen.members[3].map=8;for(int i=0;i<130;++i)(void)k.tick();});
        check(has(few,"DISBAND reason=cannot-hand-over")&&k.hunter.goals.empty()&&!k.replied(3)&&k.pirate->focus(),"thiếu người: giải tán, giữ nhiệm vụ\n"+few);
    }
    {   // Rớt một người giữa trận: đánh nốt. Người lạ dứt điểm: mất công, không phải thua.
        Rig r(data(),on);
        const auto out=r.log([&]{outing(r,4,true);arrive(r,4);r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);
            r.squad.team(3,true,88,100);for(int i=0;i<5;++i)(void)r.tick();check(r.squad.leaves==0,"trận dở: đánh nốt");
            r.hit(99,500,600,0);r.receiver.world.population.monsters.erase(500);for(int i=0;i<8;++i)(void)r.tick();});
        check(has(out,"pirate=STOLEN")&&!has(out,"pirate=LOSE")&&has(out,"DISBAND reason=cannot-hand-over"),"mất công, hết trận mới giải tán\n"+out);
    }
    {   // Chết, hồi sinh ở map khác, đồng đội hạ xong đã về: MISSED, không phải thua, không quay lại đánh một mình.
        Rig r(data(),on);
        const auto out=r.log([&]{outing(r,4,true);arrive(r,4);r.squad.team(4,true,88,100);r.boss(507800);(void)r.tick();
            r.hit(17,500,600,507200);r.set(16,0);r.feed_event(106,{});
            r.receiver.world.population.monsters.clear();r.set(16,100);r.set(12,8);r.set(13,205);r.set(14,200);
            const auto hunts=r.hunter.goals.size();
            r.squad.team(4,true,8,0);for(int i=0;i<25;++i){(void)r.tick();r.feed_event(50023,{});}
            check(r.hunter.goals.size()==hunts,"không một mình quay lại trận của đội");});
        check(has(out,"pirate=DOWN")&&has(out,"pirate=MISSED")&&!has(out,"pirate=LOSE")&&r.squad.leaves==0,"lỡ trận\n"+out);
        r.receiver.world.population.residents[900]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{I(900)}},{2,{I(2994)}},{5,{I(200)}},{6,{I(200)}}});
        for(int i=0;i<12&&!r.replied(3);++i){const auto k=r.sent.size();if(r.tick_until_sent(k)&&r.sent.back()==50004)r.dialog(40+i,{2525,3,5,4},text(6));}
        check(r.replied(3)&&!r.replied(2525),"lỡ thì hủy để nhận chung lần sau");
    }
    {   // Cả đội thua: lần sau phải thêm người, cả khi chưa ai mạnh lên. Không ghép lại đội y như cũ.
        Rig r(data(),on);
        const auto out=r.log([&]{outing(r,4,true);arrive(r,4);r.squad.team(4,true,88,100);r.boss(507800);(void)r.tick();
            r.hit(17,500,600,507200);r.squad.team(4,true,88,100,0);r.set(16,0);for(int i=0;i<20;++i){r.now+=600;r.feed_event(50023,{});}});
        check(has(out,"why=wipe")&&has(out,"size=4")&&!r.ready(),"thua cả đội\n"+out);
        r.set(16,100);r.set(12,8);r.set(13,205);r.set(14,200);r.now=3600000;
        r.receiver.world.population.residents[900]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{I(900)}},{2,{I(2994)}},{5,{I(200)}},{6,{I(200)}}});
        (void)r.log([&]{train(r,200);});   // số đo tăng 1,6 lần nhưng cấp, máu, đồ y như cũ
        check(r.ready(),"mốc sau: gom lại");const auto n=r.sent.size();
        const auto again=r.log([&]{if(r.tick_until_sent(n))r.dialog(60,{2525,3,5,4},text(6));for(int i=0;i<4;++i)(void)r.tick();});
        check(has(again,"pirate=SEEK need=5"),"thua với 4 người: lần sau cần 5\n"+again);
    }
    {   // Trả xong nhiệm vụ cuối của ngày: hết lượt thì rời đội, không giữ chỗ.
        Rig r(data(),on+R"(,"pirate_max_per_day":1)");
        const auto out=r.log([&]{outing(r,4,false);r.task_new(90,6000);r.task_progress(90,6000,1);
            const auto k=r.sent.size();check(r.tick_until_sent(k)&&r.sent.back()==50004,"về trả");r.dialog(50,{2,5,4},text(6));
            check(r.tick_until_sent(k+1)&&r.last_choice()==2,"trả");r.task_progress(90,6000,-2);for(int i=0;i<4;++i)(void)r.tick();});
        check(has(out,"pirate=PASS")&&has(out,"DISBAND reason=đã dùng 1/1")&&r.squad.leaves==1&&!r.ready(),"hết lượt: giải tán\n"+out);
    }
    // Phần KTMBOT_PIRATE_RULES_CRITERIA mà AGENTS.md nhắc tới: nay luôn chạy.
    // ----- Chết trước khi kịp đánh trúng; tính sức theo trận đã thua (contract KiemTheMobile#363) -----
    // Hải tặc đánh chết bot, rồi hồi sinh.
    const auto killed=[](Rig& r){r.hit(500,17,100,0);r.set(16,0);r.feed_event(106,{});r.now+=5000;r.set(16,100);(void)r.tick();};
    // Trận dài seconds giây, mỗi giây bot đánh trúng amount, rồi chết.
    const auto lose=[&](Rig& r,int seconds,I amount){
        r.boss(507800);for(int i=0;i<seconds;++i){r.now+=1000;r.hit(17,500,amount,507800-amount*(i+1));}
        killed(r);
    };
    // Farm 5 phút: mỗi nửa giây một đòn vào quái thường.
    const auto farm5=[](Rig& r,I amount){for(int i=0;i<620;++i){r.now+=500;r.hit(17,501,amount,9000);}};
    {   // Hải tặc đánh trúng trước, bot chết mà chưa đánh trúng lần nào: vẫn là thua.
        auto r=fight("");const auto out=r.log([&]{r.boss(507800);(void)r.tick();killed(r);});
        check(has(out,"pirate=LOSE")&&has(out,"why=death")&&has(out,"dealt=0")&&has(out,"taken=100")&&!r.ready(),"chưa kịp đánh trúng cũng là thua\n"+out);
        // Đòn hụt của hải tặc không mở trận: quái khác giết thì không phải thua.
        auto k=fight("");const auto miss=k.log([&]{k.boss(507800);(void)k.tick();k.hit(500,17,0,100);k.hit(700,17,100,0);k.set(16,0);k.feed_event(106,{});
            k.now+=5000;k.set(16,100);(void)k.tick();});
        check(!has(miss,"pirate=LOSE")&&k.ready(),"hải tặc đánh hụt: chưa vào trận\n"+miss);
    }
    {   // Như kttcd55374: farm 1100 máu/giây, đánh hải tặc 110 máu/giây. Farm vẫn 1100 thì không phải mạnh lên, dù đã lên cấp.
        auto r=fight("");const auto out=r.log([&]{train(r,550);lose(r,53,110);});
        check(has(out,"why=death")&&has(out,"fight-dps=11"),"ghi dps của trận\n"+out);   // 110 tới 112 tùy cách chia
        r.set(5,51);(void)r.log([&]{farm5(r,550);});check(!r.ready(),"farm nhanh như cũ: không phải mạnh lên");
        (void)r.log([&]{farm5(r,700);});check(r.ready(),"farm nhanh hơn 27%: dự kiến với hải tặc cũng hơn 27%, đánh lại");
    }
    // Số người cần gọi sau khi thua một mình, ở giờ hẹn kế tiếp.
    const auto called=[&](int seconds,I amount){
        Rig r(data(),on,88,250,250,active(77,6000,0));
        return r.log([&]{
            train(r,250);lose(r,seconds,amount);farm5(r,250);
            r.set(12,8);r.set(13,205);r.set(14,200);r.now=3600000;for(int i=0;i<4;++i)(void)r.tick();});
    };
    {   // Farm 500 máu/giây thì chỉ cần 2 người; nhưng đã đo với hải tặc chỉ được một nửa nên cần 4.
        const auto out=called(60,250);check(has(out,"pirate=SEEK need=4"),"số người tính theo trận đã thua\n"+out);
        // Trận quá ngắn để đo: tính như chưa đo, chỉ thêm người vì đã thua.
        const auto brief=called(3,1);check(has(brief,"pirate=SEEK need=2"),"trận 3 giây không nói gì về sức\n"+brief);
    }
    {   // Bảng "Khi thiếu số đo". Có dps trận, chưa có dps thường ngày: xét lại bằng số của trận; số thường ngày đầu tiên sau trận làm mốc.
        auto r=fight("");const auto out=r.log([&]{lose(r,53,110);});
        check(has(out," dps=0 fight-dps=112")&&has(out,"strength=11212 "),"chưa farm lần nào: strength theo dps của trận\n"+out);
        r.set(5,51);check(!r.ready(),"lên cấp, chưa đo lại: vẫn là sức của trận thua");
        r.set(17,125);check(r.ready(),"thêm 25% máu: đủ mức dù chưa có số thường ngày");r.set(17,100);r.feed_event(166,{});
        (void)r.log([&]{farm5(r,550);});check(!r.ready(),"số thường ngày đầu tiên chỉ là mốc, không phải mạnh lên");
        (void)r.log([&]{farm5(r,700);});check(r.ready(),"hơn mốc 27%: đánh lại");
        // Thiếu cả hai: chưa đánh lại một mình; số đầu tiên làm cả hai.
        auto k=fight("");(void)k.log([&]{lose(k,3,1);});k.set(5,51);k.set(17,200);check(!k.ready(),"chưa có số đo nào: chưa đánh lại");
        k.set(17,100);k.feed_event(166,{});(void)k.log([&]{farm5(k,550);});check(!k.ready(),"số đầu tiên làm mốc");
        (void)k.log([&]{farm5(k,700);});check(k.ready(),"hơn mốc: đánh lại");
    }
    {   // Đòn vào hải tặc không lẫn vào dps thường ngày, và dps thường ngày của trận là số ngay trước trận.
        auto r=fight("");const auto out=r.log([&]{train(r,550);lose(r,200,110);});
        check(has(out," dps=1100 "),"trận 200 giây không kéo số thường ngày xuống\n"+out);
    }
    {   // Trận tính giờ từ đòn trúng đầu tiên, kể cả đòn của hải tặc.
        auto r=fight(R"("pirate_fight_max_ms":60000)");r.boss(507800);(void)r.tick();r.hit(500,17,10,90);
        const auto out=r.log([&]{r.now+=60000;(void)r.tick();});check(has(out,"why=timeout")&&has(out,"dealt=0"),"đếm từ đòn của hải tặc\n"+out);
    }
    {   // Trúng một đòn khi đi ngang rồi sang map khác: trận dở. Chết ở đó vì quái khác không phải là thua.
        auto r=fight("");r.pirate->set_active(false);const auto out=r.log([&]{r.boss(507800);r.hit(500,17,10,90);r.receiver.world.population.monsters.clear();
            r.set(12,8);r.now+=20000;r.feed_event(166,{});r.hit(700,17,90,0);r.set(16,0);r.feed_event(106,{});});
        check(!has(out,"pirate=LOSE"),"chết ở map khác\n"+out);
    }
    {   // Đang chờ nhau mà hải tặc giết một người: chưa phải đội thua, hồi sinh rồi quay lại.
        Rig r(data(),on+R"(,"pirate_rally_ms":300000)",88,250,250);const auto out=r.log([&]{
            train(r,125);r.squad.team(4,true,88,900);r.squad.seen.members[3].map=8;r.task_new(77,6000);for(int i=0;i<4;++i)(void)r.tick();
            r.boss(507800);killed(r);(void)r.tick();});
        check(has(out,"pirate=DOWN")&&!has(out,"pirate=LOSE")&&r.squad.leaves==0,"một người chết lúc chờ nhau\n"+out);
    }
    // ----- Trí nhớ qua lần khởi động lại (contract KiemTheMobile#363, AGENTS.md mục cùng tên) -----
    const auto reload=[](Rig& next,const std::string& saved,std::uint64_t now){
        next.now=now;return next.with([&](c::GameIo& io){return next.pirate->recall(saved,io);});};
    const auto handover=[&](Rig& next,Rig& old){(void)next.log([&]{check(reload(next,old.pirate->memory(),old.now+180000),"đọc lại được trí nhớ");});};
    {   // QA 175, 29/12/2026, 14:49 tới 15:38, ktt391b118: đo được 294 máu/giây, cần 3 người. Worker khởi động lại, bot quên số đo nên tưởng đánh
        // một mình được, đi 45 phút rồi chết. Lúc đó bot không nhớ trận thua nào: chỉ nhớ trận thua thì không chặn được ca này.
        Rig r(data(),on);train(r,147);r.now=700000;check(!r.ready(),"cần 3 người, ngoài giờ hẹn: chờ");
        Rig k(data(),on);handover(k,r);check(!k.ready(),"khởi động lại: vẫn biết cần 3 người, không đi một mình");
        for(int i=0;i<6;++i)(void)k.tick();check(k.sent.empty()&&k.hunter.goals.empty(),"không nhận nhiệm vụ, không đánh");
        k.now=3600000;const auto out=k.log([&]{check(k.ready(),"tới giờ hẹn");for(int i=0;i<3;++i)(void)k.tick();});
        check(has(out,"pirate=SEEK need=3"),"tìm đúng số người như trước khi khởi động lại\n"+out);
        // Đo lại đủ 60 giây thì dùng số mới, không ôm số cũ.
        Rig m(data(),on);handover(m,r);train(m,500);check(m.ready(),"nay 1000 máu/giây: một mình đủ sức");
    }
    {   // QA 175, 28/12 23:55 rồi 29/12 10:05, cùng bot đó: thua quái 3000, worker khởi động lại, 2 phút sau thua lại đúng con đó, log lại ghi attempt=1.
        auto r=fight(R"("pirate_stronger_percent":20)");(void)r.log([&]{r.practice();r.die();});check(!r.ready(),"đã thua");
        auto k=fight(R"("pirate_stronger_percent":20)");handover(k,r);
        check(!k.ready(),"khởi động lại: vẫn nhớ đã thua");(void)k.log([&]{k.practice();});check(!k.ready(),"đo lại ra như cũ: vẫn chưa đánh");
        k.set(5,51);k.set(17,125);k.feed_event(166,{});check(k.ready(),"mạnh hơn 25%: đánh lại");
        auto out=k.log([&]{(void)k.tick();});check(has(out,"pirate=RETRY")&&has(out,"level:50>51")&&has(out,"hp-max:100>125"),"so đúng với lúc thua\n"+out);
        out=k.log([&]{k.die();});check(has(out,"attempt=2")&&!k.ready(),"đếm tiếp số lần thua\n"+out);
        auto m=fight(R"("pirate_stronger_percent":20)");handover(m,k);check(!m.ready(),"nhớ cả hai trận");
    }
    {   // Cả đội đã thua: nhớ số người lúc thua, lần sau phải đông hơn.
        Rig r(data(),on);(void)r.log([&]{outing(r,4,true);arrive(r,4);r.squad.team(4,true,88,100);r.boss(507800);(void)r.tick();
            r.hit(17,500,600,507200);r.set(16,0);r.squad.team(4,true,88,100,0);for(int i=0;i<30;++i){r.now+=600;r.feed_event(50023,{});}r.set(16,100);(void)r.tick();});
        Rig k(data(),on,8,205,200,active(90,6000,0));handover(k,r);k.now=7200000;const auto out=k.log([&]{for(int i=0;i<3;++i)(void)k.tick();});
        check(has(out,"need-loss=5"),"thua với 4 người: lần sau cần 5\n"+out);
    }
    {   // STOP vẫn là STOP; người vận hành mở lại bằng cách đổi một khóa Hải Tặc, trong phiên hay lúc bot tắt. Đổi khóa khác thì không quên.
        const std::string base=R"("pirate_weak_max_ms":600000)";
        auto r=fight(base);(void)r.log([&]{r.practice();r.die();r.now+=600000;r.feed_event(106,{});});
        const auto why=r.pirate->status().reason;check(!why.empty()&&!r.ready(),"đã dừng hẳn");
        auto k=fight(base);handover(k,r);k.set(17,1000);check(!k.ready()&&k.pirate->status().reason==why,"khởi động lại vẫn dừng, còn nguyên lý do");
        k.pirate->set_behavior_config(cfg(base+R"(,"loot_radius":900)"));check(!k.ready(),"đổi khóa không phải của Hải Tặc: không quên");
        k.pirate->set_behavior_config(cfg(R"("pirate_weak_max_ms":700000)"));check(k.ready(),"đổi khóa Hải Tặc: xét lại");
        auto m=fight(R"("pirate_weak_max_ms":700000)");handover(m,r);check(m.ready(),"khóa Hải Tặc đã đổi trong lúc tắt: xét lại");
        auto n=fight(base+R"(,"loot_radius":900)");handover(n,r);check(!n.ready(),"khóa khác đổi trong lúc tắt: vẫn nhớ");
    }
    {   // Số lần hủy trong ngày: khởi động lại không cho hủy thêm. Sang ngày thì đếm lại.
        constexpr I today=86400000;
        const auto cancel=[&](Rig& r,I db,int left){
            const auto n=r.sent.size();if(!r.tick_until_sent(n))return false;
            r.dialog(I(100+n),{2525,3,5,4},text(left));for(int i=0;i<6;++i)(void)r.tick();
            if(!r.replied(3))return false;
            r.task_progress(db,6500,-1);(void)r.tick();return true;
        };
        Rig r(data(),R"("pirate_cancel_max":1)",8,205,200,active(78,6500,0));r.heart(100*today);
        (void)r.log([&]{check(cancel(r,78,6),"hủy lần đầu");});
        Rig k(data(),R"("pirate_cancel_max":1)",8,205,200,active(79,6500,0));handover(k,r);k.heart(100*today+3600000);
        (void)k.log([&]{check(!cancel(k,79,5)&&!k.replied(3),"cùng ngày: hết lượt hủy, dù đã khởi động lại");});
        Rig m(data(),R"("pirate_cancel_max":1)",8,205,200,active(79,6500,0));handover(m,r);m.heart(101*today+1);
        (void)m.log([&]{check(cancel(m,79,6),"sang ngày: được hủy lại");});
    }
    {   // Đang đánh dở một mình mà khởi động lại: đánh cho xong, không bỏ đi tìm đội rồi mất lượt.
        Rig r(data(),on,88,250,250,active(77,6000,0));for(int i=0;i<4;++i)(void)r.tick();r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);train(r,125);
        Rig k(data(),on,88,250,250,active(77,6000,0));(void)k.log([&]{check(reload(k,r.pirate->memory(),k.now),"đọc lại được");});const auto out=k.log([&]{for(int i=0;i<4;++i)(void)k.tick();});
        check(k.ready()&&!k.hunter.goals.empty()&&!has(out,"pirate=SEEK"),"đánh tiếp nhiệm vụ đang dở\n"+out);
        Rig m(data(),on,88,250,250,active(80,6000,0));handover(m,r);m.now=700000;check(!m.ready(),"nhiệm vụ khác: xét lại số người như thường");
    }
    {   // Văn bản chỉ đổi khi điều cần nhớ đổi: đánh liên tục mà không ghi kho liên tục.
        auto r=fight("");check(r.pirate->memory().empty(),"chưa có gì để nhớ");
        train(r,147);const auto first=r.pirate->memory();check(!first.empty(),"đo đủ lần đầu: nhớ ngay");
        std::set<std::string> seen;for(int i=0;i<3600;++i){r.now+=1000;r.hit(17,501,250+i%97*7,9000);seen.insert(r.pirate->memory());}
        check(seen.size()>=6&&seen.size()<=14,"một giờ đánh liên tục: "+std::to_string(seen.size())+" lần đổi, mỗi 5 phút nhiều nhất một lần");
    }
    {   // Số nhớ từ lần trước có thể đã cũ (đổi phái, đổi đồ): vừa đo đủ lần đầu là nhớ số mới, không đợi 5 phút.
        auto r=fight("");train(r,147);auto k=fight("");handover(k,r);const auto old=k.pirate->memory();train(k,500);
        check(k.pirate->memory()!=old,"đo đủ lần đầu sau khi khởi động lại: nhớ ngay");
        auto m=fight("");handover(m,k);m.now=700000;Rig q(data(),on);handover(q,k);check(q.ready(),"lần sau dùng số mới: một mình đủ sức");
    }
    {   // Nhiệm vụ đánh dở đã bị hủy trong lúc bot tắt: hết đánh dở, trận thua trước đó vẫn chặn.
        auto r=fight(R"("pirate_stronger_percent":20)");(void)r.log([&]{r.practice();r.die();});r.set(5,51);r.set(17,125);r.feed_event(166,{});
        (void)r.log([&]{for(int i=0;i<4;++i)(void)r.tick();r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);});
        auto same=fight(R"("pirate_stronger_percent":20)");handover(same,r);check(same.ready(),"còn giữ nhiệm vụ đánh dở: đánh tiếp");
        Rig k(data(),R"("pirate_stronger_percent":20)",8,205,200);handover(k,r);check(!k.ready(),"không còn nhiệm vụ đó: vẫn nhớ đã thua, chưa nhận con khác");
    }
    {   // Kho bận lâu nên gói nhịp tim của ngày mới tới trước lúc đọc được trí nhớ: vẫn là sang ngày.
        constexpr I today=86400000;
        Rig r(data(),R"("pirate_cancel_max":1)",8,205,200,active(78,6500,0));r.heart(100*today);
        (void)r.log([&]{check(r.tick_until_sent(r.sent.size()),"mở hội thoại");r.dialog(100,{2525,3,5,4},text(6));for(int i=0;i<6;++i)(void)r.tick();
            r.task_progress(78,6500,-1);(void)r.tick();});
        for(const I day:{100,101}){
            Rig k(data(),R"("pirate_cancel_max":1)",8,205,200,active(79,6500,0));k.heart(day*today+5000);handover(k,r);
            (void)k.log([&]{if(k.tick_until_sent(k.sent.size())){k.dialog(100,{2525,3,5,4},text(6));for(int i=0;i<6;++i)(void)k.tick();}});
            check(k.replied(3)==(day==101),"hủy lại chỉ khi đã sang ngày "+std::to_string(day));
        }
    }
    {   // Hỏng, thiếu, phiên bản lạ: báo không đọc được, không đổi gì, chơi như chưa nhớ gì.
        auto r=fight("");(void)r.log([&]{r.practice();r.die();});const auto saved=r.pirate->memory();
        for(const auto& bad:{std::string{},std::string("rác"),std::string("999 1 2 3"),saved.substr(0,saved.size()/2),saved.substr(0,saved.size()-1),saved+"1"}){
            auto k=fight("");check(!reload(k,bad,r.now),"văn bản hỏng: báo không đọc được");check(k.ready()&&k.pirate->memory().empty(),"văn bản hỏng: như bot mới");
        }
    }
    // ----- KiemTheMobile#363, QA 175, 29/12/2026: nhiệm vụ 6020, cả đội tới chỗ tập hợp rồi đứng im 11 phút -----
    {   // Không bãi nào đánh được: cả đội biết ngay lúc nhận, không đi tập hợp, hủy để nhận con khác.
        auto d=data();auto& m=d->maps[88];m.walkable[std::size_t(300/20)*32+300/20]=0;
        Rig r(d,on);const auto out=r.log([&]{outing(r,4,true);r.hunter.accept=false;r.task_new(90,6000);
            const auto k=r.sent.size();check(r.tick_until_sent(k)&&r.sent.back()==50004,"ở lại NPC để hủy");
            r.dialog(70,{2525,3,5,4},text(6));check(r.tick_until_sent(k+1)&&r.last_choice()==3,"hủy nhiệm vụ không đánh được");
            r.task_progress(90,6000,-1);(void)r.tick();});
        check(!has(out,"pirate=RALLY")&&has(out,"pirate=CANCEL task=6000")&&has(out,"không có bãi quái")&&r.squad.leaves==0,"đội còn nguyên để nhận con khác\n"+out);
        check(std::none_of(r.mover.goals.begin(),r.mover.goals.end(),[](const auto& g){return g.map==88;}),"không đi tới map đó");
    }
    {   // Đã ở map đích, Hunter thôi vì không tới được: nhớ lại và đi hủy một mạch, dù trên đường về Hunter lại chịu nhận.
        Rig r(data(),"",88,250,250,active(77,6000,0));for(int i=0;i<3;++i)(void)r.tick();
        r.hunter.accept=false;(void)r.tick();r.hunter.accept=true;const auto hunts=r.hunter.goals.size();
        for(int i=0;i<5;++i)(void)r.tick();
        check(r.hunter.goals.size()==hunts&&!r.mover.goals.empty()&&r.mover.goals.back().map==8,"về NPC hủy, không quay lại");
    }
    {   // Hải tặc có thể hiện ra ở nhiều chỗ: chờ nhau ngoài tầm đuổi của mọi chỗ.
        auto d=data();auto& m=d->maps[88];m.width=m.height=5120;m.cols=m.rows=256;m.walkable.assign(256*256,1);
        d->monsters[0].areas={{{2500,2500},160,1},{{1700,1700},120,1}};
        Rig r(d,on);(void)r.log([&]{outing(r,4,true);r.task_new(90,6000);for(int i=0;i<3;++i)(void)r.tick();});
        check(!r.mover.goals.empty()&&r.mover.goals.back().map==88,"đi tập hợp");
        for(const auto& a:d->monsters[0].areas)
            check(std::hypot(r.mover.goals.back().at.x-a.at.x,r.mover.goals.back().at.y-a.at.y)>600+a.radius*1.41,"đứng ngoài tầm đuổi của chỗ ở x="+std::to_string(a.at.x));
    }
    // Tầm đuổi của từng con (KiemTheMobile#322): chờ nhau ngoài tầm của chính hải tặc đó, vẫn trong 1500 để tính là có mặt.
    for(const auto& [seek,least,most]:{std::tuple{0,790,1201},{300,790,1201},{600,790,1201},{900,1090,1500},{5000,1490,1500}}){
        auto d=data();auto& m=d->maps[88];m.width=m.height=5120;m.cols=m.rows=256;m.walkable.assign(256*256,1);
        d->monsters[0].areas={{{2500,2500},100,1}};d->seeks[3003]=seek;
        Rig r(d,on);(void)r.log([&]{outing(r,4,true);r.task_new(90,6000);for(int i=0;i<3;++i)(void)r.tick();});
        check(!r.mover.goals.empty()&&r.mover.goals.back().map==88,"đi tập hợp");
        const auto at=r.mover.goals.back().at;const double away=std::hypot(at.x-2500,at.y-2500);
        check(away>=least&&away<=most,"tầm "+std::to_string(seek)+": chờ cách "+std::to_string(int(away)));
        // Mover dừng cách đích gần bằng arrival_tolerance (10), về phía xa hải tặc: vẫn là đã tới, không đi vòng sang chỗ chờ khác.
        r.set(12,88);r.set(13,I(std::lround(at.x+(at.x-2500)/away*9)));r.set(14,I(std::lround(at.y+(at.y-2500)/away*9)));r.squad.team(4,true,88,900);
        const auto walks=r.mover.goals.size();const auto out=r.log([&]{for(int i=0;i<10;++i)(void)r.tick();});
        check(r.mover.goals.size()==walks&&has(out,"pirate=RALLY"),"tầm "+std::to_string(seek)+": tới chỗ chờ thì đứng chờ\n"+out);
    }
    // ----- KiemTheMobile#363, QA 175, 29/12/2026: hủy nhiệm vụ cuối của ngày để nhận chung rồi mới thấy hết lượt -----
    // Mỗi ca chạy riêng, để một ca trượt không che ca khác.
    constexpr I day=86400000;int bad=0;
    const auto run=[&](const char* name,auto&& body){try{body();}catch(const std::exception& e){++bad;std::cerr<<"gameplay-quest-pirate=FAIL "<<name<<": "<<e.what()<<"\n";}};
    for(const auto& turn:{std::pair<std::string,int>{on,1},{on+R"(,"pirate_max_per_day":3)",4}})run("lượt cuối",[&]{
        const auto& [extra,left]=turn;
        // Giữ nhiệm vụ mà hủy xong thì hết lượt (của server, hoặc của pirate_max_per_day): không vào đội, giữ nhiệm vụ.
        Rig r(data(),extra,8,205,200,active(77,6000,0));r.heart(100*day);train(r,125);
        check(r.ready(),"chưa biết số lượt: tới hỏi một lần");
        const auto out=r.log([&]{check(r.tick_until_sent(0),"đọc số lượt");r.dialog(11,{2525,3,5,4},text(left));for(int i=0;i<4;++i)(void)r.tick();});
        check(r.squad.goals.empty()&&!r.replied(3)&&r.pirate->focus(),"không vào đội, giữ nhiệm vụ\n"+out);
        check(!r.ready()&&!r.pirate->status().busy&&!has(out,"pirate=PAUSE"),"nhường việc khác ngay\n"+out);
        const auto sent=r.sent.size(),walks=r.mover.goals.size();
        for(int slot=1;slot<=5;++slot){r.now=3600000ull*unsigned(slot);r.heart(100*day+slot*3600000);check(!r.ready(),"giờ hẹn sau, cùng ngày: không tới hỏi lại");}
        check(r.sent.size()==sent&&r.mover.goals.size()==walks,"không đi lại vô ích");
        r.heart(101*day+1);check(r.ready(),"sang ngày thì đủ lượt lại: tới giờ hẹn");
        check(r.tick_until_sent(sent),"đọc lại số lượt");r.dialog(12,{2525,3,5,4},text(6));for(int i=0;i<4;++i)(void)r.tick();
        check(!r.squad.goals.empty(),"còn lượt: gom đội");
    });
    run("món cho Thương Hội",[&]{   // KiemTheMobile#388: món thưởng của nhiệm vụ hợp cấp, khi còn lượt.
        auto d=data();d->quests[6000].reward.items={{489,2}};
        const auto asks=[](Rig& r,int item){return r.with([&](c::GameIo& io){return r.pirate->gives(item,io);});};
        Rig r(d,on);r.heart(100*day);r.now=20*60000;
        check(asks(r,489)=="Hải Tặc"&&asks(r,488).empty(),"món thưởng của nhiệm vụ hợp cấp");
        r.set(5,60);check(asks(r,489).empty(),"không có nhiệm vụ hợp cấp");
    });
    run("lượt cuối, đủ mạnh",[&]{   // Lượt cuối đang giữ vẫn đánh một mình được khi đủ mạnh, không phải chờ hết pirate_recheck_ms.
        Rig r(data(),on+R"(,"pirate_recheck_ms":3600000)",8,205,200,active(77,6000,0));train(r,125);
        check(r.tick_until_sent(0),"đọc số lượt");r.dialog(11,{2525,3,5,4},text(1));for(int i=0;i<4;++i)(void)r.tick();
        check(!r.ready(),"cần 4 người, không còn lượt để nhận chung");
        for(int i=0;i<700;++i){r.now+=500;r.hit(17,501,2000,9000);}
        check(r.ready(),"một mình đủ mạnh: đánh");for(int i=0;i<4;++i)(void)r.tick();
        check(!r.hunter.goals.empty()&&!r.replied(3),"đánh nhiệm vụ đang giữ");
    });
    run("còn hai lượt",[&]{   // Còn 2 lượt kể cả lượt đang giữ: hủy xong vẫn nhận chung được, nên vẫn vào đội.
        Rig r(data(),on,8,205,200,active(77,6000,0));train(r,125);
        check(r.tick_until_sent(0),"đọc số lượt");r.dialog(11,{2525,3,5,4},text(2));for(int i=0;i<4;++i)(void)r.tick();
        check(!r.squad.goals.empty(),"còn đủ lượt: gom đội");
    });
    run("lỡ trận ở lượt cuối",[&]{   // Đi cùng đội, trận bị lỡ, mà nhiệm vụ đang giữ là lượt cuối: rời đội, không hủy.
        Rig r(data(),on);const auto out=r.log([&]{train(r,125);check(r.tick_until_sent(0),"đọc số lượt");r.dialog(11,{1,5,4},text(1));
            for(int i=0;i<4;++i)(void)r.tick();r.squad.team(4,true,8,0);(void)r.tick();arrive(r,4);r.squad.team(4,true,88,100);r.boss(507800);(void)r.tick();
            r.hit(17,500,600,507200);r.set(16,0);r.feed_event(106,{});r.receiver.world.population.monsters.clear();
            r.set(16,100);r.set(12,8);r.set(13,205);r.set(14,200);r.squad.team(4,true,8,0);
            r.receiver.world.population.residents[900]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(900)}},{2,{I(2994)}},{5,{I(200)}},{6,{I(200)}}});
            for(int i=0;i<30;++i){const auto k=r.sent.size();(void)r.tick();r.feed_event(50023,{});
                if(r.sent.size()>k&&r.sent.back()==50004)r.dialog(40+i,{2525,3,5,4},text(1));}});
        check(has(out,"pirate=MISSED")&&has(out,"pirate=DISBAND")&&!r.replied(3)&&r.pirate->focus(),"giữ nhiệm vụ cuối\n"+out);
    });
    const auto near_npc=[](Rig& r){r.set(12,8);r.set(13,205);r.set(14,200);
        r.receiver.world.population.residents[900]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(900)}},{2,{I(2994)}},{5,{I(200)}},{6,{I(200)}}});};
    // Bot đánh dps máu/giây tới chỗ hẹn ở đầu giờ, còn left lượt; đang giữ nhiệm vụ cũ hay không.
    const auto meet=[&](I dps,bool holding,const std::string& extra="",bool two_lairs=false,int seek=600){
        auto wide=data();wide->seeks[3003]=seek;auto& m=wide->maps[88];m.width=m.height=2560;m.cols=m.rows=128;m.walkable.assign(128*128,1);   // có chỗ chờ ngoài tầm đuổi
        if(two_lairs)wide->monsters[0].areas.push_back({{1700,1700},1,1});
        auto r=std::make_unique<Rig>(wide,on+extra,8,205,200,holding?active(77,6000,0):s::List{});train(*r,dps/2);
        check(r->ready(),"tới giờ hẹn");check(r->tick_until_sent(0),"đọc số lượt");r->dialog(11,holding?std::vector<I>{2525,3,5,4}:std::vector<I>{1,5,4},text(4));
        for(int i=0;i<4;++i)(void)r->tick();
        check(!r->squad.goals.empty()&&r->squad.goals.back().need==2,"đến là vào đội, không đòi số người của riêng mình");
        return r;
    };
    // Trả lời hội thoại trong n nhịp.
    const auto live=[&](Rig& r,int n,bool holding){for(int i=0;i<n;++i){const auto k=r.sent.size();(void)r.tick();
        if(r.sent.size()>k&&r.sent.back()==50004)r.dialog(100+i,holding?std::vector<I>{2525,3,5,4}:std::vector<I>{1,5,4},text(4));}};
    // ----- 1. Đội trưởng quyết số người -----
    run("người yếu không tự bỏ về",[&]{   // QA 175, 10:17:48 ngày 29/12/2026: ktt6216719 tính cần 5, đội có 4 người, đội trưởng cần 2.
        auto p=meet(170,true,R"(,"reply_ms":15000)");auto& r=*p;   // 507800/(170*600) = 5
        const auto out=r.log([&]{r.squad.team(4,false,8,0);r.led_by(18);live(r,6,true);check(!r.replied(3),"chưa chắc ai dẫn: chưa hủy");for(int i=0;i<20&&!r.replied(3);++i)live(r,1,true);});
        check(has(out,"pirate=SQUAD size=4")&&!has(out,"pirate=DISBAND")&&r.squad.leaves==0,"ở lại đội\n"+out);
        check(r.replied(3)&&!r.replied(1),"đội trưởng đứng yên là nhận dẫn: hủy nhiệm vụ cũ để nhận chung, không tự bấm nhận");
        const auto fewer=r.log([&]{r.task_progress(77,6000,-1);(void)r.tick();r.task_new(90,6000);r.squad.team(3,false,8,0);r.led_by(18);for(int i=0;i<12;++i)(void)r.tick();});
        check(!has(fewer,"pirate=DISBAND"),"bớt một người giữa đường: vẫn theo đội trưởng\n"+fewer);
        const auto alone=r.log([&]{r.squad.team(1,true,8,0);r.led_by(17);for(int i=0;i<12;++i)(void)r.tick();});
        check(has(alone,"DISBAND reason=too-few"),"còn một mình thì thôi\n"+alone);
    });
    run("đổi đội trưởng thì chờ lại",[&]{   // Mỗi lần đổi đội trưởng, người đang giữ nhiệm vụ chờ lại từ đầu rồi mới hủy.
        auto p=meet(170,true,R"(,"reply_ms":15000)");auto& r=*p;
        r.squad.team(4,false,8,0);r.led_by(18);live(r,8,true);r.led_by(19);live(r,8,true);check(!r.replied(3),"đội trưởng vừa đổi: chưa hủy");
        live(r,20,true);check(r.replied(3),"đội trưởng mới đứng yên: hủy");
    });
    run("có người rời thì chờ lại",[&]{   // Đồng đội rời đội (đi mua, hết lượt): chưa hủy, chờ đội yên lại từ đầu.
        auto p=meet(170,true,R"(,"reply_ms":15000)");auto& r=*p;
        r.squad.team(5,false,8,0);r.led_by(18);live(r,8,true);r.squad.team(4,false,8,0);r.led_by(18);live(r,8,true);check(!r.replied(3),"vừa có người rời: chưa hủy");
        r.led_by(0);live(r,30,true);check(!r.replied(3),"chưa biết ai là đội trưởng: chưa hủy");
        r.led_by(18);live(r,20,true);check(r.replied(3),"đội yên, có người dẫn: hủy");
    });
    run("đội trưởng yếu thì nhường",[&]{
        auto p=meet(170,true);auto& r=*p;
        const auto out=r.log([&]{r.squad.team(4,true,8,0);r.led_by(17);live(r,2,true);});
        check(r.squad.promoted==std::vector<I>{18}&&has(out,"pirate=HANDOVER to=18 need=5 size=4")&&r.squad.leaves==0&&!r.replied(3),"nhường người kế, chưa mất lượt\n"+out);
        const auto back=r.log([&]{r.led_by(18);live(r,2,true);r.led_by(19);live(r,2,true);r.led_by(20);live(r,2,true);r.led_by(17);live(r,2,true);});
        check(has(back,"DISBAND reason=nobody-leads size=4 need=5")&&r.squad.promoted.size()==1&&!r.replied(3)&&r.pirate->focus(),"hết một vòng: tan, giữ nhiệm vụ và lượt\n"+back);
        auto stuck=meet(170,true);auto& k=*stuck;
        const auto silent=k.log([&]{k.squad.team(4,true,8,0);k.led_by(17);live(k,10,true);});
        check(has(silent,"DISBAND reason=cannot-hand-over")&&k.squad.leaves==1,"không đổi được đội trưởng: rời để server đưa người khác lên\n"+silent);
    });
    run("đội trưởng đủ thì nhận",[&]{
        auto p=meet(500,false);auto& r=*p;   // cần 2
        const auto out=r.log([&]{r.squad.team(4,true,8,0);r.led_by(17);live(r,12,false);});
        check(r.replied(1)&&r.squad.promoted.empty()&&!has(out,"DISBAND"),"bấm nhận cho cả đội\n"+out);
    });
    run("hết hạn chờ nhau",[&]{   // Còn một người chưa tới: đội trưởng quyết, thành viên theo sau.
        auto p=meet(170,false,R"(,"pirate_rally_ms":60000)");auto& r=*p;
        const auto place=[](Rig& r,bool leader){r.squad.team(4,leader,8,0);r.led_by(leader?17:18);(void)r.tick();r.task_new(90,6000);
            r.set(12,88);r.set(13,250);r.set(14,250);r.squad.team(4,leader,88,900);r.squad.seen.members[3].map=8;r.led_by(leader?17:18);};
        const auto out=r.log([&]{place(r,false);for(int i=0;i<150;++i)(void)r.tick();});
        check(r.hunter.goals.empty()&&!has(out,"DISBAND"),"thành viên không tự vào trước, không tự bỏ về\n"+out);
        r.squad.seen.members[1].at={500,300};(void)r.tick();check(!r.hunter.goals.empty(),"đội trưởng đã vào đánh: vào theo");
        auto q=meet(300,false,R"(,"pirate_rally_ms":60000)");auto& k=*q;   // cần 3, có mặt 3
        (void)k.log([&]{place(k,true);for(int i=0;i<60;++i)(void)k.tick();check(k.hunter.goals.empty(),"chưa hết hạn: chờ");for(int i=0;i<90;++i)(void)k.tick();});
        check(!k.hunter.goals.empty(),"đội trưởng thấy đủ: đánh");
    });
    run("đội trưởng đánh ở chỗ khác",[&]{   // Hải tặc hiện ra ở chỗ thứ hai: thấy đội trưởng vào đó đánh thì cũng vào theo, không đứng chờ tới lúc giải tán.
        auto p=meet(170,false,R"(,"pirate_rally_ms":60000)",true);auto& r=*p;
        const auto out=r.log([&]{r.squad.team(4,false,8,0);r.led_by(18);(void)r.tick();r.task_new(90,6000);r.set(12,88);r.set(13,250);r.set(14,250);
            r.squad.team(4,false,88,900);r.squad.seen.members[3].map=8;r.led_by(18);for(int i=0;i<110;++i)(void)r.tick();});
        check(r.hunter.goals.empty(),"đội trưởng còn chờ: chưa vào\n"+out);
        r.squad.seen.members[1].at={1600,1500};(void)r.tick();check(!r.hunter.goals.empty(),"đội trưởng vào chỗ thứ hai: theo");
    });
    // KiemTheMobile#322: vùng trận đánh rộng theo tầm của chính hải tặc, không dưới 600. Tầm 5000: đội trưởng còn đứng ở chỗ chờ (cách gần 1500) thì
    // chưa phải là vào đánh.
    for(const auto& [seek,wait,fight]:{std::tuple{0,650,550},{300,650,550},{600,650,550},{900,950,850},{5000,1480,1250}})for(const bool second:{false,true})
    run(("thành viên theo đội trưởng, tầm "+std::to_string(seek)+(second?", chỗ thứ hai":"")).c_str(),[&]{
        auto p=meet(170,false,R"(,"pirate_rally_ms":60000)",true,seek);auto& r=*p;
        const auto lead=[&](int away){r.squad.seen.members[1].at=second?c::Point{1700,1700-away}:c::Point{300+away,300};};
        const auto out=r.log([&]{r.squad.team(4,false,8,0);r.led_by(18);(void)r.tick();r.task_new(90,6000);r.set(12,88);r.set(13,250);r.set(14,250);
            r.squad.team(4,false,88,900);r.squad.seen.members[3].map=8;r.led_by(18);lead(wait);for(int i=0;i<110;++i)(void)r.tick();});
        check(r.hunter.goals.empty(),"đội trưởng cách "+std::to_string(wait)+": chưa vào\n"+out);
        lead(fight);(void)r.tick();check(!r.hunter.goals.empty(),"đội trưởng cách "+std::to_string(fight)+": vào theo");
    });
    // ----- 2. Tính ra cần hơn 6 người -----
    const auto lost_with=[&](Rig& r,int n){   // cả đội n người vào trận rồi chết hết; đủ 6 thì bot dẫn, không thì theo người khác
        const auto place=[&,n](int map,int dist,int hp=100){r.squad.team(n,n==6,map,dist,hp);r.led_by(n==6?17:18);};
        return r.log([&]{place(8,0);(void)r.tick();r.task_new(90,6000);r.set(12,88);r.set(13,250);r.set(14,250);place(88,900);
            r.receiver.world.population.residents.clear();for(int i=0;i<4;++i)(void)r.tick();check(!r.hunter.goals.empty(),"cả đội có mặt: đánh");
            place(88,100);r.boss(507800);(void)r.tick();
            for(int i=0;i<20;++i){r.now+=1000;r.hit(17,500,100,507700-i*100);}
            place(88,100,0);r.set(16,0);for(int i=0;i<20;++i){r.now+=600;r.feed_event(50023,{});}
            r.set(16,100);r.receiver.world.population.monsters.clear();r.receiver.world.team.clear();near_npc(r);});
    };
    run("cần hơn 6: gọi đủ 6, thử một lần",[&]{
        auto p=meet(100,false);auto& r=*p;   // 507800/(100*600) = 9
        const auto five=r.log([&]{r.squad.team(5,true,8,0);r.led_by(17);live(r,2,false);});
        check(has(five,"pirate=HANDOVER to=18 need=6 size=5"),"mới có 5: chưa dám dẫn\n"+five);
        auto q=meet(100,false);auto& k=*q;
        const auto six=k.log([&]{k.squad.team(6,true,8,0);k.led_by(17);live(k,12,false);});
        check(k.replied(1)&&k.squad.promoted.empty(),"đủ 6: đi thử\n"+six);
    });
    run("thua với đủ 6 thì mạnh lên đã",[&]{
        auto p=meet(100,false);auto& r=*p;auto out=lost_with(r,6);
        check(has(out,"pirate=LOSE")&&has(out,"size=6")&&has(out,"pirate=WEAK"),"thua: yếu\n"+out);
        r.now=3600000;check(!r.ready(),"giờ hẹn sau, chưa mạnh hơn: không gọi lại y như cũ");
        r.set(5,51);r.set(17,200);r.feed_event(166,{});r.now+=60000;check(r.ready(),"lên cấp, máu gấp đôi: thử lại với đủ 6");
        auto q=meet(100,false);auto& k=*q;out=lost_with(k,4);k.now=3600000;
        check(has(out,"size=4")&&k.ready(),"thua với 4 người: còn đường gọi đủ 6\n"+out);
    });
    run("thua một mình, tính ra cần 15 người",[&]{   // như ktt521c663, 10:07 ngày 29/12/2026: 59 máu/giây trong trận
        Rig r(data(),on,88,250,250,active(77,6000,0));const auto out=r.log([&]{train(r,250);lose(r,90,59);near_npc(r);r.now=700000;(void)r.tick();r.now=3600000;for(int i=0;i<4;++i)(void)r.tick();});
        check(r.ready()&&has(out,"pirate=SEEK need=6"),"vẫn tới giờ hẹn\n"+out);
    });
    // ----- 3. Hết bình giữa chuyến (phần giữ người lại nằm ở boss_party_test) -----
    run("đi mua rồi quay lại",[&]{   // QA 175, 07:23:37–07:24:46 ngày 29/12/2026: hai bot cùng bỏ đi mua, ghi MISSED rồi hủy nhiệm vụ.
        auto p=meet(500,false,R"(,"pirate_rally_ms":60000)");auto& r=*p;std::size_t hunts=0;
        const auto away=[&]{for(int i=0;i<60;++i){r.now+=600;r.feed_event(50023,{});}};
        const auto out=r.log([&]{r.squad.team(2,true,8,0);r.led_by(17);(void)r.tick();arrive(r,2);r.led_by(17);r.squad.team(2,true,88,100);r.boss(507800);(void)r.tick();
            r.hit(17,500,600,461500);
            r.buyer.busy=true;r.feed_event(50023,{});r.receiver.world.population.monsters.clear();r.set(12,8);r.squad.team(2,true,8,0,-1);away();
            r.buyer.busy=false;(void)r.tick();check(!r.mover.goals.empty()&&r.mover.goals.back().map==88,"mua xong: quay lại bãi");away();
            hunts=r.hunter.goals.size();r.set(12,88);r.set(13,250);r.set(14,250);r.squad.team(2,true,88,900);r.squad.seen.members[1]={18,52,8,{-1,-1},-1,-1};
            for(int i=0;i<20;++i)(void)r.tick();check(r.hunter.goals.size()==hunts,"về trước: chờ đồng đội, không một mình đánh trận của đội");
            r.squad.team(2,true,88,900);r.boss(461500);(void)r.tick();(void)r.tick();});
        check(r.hunter.goals.size()>hunts,"đủ mặt: đánh tiếp\n"+out);
        check(!has(out,"pirate=MISSED")&&!has(out,"pirate=LOSE")&&!has(out,"pirate=DISBAND")&&!r.replied(3)&&r.pirate->focus()&&r.pirate->focus()->db_id==90,"vẫn là trận đó\n"+out);
        const auto won=r.log([&]{r.hit(17,500,461500,0);r.task_progress(90,6000,1);});
        check(has(won,"pirate=WIN task=6000")&&has(won,"dealt=462100"),"số liệu trận gồm cả phần trước lúc đi mua\n"+won);
    });
    run("mua xong mà đội đã đánh xong",[&]{
        auto p=meet(500,false,R"(,"pirate_rally_ms":60000)");auto& r=*p;
        const auto out=r.log([&]{r.squad.team(3,false,8,0);r.led_by(18);(void)r.tick();r.task_new(90,6000);r.set(12,88);r.set(13,250);r.set(14,250);
            r.squad.team(3,false,88,900);r.led_by(18);r.receiver.world.population.residents.clear();for(int i=0;i<4;++i)(void)r.tick();
            r.boss(507800);(void)r.tick();r.hit(17,500,600,300000);r.buyer.busy=true;r.feed_event(50023,{});r.receiver.world.population.monsters.clear();
            r.set(12,8);r.squad.team(3,false,8,0,-1);r.led_by(18);for(int i=0;i<30;++i){r.now+=600;r.feed_event(50023,{});}
            r.buyer.busy=false;r.set(12,88);r.squad.seen.members[0].map=88;for(int i=0;i<60;++i)(void)r.tick();});
        check(!has(out,"pirate=MISSED"),"chưa hết hạn chờ: chưa kết luận\n"+out);
        const auto late=r.log([&]{for(int i=0;i<60;++i)(void)r.tick();});
        check(has(late,"pirate=MISSED")&&!has(late,"pirate=LOSE"),"về rồi, hết hạn chờ mà không ai ở đó: lỡ trận\n"+late);
    });
    // Đội n người đang đánh, bot là thành viên và bỏ đi mua ở map 8.
    const auto shopping=[&](Rig& r,int n){
        r.squad.team(n,false,8,0);r.led_by(18);(void)r.tick();r.task_new(90,6000);r.set(12,88);r.set(13,250);r.set(14,250);
        r.squad.team(n,false,88,900);r.led_by(18);r.receiver.world.population.residents.clear();for(int i=0;i<4;++i)(void)r.tick();
        r.boss(507800);(void)r.tick();r.hit(17,500,600,300000);r.buyer.busy=true;r.feed_event(50023,{});r.receiver.world.population.monsters.clear();
        r.set(12,8);for(int i=0;i<30;++i){r.now+=600;r.feed_event(50023,{});}r.buyer.busy=false;
    };
    run("mua xong mà đội đã tan",[&]{   // Đồng đội rời đội trong lúc bot đi mua: không một mình đánh trận của đội, không tính là thua, giữ nhiệm vụ.
        auto p=meet(500,false);auto& r=*p;std::size_t hunts=0;
        const auto out=r.log([&]{shopping(r,2);hunts=r.hunter.goals.size();r.set(12,88);r.squad.team(1,true,88,900);r.led_by(17);r.boss(300000);for(int i=0;i<10;++i)(void)r.tick();});
        check(r.hunter.goals.size()==hunts&&has(out,"DISBAND reason=too-few"),"còn một mình: thôi\n"+out);
        check(!has(out,"pirate=LOSE")&&!has(out,"pirate=MISSED")&&!r.replied(3)&&r.pirate->focus(),"không kết luận gì về trận\n"+out);
    });
    run("mua xong, đội vơi và đã đánh xong",[&]{   // Một người rời lúc bot vắng mặt không phải là dấu hiệu đội thua.
        auto p=meet(500,false,R"(,"pirate_rally_ms":60000)");auto& r=*p;
        const auto out=r.log([&]{shopping(r,3);r.set(12,88);r.squad.team(2,false,8,0,-1);r.led_by(18);r.squad.seen.members[0]={17,52,88,{250,250},100,100};
            for(int i=0;i<130;++i){(void)r.tick();r.feed_event(50023,{});}});
        check(has(out,"pirate=MISSED")&&!has(out,"pirate=LOSE"),"lỡ trận, không phải thua\n"+out);
    });
    run("chết trên đường quay lại",[&]{   // Trận còn dở của đội: chết dọc đường không xóa số liệu, về lại không thấy hải tặc ngay thì chưa phải mất công.
        auto p=meet(500,false);auto& r=*p;
        const auto out=r.log([&]{shopping(r,2);(void)r.tick();(void)r.tick();r.set(16,0);r.feed_event(106,{});r.now+=5000;r.feed_event(50023,{});r.set(16,100);
            r.set(12,88);r.set(13,310);r.set(14,300);r.squad.team(2,false,88,100);r.led_by(18);for(int i=0;i<4;++i)(void)r.tick();
            r.boss(300000);(void)r.tick();r.hit(17,500,300000,0);r.task_progress(90,6000,1);});
        check(!has(out,"pirate=LOSE")&&!has(out,"pirate=STOLEN")&&has(out,"pirate=WIN")&&has(out,"dealt=300600"),"vẫn là trận đó\n"+out);
    });
    // ----- 4. Đang đánh dở một mình -----
    run("đánh dở một mình",[&]{
        auto r=fight("");check(!r.unfinished(),"còn trên đường: chưa phải đánh dở");
        const auto start=[&](Rig& r){r.boss(507800);(void)r.tick();r.hit(17,500,600,507200);(void)r.tick();};
        (void)r.log([&]{start(r);});check(r.unfinished()&&r.ready()&&!r.meeting(),"đã đánh trúng: đang dở");
        // Rời map đi mua rồi quay lại: vẫn dở. Về đúng chỗ mà không thấy hải tặc 10 giây: hết dở.
        const auto walk=[](Rig& r,int seconds){for(int i=0;i<seconds;++i){r.now+=1000;r.feed_event(166,{});}};
        r.receiver.world.population.monsters.clear();r.set(12,8);walk(r,60);check(r.unfinished(),"đi mua: vẫn dở");
        r.set(12,88);r.boss(507200);walk(r,20);check(r.unfinished(),"quay lại, hải tặc còn đó");
        r.receiver.world.population.monsters.clear();walk(r,12);check(!r.unfinished(),"quay lại mà không thấy hải tặc: hết dở");
        auto far=fight("");(void)far.log([&]{start(far);far.receiver.world.population.monsters.clear();far.set(12,8);walk(far,130);});
        check(!far.unfinished(),"rời map quá pirate_wait_max_ms: hết dở");
        auto lost=fight("");(void)lost.log([&]{lost.die();});check(!lost.unfinished(),"thua: hết dở");
        auto won=fight("");(void)won.log([&]{start(won);won.hit(17,500,507200,0);won.task_progress(77,6000,1);});check(!won.unfinished(),"thắng: hết dở");
        // Đi mua nhiều lần, mỗi lần về là một trận mới: vẫn không giữ bot quá pirate_fight_max_ms.
        auto loop=fight(R"("pirate_fight_max_ms":600000)");const auto begun=loop.now;(void)loop.log([&]{for(int i=0;i<20&&(!i||loop.unfinished());++i){start(loop);walk(loop,20);
            loop.receiver.world.population.monsters.clear();loop.set(12,8);walk(loop,40);loop.set(12,88);}});
        check(!loop.unfinished()&&loop.now-begun>=600000&&loop.now-begun<700000,"giữ tới pirate_fight_max_ms rồi nhường việc khác, thật "+std::to_string(loop.now-begun));
        // Một trận liền mạch quá giờ thì phải ghi thua, không lặng lẽ bỏ đi.
        auto slow=fight(R"("pirate_fight_max_ms":60000)");const auto late=slow.log([&]{start(slow);walk(slow,61);check(slow.unfinished(),"trận liền mạch: chờ ghi thua");(void)slow.tick();});
        check(has(late,"why=timeout")&&!slow.unfinished(),"quá giờ: thua, hết dở\n"+late);
        // Nối lại phiên giữa trận, về đúng chỗ mà hải tặc không còn: hết dở.
        auto again=fight("");(void)again.log([&]{start(again);again.pirate->interrupted({});again.receiver.world.population.monsters.clear();again.feed_event(104,{});again.set(13,600);again.set(14,600);walk(again,5);});
        check(again.unfinished(),"nối lại phiên: vẫn dở");walk(again,12);check(!again.unfinished(),"không thấy hải tặc ở chỗ của nó: hết dở");
        // Bộ não cho đi hẹn hạ trùm của mình: không tính là thua, xong thì đánh lại.
        auto cut=fight("");const auto out=cut.log([&]{start(cut);cut.pirate->set_active(false);for(int i=0;i<3;++i)(void)cut.tick();});
        check(!has(out,"pirate=LOSE")&&cut.ready()&&cut.unfinished(),"bị cắt ngang: không thua, còn dở\n"+out);
    });
    if(bad)return 1;
    std::cout<<"gameplay-quest-pirate=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-pirate=FAIL "<<e.what()<<"\n";return 1;}}
