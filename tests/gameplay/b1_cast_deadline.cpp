#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include "../../src/persistence/store.hpp"
#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace w=ktmbot::worker;
namespace db=ktmbot::persistence;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}

struct TemporaryStore {
    std::filesystem::path directory;
    TemporaryStore(){
        static unsigned sequence=0;
        directory=std::filesystem::temp_directory_path()/("ktmbot-cast-deadline-"+
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+
            std::to_string(++sequence));
        check(std::filesystem::create_directory(directory),"isolated synthetic BotStore directory");
    }
    ~TemporaryStore(){std::filesystem::remove_all(directory);}
    std::string path()const{return (directory/"journal.sqlite").string();}
};

struct JournalRow {
    std::string bot,intent,operation,before,status,receipt,world;
    I role=0,lease=0,generation=0;
};

// The real MainQuest, core Codec and Store callbacks run here. Only the server
// input/clock is synthetic; no GameServer, GameDB or existing BotStore is used.
struct Driver {
    TemporaryStore temporary;
    db::Store store{temporary.path()};
    db::Lease lease;
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    c::SessionIdentity id{"bot","qa",17,0,3};
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    std::vector<c::ProtocolOutcome> committed;
    std::uint64_t deadline=0;

    Driver(){
        store.register_bot({"bot","qa","group","synthetic-account","eco"});
        store.desired("bot","online");check(store.update_role("bot",17),"persist synthetic observed role");
        lease=store.acquire("bot","worker",120000);check(lease.granted,"real Store lease");
        id.lease_epoch=std::uint64_t(lease.epoch);
        std::string error;
        auto tasks=ktmbot::gameplay::quest::Catalog::load(R"(<Tasks>
<Task ID="117" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2201" TargetNum="8" TargetMapCode="35"/>
</Tasks>)","synthetic-deadline",error);
        check(bool(tasks),"synthetic hunt catalog");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=1000;cfg.move_wait_ms=3000;cfg.max_completed=1;
        cfg.grids.emplace(35,std::make_shared<const ktmbot::gameplay::movement::Grid>(
            640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{
            {35,1,2201,200,0},{{150,100}},"synthetic-deadline"});
        s::List active{s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{I(0)}}}}};
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        s::Object role{{1,{I(17)}},{5,{I(5)}},{12,{I(35)}},{13,{I(100)}},{14,{I(100)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(50)}},{19,{I(100)}},{20,{I(50)}},{21,{I(100)}},
            {51,{I(1)}},{26,{std::move(active)}},{28,{std::move(skills)}}};
        auto body=s::encode_message(*schema,"role_data",role);check(bool(body),"role Codec encodes");
        auto decoded=s::decode_message(*schema,"role_data",*body,{1});check(bool(decoded),"role Codec decodes defaults");
        receiver.world.bind(std::move(*decoded));
        receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(101)}},{6,{I(150)}},{7,{I(100)}},{9,{I(134)}},{11,{I(2201)}},{12,{I(2)}}});
        quest.bind(receiver.world,id,cfg);
    }
    std::vector<JournalRow> rows(){
        struct ReadOnly {
            sqlite3* handle=nullptr;
            explicit ReadOnly(const std::string& path){
                check(sqlite3_open_v2(path.c_str(),&handle,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK,
                      "read synthetic persisted journal");
            }
            ~ReadOnly(){sqlite3_close(handle);}
        } connection(temporary.path());
        db::Statement query(connection.handle,
            "SELECT i.bot_id,i.intent_id,i.operation,i.before_state,i.status,i.server_result,"
            "a.world,a.role_id,a.lease_epoch,a.connection_generation FROM intents i "
            "JOIN gameplay_intent_authority a ON i.bot_id=a.bot_id AND i.intent_id=a.intent_id ORDER BY i.rowid");
        std::vector<JournalRow> result;
        int step;
        while((step=query.step())==SQLITE_ROW)
            result.push_back({query.value(0),query.value(1),query.value(2),query.value(3),
                query.value(4),query.value(5),query.value(6),query.number(7),query.number(8),query.number(9)});
        check(step==SQLITE_DONE,"journal SELECT completes");return result;
    }
    JournalRow row(){auto result=rows();check(result.size()==1,"exactly one durable original intent");return result.front();}
    bool tick(std::uint64_t now,std::uint64_t observed_at=0){
        c::CoreStateView view{id,&receiver.world,observed_at?observed_at:now,false};
        c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        return quest.tick(cfg,view,budget,receiver,*schema,now,
            [&](const auto& request,const std::string& before){
                if(!store.start_gameplay_intent(request,lease,before))return false;
                requests.push_back(request);return true;
            },
            [&](const c::ProtocolOutcome& outcome,const c::SessionIdentity& authority,const std::string& receipt,bool reconciled){
                check(!reconciled&&c::same_authority(outcome.request.session,authority),"original full authority reaches journal");
                const bool ok=store.finish_gameplay_intent(outcome,authority,lease,receipt,reconciled);
                if(ok)committed.push_back(outcome);return ok;
            },
            [&](int command,std::span<const std::uint8_t> body){
                check(command==45009&&row().status=="pending","ordinary cast follows durable pending journal");
                packets.push_back({command,{body.begin(),body.end()}});return true;
            });
    }
    void start(){
        tick(100);check(packets.size()==1&&requests.size()==1,"one admitted ordinary cast");
        deadline=requests.front().deadline_monotonic_ms;check(deadline==1100,"configured exact host deadline");
        const auto saved=row();
        check(saved.operation=="b1.combat.cast"&&saved.bot==id.bot_id&&saved.world==id.world_id&&
              saved.role==id.role_id&&saved.lease==I(id.lease_epoch)&&saved.generation==I(id.connection_generation),
              "SQLite preserves all five original authority fields");
        check(saved.intent==requests.front().intent_id&&saved.before.find("actor=101")!=std::string::npos,
              "original target and intent persisted before receipt");
    }
    void observe(int command,const char* layout,s::Object fields,std::uint64_t now,const c::SessionIdentity& source){
        auto body=s::encode_message(*schema,layout,fields);check(bool(body),"server fixture encodes");
        auto event=receiver.world.receive({command,*body},*schema,true);
        quest.observe(command,event,receiver.world,source,now,*body);
    }
    void ack(std::uint64_t now,const c::SessionIdentity& source,I code=19){
        observe(45009,"g2_c_use_skill_result",{{1,{code}}},now,source);
    }
    void ack(std::uint64_t now,I code=19){ack(now,id,code);}
    void hit(std::uint64_t now,const c::SessionIdentity& source){
        observe(45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(10)}},{5,{I(124)}}},now,source);
    }
    void hit(std::uint64_t now){hit(now,id);}
    void expect_indeterminate(){
        check(quest.failed(),"expired or ambiguous cast fails host");
        check(row().status=="indeterminate","expired cast stays durably indeterminate, never confirmed/rejected");
        check(committed.size()==1&&committed.front().phase==c::RequestPhase::indeterminate&&
              !committed.front().server_observed&&!committed.front().postcondition_verified,
              "timeout records uncertainty, not a fabricated server verdict");
        const auto unresolved=store.unresolved_intents(id.bot_id);
        check(unresolved.size()==1&&unresolved.front().first==requests.front().intent_id&&
              unresolved.front().second=="indeterminate","original unresolved intent retained");
        auto next=requests.front();next.intent_id="distinct-after-expiry";
        check(!store.start_gameplay_intent(next,lease,"synthetic proposed next cast"),"unresolved Store state blocks next side effect");
        ack(deadline+1);hit(deadline+2);tick(deadline+1000);
        check(packets.size()==1&&requests.size()==1&&committed.size()==1&&row().status=="indeterminate",
              "late receipts never replay, resolve or replace the failed original");
    }
};

int main(){
    unsigned cases=0,failures=0;
    auto run=[&](const std::string& name,const std::function<void()>& test){
        ++cases;try{test();std::cout<<"case="<<name<<" PASS\n";}
        catch(const std::exception& error){++failures;std::cerr<<"case="<<name<<" FAIL "<<error.what()<<'\n';}
    };
    for(bool hit_first:{false,true})run(hit_first?"before_hit_then_ack":"before_ack_then_hit",[&]{
        Driver d;d.start();
        if(hit_first){d.hit(d.deadline-2);d.ack(d.deadline-1);}else{d.ack(d.deadline-2);d.hit(d.deadline-1);}
        d.tick(d.deadline-1);
        check(!d.quest.failed()&&d.row().status=="confirmed"&&d.committed.size()==1,
              "both receipt orders strictly before deadline confirm actual journal");
        check(d.committed.front().committed_for(d.id)&&d.row().receipt.find("damage=10")!=std::string::npos&&
              d.store.unresolved_intents(d.id.bot_id).empty(),"confirmed result retains authoritative damage and clears pending");
    });
    for(std::uint64_t late:{0,1})for(bool late_ack:{false,true})
        run(std::string(late?"after_":"exact_")+(late_ack?"ack":"hit"),[&]{
            Driver d;d.start();
            if(late_ack){d.hit(d.deadline-1);d.ack(d.deadline+late);}
            else{d.ack(d.deadline-1);d.hit(d.deadline+late);}
            d.tick(d.deadline+late);d.expect_indeterminate();
        });
    for(std::uint64_t late:{0,1})run(late?"late_host_poll":"exact_host_poll",[&]{
        Driver d;d.start();d.ack(110);d.hit(111);
        d.tick(d.deadline+late,111);d.expect_indeterminate(); // frozen observed_at cannot hide late host time
    });
    for(bool missing_ack:{false,true})run(missing_ack?"missing_ack":"missing_hit",[&]{
        Driver d;d.start();if(missing_ack)d.hit(110);else d.ack(110);
        d.tick(d.deadline-1);check(!d.quest.failed()&&d.row().status=="pending","incomplete receipt remains pending before deadline");
        d.tick(d.deadline);d.expect_indeterminate();
    });
    const std::vector<std::function<void(c::SessionIdentity&)>> mutations{
        [](auto& id){id.bot_id="other";},[](auto& id){id.world_id="other";},[](auto& id){++id.role_id;},
        [](auto& id){++id.lease_epoch;},[](auto& id){++id.connection_generation;}};
    for(std::size_t i=0;i<mutations.size();++i)run("foreign_authority_"+std::to_string(i),[&]{
        Driver d;d.start();auto foreign=d.id;mutations[i](foreign);
        d.ack(110,foreign);d.hit(111,foreign);d.tick(112);
        check(d.row().status=="pending"&&d.committed.empty(),"foreign authority cannot supply cast evidence");
        d.tick(d.deadline);d.expect_indeterminate();
    });
    run("duplicate_ack",[]{
        Driver d;d.start();d.ack(110);d.ack(111);d.hit(112);d.tick(113);d.expect_indeterminate();
    });
    run("timely_terminal_denial",[]{
        Driver d;d.start();d.ack(d.deadline-1,2);d.tick(d.deadline-1);
        check(d.row().status=="rejected"&&d.committed.size()==1&&
              d.committed.front().phase==c::RequestPhase::rejected&&d.packets.size()==1,
              "reviewed denial before deadline remains a terminal rejected intent");
    });
    for(std::uint64_t late:{0,1})run(late?"after_denial":"exact_denial",[&]{
        Driver d;d.start();d.ack(d.deadline+late,2);d.tick(d.deadline+late);d.expect_indeterminate();
    });
    run("lost_connection",[]{
        Driver d;d.start();
        d.quest.interrupted([&](const c::ProtocolOutcome& outcome,const c::SessionIdentity& authority,const std::string& receipt,bool reconciled){
            const bool ok=d.store.finish_gameplay_intent(outcome,authority,d.lease,receipt,reconciled);
            if(ok)d.committed.push_back(outcome);return ok;
        });
        d.expect_indeterminate();
    });
    std::cout<<"b1-cast-deadline="<<(failures?"FAIL":"PASS")<<" cases="<<cases<<" failures="<<failures
             <<" checks="<<checks<<" (synthetic core Codec/MainQuest/SQLite; no live server)\n";
    return failures?1:0;
}
