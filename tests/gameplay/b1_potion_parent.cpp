#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include "../../src/persistence/store.hpp"
#include "fake_game_data.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace w=ktmbot::worker;
namespace b=ktmbot::gameplay::combat;
namespace e=ktmbot::gameplay::economy;
namespace m=ktmbot::gameplay::movement;
namespace db=ktmbot::persistence;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool value,const char* reason){++checks;if(!value)throw std::runtime_error(reason);}
static std::string source(64,'a');
static std::string policy_text(){
    return "config 100 99 0 0 5 3000\nbuff 100020\nbuff 100021\nbuff 100022\n"
        "item 100 0 100021 0 100 5000 500 "+source+"\nmap 35 100\n";
}
static const std::string tasks_xml=R"(<Tasks><Task ID="119" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="900" DestNPC="900" TargetType="1" TargetNPC="2201" TargetNum="8" TargetMapCode="35"/></Tasks>)";
struct Temporary {
    std::filesystem::path path;
    Temporary(){static unsigned serial=0;path=std::filesystem::temp_directory_path()/("ktmbot-potion-parent-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial));
        check(std::filesystem::create_directory(path),"isolated temporary directory");}
    ~Temporary(){std::filesystem::remove_all(path);}
};
struct Capture {
    std::ostringstream text;std::streambuf* previous=std::cout.rdbuf(text.rdbuf());
    ~Capture(){std::cout.rdbuf(previous);std::cout<<text.str();}
    std::size_t count(std::string_view token)const{const auto data=text.str();std::size_t n=0,p=0;
        while((p=data.find(token,p))!=std::string::npos){++n;p+=token.size();}return n;}
};
struct Row {std::string intent,operation,status,before,receipt,world;I role=0,lease=0,generation=0;};

// Real MainQuest, core Codec/World and durable temporary BotStore. All server
// inputs and clocks are explicit fixtures; there is no backend or seeded QA DB.
struct Driver {
    Temporary temporary;
    db::Store store{(temporary.path/"journal.sqlite").string()};
    db::Lease lease;
    c::SessionIdentity id{"potion-parent","qa",17,0,3};
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    Capture log;
    int task=119,map=35,progress=0;I task_db=33;
    bool task_active=true,admit=true,send_ok=true,finish_ok=true,owns=true,allowed=true,resync=false;
    std::uint64_t observed_at=90,now=0;
    std::vector<s::Frame> packets;
    std::vector<std::uint64_t> packet_times;
    std::vector<c::ProtocolRequest> requests;
    explicit Driver(bool enabled=true){
        store.register_bot({id.bot_id,id.world_id,"group","synthetic-account","eco"});store.desired(id.bot_id,"online");
        check(store.update_role(id.bot_id,17),"unit role persists");lease=store.acquire(id.bot_id,"unit-worker",120000);
        check(lease.granted,"real Store lease");id.lease_epoch=lease.epoch;
        std::string error;auto tasks=ktmbot::gameplay::quest::Catalog::load(tasks_xml,"synthetic-potion-parent",error);
        check(bool(tasks),"source hunt catalog");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=3000;cfg.move_wait_ms=10000;cfg.max_completed=1;
        cfg.limits={128,20,5};cfg.search_limit=2000;
        for(int code:{6,35})cfg.grids.emplace(code,std::make_shared<const m::Grid>(640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.npcs.push_back({35,900,{150,100}});
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{{35,1,2201,200,0},{{150,100}},source});
        if(enabled)enable();load();monster();
    }
    void enable(){cfg.potion_policy=b::PotionPolicy::parse(policy_text());check(bool(cfg.potion_policy),"explicit potion policy");}
    void load(int hp=40,std::uint64_t at=90,int x=100){
        s::List active,bag,skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        if(task_active)active.emplace_back(s::Object{{1,{task_db}},{2,{I(task)}},{3,{I(progress)}}});
        for(const auto& row:receiver.world.goods.storage.rows(0))bag.emplace_back(row);
        s::Object role{{1,{I(id.role_id)}},{5,{I(6)}},{7,{I(0)}},{9,{I(1000)}},{10,{I(0)}},
            {12,{I(map)}},{13,{I(x)}},{14,{I(100)}},{15,{I(2)}},{16,{I(hp)}},{17,{I(200)}},
            {18,{I(25)}},{19,{I(100)}},{20,{I(50)}},{21,{I(100)}},{25,{I(100)}},{41,{I(0)}},
            {26,{std::move(active)}},{27,{std::move(bag)}},{28,{std::move(skills)}},{50,{I(12)}},{51,{I(1)}}};
        auto packet=s::encode_message(*schema,"role_data",role);check(bool(packet),"actual role104 encodes");
        auto decoded=s::decode_message(*schema,"role_data",*packet,{1});check(bool(decoded),"actual role104 decodes defaults");
        receiver.world.bind(std::move(*decoded));receiver.context.active=true;observed_at=at;quest.bind(receiver.world,id,cfg);
    }
    void monster(int x=150){receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{I(101)}},{6,{I(x)}},{7,{I(100)}},{9,{I(134)}},{11,{I(2201)}},{12,{I(2)}}});}
    c::CoreStateView view()const{return {id,&receiver.world,observed_at,resync};}
    std::vector<Row> rows(){
        sqlite3* reader=nullptr;check(sqlite3_open_v2((temporary.path/"journal.sqlite").c_str(),&reader,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK,"read real temporary journal");
        std::vector<Row> out;{
            db::Statement q(reader,"SELECT i.intent_id,i.operation,i.status,i.before_state,i.server_result,a.world,a.role_id,a.lease_epoch,a.connection_generation FROM intents i LEFT JOIN gameplay_intent_authority a ON i.bot_id=a.bot_id AND i.intent_id=a.intent_id ORDER BY i.rowid");
            int step;while((step=q.step())==SQLITE_ROW)out.push_back({q.value(0),q.value(1),q.value(2),q.value(3),q.value(4),q.value(5),q.number(6),q.number(7),q.number(8)});
            check(step==SQLITE_DONE,"ordered journal SELECT complete");}
        sqlite3_close(reader);return out;
    }
    Row row(){auto all=rows();check(!all.empty(),"journal row present");return all.back();}
    w::QaStartIntent start(){return [&](const c::ProtocolRequest& request,const std::string& before){
        if(!admit)return false;const bool ok=store.start_gameplay_intent(request,lease,before);
        if(ok)requests.push_back(request);return ok;
    };}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& outcome,const c::SessionIdentity& authority,const std::string& receipt,bool reconciled){
        if(!finish_ok&&outcome.phase==c::RequestPhase::confirmed)return false;
        return store.finish_gameplay_intent(outcome,authority,lease,receipt,reconciled);
    };}
    ktmcore::session::Send send(){return [&](int command,std::span<const std::uint8_t> body){
        const auto saved=row();check(saved.status==(command==413?"indeterminate":"pending"),"durable original precedes every side effect");
        if(command==160){auto decoded=s::decode_message(*schema,"cs_spr_use_goods",body,{1});check(bool(decoded),"core ordinary item packet");
            const auto* ids=ktmbot::gameplay::quest::wire::get<s::List>(*decoded,2);
            check(b::potion_detail::number(*decoded,1)==id.role_id&&ids&&ids->size()==1,"one actual own item instance");}
        packets.push_back({command,{body.begin(),body.end()}});packet_times.push_back(now);return send_ok;
    };}
    bool tick(std::uint64_t at,std::size_t queued=0){now=at;return quest.tick(cfg,view(),{id,1,queued,4096,1,owns,true,allowed},receiver,*schema,at,start(),finish(),send());}
    void receive(int command,s::Bytes body,std::uint64_t at,const c::SessionIdentity* from=nullptr){
        auto event=receiver.world.receive({command,body},*schema,true);observed_at=at;
        quest.observe(command,event,receiver.world,from?*from:id,at,body);
    }
    void add(I item=100,I count=5,I instance=5001,std::uint64_t at=91){
        auto packet=s::encode_message(*schema,"add_goods_data",{{1,{I(17)}},{2,{instance}},{3,{item}},
            {4,{I(0)}},{5,{count}},{6,{I(1)}},{7,{I(0)}},{8,{I(1)}},{11,{I(instance==5001?3:4)}},{13,{I(-1)}}});
        check(bool(packet),"source-shaped ordinary reward addition");receive(130,*packet,at);
    }
    void bag(std::uint64_t at=110,I count=4,I instance=5001,const c::SessionIdentity* from=nullptr){
        receive(131,s::encode_direct(std::array<std::int32_t,8>{0,3,int(instance),-1,0,int(count),instance==5001?3:4,0}),at,from);
    }
    void health(std::uint64_t at=111,int hp=140,const c::SessionIdentity* from=nullptr){
        auto packet=s::encode_message(*schema,"sprite_life_change_data",{{1,{I(17)}},{2,{I(hp)}},{3,{I(25)}},
            {4,{I(50)}},{5,{I(200)}},{6,{I(100)}},{7,{I(100)}}});check(bool(packet),"raw own166");receive(166,*packet,at,from);
    }
    void buff(int which=100020,int active=1,std::uint64_t at=92,I duration=1800000){
        auto packet=s::encode_message(*schema,"g2_c_sprite_buff",{{1,{I(17)}},{2,{I(which)}},{3,{I(0)}},
            {4,{I(123456)}},{5,{duration}},{6,{I(1)}},{7,{I(active)}}});check(bool(packet),"own live food buff");receive(45015,*packet,at);
    }
    void hit(std::uint64_t at=110){
        auto ack=s::encode_message(*schema,"g2_c_use_skill_result",{{1,{I(19)}}});check(bool(ack),"normal cast ACK");receive(45009,*ack,at);
        auto hit=s::encode_message(*schema,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(10)}},{5,{I(124)}}});
        check(bool(hit),"normal target hit");receive(45014,*hit,at+1);
    }
    void food(){cfg.food_policy=e::FoodPolicy::parse("buff 100020\nitem 128 100020 1 0 15 15 1800000 "+source+"\nmap 35 128\n");
        check(bool(cfg.food_policy),"explicit ordinary food");quest.bind(receiver.world,id,cfg);add(128,2,5002);}
    void loot(){cfg.loot_policy=ktmbot::gameplay::loot::LootPolicy::parse("limit 600 1000 750 4\nfilter 0 0 1 -1 1\nitem 501 0 10 "+source+"\nmap 35 501\n");
        check(bool(cfg.loot_policy),"explicit ordinary loot");quest.bind(receiver.world,id,cfg);
        auto packet=s::encode_message(*schema,"new_goods_pack_data",{{1,{I(17)}},{2,{I(301)}},{3,{I(110)}},
            {4,{I(100)}},{5,{I(501)}},{6,{I(12345)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
        check(bool(packet),"normal ground pack");receive(147,*packet,92);}
    void begin(){add();tick(100);check(!quest.failed()&&requests.size()==1&&packets.size()==1&&packets.front().command==160,"actual parent potion admission");
        const auto saved=row();check(saved.operation=="b1.potion.use"&&saved.status=="pending"&&saved.world==id.world_id&&saved.role==17&&saved.lease==I(id.lease_epoch)&&saved.generation==3,"all original authority persisted");
        check(saved.before.starts_with("task=119;started-ms=100;deadline-ms=3100;reply-ms=3000;item=100;db=5001;count-before=5;"),"exact original Oracle admission wrapper");}
    void confirmed(std::uint64_t at=112){tick(at);check(!quest.failed()&&row().status=="confirmed","real parent confirms only complete potion evidence");
        check(row().receipt.starts_with("server potion task=119;confirmed-ms="+std::to_string(at)+";item=100;")&&row().receipt.find("causal-item-id=0;proof=consumption-and-own-vital-rise;")!=std::string::npos,"actual host time and honest Oracle receipt wrapper");
        check(log.count("combat-potion=QUEUED")==1&&log.count("combat-potion=CONFIRMED")==1&&log.count("main-step=CONFIRMED")==0,"child actual-only potion counts distinct from main quest steps");}
    void unresolved(){check(quest.failed()&&row().status=="indeterminate","uncertain original remains indeterminate");
        const auto count=packets.size();tick(10000);tick(20000);check(packets.size()==count&&requests.size()==1,"failed original never replays");}
};

static void write(const std::filesystem::path& path,const std::string& text){std::ofstream out(path,std::ios::binary);out<<text;check(bool(out),"write isolated fixture");}
static void write_policy_fixture(const std::filesystem::path& path){
    write(path/"SystemTasks.xml",tasks_xml);
    write(path/"policy.txt","750 10000 3000 2000 128 20 5 1\n");
}
// Dữ liệu game thu nhỏ: map 35 và NPC 900, như config server đã nạp.
static std::shared_ptr<const ktmbot::contracts::GameData> fixture_game(){
    auto game=std::make_shared<ktmbot::tests::FakeGameData>();
    game->add_map(35);game->npc_spots.push_back({35,900,{150,100}});
    return game;
}
static std::shared_ptr<const w::QuestResources> load_fixture(const std::filesystem::path& path){
    return w::QuestResources::load(path,fixture_game(),path/"SystemTasks.xml");
}

int main(){
    unsigned cases=0,failures=0;
    auto run=[&](const std::string& name,const std::function<void()>& test){++cases;
        try{test();std::cout<<"case="<<name<<" PASS\n";}catch(const std::exception& error){++failures;std::cerr<<"case="<<name<<" FAIL "<<error.what()<<'\n';}};
    run("default_OFF_unchanged_basic_cast",[]{Driver d(false);d.add();d.tick(100);
        check(d.requests.size()==1&&d.row().operation=="b1.combat.cast"&&d.packets[0].command==45009,"optional potion absent preserves actual cast path");});
    run("no_item_defers_then_observed_reward_allows_potion",[]{Driver d;d.tick(100);check(d.row().operation=="b1.combat.cast","missing owned item does not block hunt");
        d.hit();d.tick(112);d.add(100,5,5001,200);d.tick(5000);check(d.row().operation=="b1.potion.use"&&d.packets.back().command==160,"only actual130 owned reward permits potion");});
    for(int buff:{100020,100021,100022})run("known_buff_defers_combat_"+std::to_string(buff),[&]{Driver d;d.add();d.buff(buff);d.tick(100);
        check(d.row().operation=="b1.combat.cast"&&!d.quest.failed()&&d.log.count("combat-potion=")==0,"known recovery buff does not create 30-minute combat stall or fake use");});
    run("malformed_buff_does_not_authorize_item",[]{Driver d;d.add();d.receiver.world.character.role.set(36,5);d.tick(100);
        check(d.row().operation=="b1.combat.cast"&&d.packets.size()==1,"unproven absence defers item only");});
    run("unreviewed_current_map_defers_item",[]{Driver d;d.add();d.cfg.potion_policy->permissions={{6,100}};d.tick(100);
        check(d.row().operation=="b1.combat.cast","no potion map permission does not expand item policy");});
    run("quest_drop_wildcard_hunt_supported",[]{Driver d;auto xml=tasks_xml;
        xml.replace(xml.find("TargetType=\"1\""),14,"TargetType=\"2\"");
        xml.replace(xml.find("TargetMapCode=\"35\""),18,"TargetMapCode=\"-4\"");
        std::string error;auto tasks=ktmbot::gameplay::quest::Catalog::load(xml,"synthetic-quest-drop",error);
        check(bool(tasks),"source-shaped TargetType2 wildcard task");d.cfg.tasks=std::move(*tasks);d.quest.bind(d.receiver.world,d.id,d.cfg);
        d.begin();d.bag();d.health();d.confirmed();});
    run("completed_hunt_does_not_consume",[]{Driver d;d.progress=8;d.load();d.add();d.tick(100);
        check(d.log.count("combat-potion=")==0&&std::none_of(d.packets.begin(),d.packets.end(),[](const auto& p){return p.command==160;}),"potion is admitted only for selected unfinished hunt");});
    for(bool health_first:{false,true})run(health_first?"health_then_bag":"bag_then_health",[&]{Driver d;d.begin();
        if(health_first){d.health(110);d.bag(111);}else{d.bag();d.health();}d.confirmed();
        d.tick(122);check(d.packets.size()==2&&d.packets.back().command==45009,"combat resumes after durable confirmation");});
    for(bool bag_only:{false,true})run(bag_only?"bag_only_pending":"vitals_only_pending",[&]{Driver d;d.begin();if(bag_only)d.bag();else d.health();d.tick(112);
        check(d.row().status=="pending"&&d.packets.size()==1,"one receipt cannot release parent slot");d.tick(3100);d.unresolved();});
    for(std::uint64_t late:{3100,3101})run("host_deadline_"+std::to_string(late),[&]{Driver d;d.begin();d.bag();d.health();d.tick(late);d.unresolved();});
    run("host_before_deadline",[]{Driver d;d.begin();d.bag(3097);d.health(3098);d.confirmed(3099);});
    for(bool last_bag:{false,true})run(last_bag?"late_bag_arrival":"late_vital_arrival",[&]{Driver d;d.begin();
        if(last_bag){d.health(3099);d.bag(3100);}else{d.bag(3099);d.health(3100);}d.tick(3100);d.unresolved();});
    run("late_poll_even_when_admission_disabled",[]{Driver d;d.begin();d.owns=false;d.allowed=false;d.tick(3100);d.unresolved();});
    run("regressed_host_clock",[]{Driver d;d.begin();d.tick(99);d.unresolved();});
    const std::vector<std::function<void(c::SessionIdentity&)>> changed{
        [](auto& x){x.bot_id="foreign";},[](auto& x){x.world_id="foreign";},[](auto& x){++x.role_id;},
        [](auto& x){++x.lease_epoch;},[](auto& x){++x.connection_generation;}};
    for(unsigned i=0;i<changed.size();++i)run("authority_fence_"+std::to_string(i),[&]{Driver d;d.begin();changed[i](d.id);d.tick(110);d.unresolved();});
    for(unsigned i=0;i<changed.size();++i)run("foreign_receipt_"+std::to_string(i),[&]{Driver d;d.begin();auto foreign=d.id;changed[i](foreign);
        d.bag(110,4,5001,&foreign);d.health(111,140,&foreign);d.tick(112);check(d.row().status=="pending","foreign evidence cannot commit");d.tick(3100);d.unresolved();});
    for(int mutation:{0,1,2,3})run("original_task_context_"+std::to_string(mutation),[&]{Driver d;d.begin();
        if(mutation==0)++d.progress;if(mutation==1)++d.task_db;if(mutation==2)d.task_active=false;if(mutation==3)d.map=6;
        d.load(40,110);d.tick(111);d.unresolved();});
    for(bool remove:{false,true})run(remove?"pending_policy_removed":"pending_policy_changed",[&]{Driver d;d.begin();
        if(remove)d.cfg.potion_policy.reset();else ++d.cfg.potion_policy->reply_ms;d.tick(110);d.unresolved();});
    run("disconnect_no_replay",[]{Driver d;d.begin();d.quest.interrupted(d.finish());d.unresolved();});
    run("failed_send_no_replay",[]{Driver d;d.send_ok=false;d.add();d.tick(100);d.unresolved();});
    run("admission_failure_sends_nothing",[]{Driver d;d.admit=false;d.add();d.tick(100);d.tick(1000);
        check(d.quest.failed()&&d.packets.empty()&&d.rows().empty(),"failed durable admission cannot send");});
    run("confirmation_journal_failure",[]{Driver d;d.begin();d.bag();d.health();d.finish_ok=false;d.tick(112);d.unresolved();});
    run("finite_budget_defers_additional_potion_not_combat",[]{Driver d;d.cfg.potion_policy->max_uses=1;d.begin();d.bag();d.health();d.confirmed();
        d.health(6000,40);d.tick(6001);check(d.packets.size()==2&&d.packets.back().command==45009,"budget exhaustion does not create extra item use or stall combat");});
    run("cast_pending_owns_slot",[]{Driver d(false);d.add();d.tick(100);d.enable();d.quest.bind(d.receiver.world,d.id,d.cfg);d.tick(101);
        check(d.requests.size()==1&&d.row().operation=="b1.combat.cast","potion cannot overlap pending cast");});
    run("movement_pending_owns_slot",[]{Driver d;d.monster(500);d.cfg.movement_policy=w::MovementPolicy{2,5000,20};d.tick(100);d.add(100,5,5001,101);d.tick(102);
        check(d.requests.size()==1&&d.packets[0].command==107&&d.quest.movement_pending(),"potion cannot bypass real pending movement");});
    run("loot_pending_owns_slot",[]{Driver d;d.add();d.loot();d.tick(100);d.tick(110);
        check(d.requests.size()==1&&d.packets[0].command==150,"normal loot admission owns the parent slot before potion");});
    run("potion_pending_blocks_new_loot_and_food",[]{Driver d;d.begin();d.loot();d.food();d.tick(110);
        check(d.requests.size()==1&&d.packets.size()==1&&d.row().operation=="b1.potion.use","pending potion prevents food, loot and combat overlap");});
    run("recovery_pending_owns_slot",[]{Driver d;d.cfg.recovery_policy=m::RecoveryPolicy::parse("limit 2 10000\ntown 35 6 100 100 49 "+source+"\nsit 6 100 100 "+source+"\n");
        check(bool(d.cfg.recovery_policy),"bounded ordinary recovery");d.load(0);d.add();d.tick(100);d.health(110,40);d.tick(111);
        check(d.requests.size()==1&&d.packets[0].command==50011,"pending revival cannot coexist with potion");});
    run("food_pending_owns_slot",[]{Driver d;d.food();d.tick(100);d.add(100,5,5001,101);d.tick(102);
        check(d.requests.size()==1&&d.row().operation=="b4.food.use","pending food cannot coexist with potion");});
    run("potion_then_food_source_click_gap",[]{Driver d;d.food();d.begin();d.bag();d.health();d.confirmed();
        d.tick(200);d.tick(611);check(d.packets.size()==1,"food cannot consume selector or send inside shared 500ms receipt gap");
        d.tick(621);check(d.packets.size()==2&&d.row().operation=="b4.food.use"&&d.packet_times.back()-112>=500,"source item click floor enforced before actual food selection/send");});
    run("food_then_potion_gap_survives_bind",[]{Driver d;d.cfg.potion_policy->items.at(100).item_click_ms=1500;
        d.food();d.tick(100);d.bag(110,1,5002);d.buff(100020,1,111);d.tick(112);
        check(d.row().status=="confirmed"&&d.row().operation=="b4.food.use","food observed before next item");
        d.buff(100020,0,113);d.add(100,5,5001,114);d.load(40,115);d.monster();d.tick(200);d.tick(1101);d.tick(1611);
        check(d.packets.size()==1,"normal bind cannot erase global gate after core's separate 1000ms selector interval");d.tick(1621);
        check(d.packets.size()==2&&d.row().operation=="b1.potion.use","potion begins only after food global gap");});
    run("login_bag_rewrite_closes_item_click",[]{
        // The server drops any item or dialog click for 500 ms after its own post-login bag rewrite.
        for(const auto& [age,used]:{std::pair{161,false},std::pair{499,false},std::pair{500,true}}){
            Driver d;d.add();ktmcore::session::WorldEvent reload;reload.goods.reload=true;
            d.quest.observe(237,reload,d.receiver.world,d.id,1000);d.tick(1000+age);
            const bool sent=!d.packets.empty()&&d.packets.front().command==160;
            check(sent==used,"potion waits out the server's click lock after the bag rewrite");
        }});
    run("login_bag_rewrite_closes_dialog_click",[]{
        for(const auto& [age,rewritten,opened]:{std::tuple{6999,0,true},std::tuple{7000,0,false},std::tuple{11999,0,false},
                std::tuple{12000,0,true},std::tuple{9000,8501,false},std::tuple{9000,8500,true}}){
            Driver d(false);d.progress=8;d.load(200,90,150);
            d.receiver.world.population.residents[77]=std::make_shared<ktmcore::state::Entity>(s::Object{
                {1,{I(77)}},{2,{I(900)}},{5,{I(150)}},{6,{I(100)}}});
            d.allowed=false;d.tick(1000);d.allowed=true;check(d.packets.empty(),"closed gate only starts the login clock");
            if(rewritten){ktmcore::session::WorldEvent reload;reload.goods.reload=true;
                d.quest.observe(237,reload,d.receiver.world,d.id,1000+rewritten);}
            d.tick(1000+age);const bool sent=!d.packets.empty()&&d.packets.front().command==50004;
            check(sent==opened,"NPC click avoids the pending rewrite and the lock it leaves");
        }});
    run("source_gap_not_hardcoded",[]{Driver d;d.cfg.potion_policy->items.at(100).item_click_ms=700;d.food();d.begin();d.bag();d.health();d.confirmed();
        d.tick(700);d.tick(811);check(d.packets.size()==1,"configured source floor above500 retained");d.tick(821);
        check(d.row().operation=="b4.food.use"&&d.packet_times.back()-112>=700,"shared gate derives source rule");});
    for(int variant:{0,1,2,3,4})run("source_policy_loader_"+std::to_string(variant),[&]{Temporary temp;write_policy_fixture(temp.path);
        if(variant==0){auto loaded=load_fixture(temp.path);check(!loaded->potion_policy,"absent file remains off");return;}
        auto text=policy_text();if(variant==3)text.replace(text.find("map 35 100"),10,"map 6 100");
        if(variant==4)text+="item 100 0 100021 0 100 5000 500 "+source+"\n";
        write(temp.path/"combat-potions.txt",text);
        if(variant!=2)write(temp.path/"combat-potions.sha256",w::QuestResources::hash(text)+'\n');
        bool failed=false;try{auto loaded=load_fixture(temp.path);check(variant==1&&loaded->potion_policy&&loaded->potion_policy->items.at(100).source_sha==source,"source-hashed optional policy loads");}
        catch(const std::runtime_error&){failed=true;}check(failed==(variant!=1),"hash/collision/duplicate policy drift fails closed");});
    run("source_policy_hash_mismatch",[]{Temporary temp;write_policy_fixture(temp.path);write(temp.path/"combat-potions.txt",policy_text());
        write(temp.path/"combat-potions.sha256",std::string(64,'b')+'\n');bool failed=false;try{(void)load_fixture(temp.path);}catch(const std::runtime_error&){failed=true;}
        check(failed,"policy bytes must match pinned SHA");});
    for(bool cancelled:{false,true})run(cancelled?"move_cancel_terminal_log_once":"move_nonarrival_terminal_log_once",[&]{Driver d(false);d.monster(500);d.cfg.movement_policy=w::MovementPolicy{2,5000,20};d.tick(100);
        check(d.packets.size()==1&&d.packets[0].command==107,"real parent move admitted");
        const auto at=cancelled?102:d.requests.front().deadline_monotonic_ms-5000;
        if(cancelled)check(d.quest.request_move_cancel(d.view(),101),"ordinary explicit cancellation");
        d.tick(at);check(d.packets.back().command==413,"normal stop substep");check(d.tick(at+1),"actual reload request");
        check(d.quest.movement_disconnected(d.id,at+2,d.finish()),"actual old socket boundary");++d.id.connection_generation;d.load(40,at+3,120);
        check(d.quest.fresh_role_loaded(d.view(),at+4,d.finish()),"fresh actual104 reconciles negative route postcondition");
        const auto expected="main-step=RECONCILED task=119 kind=move result="+std::string(cancelled?"cancel":"nonarrival")+" generation=4 intent="+d.requests.front().intent_id;
        check(d.row().status=="rejected"&&d.log.count(expected)==1&&d.log.count("main-step=REJECTED")==0,"negative postcondition log follows durable terminal once, not server rejection");
        d.tick(at+5);check(d.log.count(expected)==1,"later tick cannot duplicate negative terminal log");});
    std::cout<<"b1-potion-parent="<<(failures?"FAIL":"PASS")<<" cases="<<cases<<" failures="<<failures<<" checks="<<checks<<'\n';
    return failures?1:0;
}
