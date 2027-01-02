// Thương Hội (KiemTheMobile#388, AGENTS.md mục cùng tên): từng luật với cổng giả. World của ktmcore nhận hội thoại 50005 thật, gói nhiệm vụ 125/139
// đưa thẳng vào WorldEvent như army_criteria_test. Mã nhiệm vụ, NPC, quái, map, món ở đây chỉ là dữ liệu test, không phải danh sách duyệt tay.
#include "../contract/firm.hpp"
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <cmath>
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
    std::map<int,c::QuestDef> quests;std::optional<c::FirmDef> def;std::vector<c::GrowPointDef> plants;std::map<int,c::ItemDef> goods;
    std::map<int,std::vector<int>> drops;std::vector<c::SongJinDef> battles;
    void add_map(int id){
        auto& m=maps[id];m.id=id;m.allow_attack=true;m.width=m.height=640;m.cols=m.rows=32;m.walkable.assign(32*32,1);m.type="city";m.team={true,true,true,true,true,true,true};
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{std::vector<c::NpcSpot> o;for(auto& n:npc_spots)if(n.npc==npc)o.push_back(n);return o;}
    const std::vector<c::Gate>& gates()const override{return gate_list;}
    std::vector<c::MonsterSpawn> spawns(int m)const override{std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.monster==m)o.push_back(x);return o;}
    std::vector<c::MonsterSpawn> map_spawns(int m)const override{std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.map==m)o.push_back(x);return o;}
    std::optional<int> seek_range(int)const override{return 200;}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return {};}
    std::vector<int> quests_of_kind(int kind)const override{std::vector<int> o;for(const auto& [id,q]:quests)if(q.kind==kind)o.push_back(id);return o;}
    std::optional<c::FirmDef> firm()const override{return def;}
    std::vector<c::GrowPointDef> grow_points(int code)const override{std::vector<c::GrowPointDef> o;for(auto& p:plants)if(p.code==code)o.push_back(p);return o;}
    std::vector<int> droppers(int item)const override{auto it=drops.find(item);return it==drops.end()?std::vector<int>{}:it->second;}
    std::vector<c::SongJinDef> song_jin()const override{return battles;}
    const c::ItemDef* item(int id)const override{auto it=goods.find(id);return it==goods.end()?nullptr:&it->second;}
};
constexpr int kNpc=2965,kField=1635,kToken=8009,kDeliver=8011,kGet=8016,kNext=8017,kCollect=8000;
// Hai điểm hái ở map 86, một con canh quái 2966 với tới cả hai. NPC ở map 8.
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(8);d->add_map(86);
    d->npc_spots={{8,kNpc,{200,200}}};
    d->gate_list={{8,1,{600,600},60,86,{20,20}},{86,2,{20,20},60,8,{600,600}}};
    d->monsters={{86,2966,55,"Kiếm Tặc",false,{{{300,300},0,1}},800000,78000},{86,100,55,"quái thường",true,{{{300,300},0,9}},500,10000}};
    d->plants={{86,1630,"hoa",{250,300},10000,60000},{86,1630,"hoa",{350,300},10000,60000}};
    const auto add=[&](int id,c::QuestTarget target,int item,int count,int max){
        c::QuestDef q;q.id=id;q.kind=int(c::QuestKind::firm);q.min_level=60;q.max_level=max;q.accept_npc=q.finish_npc=kNpc;q.target=target;q.target_count=count;
        q.target_items={{item,count}};d->quests[id]=q;
    };
    add(kDeliver,c::QuestTarget::transfer_item,489,10,150);add(kGet,c::QuestTarget::get_item,2947,1,89);add(kNext,c::QuestTarget::transfer_item,2947,1,89);
    add(kCollect,c::QuestTarget::collect,2941,3,150);
    d->quests[kNext].prev=kGet;d->quests[kNext].finish_map=1635;d->quests[kGet].finish_map=d->quests[kDeliver].finish_map=-2;d->quests[kCollect].target_map=86;d->quests[kCollect].target_id=1630;
    d->def=c::FirmDef{60,50,40,{{10,188,2}}};d->goods[188].stack=1;
    return d;
}
// Thêm map trận có cùng NPC đó, và nhiệm vụ nộp hai lệnh bài do quái 11 trong trận rơi.
static std::shared_ptr<Data> with_battle(){
    auto d=data();d->add_map(kField);d->npc_spots.push_back({kField,kNpc,{200,200}});
    auto q=d->quests[kDeliver];q.id=kToken;q.target_count=2;q.target_items={{645,2}};d->quests[kToken]=q;
    d->drops[645]={11};c::SongJinDef def;def.map=kField;def.foes={{11,{300,300},20}};d->battles={def};
    return d;
}
static s::Schema schema(){
    auto out=s::build_schema({{"gift","int int int",{}},
        {"g2_c_lua_npcdialog","int int text %text *gift bool %text",{}},
        {"c2_g_lua_npcdialog","int int int gift %text",{}},
        {"sprite_chat","text text text int",{}}});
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
    double rate=0;
    std::optional<g::TooStrong> strong;   // quá sức (KiemTheMobile#298); đánh thử thì nhận lại
    bool hunt(const g::HuntGoal& h)override{if(h.trial||(strong&&(strong->party>1||strong->monster!=h.monster)))strong.reset();if(accept&&!strong)goals.push_back(h);return accept&&!strong;}
    std::optional<g::TooStrong> too_strong()const override{return strong;}
    void stop()override{++stops;}
    double boss_rate()const override{return rate;}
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
struct MockGatherer final : g::Gatherer {
    std::vector<g::GatherGoal> goals;int stops=0;bool busy=false;c::TickResult result=c::TickResult::working;std::string reason;
    bool gather(const g::GatherGoal& goal)override{goals.push_back(goal);return true;}
    void stop()override{++stops;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return result;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {busy,reason};}
};
struct MockSquad final : g::Squad {   // nhờ giúp (KiemTheMobile#468)
    std::vector<g::SquadGoal> goals;g::SquadView team;int left=0;
    bool gather(const g::SquadGoal& x)override{goals.push_back(x);return true;}
    g::SquadView view(const c::GameIo&)const override{return team;}
    void leave()override{++left;team={};}
    void size(int n){team={};team.in_team=team.leader=n>1;for(int i=0;i<n;++i)team.members.push_back({17+i,80,86,{300,300},100,100});}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockDesk final : g::HelpDesk {
    std::vector<g::HelpAsk> asks;int stops=0;bool accept=true;
    bool ask(const g::HelpAsk& a)override{if(accept)asks.push_back(a);return accept;}
    void stop_asking()override{++stops;}
    int coming()const override{return 0;}
    std::vector<g::HelpCall> calls(const c::GameIo&)const override{return {};}
    Answer answer(const std::string&,int,const c::GameIo&)override{return Answer::closed;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,"không có kênh nào"};}
};
struct MockClicks final : g::ClickClock {
    bool ready(std::uint64_t)const override{return true;}
    void note(std::uint64_t)override{}
};
static std::string text(int done,int left){
    return "<color=#ffd700>Tuần này bạn đã hoàn thành :"+std::to_string(done)+"/40\nSố lượt còn lại :"+std::to_string(left)+"</color>\n\nNhiệm Vụ :Nộp đồ";
}
static s::List active(I db,I task,I progress){return s::List{s::Value{s::Object{{1,{db}},{2,{task}},{3,{progress}}}}};}
constexpr I kHour=3600000,kDay=24*kHour,kMonday=739000/7*7*kDay;   // một ngày thứ Hai theo giờ máy chủ

struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockGatherer gatherer;MockSquad squad;MockDesk desk;bool friends=false;
    ktmcore::session::Receiver receiver;s::Schema sch=schema();
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<int> sent;std::vector<s::Bytes> bodies;std::vector<std::string> intents;
    std::vector<c::RequestPhase> closed;
    std::uint64_t now=1000;I clock=kMonday+kHour;
    std::string giver;std::vector<int> asked;   // Ports::source
    std::string fight;bool wired=false;         // Ports::battle; wired sai thì không nối
    std::string extra;                          // khóa config thêm
    std::shared_ptr<Data> d;
    std::unique_ptr<g::Activity> firm;
    Rig(std::shared_ptr<Data> from,s::List tasks={},int map=8,int x=205,int y=200,I level=80,I faction=3,I prestige=100):d(std::move(from)){
        receiver.context.active=true;
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{4,{faction}},{5,{level}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},{16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},
            {25,{I(20)}},{47,{prestige}},{50,{I(10)}},{51,{I(1)}},{26,{std::move(tasks)}},{28,{std::move(skills)}}});
        receiver.world.population.residents[900]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(900)}},{2,{I(kNpc)}},{5,{I(200)}},{6,{I(200)}}});
        make();
    }
    void make(){
        g::quest::Ports ports{mover,hunter,buyer,builder,clicks,nullptr,&gatherer};
        ports.source=[this](int item,const c::GameIo&){asked.push_back(item);return giver;};
        if(friends){ports.squad=&squad;ports.desk=&desk;}
        if(wired)ports.battle=[this](const c::QuestDef&,const c::GameIo&){return fight;};
        firm=g::quest::make_firm(d,ports);
        firm->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"hunt_max_kill_ms":120000,"activity_firm":true)"+extra+"}"));
        firm->set_active(true);feed_event(104,{});heart();
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){intents.push_back(r.capability_id);return true;};
        const c::FinishIntent finish=[this](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){closed.push_back(o.phase);return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){sent.push_back(command);bodies.emplace_back(body.begin(),body.end());return true;};
        c::GameIo io{view,budget,receiver,sch,now,start,finish,send};
        return f(io);
    }
    bool ready(){return with([&](c::GameIo& io){return firm->ready(io);});}
    // Như bộ não: chỉ tick khi sẵn sàng hoặc còn bận.
    void tick(int n=1){for(;n>0;--n){now+=600;if(ready()||firm->status().busy)with([&](c::GameIo& io){return firm->tick(io);});}}
    void wire(const std::string& battle,const std::string& keys={}){wired=true;fight=battle;extra=keys;make();}
    // ----- Trong trận: hoạt động Tống Kim gọi visit, bộ não tick khi còn chờ server -----
    g::BattleWant want(){return with([&](c::GameIo& io){return firm->errand()->want(io);});}
    c::TickResult call(){
        now+=600;
        if(firm->status().busy)return with([&](c::GameIo& io){(void)firm->tick(io);return c::TickResult::working;});
        return with([&](c::GameIo& io){return firm->errand()->visit(io);});
    }
    c::TickResult calls(std::size_t before,int n=12){auto r=c::TickResult::working;for(int i=0;i<n&&sent.size()==before&&r==c::TickResult::working;++i)r=call();return r;}
    // Bấm NPC rồi chọn, trong trận: trả lựa chọn, 0 là không chọn gì, -1 là không bấm.
    I talk(std::vector<I> choices,const std::string& words){
        auto before=sent.size();(void)calls(before);if(sent.size()==before)return -1;
        check(sent.back()!=50006,"bấm NPC trước khi chọn");
        before=sent.size();dialog(++talks,std::move(choices),words);(void)calls(before,4);
        return sent.size()>before?last_choice():0;
    }
    bool tick_until_sent(std::size_t before,int n=12){for(int i=0;i<n&&sent.size()==before;++i)tick();return sent.size()>before;}
    void feed_event(int command,const ktmcore::session::WorldEvent& ev){with([&](c::GameIo& io){firm->observe({command,{}},ev,io);return 0;});}
    void heart(I later=0){
        clock+=later;const s::Schema one{{"heart",{{"int","int","long","long"},{}}}};
        const auto body=s::encode_message(one,"heart",{{1,{I(17)}},{2,{I(1)}},{3,{clock}},{4,{I(0)}}});check(body.has_value(),"mã hóa nhịp tim");
        with([&](c::GameIo& io){firm->observe({23,*body},{},io);return 0;});
    }
    void dialog(I conversation,std::vector<I> choices,const std::string& words){
        s::Object options;for(auto ch:choices)options.push_back({int(ch),{std::string("lựa chọn")}});
        auto body=s::encode_message(sch,"g2_c_lua_npcdialog",{{1,{conversation}},{2,{I(900)}},{3,{words}},{4,{options}}});
        check(body.has_value(),"mã hóa 50005");
        auto ev=receiver.world.receive({50005,*body},sch,true,I(now));
        with([&](c::GameIo& io){firm->observe({50005,*body},ev,io);return 0;});
    }
    void task_new(I db,I task){ktmcore::session::WorldEvent ev;ev.task=s::Object{{1,{db}},{2,{task}},{3,{I(0)}}};feed_event(125,ev);}
    void task_progress(I db,I task,I progress){
        ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{std::int32_t(db),std::int32_t(task),std::int32_t(progress),0,0};feed_event(139,ev);
    }
    void bag(std::map<int,int> items){
        std::vector<s::Object> rows;I db=7000;
        for(auto [item,n]:items)rows.push_back({{1,{++db}},{2,{I(item)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{I(n)}}});
        check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi thử");feed_event(130,{});
    }
    void fill(int slots){std::map<int,int> m;for(int i=0;i<slots;++i)m[50000+i]=1;bag(m);}
    // Có Squad và HelpDesk, biết sức mình là 5000 máu mỗi giây: một mình 160 giây một con canh, hai người thì kịp.
    void befriend(const std::string& patch=""){friends=true;extra=patch;hunter.rate=5000;make();}
    void stand(c::Point at){receiver.world.character.role.set(12,I(86));receiver.world.character.role.set(13,I(at.x));receiver.world.character.role.set(14,I(at.y));}
    bool unfinished(){return with([&](c::GameIo& io){return firm->unfinished(io);});}
    void hurt(I hp){receiver.world.character.role.set(16,hp);feed_event(110,{});}
    int chats()const{return int(std::count(sent.begin(),sent.end(),159));}
    void foe_max(I actor,I hp,I most){foe(actor,hp);receiver.world.population.monsters[actor]->set(10,most);}
    void foe(I actor,I hp,int x=300,int y=300){receiver.world.population.monsters[actor]=std::make_shared<ktmcore::state::Entity>(
        s::Object{{1,{actor}},{6,{I(x)}},{7,{I(y)}},{9,{hp}},{11,{I(2966)}},{12,{I(55)}},{17,{I(5)}}});}
    I last_choice(){
        if(sent.empty()||sent.back()!=50006)return 0;
        auto row=s::decode_message(sch,"c2_g_lua_npcdialog",bodies.back());check(row.has_value(),"giải mã trả lời hội thoại");
        for(auto& [k,v]:*row)if(k==3)if(auto n=std::get_if<I>(&v.data))return *n;
        return 0;
    }
    // Bấm NPC, server mở hội thoại, bot chọn: trả lựa chọn, 0 là không chọn gì.
    I visit(std::vector<I> choices,const std::string& words){
        if(!tick_until_sent(sent.size()))return -1;
        check(sent.back()!=50006,"bấm NPC trước khi chọn");
        const auto before=sent.size();dialog(++talks,std::move(choices),words);
        return tick_until_sent(before,4)?last_choice():0;
    }
    I talks=0;
    std::string reason()const{return firm->status().reason;}
    bool says(const std::string& part)const{return reason().find(part)!=std::string::npos;}
};
static const std::vector<I> kIdle{1,4,5},kHeld{2525,3,4,5},kFull{2,2525,3,4,5};

int main(){try{
    {   // Khi nào làm.
        Rig ok(data());check(ok.firm->id()=="firm"&&ok.ready(),"đủ cấp, uy danh, phái: sẵn sàng");
        auto old=data();old->def.reset();Rig none(old);check(!none.ready()&&none.says("server không có"),"server cũ: không có hoạt động này");
        Rig low(data(),{},8,205,200,59);check(!low.ready()&&low.says("chưa đủ cấp 60"),"thiếu cấp");
        Rig free(data(),{},8,205,200,80,0);check(!free.ready()&&free.says("chưa vào phái"),"chưa vào phái");
        Rig poor(data(),{},8,205,200,80,3,49);check(!poor.ready()&&poor.says("thiếu uy danh: có 49, cần 50"),"thiếu uy danh");
        Rig held(data(),active(5,kDeliver,0),8,205,200,80,3,49);held.giver="Hải Tặc";held.bag({{489,10}});check(held.ready(),"đang giữ nhiệm vụ thì uy danh tụt vẫn trả được");
    }
    {   // Nộp món: nhận, chờ hoạt động khác, đủ thì trả.
        Rig r(data());r.giver="Hải Tặc";
        check(r.visit(kIdle,text(3,37))==1,"nhận bằng lựa chọn 1");
        r.task_new(5,kDeliver);r.tick(2);
        check(!r.ready()&&r.says("chờ Hải Tặc cho món 489, có 0/10")&&r.asked.back()==489,"giữ nhiệm vụ, nhường cho hoạt động có món");
        r.bag({{489,4}});check(!r.ready()&&r.says("có 4/10"),"lý do theo số món");
        r.bag({{489,10}});check(r.ready(),"đủ món: về trả dù server chưa báo tiến độ");
        r.task_progress(5,kDeliver,10);
        check(r.visit(kFull,text(3,37))==2,"trả bằng lựa chọn 2");
        r.task_progress(5,kDeliver,-2);r.tick();r.bag({});
        check(r.visit(kIdle,text(4,36))==1,"trả xong thì nhận tiếp");
    }
    {   // Không còn nguồn thì hủy, mất một lượt; không bao giờ chọn 2525.
        Rig r(data(),active(5,kDeliver,0));
        check(r.visit(kHeld,text(3,2))==3,"không hoạt động nào có món: hủy bằng lựa chọn 3");
        check(r.says("không hoạt động nào còn cho món 489"),"lý do hủy");
        r.task_progress(5,kDeliver,-1);r.dialog(99,{},"Hủy nhiệm vụ thành công, mất 1 lượt");r.tick();
        check(r.visit(kIdle,text(3,1))==1,"còn một lượt: nhận cái khác");
        r.task_new(6,kDeliver);r.tick();
        check(r.visit(kHeld,text(3,1))==3,"hủy lượt cuối");
        r.task_progress(6,kDeliver,-1);r.tick(2);
        check(!r.ready()&&r.says("hết lượt Thương Hội tuần này"),"hết lượt thì thôi");
        r.heart(6*kDay);check(!r.ready(),"chưa sang tuần");
        r.heart(kDay);check(r.ready(),"sang thứ Hai: có lượt lại");
        for(const auto& body:r.bodies){auto row=s::decode_message(r.sch,"c2_g_lua_npcdialog",body);if(row)for(auto& [k,v]:*row)if(k==3)if(auto n=std::get_if<I>(&v.data))check(*n!=2525,"không dùng Hoàn Thành Nhanh");}
    }
    {   // Vừa vào game, chưa có gói nhịp tim: hoạt động khác chưa biết còn lượt không, chưa hủy vội.
        Rig r(data(),active(5,kDeliver,0));r.clock=0;r.make();check(!r.ready()&&r.says("chờ giờ máy chủ"),"chưa kết luận");
        r.heart(kMonday);check(r.ready(),"có giờ rồi mà vẫn không ai cho: hủy");
    }
    {   // NPC chỉ mở bảng thông tin (hết lượt từ trước): thôi tới hôm sau.
        Rig r(data());check(r.visit({5},"Chủ thương hội")==0,"không có lựa chọn nhận");r.tick(2);
        r.now+=g::quest::kFirmRecheckMs;check(!r.ready()&&r.says("hôm nay không giao"),"không đứng hỏi lại cả ngày");
        r.heart(kDay);check(r.ready(),"hôm sau hỏi lại");
    }
    {   // Chờ quá lâu mà không thêm món nào thì hủy; có thêm thì tính lại từ đầu.
        Rig r(data(),active(5,kDeliver,0));r.giver="Hải Tặc";check(!r.ready(),"chờ");
        r.heart(23*kHour);r.bag({{489,1}});r.heart(23*kHour);check(!r.ready(),"vừa thêm món: chờ tiếp");
        r.heart(2*kHour);check(r.ready()&&r.visit(kHeld,text(0,40))==3&&r.says("quá lâu"),"một ngày không thêm món nào: hủy");
    }
    {   // Lấy món ở NPC; nhiệm vụ nối phải giao trong Tống Kim nên hủy, dù món đã có trong túi.
        Rig r(data(),active(5,kGet,0));
        check(r.visit(kHeld,text(1,30))==0,"mở hội thoại để lấy món, không chọn gì");
        r.bag({{2947,1}});r.task_progress(5,kGet,1);
        check(r.visit(kFull,text(1,30))==2,"có món thì trả");
        r.task_progress(5,kGet,-2);r.tick();check(r.visit(kIdle,text(2,29))==1,"nhận nhiệm vụ nối");
        r.task_new(6,kNext);r.tick();check(r.visit(kHeld,text(2,29))==3&&r.says("trong chiến trường Tống Kim"),"không giao trong thành: hủy");
        r.task_progress(6,kNext,-1);r.bag({});r.tick();check(r.visit(kIdle,text(2,28))==1,"hủy xong thì nhận cái khác");
        Rig bad(data(),active(5,kGet,0));
        check(bad.visit(kHeld,text(1,30))==0&&bad.visit(kHeld,text(1,30))==0&&bad.visit(kHeld,text(1,30))==3,"hai lần không được món thì hủy");
    }
    {   // Thư Tống Kim (KiemTheMobile#466): còn trận thì giữ, không tới NPC trong thành; hết trận thì hủy.
        Rig r(with_battle(),active(6,kNext,0));r.wire("trận Tống Kim 19 giờ");r.bag({{2947,1}});
        r.tick(5);check(!r.ready()&&r.sent.empty()&&r.mover.goals.empty()&&r.says("chờ trận Tống Kim 19 giờ để giao thư"),"còn trận: giữ, không đi đâu");
        for(int day=0;day<3;++day)r.heart(20*kHour);
        check(!r.ready()&&r.says("để giao thư"),"chờ hơn 24 giờ vẫn giữ");
        r.fight.clear();check(r.ready()&&r.visit(kHeld,text(2,29))==3&&r.says("no-battle"),"hết trận: hủy");
        Rig lost(with_battle(),active(6,kNext,0));lost.wire("trận Tống Kim 19 giờ");check(lost.ready()&&lost.visit(kHeld,text(2,29))==3&&lost.says("letter-lost"),"mất thư: hủy");
        Rig off(with_battle(),active(6,kNext,0));off.wire("trận Tống Kim 19 giờ",R"(,"firm_song_jin":false)");off.bag({{2947,1}});
        check(off.ready()&&off.visit(kHeld,text(2,29))==3&&off.says("trong chiến trường Tống Kim"),"khóa tắt: hủy như trước");
        check(off.want().npc==0&&off.want().missing==0,"khóa tắt: trong trận không có việc");
    }
    {   // Lệnh bài: giữ, biết còn thiếu mấy cái, đủ thì về thành trả.
        Rig r(with_battle(),active(5,kToken,0));r.wire("trận Tống Kim 19 giờ");r.bag({{645,1}});
        check(!r.ready()&&r.says("chờ trận Tống Kim 19 giờ, món 645 có 1/2"),"giữ, lý do theo số món");
        auto w=r.want();check(w.npc==0&&w.item==645&&w.missing==1&&!w.must,"còn thiếu một cái");
        r.bag({{645,2}});w=r.want();check(w.npc==kNpc&&!w.must&&w.missing==0,"đủ: trả được ngay, không bắt buộc trong trận");
        check(r.ready()&&r.visit(kFull,text(2,29))==2,"đủ: trả trong thành");
        Rig none(with_battle(),active(5,kToken,0));none.wire("");check(none.visit(kHeld,text(2,29))==3&&none.says("no-battle"),"hết trận: hủy");
        Rig herb(with_battle(),active(5,kDeliver,0));herb.wire("");herb.giver="Hải Tặc";check(herb.want().missing==0&&!herb.ready(),"món không rơi trong trận: không tính là việc của trận");
    }
    {   // Trong trận: lấy thư, trả, nhận giao thư, giao, nhận tiếp; cả chuỗi tại chỗ, không bao giờ hủy.
        Rig r(with_battle(),active(5,kGet,0),kField);r.wire("trận Tống Kim 19 giờ");r.firm->set_active(false);
        check(r.want().npc==0,"nhiệm vụ chưa xong thì không tới chỉ để xem");
        check(r.talk(kHeld,text(1,30))==0,"mở hội thoại lấy thư");
        r.bag({{2947,1}});r.task_progress(5,kGet,1);check(r.talk(kFull,text(1,30))==2,"trả");
        r.task_progress(5,kGet,-2);check(r.talk(kIdle,text(2,29))==1,"nhận nhiệm vụ giao thư");
        r.task_new(6,kNext);check(r.call()==c::TickResult::working,"xác nhận nhận");
        const auto w=r.want();check(w.npc==kNpc&&w.must,"có thư: trả được, chỉ trong trận");
        check(r.talk(kFull,text(2,29))==2,"giao thư");
        r.bag({});r.task_progress(6,kNext,-2);check(r.talk(kIdle,text(3,28))==1,"nhận tiếp");
        r.task_new(7,kDeliver);(void)r.call();const auto before=r.sent.size();
        check(r.calls(before)==c::TickResult::done&&r.sent.size()==before,"việc không xong được tại chỗ: thôi, không hủy");
        check(r.mover.goals.empty(),"không tự đi đâu");
        check(r.firm->memory().find(" 3 28 ")!=std::string::npos,"trí nhớ đếm lượt như trả trong thành");
    }
    {   // NPC trong trận không cho trả, hoặc không trả lời.
        Rig r(with_battle(),active(6,kNext,0),kField);r.wire("trận Tống Kim 19 giờ");r.bag({{2947,1}});
        check(r.talk(kHeld,text(2,29))==0,"không có lựa chọn trả thì không chọn gì, không hủy");
        Rig m(with_battle(),active(6,kNext,0),kField);m.wire("trận Tống Kim 19 giờ");m.bag({{2947,1}});
        auto last=c::TickResult::working;for(int i=0;i<60&&last==c::TickResult::working;++i)last=m.call();
        check(last==c::TickResult::idle&&m.sent.size()==3,"NPC im lặng ba lần: thôi");
        Rig a(with_battle(),active(6,kNext,0),kField,450,450);a.wire("trận Tống Kim 19 giờ");a.bag({{2947,1}});
        check(a.call()==c::TickResult::done&&a.sent.empty()&&a.mover.goals.empty(),"không đứng cạnh NPC: không bấm, không đi");
    }
    {   // Trận đóng, hoặc ngã, lúc đang chờ server: đóng ý định ngay, không đợi hết reply_ms.
        Rig r(with_battle(),active(6,kNext,0),kField);r.wire("trận Tống Kim 19 giờ");r.bag({{2947,1}});
        (void)r.calls(0);check(r.firm->status().busy,"đang chờ hội thoại");
        r.with([&](c::GameIo& io){r.firm->errand()->leave(io);return 0;});check(!r.firm->status().busy&&r.closed.back()==c::RequestPhase::rejected,"thôi ngay");
        (void)r.calls(r.sent.size());check(r.firm->status().busy,"bấm lại");
        r.receiver.world.character.role.set(16,I(0));(void)r.call();check(!r.firm->status().busy,"ngã: thôi ngay");
    }
    {   // Cấp vượt khoảng của nhiệm vụ.
        Rig r(data(),active(5,kGet,0),8,205,200,95);check(r.visit(kHeld,text(1,30))==3&&r.says("cấp ngoài khoảng"),"quá cấp thì hủy");
    }
    {   // Hái: không có con canh ở gần thì hái; con canh ra thì ngừng hái, hạ nó, rồi hái tiếp.
        Rig r(data(),active(5,kCollect,0),86,240,300);r.hunter.rate=40000;
        r.tick(2);check(r.gatherer.goals.size()==1&&r.gatherer.goals[0].map==86&&r.gatherer.goals[0].code==1630&&r.gatherer.goals[0].item==2941&&r.gatherer.goals[0].count==3,"giao Gatherer");
        r.foe(501,800000);r.gatherer.busy=true;const auto stops=r.gatherer.stops;r.tick(2);
        check(r.gatherer.stops>stops&&r.hunter.goals.empty(),"ngừng hái, chờ lần bấm dở đóng xong");
        r.gatherer.busy=false;r.tick(2);
        check(!r.hunter.goals.empty()&&r.hunter.goals.back().monster==2966&&r.hunter.goals.back().actor==501&&r.hunter.goals.back().special&&r.hunter.goals.back().map==86,"hạ con canh");
        r.foe(501,0);const auto dug=r.gatherer.goals.size();r.tick(3);check(r.gatherer.goals.size()>dug&&r.hunter.stops>0,"nó chết thì hái tiếp");
        r.bag({{2941,3}});r.gatherer.result=c::TickResult::done;r.tick(3);
        check(!r.mover.goals.empty()&&r.mover.goals.back().map==8,"đủ món thì về trả");
    }
    {   // Đo bằng một con rồi mới kết luận; quá sức thì hủy.
        Rig r(data(),active(5,kCollect,0),86,240,300);r.foe(501,800000);r.tick(2);
        check(!r.hunter.goals.empty(),"chưa đo: đánh thử một con");
        r.hunter.rate=5000;r.tick(2);check(!r.mover.goals.empty()&&r.mover.goals.back().map==8&&r.says("con canh quá sức")&&r.hunter.stops>0,"160 giây một con: về hủy");
        Rig weak(data(),active(5,kCollect,0));weak.hunter.rate=5000;check(weak.visit(kHeld,text(0,40))==3&&weak.gatherer.goals.empty(),"biết trước là quá sức: hủy, không đi");
    }
    {   // Đánh mãi không hạ, Gatherer bỏ cuộc, hái mãi không thêm món.
        Rig r(data(),active(5,kCollect,0),86,240,300);r.foe(501,800000);r.tick(2);r.now+=240000;r.tick(3);check(r.says("mãi không hạ được"),"không đo được sức vẫn có giới hạn");
        Rig f(data(),active(5,kCollect,0),86,240,300);f.hunter.rate=40000;f.gatherer.reason="hái hỏng 10 lần";f.gatherer.result=c::TickResult::failed;f.tick(4);
        check(f.says("hái hỏng 10 lần")&&f.mover.goals.back().map==8,"Gatherer bỏ cuộc: hủy, không dừng bot");
        Rig l(data(),active(5,kCollect,0),86,240,300);l.hunter.rate=40000;l.tick(int(g::quest::kFirmGatherMs/600)+5);check(l.says("hái mãi không thêm món"),"30 phút không được món nào");
    }
    {   // Bot chết khi đang hái: đổi hướng, và nhớ qua lần khởi động lại.
        Rig r(data(),active(5,kCollect,0),86,240,300);r.hunter.rate=40000;r.tick(2);
        r.receiver.world.character.role.set(16,I(0));r.feed_event(110,{});r.receiver.world.character.role.set(16,I(100));r.tick(2);
        check(r.says("bot chết"),"thua một lần là hủy");
        const auto saved=r.firm->memory();check(!saved.empty(),"có trí nhớ");
        r.make();check(r.with([&](c::GameIo& io){return r.firm->recall(saved,io);}),"đọc lại được");
        r.gatherer.goals.clear();r.tick(2);check(r.says("bot chết")&&r.gatherer.goals.empty(),"khởi động lại vẫn hủy, không hái lại");
        check(!r.with([&](c::GameIo& io){return r.firm->recall("1 hỏng",io);}),"trí nhớ hỏng thì bỏ");
    }
    {   // Khởi động lại giữ số lượt tuần và số món đang chờ.
        Rig r(data(),active(5,kDeliver,0));check(r.visit(kHeld,text(3,1))==3,"hủy lượt cuối");r.task_progress(5,kDeliver,-1);r.tick();std::erase_if(r.receiver.world.character.role.fields,[](const auto& f){return f.first==26;});
        const auto saved=r.firm->memory();r.make();check(r.with([&](c::GameIo& io){return r.firm->recall(saved,io);})&&!r.ready()&&r.says("hết lượt"),"nhớ là đã hết lượt tuần này");
    }
    {   // Mốc thưởng cần hai ô: thiếu thì báo Outfitter dọn, đủ thì trả, không bao giờ hủy.
        Rig r(data(),active(5,kDeliver,10));std::map<int,int> goods{{489,10}};for(int i=0;i<18;++i)goods[50000+i]=1;r.bag(goods);
        check(r.visit(kFull,text(9,31))==0,"mốc 10, còn một ô: chưa trả");r.tick();
        check(!r.ready()&&r.firm->bag_slots()==2&&r.says("cần 2 ô, còn 1"),"báo số ô cần");
        goods.erase(50000);r.bag(goods);check(r.ready()&&r.firm->bag_slots()==0&&r.visit(kFull,text(9,31))==2,"đủ ô thì trả");
        Rig full(data());full.fill(20);check(!full.ready()&&full.firm->bag_slots()==1,"túi đầy: chưa nhận");
    }
    {   // Có đủ món mà server không cho trả: hai lần thì hủy.
        Rig r(data(),active(5,kDeliver,0));r.bag({{489,10}});check(r.visit(kHeld,text(0,40))==0,"chưa có lựa chọn trả");r.tick();check(!r.ready(),"tạm thôi");
        r.now+=g::quest::kFirmRecheckMs;check(r.visit(kHeld,text(0,40))==0,"lần hai");r.tick();check(r.visit(kHeld,text(0,40))==3,"hủy");
    }
    // ----- Nhờ giúp khi quá sức (KiemTheMobile#468) -----
    const auto at_post=[](Rig& r){   // tới lúc đã nhờ
        r.tick(2);check(!r.mover.goals.empty()&&r.mover.goals.back().map==86&&r.desk.asks.empty()&&!r.unfinished(),"đi tới chỗ chờ trước, chưa nhờ");
        const auto at=r.mover.goals.back().at;check(std::hypot(at.x-300.0,at.y-300.0)>200,"đứng ngoài tầm con canh");
        r.stand(at);r.tick(2);check(r.desk.asks.size()==1&&r.unfinished()&&r.ready(),"tới nơi mới nhờ, giữ việc này");
        return at;
    };
    {   // Có người tới: hạ con canh cùng đội, hái, cảm ơn rồi rời đội.
        Rig r(data(),active(5,kCollect,0),86,20,20);r.befriend();const auto at=at_post(r);
        const auto& ask=r.desk.asks[0];check(ask.target=="Kiếm Tặc"&&ask.level==55&&ask.hp==800000&&ask.people==1&&ask.at.map==86&&ask.at.at.x==at.x&&ask.until_server_ms>0,"nhờ đúng con, đúng chỗ");
        const auto& team=r.squad.goals.at(0);check(team.radius==1000&&team.only==0&&team.need==2&&team.title.empty()&&team.min_level<=1,"ai tới cũng mời, không rao");
        r.tick(10);check(r.hunter.goals.empty()&&r.gatherer.goals.empty(),"chưa ai tới thì đứng chờ");
        r.squad.size(2);r.foe(501,800000);r.tick(2);
        check(!r.hunter.goals.empty()&&r.hunter.goals.back().actor==501&&r.hunter.goals.back().party==2&&r.hunter.goals.back().special&&r.desk.stops>0,"đủ người: cả đội hạ con canh");
        r.foe(501,0);r.tick(3);check(!r.gatherer.goals.empty(),"nó chết thì hái");
        r.squad.size(1);r.tick(2);check(r.unfinished(),"người giúp về rồi mà không còn con canh: hái nốt");
        r.squad.size(2);r.bag({{2941,3}});r.gatherer.result=c::TickResult::done;r.tick(3);
        check(r.squad.left==1&&r.chats()==1&&!r.unfinished()&&r.mover.goals.back().map==8,"xong: cảm ơn, rời đội, về trả");
    }
    {   // Không ai tới: hủy, không nhờ lại, kể cả sau khi khởi động lại.
        Rig r(data(),active(5,kCollect,0),86,20,20);r.befriend();at_post(r);r.now+=300000;r.tick(3);
        check(r.says("nobody-came")&&r.squad.left==1&&!r.unfinished()&&r.mover.goals.back().map==8,"hết giờ không ai tới: về hủy");
        const auto saved=r.firm->memory();r.make();check(r.with([&](c::GameIo& io){return r.firm->recall(saved,io);}),"đọc lại");r.tick(3);check(r.desk.asks.size()==1,"không nhờ lại");
    }
    {   // Khởi động lại giữa lúc nhờ: coi như đã nhờ.
        Rig r(data(),active(5,kCollect,0),86,20,20);r.befriend();at_post(r);const auto saved=r.firm->memory();r.make();
        check(r.with([&](c::GameIo& io){return r.firm->recall(saved,io);}),"đọc lại");r.tick(3);check(r.desk.asks.size()==1&&r.says("con canh quá sức"),"mỗi nhiệm vụ nhờ một lần");
    }
    {   // Ngã khi có người giúp, hoặc mọi người bỏ đi lúc con canh còn sống: hủy.
        Rig r(data(),active(5,kCollect,0),86,20,20);r.befriend();at_post(r);r.squad.size(2);r.foe(501,800000);r.tick(2);r.hurt(0);r.hurt(100);r.tick(2);check(r.says("help-failed")&&r.squad.left==1,"ngã là thôi");
        Rig l(data(),active(5,kCollect,0),86,20,20);l.befriend();at_post(l);l.squad.size(2);l.foe(501,800000);l.tick(2);l.squad.size(1);l.tick(3);check(l.says("help-failed"),"mọi người đi hết");
    }
    {   // Giữ chân: cả đội cũng không hạ nổi thì chờ đồng đội đánh con canh rồi hái; bị đánh thì đánh trả; năm lần liền thì thôi.
        auto d=data();d->monsters[0].max_hp=80000000;Rig r(d,active(5,kCollect,0),86,20,20);r.befriend();at_post(r);check(r.desk.asks[0].people==5,"nhờ năm người");
        r.squad.size(3);r.foe_max(501,80000000,80000000);r.tick(3);check(r.gatherer.goals.empty(),"chưa đủ người, còn giờ: chờ");r.now+=300000;r.tick(2);
        check(r.hunter.goals.empty()&&r.gatherer.goals.empty(),"chờ đồng đội ra tay");
        r.foe_max(501,79000000,80000000);r.tick(2);check(!r.gatherer.goals.empty()&&r.hunter.goals.empty(),"có người giữ chân rồi thì hái");
        I hp=100;for(int i=0;i<5;++i){check(!r.says("help-failed"),"chưa đủ năm lần");r.hurt(--hp);r.tick(2);check(!r.hunter.goals.empty(),"bị đánh thì đánh trả");r.now+=3000;r.tick(2);}
        check(r.says("help-failed"),"bị ngắt năm lần liền");
    }
    {   // Chạy thật 02/01/2027, map 92: chỗ chờ đi được nhưng bị vật cản quây kín thì không chọn.
        Rig open(data(),active(5,kCollect,0),86,20,20);open.befriend();const auto first=at_post(open);
        auto d=data();auto& m=d->maps.at(86);const int cx=first.x/m.cell,cy=first.y/m.cell;
        for(int x=cx-1;x<=cx+1;++x)for(int y=cy-1;y<=cy+1;++y)if((x!=cx||y!=cy)&&x>=0&&y>=0&&x<m.cols&&y<m.rows)m.walkable[std::size_t(x*m.rows+y)]=0;
        Rig r(d,active(5,kCollect,0),86,300,300);r.befriend();const auto at=at_post(r);
        check(at.x/m.cell!=cx||at.y/m.cell!=cy,"chỗ bị quây kín: chọn chỗ khác");
    }
    {   // Tắt khóa, không có kênh nào, hoặc chưa đo sức: như trước. Có hẹn của mình thì thôi nhờ.
        Rig off(data(),active(5,kCollect,0));off.befriend(R"(,"help_ask":false)");check(off.visit(kHeld,text(0,40))==3&&off.says("con canh quá sức")&&off.desk.asks.empty(),"tắt help_ask");
        Rig mute(data(),active(5,kCollect,0),86,20,20);mute.befriend();mute.desk.accept=false;mute.tick(2);mute.stand(mute.mover.goals.back().at);mute.tick(4);
        check(mute.says("con canh quá sức")&&mute.squad.goals.empty()&&mute.mover.goals.back().map==8,"không nhờ được thì hủy như trước");
        Rig met(data(),active(5,kCollect,0),86,20,20);met.befriend();at_post(met);met.firm->set_active(false);check(met.firm->status().busy,"còn phải rời đội");met.tick(3);check(met.squad.left==1&&!met.unfinished(),"hẹn của mình cắt ngang");
    }
    std::cout<<"gameplay-quest-firm=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-firm=FAIL "<<e.what()<<"\n";return 1;}}
