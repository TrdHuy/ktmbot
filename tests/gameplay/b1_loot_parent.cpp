#include <tuple>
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
        directory=std::filesystem::temp_directory_path()/("ktmbot-loot-parent-"+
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
</Tasks>)","synthetic-loot-parent",error);
        check(bool(tasks),"synthetic hunt catalog");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=1000;cfg.move_wait_ms=3000;cfg.max_completed=1;
        cfg.grids.emplace(35,std::make_shared<const ktmbot::gameplay::movement::Grid>(
            640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{
            {35,1,2201,200,0},{{150,100}},"synthetic-loot-parent"});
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
    bool tick(std::uint64_t now,std::uint64_t observed_at=0,bool owns=true){
        c::CoreStateView view{id,&receiver.world,observed_at?observed_at:now,false};
        c::WorkerBudget budget{id,1,0,4096,1,owns,true,true};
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
                check((command==150||command==45009)&&row().status=="pending","ordinary action follows durable pending journal");
                packets.push_back({command,{body.begin(),body.end()}});return true;
            });
    }
    void enable(){
        auto policy=ktmbot::gameplay::loot::LootPolicy::parse("limit 600 1000 750 4\nfilter 0 0 1 -1 1\nitem 501 0 10 "+std::string(64,'a')+"\nmap 35 501\n");
        check(bool(policy),"explicit source-shaped loot policy");cfg.loot_policy=*policy;
        receiver.context.active=true;receiver.world.character.role.set(25,100);
        quest.bind(receiver.world,id,cfg);
        check(receiver.world.items.contains(501),"parent installs loot item before real147 decoder");
    }
    void receive(int command,s::Bytes body,std::uint64_t now){
        auto event=receiver.world.receive({command,body},*schema,true);
        quest.observe(command,event,receiver.world,id,now,body);
    }
    void pack(){
        auto raw=s::encode_message(*schema,"new_goods_pack_data",{{1,{I(17)}},{2,{I(301)}},{3,{I(110)}},
            {4,{I(100)}},{5,{I(501)}},{6,{I(12345)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
        check(bool(raw),"pack147 encodes through real core schema");receive(147,*raw,900);
    }
    void receipts(std::uint64_t now){
        auto raw=s::encode_message(*schema,"add_goods_data",{{1,{I(17)}},{2,{I(6001)}},{3,{I(501)}},
            {4,{I(0)}},{5,{I(1)}},{6,{I(0)}},{7,{I(0)}},{8,{I(1)}},
            {9,{std::string("1900-01-01 12$00$00")}},{10,{I(100)}},{11,{I(4)}},
            {12,{s::Object{}}},{13,{I(-1)}},{14,{std::string{}}},{15,{I(0)}}});
        check(bool(raw),"bag130 encodes through real core schema");receive(130,*raw,now);
        const std::string removed="301:17",echo="17:501";
        receive(148,{removed.begin(),removed.end()},now+1);
        receive(150,{echo.begin(),echo.end()},now+2);
    }
    void start_loot(){
        enable();pack();tick(1000);
        check(packets.size()==1&&packets.front().command==150&&requests.size()==1,"parent selects loot before next cast");
        auto r=row();check(r.operation=="b1.loot.take"&&r.status=="pending","actual journal owns pickup slot");
        check(r.before.find("task=117;started-ms=1000;deadline-ms=2000;reply-ms=1000;")==0,
              "original monotonic deadline and task persisted with lower source context");
        check(r.before.find("loot-source="+std::string(64,'a'))!=std::string::npos,"source hash persists");
    }
};
int main(){
    try{
        {
            Driver d;d.start_loot();d.tick(1100);
            check(d.packets.size()==1&&d.row().status=="pending","pending pickup blocks hunt and duplicate sends");
            d.receipts(1200);d.tick(1203);
            check(!d.quest.failed()&&d.row().status=="confirmed","parent forwards full typed proof into SQLite");
            check(d.row().receipt.find("server ground-loot ")==0&&d.store.unresolved_intents("bot").empty(),
                  "ground-loot result clears exactly its original intent");
        }
        for(bool gate:{false,true}){
            Driver d;d.start_loot();d.receipts(1997);d.tick(2000,0,gate);
            check(d.quest.failed()&&d.row().status=="indeterminate","host deadline processed even with scheduling gate closed");
            d.tick(3000);check(d.packets.size()==1&&d.rows().size()==1,"late proof never admits cast or replay");
        }
        {
            Driver d;d.start_loot();d.receipts(2000);d.tick(2003);
            check(d.quest.failed()&&d.row().status=="indeterminate","late incoming receipts cannot confirm through parent");
        }
        for(const auto& [age,rewritten,loots]:{std::tuple{6999,false,true},{7000,false,false},{11999,false,false},
                                              {12000,false,true},{9000,true,true}}){
            // The post-login bag rewrite (237) has no place inside a pickup proof.
            Driver d;d.enable();const bool owns=false;
            d.tick(1000,0,owns);check(d.packets.empty(),"closed gate only starts the login clock");
            if(rewritten){ktmcore::session::WorldEvent reload;reload.goods.reload=true;d.quest.observe(237,reload,d.receiver.world,d.id,5000);}
            d.pack();d.tick(1000+age);
            check(d.packets.size()==1&&(d.packets.front().command==150)==loots,"pickup avoids only the pending bag rewrite window");
        }
        {
            Driver d;d.tick(1000);
            check(d.packets.size()==1&&d.packets.front().command==45009,"absent loot policy preserves ordinary hunt path");
        }
        {
            Driver d;d.start_loot();
            d.quest.interrupted([&](const auto& outcome,const auto& authority,const auto& receipt,bool reconciled){
                return d.store.finish_gameplay_intent(outcome,authority,d.lease,receipt,reconciled);});
            check(d.quest.failed()&&d.row().status=="indeterminate","parent disconnect persists original pickup uncertainty");
            d.id.connection_generation++;d.quest.bind(d.receiver.world,d.id,d.cfg);d.tick(1300);
            check(d.packets.size()==1&&d.rows().size()==1,"fresh bind cannot clear unresolved pickup");
        }
        std::cout<<"b1-loot-parent=PASS checks="<<checks<<" (real MainQuest/core Codec/temp SQLite; synthetic server input)\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"b1-loot-parent=FAIL "<<e.what()<<" checks="<<checks<<'\n';return 1;}
}
