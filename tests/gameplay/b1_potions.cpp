#include "../../src/gameplay/survival/potion_session.hpp"
#include "../../src/gameplay/quest/observed.hpp"
#include "../../src/session/gameplay_catalog.hpp"
#include "../../src/persistence/store.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace b=ktmbot::gameplay::survival;
namespace w=ktmbot::gameplay::survival;
namespace db=ktmbot::persistence;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}
static std::string policy_text(bool mana=false){
    return "config 100 60 "+std::string(mana?"111 50":"0 0")+" 4 3000\n"
        "buff 100020\nbuff 100021\nbuff 100022\nitem 100 0 100021 0 100 5000 500 "+std::string(64,'a')+
        "\nmap 35 100\n"+(mana?"item 111 1 100022 0 100 5000 500 "+std::string(64,'a')+"\nmap 35 111\n":"");
}
static s::Object bag_row(I db=5001,I item=100,I count=3){
    return {{1,{db}},{2,{item}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{count}},{10,{I(1)}},{11,{I(3)}}};
}
struct TemporaryStore {
    std::filesystem::path directory;
    TemporaryStore(){static unsigned serial=0;directory=std::filesystem::temp_directory_path()/("ktmbot-potion-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial));
        check(std::filesystem::create_directory(directory),"isolated temporary journal");}
    ~TemporaryStore(){std::filesystem::remove_all(directory);}
    std::string path()const{return (directory/"journal.sqlite").string();}
};
struct Row {std::string bot,intent,operation,before,status,receipt,world;I role=0,lease=0,generation=0;};

// The real core Codec/World and real temporary Store are used. Server packets
// and clock are synthetic; there is no backend or existing database access.
struct Driver {
    TemporaryStore temporary;
    db::Store store{temporary.path()};
    db::Lease lease;
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    b::PotionPolicy policy;
    w::PotionSession session;
    c::SessionIdentity id{"potion-bot","qa-potion",17,0,3};
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    std::vector<c::ProtocolOutcome> outcomes;
    std::uint64_t sequence=0,deadline=0;
    bool admission=true,send_ok=true,finish_ok=true,resync=false,allowed=true,mutate_admission=false;
    explicit Driver(bool mana=false){
        auto parsed=b::PotionPolicy::parse(policy_text(mana));check(bool(parsed),"explicit synthetic potion policy parses");policy=*parsed;
        store.register_bot({id.bot_id,id.world_id,"group","synthetic-account","eco"});store.desired(id.bot_id,"online");
        check(store.update_role(id.bot_id,17),"observed synthetic role persisted");lease=store.acquire(id.bot_id,"worker",120000);
        check(lease.granted,"real temporary Store lease");id.lease_epoch=std::uint64_t(lease.epoch);
        s::Object role{{1,{I(17)}},{5,{I(6)}},{12,{I(35)}},{13,{I(100)}},{14,{I(100)}},
            {16,{I(40)}},{17,{I(200)}},{18,{I(25)}},{19,{I(100)}},{20,{I(50)}},{21,{I(100)}},
            {27,{s::List{s::Value{bag_row()},s::Value{bag_row(5002,111,2)}}}}};
        auto body=s::encode_message(*schema,"role_data",role);check(bool(body),"real Codec role encoding");
        auto decoded=s::decode_message(*schema,"role_data",*body,{1});check(bool(decoded),"real Codec role decoding");
        receiver.world.bind(std::move(*decoded));
    }
    c::CoreStateView view(std::uint64_t now=100)const{return {id,&receiver.world,now,resync};}
    c::WorkerBudget budget()const{return {id,1,0,4096,1,true,true,allowed};}
    std::vector<Row> rows(){
        struct Reader {sqlite3* ptr=nullptr;explicit Reader(const std::string& path){
            check(sqlite3_open_v2(path.c_str(),&ptr,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK,"read synthetic journal");}
            ~Reader(){sqlite3_close(ptr);}} reader(temporary.path());
        db::Statement query(reader.ptr,"SELECT i.bot_id,i.intent_id,i.operation,i.before_state,i.status,i.server_result,"
            "a.world,a.role_id,a.lease_epoch,a.connection_generation FROM intents i JOIN gameplay_intent_authority a "
            "ON i.bot_id=a.bot_id AND i.intent_id=a.intent_id ORDER BY i.rowid");
        std::vector<Row> out;int step;
        while((step=query.step())==SQLITE_ROW)out.push_back({query.value(0),query.value(1),query.value(2),query.value(3),
            query.value(4),query.value(5),query.value(6),query.number(7),query.number(8),query.number(9)});
        check(step==SQLITE_DONE,"journal rows complete");return out;
    }
    Row row(){auto all=rows();check(all.size()==1,"one original durable potion intent");return all.front();}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& out,const c::SessionIdentity& authority,const std::string& text,bool reconcile){
        check(!reconcile&&c::same_authority(out.request.session,authority),"full original authority, no reconciliation shortcut");
        if(!finish_ok&&out.phase==c::RequestPhase::confirmed)return false;
        bool ok=store.finish_gameplay_intent(out,authority,lease,text,reconcile);if(ok)outcomes.push_back(out);return ok;
    };}
    w::PotionSession::Tick tick(std::uint64_t now,std::uint64_t observed=0){
        return session.tick(policy,view(observed?observed:now),budget(),*schema,now,sequence,
            [&](const c::ProtocolRequest& request,const std::string& before){
                if(!admission||!store.start_gameplay_intent(request,lease,before))return false;
                requests.push_back(request);if(mutate_admission)receiver.world.character.role.set(16,39);return true;},
            finish(),[&](int cmd,std::span<const std::uint8_t> body){
                auto saved=rows();check(!saved.empty()&&saved.back().status=="pending","durable intent before every send");
                check(cmd==160,"only ordinary use packet");auto data=s::decode_message(*schema,"cs_spr_use_goods",body,{1});
                check(data&&b::potion_detail::number(*data,1)==id.role_id,"core packet owns current role");
                const auto* ids=ktmbot::gameplay::quest::wire::get<s::List>(*data,2);
                check(ids&&ids->size()==1,"one observed item instance per intent");
                packets.push_back({cmd,{body.begin(),body.end()}});return send_ok;},receiver);
    }
    // Server trả lời ba ping liên tiếp: chắc chắn đã đi qua lệnh trước (survival/server_passed.hpp).
    void server_passes(){for(int i=0;i<3;++i){receiver.pulse.timing.received(613,0);session.server_tick(receiver);}}
    void start(){auto result=tick(100);check(result.admitted&&requests.size()==1&&packets.size()==1,"one potion durably admitted and sent");
        deadline=requests.front().deadline_monotonic_ms;check(deadline==3100,"explicit exact potion deadline");
        auto saved=row();check(saved.bot==id.bot_id&&saved.world==id.world_id&&saved.role==id.role_id&&
            saved.lease==I(id.lease_epoch)&&saved.generation==I(id.connection_generation)&&saved.operation=="b1.potion.use",
            "all five authority fields and operation persisted");}
    void receive(int cmd,s::Bytes bytes,std::uint64_t now,const c::SessionIdentity& from){
        auto event=receiver.world.receive({cmd,bytes},*schema,true);session.observe(cmd,event,receiver.world,from,now,bytes);
    }
    void bag(std::uint64_t now=110,I count=2,I db=5001,int site=0,int index=3,const c::SessionIdentity* from=nullptr){
        receive(131,s::encode_direct(std::array<std::int32_t,8>{0,3,int(db),-1,site,int(count),index,0}),now,from?*from:id);
    }
    void health(std::uint64_t now=111,I hp=140,I mp=25,I role=17,I max_hp=200,I max_mp=100,const c::SessionIdentity* from=nullptr){
        auto body=s::encode_message(*schema,"sprite_life_change_data",{{1,{role}},{2,{hp}},{3,{mp}},{4,{I(50)}},
            {5,{max_hp}},{6,{max_mp}},{7,{I(100)}}});check(bool(body),"source-shaped vital receipt encodes");
        receive(166,*body,now,from?*from:id);
    }
    void set_buffs(I buff){
        std::erase_if(receiver.world.character.role.fields,[](const auto& f){return f.first==36;});
        receiver.world.character.role.fields.emplace_back(36,s::Value{s::List{s::Value{s::Object{
            {1,{buff}},{2,{I(1)}},{3,{I(5000)}},{4,{I(1)}}}}}});
    }
    // KiemTheMobile#283: tới hạn thì đối chiếu với túi của server, không dừng. used: túi có cho thấy bình đã mất một không.
    void expire(bool used,std::uint64_t late=0,std::uint64_t observed=0){tick(deadline+late,observed);
        expect_reconciled(used?c::RequestPhase::confirmed:c::RequestPhase::rejected);
        check(row().receipt.find("why=no server reply before deadline")!=std::string::npos&&packets.size()==1,"receipt names the timeout");}
    void expect_reconciled(c::RequestPhase phase){
        check(!session.failed()&&!session.active(),"reconciled potion leaves session usable");
        check(row().status==(phase==c::RequestPhase::confirmed?"confirmed":"rejected"),"journal closed from server bag");
        check(outcomes.size()==1&&outcomes.front().phase==phase&&outcomes.front().server_observed&&
              outcomes.front().postcondition_verified,"one outcome verified by authoritative bag");
        check(row().receipt.find("potion-reconciled=bag")!=std::string::npos,"receipt names bag reconciliation");
    }
    void expect_unresolved(){
        check(!session.failed()&&row().status=="indeterminate"&&packets.size()==1,"unexplained bag: closed as unknown, session usable, no second use");
        check(outcomes.size()==1&&outcomes.front().phase==c::RequestPhase::indeterminate&&!outcomes.front().server_observed,"no fabricated effect");
        check(row().receipt.find("conflicting potion inventory receipt (")!=std::string::npos,"journal names the difference");
    }
    void expect_indeterminate(){
        check(session.failed()&&row().status=="indeterminate","uncertain original stays durably indeterminate");
        check(outcomes.size()==1&&outcomes.front().phase==c::RequestPhase::indeterminate&&
            !outcomes.front().server_observed&&!outcomes.front().postcondition_verified,"no fabricated successful effect");
        auto next=requests.front();next.intent_id="new-attempt-after-unresolved";
        check(!store.start_gameplay_intent(next,lease,"not admitted"),"unresolved original blocks subsequent side effect");
        bag(deadline+1);health(deadline+2);tick(deadline+10000);
        check(packets.size()==1&&requests.size()==1&&outcomes.size()==1&&row().status=="indeterminate","no replay or late replacement");
    }
    void confirmed(){
        check(!session.failed()&&!session.active()&&row().status=="confirmed"&&outcomes.size()==1,
            "actual durable confirmation requires both receipts");
        check(outcomes.front().committed_for(id)&&row().receipt.find("causal-item-id=0")!=std::string::npos&&
            row().receipt.find("own-vital-rise=1")!=std::string::npos,"honest recovery scope and full authority");
    }
};

int main(int argc,char** argv){
    if(argc==2){
        std::ifstream input(argv[1]);std::string text((std::istreambuf_iterator<char>(input)),{});
        auto policy=b::PotionPolicy::parse(text);
        if(!input.eof()&&input.fail())return 2;
        if(!policy){std::cerr<<"potion-policy=FAIL\n";return 1;}
        std::cout<<"potion-policy=PASS items="<<policy->items.size()<<" source="<<policy->items.begin()->second.source_sha<<'\n';return 0;
    }
    if(argc!=1)return 2;
    unsigned cases=0,failures=0;
    auto run=[&](const std::string& name,const std::function<void()>& test){++cases;
        try{test();std::cout<<"case="<<name<<" PASS\n";}
        catch(const std::exception& error){++failures;std::cerr<<"case="<<name<<" FAIL "<<error.what()<<'\n';}};
    for(bool first:{false,true})run(first?"own_health_then_bag":"bag_then_own_health",[&]{
        Driver d;d.start();if(first){d.health(110);d.bag(111);}else{d.bag();d.health();}
        check(d.tick(112).confirmed,"same-generation timely proof confirms");d.confirmed();
    });
    run("MP_core_selection_and_observed_recovery_unit_only",[]{
        Driver d(true);d.receiver.world.character.role.set(16,200);d.start();
        check(d.row().before.find("item=111;")!=std::string::npos,"core selects configured MP potion only when HP not due");
        d.bag(110,1,5002);d.health(111,200,75);d.tick(112);d.confirmed();
    });
    run("both_resources_one_durable_item",[]{Driver d(true);d.start();
        check(d.row().before.find("item=100;")!=std::string::npos,"core order serialized into one HP intent");});
    run("last_instance_removed",[]{Driver d;check(d.receiver.world.goods.storage.replace(0,{bag_row(5001,100,1)}),"single instance");
        d.start();d.bag(110,0);d.health();d.tick(112);d.confirmed();});
    for(bool bag:{false,true})run(bag?"bag_only":"vitals_only",[&]{Driver d;d.start();if(bag)d.bag();else d.health();
        d.tick(112);check(d.row().status=="pending","one independent receipt cannot confirm");d.expire(bag);});
    run("snapshots_are_not_receipts",[]{Driver d;d.start();
        check(d.receiver.world.goods.storage.replace(0,{bag_row(5001,100,2)}),"mutated snapshot fixture");
        d.receiver.world.character.role.set(16,140);d.tick(112);check(d.row().status=="pending","snapshot delta alone not proof");d.expire(true);});
    run("wrong_vital_does_not_confirm",[]{Driver d;d.start();d.bag();d.health(111,40,75);d.tick(112);d.expire(true);});
    run("no_vital_increase_does_not_confirm",[]{Driver d;d.start();d.bag();d.health(111,40,25);d.tick(112);d.expire(true);});
    run("foreign_role_health",[]{Driver d;d.start();d.bag();d.health(111,140,25,18);d.tick(112);d.expire(true);});
    const std::vector<std::function<void(c::SessionIdentity&)>> mutations{
        [](auto& v){v.bot_id="other";},[](auto& v){v.world_id="other";},[](auto& v){++v.role_id;},
        [](auto& v){++v.lease_epoch;},[](auto& v){++v.connection_generation;}};
    for(unsigned n=0;n<mutations.size();++n)run("foreign_authority_"+std::to_string(n),[&]{
        Driver d;d.start();auto other=d.id;mutations[n](other);d.bag(110,2,5001,0,3,&other);d.health(111,140,25,17,200,100,&other);
        d.tick(112);check(d.row().status=="pending","foreign authority cannot supply receipts");d.expire(true);});
    for(bool bag:{false,true})for(std::uint64_t late:{0,1})run(std::string(late?"after_":"exact_")+(bag?"bag_deadline":"health_deadline"),[&]{
        Driver d;d.start();if(bag){d.health(d.deadline-1);d.bag(d.deadline+late);}else{d.bag(d.deadline-1);d.health(d.deadline+late);}
        d.expire(true,late);});
    for(std::uint64_t late:{0,1})run(late?"late_host_poll":"exact_host_poll",[&]{Driver d;d.start();d.bag();d.health();
        d.expire(true,late,111);});
    run("stale_arrival",[]{Driver d;d.start();d.bag(99);d.health();d.tick(112);d.expect_indeterminate();});
    run("stale_view_cannot_confirm",[]{Driver d;d.start();d.bag();d.health();d.tick(112,100);
        check(d.row().status=="pending","view older than receipt not fresh proof");d.tick(113);d.confirmed();});
    // KiemTheMobile#462: biên nhận túi lệch với món đang nhớ thì đóng theo túi server, không dừng, không uống lần hai.
    run("duplicate_bag_is_read_from_bag",[]{Driver d;d.start();d.bag(110);d.bag(111);d.health(112);d.tick(113);d.expect_reconciled(c::RequestPhase::confirmed);});
    run("duplicate_health_is_not_another_use",[]{Driver d;d.start();d.bag();d.health(111);d.health(112);d.tick(113);d.confirmed();
        check(d.session.uses()==1&&d.packets.size()==1,"health refresh cannot admit another action");});
    for(int bad=0;bad<4;++bad)run("conflicting_instance_"+std::to_string(bad),[&]{Driver d;d.start();
        if(bad==0)d.bag(110,1);if(bad==1)d.bag(110,2,5001,1);if(bad==2)d.bag(110,2,5001,0,8);
        if(bad==3)d.bag(110,2,5001);if(bad==3)d.bag(111,1,5001);
        d.health(112);d.tick(113);
        if(bad==2){d.expect_reconciled(c::RequestPhase::confirmed);check(d.row().receipt.find("index=3>8")!=std::string::npos,"chỉ đổi ô: đã uống, ghi chỗ lệch");return;}
        check(d.row().status=="pending","chưa giải thích được: chờ tới hạn");d.tick(d.deadline);d.expect_unresolved();});
    run("foreign_instance_does_not_confirm",[]{Driver d;d.start();d.bag(110,1,5002);d.health();d.tick(112);d.expire(false);});
    for(int bad=0;bad<4;++bad)run("context_change_"+std::to_string(bad),[&]{Driver d;d.start();
        if(bad==0)d.receiver.world.character.role.set(12,6);if(bad==1)d.receiver.world.character.role.set(5,7);
        d.bag();if(bad==2)d.health(111,140,25,17,201,100);else if(bad==3)d.health(111,0);else d.health();
        d.tick(112);d.expect_reconciled(c::RequestPhase::confirmed);});
    // Đổi trạng thái là chuyện thường khi chơi: đóng ý định theo túi server, không dừng (ca 175 ngày 24/12/2026).
    run("context_change_bag_unchanged",[]{Driver d;d.start();d.receiver.world.character.role.set(5,7);d.health();
        check(!d.tick(112).confirmed&&!d.session.failed()&&d.row().status=="pending","bag unchanged: wait for deadline");
        d.tick(d.deadline);d.expect_reconciled(c::RequestPhase::rejected);});
    run("inventory_reload",[]{Driver d;d.start();ktmcore::session::WorldEvent event;event.goods.reload=true;
        d.session.observe(237,event,d.receiver.world,d.id,110,{});d.tick(111);
        check(!d.session.failed()&&d.row().status=="pending","reload with bag unchanged: wait for deadline");
        d.tick(d.deadline);d.expect_reconciled(c::RequestPhase::rejected);});
    run("inventory_reload_consumed",[]{Driver d;d.start();ktmcore::session::WorldEvent event;event.goods.reload=true;
        check(d.receiver.world.goods.storage.replace(0,{bag_row(5001,100,2)}),"server rewrote bag");
        d.session.observe(237,event,d.receiver.world,d.id,110,{});d.tick(111);d.expect_reconciled(c::RequestPhase::confirmed);});
    run("reconnect_never_replays",[]{Driver d;d.start();++d.id.connection_generation;d.tick(110);d.expect_indeterminate();});
    run("lost_connection",[]{Driver d;d.start();d.session.interrupted(d.finish());d.expect_indeterminate();});
    run("send_failure",[]{Driver d;d.send_ok=false;d.start();d.expect_indeterminate();});
    run("admission_failure_no_packet",[]{Driver d;d.admission=false;d.tick(100);
        check(d.session.failed()&&d.rows().empty()&&d.packets.empty(),"failed durable admission prevents send");});
    run("baseline_changes_during_admission",[]{Driver d;d.mutate_admission=true;d.tick(100);
        check(d.packets.empty()&&d.row().status=="indeterminate","changed baseline after journal cannot dispatch");});
    run("journal_confirmation_failure",[]{Driver d;d.start();d.finish_ok=false;d.bag();d.health();d.tick(112);d.expect_indeterminate();});
    for(I buff:{100020,100021,100022})run("known_recovery_buff_"+std::to_string(buff),[&]{Driver d;d.set_buffs(buff);d.tick(1000000);
        check(d.rows().empty()&&d.packets.empty(),"known food/potion buff not expired from local time guess");});
    run("new_food_buff_during_pending",[]{Driver d;d.start();auto data=s::encode_message(*d.schema,"g2_c_sprite_buff",{
        {1,{I(17)}},{2,{I(100020)}},{4,{I(1000)}},{5,{I(1800000)}},{6,{I(1)}},{7,{I(1)}}});
        check(bool(data),"food buff source-shaped packet");d.receive(45015,*data,110,d.id);d.tick(111);d.expect_indeterminate();});
    // Food buff 100020 level 1 heals 15 HP per tick. An HP potion is still proven by
    // one own 166 rising more than that, without waiting for the food to expire.
    auto fed=[](Driver& d){d.policy.food_growth[100020]={{0,15},{30,30}};d.set_buffs(100020);};
    run("food_buff_allows_hp_potion",[&]{Driver d;fed(d);d.start();d.bag();d.health(111,70);d.tick(112);d.confirmed();
        check(d.row().receipt.find("proof=consumption-and-tick-above-food;food-margin=15")!=std::string::npos,"food-aware proof recorded");});
    run("food_tick_alone_is_not_proof",[&]{Driver d;fed(d);d.start();d.bag();d.health(111,55);d.tick(112);d.expire(true);});
    run("food_near_full_hp_ends_at_maximum",[&]{Driver d;fed(d);d.start();d.bag();d.health(111,190);d.health(112,200);d.tick(113);d.confirmed();});
    run("food_full_hp_without_a_big_tick",[&]{Driver d;fed(d);d.policy.thresholds[0]=99;d.receiver.world.character.role.set(16,I(192));d.start();
        d.bag();d.health(111,200);d.tick(112);d.confirmed();
        check(d.row().receipt.find("proof=consumption-and-full-under-food;food-margin=15")!=std::string::npos,"full-HP proof recorded");});
    run("food_full_hp_still_needs_the_bag",[&]{Driver d;fed(d);d.start();d.health(111,200);d.tick(112);d.expire(false);});
    run("food_ticks_then_potion_tick",[&]{Driver d;fed(d);d.start();d.bag();d.health(111,55);d.health(112,70);d.health(113,140);d.tick(114);d.confirmed();});
    run("food_buff_expiring_during_potion",[&]{Driver d;fed(d);d.start();auto off=s::encode_message(*d.schema,"g2_c_sprite_buff",{
        {1,{I(17)}},{2,{I(100020)}},{4,{I(1000)}},{5,{I(1800000)}},{6,{I(1)}},{7,{I(0)}}});check(bool(off),"buff end packet");
        d.receive(45015,*off,110,d.id);std::erase_if(d.receiver.world.character.role.fields,[](const auto& f){return f.first==36;});
        d.receiver.world.character.role.fields.emplace_back(36,s::Value{s::List{}});
        d.bag(111);d.health(112,70);d.tick(113);d.confirmed();});
    run("food_reapplied_during_potion",[&]{Driver d;fed(d);d.start();auto on=s::encode_message(*d.schema,"g2_c_sprite_buff",{
        {1,{I(17)}},{2,{I(100020)}},{4,{I(1000)}},{5,{I(1800000)}},{6,{I(1)}},{7,{I(1)}}});check(bool(on),"buff packet");
        d.receive(45015,*on,110,d.id);d.tick(111);d.expect_indeterminate();});
    run("food_above_role_level_not_eligible",[]{Driver d;d.policy.food_growth[100020]={{30,30}};d.set_buffs(100020);d.tick(100);
        check(d.packets.empty()&&d.rows().empty(),"no food the role can eat explains the buff: block");});
    run("potion_buff_still_blocks_under_food_policy",[]{Driver d;d.policy.food_growth[100020]={{0,15}};d.set_buffs(100021);d.tick(100);
        check(d.packets.empty()&&d.rows().empty(),"active potion buff never stacks");});
    run("food_margin_at_or_above_potion_tick_blocks",[]{Driver d;d.policy.food_growth[100020]={{0,100}};d.set_buffs(100020);d.tick(100);
        check(d.packets.empty()&&d.rows().empty(),"potion tick must exceed food tick to be provable");});
    // KiemTheMobile#308: đang no vẫn uống bình nội lực, chứng minh bằng một nhịp hồi vượt mức thức ăn; đòn đánh tiêu nội lực trong lúc chờ.
    auto thirsty=[&](Driver& d){fed(d);d.policy.mana_growth[100020]={{0,15},{30,30}};d.receiver.world.character.role.set(16,200);};
    run("food_buff_allows_mana_potion",[&]{Driver d(true);thirsty(d);d.start();
        check(d.row().before.find("item=111;")!=std::string::npos,"mana potion under food");
        d.bag(110,1,5002);d.health(111,200,60);d.tick(112);d.confirmed();
        check(d.row().receipt.find("resource=1;")!=std::string::npos&&
              d.row().receipt.find("proof=consumption-and-tick-above-food;food-margin=15")!=std::string::npos,"mana proof recorded");});
    run("food_tick_alone_is_not_mana_proof",[&]{Driver d(true);thirsty(d);d.start();d.bag(110,1,5002);d.health(111,200,40);d.tick(112);
        check(d.row().status=="pending","food tick alone");d.expire(true);});
    run("mana_rise_still_needs_the_bag",[&]{Driver d(true);thirsty(d);d.start();d.health(111,200,60);d.tick(112);d.expire(false);});
    for(bool food:{true,false})run(food?"mana_spent_while_fed":"mana_spent_without_food",[&]{Driver d(true);thirsty(d);
        if(!food)std::erase_if(d.receiver.world.character.role.fields,[](const auto& f){return f.first==36;}),
            d.receiver.world.character.role.fields.emplace_back(36,s::Value{s::List{}});
        d.start();d.bag(110,1,5002);d.health(111,200,0);d.tick(112);check(d.row().status=="pending","hit spent mana");
        d.health(113,200,20);d.tick(114);d.confirmed();});   // 20 còn thấp hơn 25 lúc uống nhưng nhịp hồi vượt 15
    run("mana_spent_faster_than_restored_closes_by_bag",[&]{Driver d(true);thirsty(d);d.policy.reply_ms=15000;d.tick(100);
        d.bag(110,1,5002);d.health(4000,200,10);d.tick(4001);check(d.row().status=="pending","potion buff still running");
        d.health(5100,200,5);d.tick(5101);d.expect_reconciled(c::RequestPhase::confirmed);});
    run("mana_silent_server_then_use_again",[&]{Driver d(true);thirsty(d);d.start();d.expire(false);d.server_passes();d.tick(d.deadline+1);
        check(d.packets.size()==2&&d.rows().back().before.find("item=111;")!=std::string::npos,"dropped mana potion used again");});
    run("health_then_mana_without_waiting",[&]{Driver d(true);thirsty(d);d.receiver.world.character.role.set(16,40);d.start();
        d.bag();d.health(111,110,30);d.tick(112);check(d.rows().back().status=="confirmed","HP first");
        d.tick(1100);check(d.packets.size()==2&&d.rows().back().before.find("item=111;")!=std::string::npos,"mana while HP buff runs");
        d.bag(1110,1,5002);d.health(1111,115,80);d.tick(1112);check(d.rows().back().status=="confirmed","mana confirmed");
        d.tick(5611);check(d.packets.size()==2,"HP buff gap kept");d.tick(5612);
        check(d.packets.size()==3&&d.rows().back().before.find("item=100;")!=std::string::npos,"HP again while mana buff runs");});
    run("potion_buff_blocks_only_its_resource",[&]{Driver d(true);thirsty(d);d.policy.food_growth[100021]={{0,100}};d.policy.mana_growth[100021]={{0,0}};
        d.receiver.world.character.role.set(16,40);d.set_buffs(100021);d.start();
        check(d.row().before.find("item=111;")!=std::string::npos,"HP buff leaves mana potion usable");});
    run("missing_typed_vitals",[]{Driver d;std::erase_if(d.receiver.world.character.role.fields,[](const auto& p){return p.first==17;});
        d.tick(100);check(d.packets.empty()&&d.rows().empty(),"missing max HP is not guessed");});
    run("malformed_buff_snapshot",[]{Driver d;std::erase_if(d.receiver.world.character.role.fields,[](const auto& p){return p.first==36;});
        d.tick(100);check(d.packets.empty(),"missing decoded buff field fails closed");});
    run("dead_no_potion",[]{Driver d;d.receiver.world.character.role.set(16,0);d.tick(100);check(d.packets.empty(),"dead role uses no potion");});
    run("above_threshold",[]{Driver d;d.receiver.world.character.role.set(16,122);d.tick(100);check(d.packets.empty(),"core percentage policy suppresses unnecessary use");});
    run("missing_owned_potion",[]{Driver d;check(d.receiver.world.goods.storage.replace(0,{bag_row(5002,111,2)}),"no HP item");
        d.tick(100);check(d.packets.empty()&&!d.session.failed(),"catalog item is not fabricated inventory");});
    run("policy_and_budget_denied",[]{Driver d;d.allowed=false;d.tick(100);check(d.packets.empty(),"worker policy gates admission");});
    run("pending_deadline_even_without_dispatch_budget",[]{Driver d;d.start();d.allowed=false;d.expire(false);});
    run("silent_server_then_use_again",[]{Driver d;d.start();d.expire(false);d.tick(d.deadline+1);
        check(d.packets.size()==1,"server may still run the first use: no second potion");d.server_passes();d.tick(d.deadline+1);
        check(d.packets.size()==2&&d.rows().back().status=="pending","dropped potion is used again under a new intent");
        d.tick(d.requests.back().deadline_monotonic_ms);const auto second=d.requests.back().deadline_monotonic_ms;
        d.server_passes();d.tick(second);d.tick(second+2999);check(d.packets.size()==2,"second miss waits one more reply window");
        d.tick(second+3000);check(d.packets.size()==3&&!d.session.failed(),"then tries again");});
    run("unreadable_bag_at_deadline_does_not_stop",[]{Driver d;d.start();
        check(d.receiver.world.goods.storage.replace(0,{bag_row(5001,100,1)}),"two potions gone");
        d.tick(d.deadline);check(!d.session.failed()&&!d.session.active()&&d.row().status=="indeterminate","left for the brain to reconcile (judge_live)");});
    run("source_duration_and_lifetime_budget",[]{Driver d;d.policy.max_uses=1;d.start();d.bag();d.health(111,60);d.tick(112);d.confirmed();
        check(d.session.next_allowed_at()==5612,"full source duration plus source click gap after receipt");
        d.tick(5611);d.tick(5612);check(d.packets.size()==1&&d.rows().size()==1,"duration gate and explicit lifetime budget prevent another use");});
    run("valid_second_use_after_gap",[]{Driver d;d.start();d.bag();d.health(111,60);d.tick(112);d.confirmed();
        d.tick(5611);check(d.packets.size()==1,"no early hidden buff overwrite");d.tick(5612);
        check(d.packets.size()==2&&d.rows().size()==2&&d.rows().back().status=="pending","distinct legitimate later potion uses new durable intent");});
    run("policy_validation",[]{
        for(const auto& value:std::vector<std::string>{"",policy_text()+"buff 100020\n",policy_text()+"map 35 100\n",
            policy_text()+"unknown 1\n","config 100 100 0 0 1 1000\n",policy_text()+"config 100 60 0 0 1 3000\n"})
            check(!b::PotionPolicy::parse(value),"partial/duplicate policy rejected");
        Driver d;d.policy.items.at(100).resource=1;d.tick(100);check(d.packets.empty(),"misclassified resource policy blocked");
    });
    std::cout<<"b1-potions="<<(failures?"FAIL":"PASS")<<" cases="<<cases<<" failures="<<failures<<" checks="<<checks<<'\n';
    return failures?1:0;
}
