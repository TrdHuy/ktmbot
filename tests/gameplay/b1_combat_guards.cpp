#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include "../../src/persistence/store.hpp"
#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace h=ktmbot::gameplay::combat;
namespace m=ktmbot::gameplay::movement;
namespace w=ktmbot::worker;
namespace db=ktmbot::persistence;
namespace g=ktmcore::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool yes,const char* why){++checks;if(!yes)throw std::runtime_error(why);}

// The basic range 140 and the level-one skill21 subset below are transcribed
// from EXT f02a9bdfd179aa60ba27cba7ba116ba9319dd134, Config/Config/KT_Skill:
// SkillData.xml SHA256 685b348e2bf4cc0180d0197955d4781ec624a2460e2392723fc40c7cd76676e6
// SkillPropertiesLua.xml SHA256 454d0278735778ef3a2b889622c2ef7c2e21841b337ec69af78ea34a706c2c60
// Only source metadata is reused: all role, monster, clock and map observations
// here are unit fixtures. No character is granted a skill in a running game.
static constexpr int basic_range=140;
static s::List bag_item(std::optional<int> position){
    s::Object item{{1,{I(5001)}},{2,{I(501)}},{5,{std::string{}}},{6,{std::string{}}},
        {8,{std::string{}}},{9,{I(1)}},{11,{I(1)}}};
    if(position)item.emplace_back(3,s::Value{I(*position)});
    return {s::Value{std::move(item)}};
}
struct Temporary {
    std::filesystem::path path;
    Temporary(){static unsigned serial=0;path=std::filesystem::temp_directory_path()/("ktmbot-combat-guards-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial));
        check(std::filesystem::create_directory(path),"isolated temporary BotStore");}
    ~Temporary(){std::filesystem::remove_all(path);}
};
struct Row {std::string bot,intent,operation,status,world;I role=0,lease=0,generation=0;};

// Actual MainQuest, core Codec and temporary SQLite callbacks. The send hook
// reads committed storage independently before recording any outgoing packet.
struct Driver {
    Temporary temporary;
    db::Store store{(temporary.path/"journal.sqlite").string()};
    db::Lease lease;
    c::SessionIdentity id{"combat-guards","qa",17,0,3};
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    bool admit=true;

    Driver(){
        store.register_bot({id.bot_id,id.world_id,"group","synthetic-account","eco"});store.desired(id.bot_id,"online");
        check(store.update_role(id.bot_id,id.role_id),"synthetic observed role persists");
        lease=store.acquire(id.bot_id,"unit-worker",120000);check(lease.granted,"actual Store lease");id.lease_epoch=lease.epoch;
        std::string error;auto catalog=ktmbot::gameplay::quest::Catalog::load(R"(<Tasks>
<Task ID="117" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2201" TargetNum="8" TargetMapCode="35"/>
</Tasks>)","synthetic-combat-guards",error);
        check(bool(catalog),"bounded unit hunt catalog");cfg.tasks=std::move(*catalog);
        cfg.decision_ms=10;cfg.reply_ms=3000;cfg.move_wait_ms=30000;cfg.max_completed=1;
        cfg.limits={128,20,5};cfg.search_limit=2000;
        grid(false);cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{
            {35,1,2201,basic_range,0},{{240,100}},"source-metadata-unit-fixture"});
        load();monster(240);
    }
    void grid(bool wall){
        std::vector<std::uint8_t> cells(32*32,1);
        if(wall)for(int y=0;y<10;++y)cells[9*32+y]=0;
        cfg.grids[35]=std::make_shared<const m::Grid>(640,640,std::move(cells));
    }
    void load(s::List bag={},int mp=50,int skill=1){
        s::List active{s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{I(0)}}}}};
        s::List skills{s::Value{s::Object{{2,{I(skill)}},{3,{I(1)}}}}};
        s::Object role{{1,{I(17)}},{5,{I(10)}},{12,{I(35)}},{13,{I(100)}},{14,{I(100)}},
            {16,{I(100)}},{17,{I(200)}},{18,{I(mp)}},{19,{I(100)}},{20,{I(50)}},{21,{I(100)}},
            {26,{std::move(active)}},{27,{std::move(bag)}},{28,{std::move(skills)}},{50,{I(12)}},{51,{I(1)}}};
        auto raw=s::encode_message(*schema,"role_data",role);check(bool(raw),"ordinary role104 Codec encode");
        auto decoded=s::decode_message(*schema,"role_data",*raw,{1});check(bool(decoded),"ordinary role104 Codec decode");
        receiver.world.bind(std::move(*decoded));receiver.context.active=true;quest.bind(receiver.world,id,cfg);
    }
    void monster(int x){
        auto raw=s::encode_message(*schema,"monster_data",{{1,{I(101)}},{6,{I(x)}},{7,{I(100)}},
            {9,{I(134)}},{11,{I(2201)}},{12,{I(2)}},{17,{I(0)}}});check(bool(raw),"observed monster Codec encode");
        auto decoded=s::decode_message(*schema,"monster_data",*raw,{1});check(bool(decoded),"observed monster Codec decode");
        receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(std::move(*decoded));
    }
    c::CoreStateView view(std::uint64_t now=100){return {id,&receiver.world,now,false};}
    c::WorkerBudget budget(){return {id,1,0,4096,1,true,true,true};}
    std::vector<Row> rows(){
        struct ReadOnly {sqlite3* handle=nullptr;explicit ReadOnly(const std::filesystem::path& path){
            check(sqlite3_open_v2(path.c_str(),&handle,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK,"read actual temporary journal");}
            ~ReadOnly(){sqlite3_close(handle);}} sql(temporary.path/"journal.sqlite");
        db::Statement q(sql.handle,"SELECT i.bot_id,i.intent_id,i.operation,i.status,a.world,a.role_id,a.lease_epoch,a.connection_generation "
            "FROM intents i JOIN gameplay_intent_authority a ON i.bot_id=a.bot_id AND i.intent_id=a.intent_id ORDER BY i.rowid");
        std::vector<Row> out;int step;while((step=q.step())==SQLITE_ROW)
            out.push_back({q.value(0),q.value(1),q.value(2),q.value(3),q.value(4),q.number(5),q.number(6),q.number(7)});
        check(step==SQLITE_DONE,"ordered journal SELECT completes");return out;
    }
    bool start(const c::ProtocolRequest& request,const std::string& before){
        if(!admit)return false;
        if(!store.start_gameplay_intent(request,lease,before))return false;
        requests.push_back(request);return true;
    }
    bool send(int command,std::span<const std::uint8_t> body){
        const auto saved=rows();check(saved.size()==1&&saved[0].status=="pending","one durable pending intent before send");
        const auto& row=saved[0];check(row.bot==id.bot_id&&row.world==id.world_id&&row.role==id.role_id&&
            row.lease==I(id.lease_epoch)&&row.generation==I(id.connection_generation)&&row.intent==requests.front().intent_id,
            "all five original authority fields precede packet");
        packets.push_back({command,{body.begin(),body.end()}});return true;
    }
    void tick(std::uint64_t now=100){
        quest.tick(cfg,view(now),budget(),receiver,*schema,now,
            [&](const auto& request,const std::string& before){return start(request,before);},
            [&](const c::ProtocolOutcome& result,const auto& authority,const std::string& receipt,bool reconciled){
                return store.finish_gameplay_intent(result,authority,lease,receipt,reconciled);},
            [&](int command,std::span<const std::uint8_t> body){return send(command,body);});
    }
    void no_dispatch(){check(packets.empty()&&requests.empty()&&rows().empty(),"guard produces no packet and no durable side effect");}
    void cast(int skill=1){
        check(packets.size()==1&&packets[0].command==45009&&rows()[0].operation=="b1.combat.cast","one ordinary cast intent and packet");
        auto decoded=s::decode_message(*schema,"c2_g_use_skill",packets[0].body,{1});check(bool(decoded),"actual cast packet decodes");
        ktmcore::state::Entity row(*decoded);check(row.number(1)==skill&&row.number(3)==101,"encoded selected skill and observed target");
        check(receiver.world.character.role.number(13)==100&&receiver.world.character.role.number(14)==100,
              "planning never invents hero movement");
    }
    std::vector<g::Position> move(){
        check(packets.size()==1&&packets[0].command==107&&rows()[0].operation=="b1.move","out-of-cast gate queues ordinary movement only");
        auto decoded=s::decode_message(*schema,"sprite_move_data",packets[0].body,{1});check(bool(decoded),"actual C107 packet decodes");
        ktmcore::state::Entity row(*decoded);auto nodes=g::Motion::decode_nodes(row.text(6),false);
        check(row.number(1)==id.role_id&&nodes.size()>=2,"own movement has encoded route");
        check(nodes.front().x==100&&nodes.front().y==100,"route begins at original observed hero position");
        for(std::size_t i=1;i<nodes.size();++i)check(cfg.grids.at(35)->clear(nodes[i-1],nodes[i]),"every emitted segment clears source-format obstacle");
        check(receiver.world.character.role.number(13)==100&&receiver.world.character.role.number(14)==100,
              "move packet does not update authoritative position locally");
        tick(110);check(packets.size()==1&&requests.size()==1,"pending movement cannot also admit a cast");return {nodes.begin(),nodes.end()};
    }
};

// A source-derived subset for guard testing, not a second runtime skill loader.
// Skill21 fumodaofa: type5, enemy, radius520, weapon13, cost type1, level1 cost2.
// PropertyDictionary.xml maps skill_cost_v to1281. No other damage/effect curve
// is claimed here; the fixture only exercises ordinary planner admission.
struct SourceMpSkill {
    g::Spells book;
    std::vector<g::Learned> learned{{21,1,0,0,0,true}};
    SourceMpSkill(){g::Skill skill;skill.id=21;skill.type=5;skill.target="enemy";skill.radius=520;
        skill.weapon=13;skill.cost_type=1;skill.requirement=10;skill.maximum=20;skill.curve="fumodaofa";
        book.skills.emplace(skill.id,std::move(skill));g::Column cost{2,1,{}};cost.values[0]=2;
        book.curves["fumodaofa"][1281][0]=cost;
    }
    h::CastPlan plan(Driver& d,int category=13,std::uint64_t now=100,std::optional<int> supplied_mp={}){
        auto role_mp=d.receiver.world.character.role.number(18);
        g::CombatSkills data{book,{0,0,category,true},learned,true,{100,supplied_mp.value_or(int(role_mp)),50},I(now)};
        std::vector<g::Monster> monsters{{101,{150,100},134,2201,2,0}};
        g::Population scene{monsters,{}, {100,100},1,0,false,{}};
        return h::plan_cast(d.view(now),d.budget(),scene,data,21,600,true,*d.schema,now,now+3000,"source-mp-guard");
    }
    void dispatch_if_prepared(Driver& d,const h::CastPlan& plan){
        if(plan.command&&d.start(plan.command->request,"source-metadata-unit skill=21;level=1"))
            d.send(plan.command->packet.command,plan.command->packet.body);
    }
};

int main(){
    unsigned cases=0,failures=0;
    auto run=[&](const std::string& name,const std::function<void()>& body){++cases;
        try{body();std::cout<<"case="<<name<<" PASS\n";}
        catch(const std::exception& e){++failures;std::cerr<<"case="<<name<<" FAIL "<<e.what()<<'\n';}};
    for(int delta:{-1,0,1})run("parent_range_"+std::to_string(delta),[&]{
        Driver d;d.monster(100+basic_range+delta);d.tick();
        if(delta<=0){d.cast();d.tick(110);check(d.packets.size()==1,"pending cast is not replayed");}
        else{auto nodes=d.move();check(nodes.back().x<100+basic_range+delta,"approach stops before actual target");}
    });
    run("parent_wall_line_of_sight",[]{Driver d;d.grid(true);d.monster(239);d.tick();
        check(!d.cfg.grids.at(35)->clear({100,100},{239,100}),"within-range target is obstructed in actual fixture");
        auto route=d.move();check(route.size()>2,"actual host C107 detours around wall instead of casting through it");});
    for(int position:{-1,0,3})run("parent_observed_item_slot_"+std::to_string(position),[&]{
        Driver d;d.load(bag_item(position));
        d.monster(239);d.tick();if(position<0)d.cast();else d.no_dispatch();
    });
    run("parent_missing_item_slot",[]{Driver d;
        d.load(bag_item({}));d.monster(239);d.tick();d.no_dispatch();
        check(d.receiver.world.goods.storage.rows(0).size()==1,"missing-slot case still has an observed item");});
    run("parent_equipment_guard_recovers_from_fresh_snapshot",[]{Driver d;
        d.load(bag_item(0));d.monster(239);d.tick();d.no_dispatch();
        ++d.id.connection_generation;d.load();d.monster(239);d.tick(200);d.cast();});
    for(bool move:{false,true})run(move?"move_journal_refusal":"cast_journal_refusal",[&]{
        Driver d;d.monster(move?241:239);d.admit=false;d.tick();d.no_dispatch();check(d.quest.failed(),"failed journal admission stops host");});
    for(int mp:{1,2,3})run("planner_source_mp_"+std::to_string(mp),[&]{
        Driver d;d.load({},mp,21);SourceMpSkill source;auto plan=source.plan(d);source.dispatch_if_prepared(d,plan);
        if(mp==1){check(!plan.command&&!plan.approach&&plan.result.reason=="Nội lực không đủ!","actual core MP warning preserved by bot adapter");d.no_dispatch();}
        else d.cast(21);
    });
    run("planner_mp_must_match_observed_role",[]{Driver d;d.load({},1,21);SourceMpSkill source;
        auto plan=source.plan(d,13,100,2);source.dispatch_if_prepared(d,plan);d.no_dispatch();
        check(plan.result.reason.find("not synchronized")!=std::string::npos,"caller cannot inflate MP above observed snapshot");});
    run("planner_source_wrong_weapon",[]{Driver d;d.load({},2,21);SourceMpSkill source;auto plan=source.plan(d,12);
        source.dispatch_if_prepared(d,plan);d.no_dispatch();check(plan.result.reason.find("vũ khí")!=std::string::npos,"bot adapter preserves source weapon denial");});
    for(std::uint64_t now:{599,600})run("planner_observed_cooldown_"+std::to_string(now),[&]{
        Driver d;d.load({},2,21);SourceMpSkill source;source.learned[0].start=100;source.learned[0].cooldown=500;
        auto plan=source.plan(d,13,now);source.dispatch_if_prepared(d,plan);
        if(now==599){check(!plan.command&&!plan.approach,"observed cooldown withholds cast before expiry");d.no_dispatch();}else d.cast(21);
    });
    std::cout<<"b1-combat-guards="<<(failures?"FAIL":"PASS")<<" cases="<<cases<<" failures="<<failures<<" checks="<<checks
             <<" (synthetic MainQuest/core Codec/SQLite and source-metadata planner fixtures; no live skill support claim)\n";
    return failures?1:0;
}
