#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include "../../src/persistence/store.hpp"
#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace m=ktmbot::gameplay::movement;
namespace w=ktmbot::worker;
namespace db=ktmbot::persistence;
namespace g=ktmcore::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}

// Isolated observations exercise the production MainQuest, core Codec, Grid
// and durable SQLite admission. No running character or server is modified.
struct Driver {
    struct Row {std::string bot,intent,operation,status,world;I role,lease,generation;};
    std::filesystem::path directory;
    std::unique_ptr<db::Store> store;
    db::Lease lease;
    c::SessionIdentity id{"hunt-route","qa",17,0,3};
    std::optional<c::SessionIdentity> budget_authority;
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    bool admit=true,send_ok=true,resync=false;
    std::vector<c::ProtocolRequest> requests;
    std::vector<s::Frame> packets;

    Driver(){
        static unsigned serial=0;
        directory=std::filesystem::temp_directory_path()/("ktmbot-hunt-route-"+
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial));
        check(std::filesystem::create_directory(directory),"isolated journal directory");
        store=std::make_unique<db::Store>((directory/"journal.sqlite").string());
        store->register_bot({id.bot_id,id.world_id,"group","synthetic-account","eco"});
        store->desired(id.bot_id,"online");check(store->update_role(id.bot_id,id.role_id),"fixture role persists");
        lease=store->acquire(id.bot_id,"unit-worker",120000);check(lease.granted,"actual Store lease");id.lease_epoch=lease.epoch;
        std::string error;auto tasks=ktmbot::gameplay::quest::Catalog::load(R"(<Tasks>
<Task ID="118" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2202" TargetNum="8" TargetMapCode="35"/>
</Tasks>)","synthetic-hunt-route",error);
        check(bool(tasks),"fixture hunt catalog");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=1000;cfg.move_wait_ms=15000;cfg.max_completed=1;
        cfg.limits={128,2,5};cfg.search_limit=2000;
        cfg.movement_policy=w::MovementPolicy{2,5000,20};
        cfg.hunts.emplace(std::pair{35,2202},w::QuestResources::HuntResource{
            {35,1,2202,140,0},{{240,100},{100,400}},"synthetic-reviewed-spawn-fixture"});
        wall(31);load();
    }
    ~Driver(){store.reset();std::filesystem::remove_all(directory);}
    void wall(int height){
        std::vector<std::uint8_t> cells(32*32,1);
        for(int y=0;y<height;++y)cells[10*32+y]=0;
        cfg.grids[35]=std::make_shared<const m::Grid>(640,640,std::move(cells));
    }
    void spawns(std::vector<g::Position> points){cfg.hunts.at({35,2202}).spawns=std::move(points);}
    void load(){
        s::List tasks{s::Value{s::Object{{1,{I(33)}},{2,{I(118)}},{3,{I(0)}}}}};
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        s::Object role{{1,{I(id.role_id)}},{5,{I(6)}},{12,{I(35)}},{13,{I(100)}},{14,{I(100)}},
            {16,{I(100)}},{17,{I(200)}},{18,{I(50)}},{19,{I(100)}},{20,{I(50)}},{21,{I(100)}},
            {26,{std::move(tasks)}},{28,{std::move(skills)}},{50,{I(12)}},{51,{I(1)}}};
        auto raw=s::encode_message(*schema,"role_data",role);check(bool(raw),"actual role104 encoder");
        auto parsed=s::decode_message(*schema,"role_data",*raw,{1});check(bool(parsed),"actual role104 decoder/defaults");
        receiver.world.bind(std::move(*parsed));receiver.context.active=true;quest.bind(receiver.world,id,cfg);
    }
    void monster(int code,g::Position point){
        auto raw=s::encode_message(*schema,"monster_data",{{1,{I(101)}},{6,{I(point.x)}},{7,{I(point.y)}},
            {9,{I(134)}},{11,{I(code)}},{12,{I(2)}},{17,{I(0)}}});check(bool(raw),"actual monster encoder");
        auto parsed=s::decode_message(*schema,"monster_data",*raw,{1});check(bool(parsed),"actual monster decoder");
        receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(std::move(*parsed));
    }
    c::CoreStateView view(std::uint64_t now){return {id,&receiver.world,now,resync};}
    c::WorkerBudget budget(){return {budget_authority.value_or(id),1,0,4096,1,true,true,true};}
    std::vector<Row> rows(){
        struct ReadOnly {sqlite3* handle=nullptr;explicit ReadOnly(const std::filesystem::path& p){
            check(sqlite3_open_v2(p.c_str(),&handle,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK,"independent read-only journal");}
            ~ReadOnly(){sqlite3_close(handle);}} sql(directory/"journal.sqlite");
        db::Statement query(sql.handle,"SELECT i.bot_id,i.intent_id,i.operation,i.status,a.world,a.role_id,a.lease_epoch,a.connection_generation "
            "FROM intents i JOIN gameplay_intent_authority a ON i.bot_id=a.bot_id AND i.intent_id=a.intent_id ORDER BY i.rowid");
        std::vector<Row> result;int step;
        while((step=query.step())==SQLITE_ROW)result.push_back({query.value(0),query.value(1),query.value(2),query.value(3),
            query.value(4),query.number(5),query.number(6),query.number(7)});
        check(step==SQLITE_DONE,"journal SELECT completes");return result;
    }
    void tick(std::uint64_t now){
        quest.tick(cfg,view(now),budget(),receiver,*schema,now,
            [&](const c::ProtocolRequest& request,const std::string& before){
                if(!admit||!store->start_gameplay_intent(request,lease,before))return false;
                requests.push_back(request);return true;
            },[&](const c::ProtocolOutcome& result,const c::SessionIdentity& authority,const std::string& receipt,bool reconciled){
                return store->finish_gameplay_intent(result,authority,lease,receipt,reconciled);
            },[&](int command,std::span<const std::uint8_t> body){
                const auto saved=rows();check(saved.size()==1&&saved.front().status=="pending","one committed intent precedes dispatch");
                const auto& row=saved.front();check(row.bot==id.bot_id&&row.world==id.world_id&&row.role==id.role_id&&
                    row.lease==I(id.lease_epoch)&&row.generation==I(id.connection_generation)&&row.intent==requests.front().intent_id,
                    "packet bound to all five original authority fields");
                packets.push_back({command,{body.begin(),body.end()}});return send_ok;
            });
    }
    void none(){check(packets.empty()&&requests.empty()&&rows().empty(),"no packet, admitted intent or durable side effect");}
    void seek(){tick(100);none();tick(1090);none();tick(1100);}
    void move(g::Position target){
        const auto saved=rows();check(packets.size()==1&&packets[0].command==107&&saved.size()==1&&
            saved.front().operation=="b1.move","only one selected movement reaches journal and wire");
        auto raw=s::decode_message(*schema,"sprite_move_data",packets[0].body,{1});check(bool(raw),"ordinary C107 decodes");
        ktmcore::state::Entity row(*raw);auto nodes=g::Motion::decode_nodes(row.text(6),false);
        check(row.number(1)==id.role_id&&row.number(4)==I(target.x)&&row.number(5)==I(target.y),"own route reaches selected reviewed anchor");
        check(nodes.size()>=2&&nodes.front().x==100&&nodes.front().y==100&&
            nodes.back().x==target.x&&nodes.back().y==target.y,"exact observed origin and source target encoded");
        for(std::size_t i=1;i<nodes.size();++i)check(cfg.grids.at(35)->clear(nodes[i-1],nodes[i]),"every emitted segment remains collision-valid");
        check(receiver.world.character.role.number(13)==100&&receiver.world.character.role.number(14)==100,
              "planning does not predict or mutate authoritative position");
        tick(1110);check(packets.size()==1&&requests.size()==1,"pending selected route is neither replayed nor accompanied by cast");
    }
};

int main(){
    unsigned cases=0,failures=0;
    auto run=[&](const std::string& name,const std::function<void()>& body){++cases;
        try{body();std::cout<<"case="<<name<<" PASS\n";}
        catch(const std::exception& e){++failures;std::cerr<<"case="<<name<<" FAIL "<<e.what()<<'\n';}};
    for(bool policy:{false,true})run(policy?"closest_unroutable_policy":"closest_unroutable_legacy",[&]{
        Driver d;if(!policy)d.cfg.movement_policy.reset();
        check(d.cfg.grids.at(35)->walkable({240,100}),"nearest anchor itself is walkable");
        check(!d.cfg.grids.at(35)->journey({100,100},{240,100},2000).path,"nearest walkable anchor has no legal route");
        check(bool(d.cfg.grids.at(35)->journey({100,100},{100,400},2000).path),"later source anchor has a legal route");
        d.seek();d.move({100,400});
    });
    run("source_order_does_not_override_nearest_valid",[]{Driver d;d.wall(0);
        d.spawns({{100,400},{100,300},{100,500}});d.seek();d.move({100,300});});
    run("nearest_route_exceeds_wait_budget",[]{Driver d;d.wall(21);d.cfg.move_wait_ms=7000;
        d.spawns({{380,100},{100,400}});
        const auto route=d.cfg.grids.at(35)->journey({100,100},{380,100},2000);check(bool(route.path),"nearest route exists");
        double distance=0;for(std::size_t i=1;i<route.path->size();++i)distance+=((*route.path)[i]-(*route.path)[i-1]).length();
        check(!m::route_wait_ms(distance,12,d.cfg.move_wait_ms),"nearest detour exceeds configured duration");
        d.seek();d.move({100,400});
    });
    run("all_unroutable_no_admission",[]{Driver d;d.spawns({{240,100},{400,300}});d.seek();d.none();d.tick(2100);d.none();});
    run("all_over_duration_no_admission",[]{Driver d;d.wall(0);d.cfg.move_wait_ms=2000;
        d.spawns({{100,300},{100,400}});d.seek();d.none();d.tick(2100);d.none();});
    run("source_anchor_cannot_become_actor",[]{Driver d;d.wall(0);d.spawns({{150,100}});d.seek();d.move({150,100});});
    run("foreign_template_cannot_become_actor",[]{Driver d;d.wall(0);d.spawns({{150,100}});
        d.monster(2201,{150,100});d.seek();d.move({150,100});});
    run("observed_matching_actor_precedes_anchor_search",[]{Driver d;d.wall(0);d.monster(2202,{150,100});d.tick(100);
        check(d.packets.size()==1&&d.packets[0].command==45009&&d.rows().front().operation=="b1.combat.cast","only real matching visible actor admits a cast");
        auto parsed=s::decode_message(*d.schema,"c2_g_use_skill",d.packets[0].body,{1});check(bool(parsed),"ordinary cast decodes");
        ktmcore::state::Entity cast(*parsed);check(cast.number(1)==1&&cast.number(3)==101,"observed actor identity, not template/anchor, is encoded");
    });
    run("unreachable_observed_actor_does_not_switch_to_spawn",[]{Driver d;d.monster(2202,{400,100});d.tick(100);d.none();d.tick(1100);d.none();});
    for(int field=0;field<5;++field)run("authority_mismatch_"+std::to_string(field),[&]{
        Driver d;auto foreign=d.id;
        if(field==0)foreign.bot_id="other";if(field==1)foreign.world_id="other";if(field==2)++foreign.role_id;
        if(field==3)++foreign.lease_epoch;if(field==4)++foreign.connection_generation;
        d.budget_authority=foreign;d.seek();d.none();
    });
    run("resynchronizing_state_does_not_admit",[]{Driver d;d.resync=true;d.seek();d.none();});
    run("selected_route_journal_refusal",[]{Driver d;d.admit=false;d.seek();d.none();check(d.quest.failed(),"journal refusal stops parent");});
    run("selected_route_send_failure_is_not_replayed",[]{Driver d;d.send_ok=false;d.seek();
        check(d.packets.size()==1&&d.requests.size()==1&&d.rows().front().status=="indeterminate","send loss preserves original unresolved intent");
        d.tick(2100);check(d.packets.size()==1&&d.requests.size()==1,"no fallback or replay after an admitted send loss");
    });
    std::cout<<"b1-hunt-route-selection="<<(failures?"FAIL":"PASS")<<" cases="<<cases<<" failures="<<failures<<" checks="<<checks
        <<" (synthetic MainQuest/core Codec/Grid/SQLite; not live task or monster proof)\n";
    return failures?1:0;
}
