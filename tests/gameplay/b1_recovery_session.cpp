#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace w=ktmbot::worker;
namespace m=ktmbot::gameplay::movement;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}

struct Driver {
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    std::vector<std::string> before,receipts;
    unsigned indeterminate=0;
    bool admit=true,send_ok=true;
    std::uint64_t observed_at=0; // zero uses test tick time; nonzero models production's last packet time
    Driver(bool enabled=true){
        std::string error;
        auto tasks=ktmbot::gameplay::quest::Catalog::load(R"(<Tasks><Task ID="117" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2201" TargetNum="8" TargetMapCode="35"/></Tasks>)","synthetic-recovery-unit",error);
        check(bool(tasks),"load synthetic task");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=3000;cfg.move_wait_ms=10000;cfg.max_completed=1;
        cfg.limits={64,20,10};cfg.search_limit=2000;
        for(int map:{6,35})cfg.grids.emplace(map,std::make_shared<const m::Grid>(640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{{35,1,2201,200,0},{{150,100}},"synthetic-unit"});
        cfg.gates.push_back(m::MapGate{6,1,{7,"ordinary",{130,100},35,0,{150,100},60},{100,100}});
        const std::string source(64,'a');
        if(enabled)cfg.recovery_policy=m::RecoveryPolicy::parse("limit 2 10000\ntown 35 6 100 100 49 "+source+
            "\ntown 6 6 100 100 49 "+source+"\nsit 6 100 100 "+source+"\n");
        check(!enabled||cfg.recovery_policy.has_value(),"explicit recovery policy parses");
        bind(35,0,150);
    }
    void bind(int map,int hp,int x=100){
        s::List tasks{s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{I(3)}}}}};
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        auto fields=s::Object{{1,{I(id.role_id)}},{5,{I(5)}},{7,{I(0)}},{9,{I(1500)}},{10,{I(0)}},
            {12,{I(map)}},{13,{I(x)}},{14,{I(100)}},{15,{I(2)}},{16,{I(hp)}},{17,{I(100)}},
            {18,{I(20)}},{19,{I(100)}},{20,{I(20)}},{21,{I(100)}},{41,{I(1348)}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(tasks)}},{28,{std::move(skills)}}};
        // Exercise the Codec's real default-zero fields rather than only a
        // hand-built World (PKMode0 and silver0 are omitted on the wire).
        auto packet=s::encode_message(*schema,"role_data",fields);check(bool(packet),"role snapshot encodes");
        auto decoded=s::decode_message(*schema,"role_data",*packet,{1});check(bool(decoded),"role snapshot decodes");
        receiver.world.bind(std::move(*decoded));quest.bind(receiver.world,id,cfg);
    }
    c::CoreStateView view(std::uint64_t now){return {id,&receiver.world,observed_at?observed_at:now,false};}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& out,const c::SessionIdentity& authority,const std::string& text,bool reconciled){
        if(out.phase==c::RequestPhase::confirmed){
            check(!reconciled&&c::same_authority(out.request.session,authority),"recovery confirms within original authority");
            receipts.push_back(text);
        }else if(out.phase==c::RequestPhase::indeterminate)++indeterminate;
        return true;
    };}
    bool tick(std::uint64_t now){
        c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        return quest.tick(cfg,view(now),budget,receiver,*schema,now,
            [&](const auto& request,const std::string& text){if(admit){requests.push_back(request);before.push_back(text);}return admit;},finish(),
            [&](int command,std::span<const std::uint8_t> body){packets.push_back({command,{body.begin(),body.end()}});return send_ok;});
    }
    void observe(int command,const char* layout,s::Object fields,std::uint64_t now){
        auto body=s::encode_message(*schema,layout,fields);check(bool(body),"source-shaped server packet encodes");
        auto event=receiver.world.receive({command,*body},*schema,true);
        quest.observe(command,event,receiver.world,id,now,*body);
    }
    void revival(std::uint64_t now=110){
        observe(119,"monster_realive_data",{{1,{I(17)}},{2,{I(100)}},{3,{I(100)}},{4,{I(2)}},{5,{I(1)}},{6,{I(20)}},{7,{I(20)}},{8,{I(20)}}},now);
    }
    void notice(std::uint64_t now=115,std::string text="17:6:100:100:2:0",bool raw=true){
        const s::Bytes body{text.begin(),text.end()};
        auto event=receiver.world.receive({162,body},*schema,true);
        quest.observe(162,event,receiver.world,id,now,raw?std::span<const std::uint8_t>{body}:std::span<const std::uint8_t>{});
    }
    void map_reply(std::uint64_t now=120){
        observe(123,"scmap_change",{{1,{I(17)}},{3,{I(6)}},{4,{I(100)}},{5,{I(100)}},{6,{I(2)}},{7,{I(-1)}}},now);
    }
    void transfer(std::uint64_t now=120){
        const auto size=packets.size(),intent_count=requests.size();
        notice(now-5);tick(now-4);
        check(packets.size()==size+1&&packets.back().command==123&&requests.size()==intent_count,
              "source forced-map request is a single follow-up inside the original revival intent");
        auto row=s::decode_message(*schema,"scmap_change",packets.back().body);
        check(row&&ktmcore::state::Entity(*row).number(2)==-1,"forced response uses core gate-minus-one packet");
        map_reply(now);
    }
    void posture(std::uint64_t now=150){
        observe(50007,"g2_c_sprite_change_action",{{1,{I(17)}},{2,{I(2)}},{3,{I(100)}},{4,{I(100)}},{5,{I(8)}}},now);
    }
    void health(int hp,std::uint64_t now,int actor=17){
        observe(166,"sprite_life_change_data",{{1,{I(actor)}},{2,{I(hp)}},{3,{I(20)}},{4,{I(20)}},{5,{I(100)}},{6,{I(100)}},{7,{I(100)}}},now);
    }
    bool enter(std::uint64_t now=125){return quest.region_entered(view(now),finish(),now);}
};

static void complete_cycle(){
    Driver d;d.tick(100);
    check(d.packets.size()==1&&d.packets[0].command==50011,"dead role queues ordinary revival once");
    auto request=s::decode_message(*d.schema,"c2_g_client_revive",d.packets[0].body);
    check(request&&ktmcore::state::Entity(*request).number(1)==1,"only free town method1");
    check(d.requests[0].capability_id=="b1.revive.town"&&!d.quest.scene_pulse_allowed(),"durable revival owns action slot");
    d.tick(101);check(d.packets.size()==1&&d.receipts.empty(),"sending does not prove revival or allow replay");
    d.revival();d.tick(111);check(d.receipts.empty()&&!d.quest.region_entry(),"own119 alone insufficient cross-map");
    d.transfer();check(d.quest.region_entry()&&d.quest.region_entry()->second==6,"123 delegates destination handshake");
    check(d.enter()&&d.receipts.size()==1&&!d.quest.failed(),"host authoritative entry completes revival");
    check(d.receipts[0].find("own-revive=1;forced-notice=1;forced-request=1;map-transfer=1;region-entered=1")!=std::string::npos,"journal carries complete source-shaped revival chain");
    check(d.before[0].find("quest-state-sha=")!=std::string::npos&&d.receipts[0].find("bag-sha=")!=std::string::npos,"journal preserves state context digests");
    ++d.id.connection_generation;d.bind(6,20);d.tick(140);
    check(d.packets.size()==3&&d.packets.back().command==50008,"fresh town role sits before returning to hunt");
    auto sit=s::decode_message(*d.schema,"c2_g_sprite_change_action",d.packets.back().body);
    check(sit&&ktmcore::state::Entity(*sit).number(4)==8,"normal sitting action8");
    d.posture();d.health(100,155,18);d.tick(156);
    check(d.receipts.size()==1,"foreign health cannot prove own recovery");
    d.health(60,160);d.tick(161);check(d.receipts.size()==1&&d.packets.size()==3,"below target stays seated with no repeated request");
    d.health(100,180);d.tick(181);
    check(d.receipts.size()==2&&!d.quest.failed(),"posture and own authoritative target HP confirm sitting");
    d.tick(200);check(d.packets.size()==4&&d.packets.back().command==123,"resume ordinary reviewed gate route after confirmed rest");
}

static void lifecycle_failures(){
    Driver disabled(false);disabled.tick(100);check(disabled.packets.empty(),"recovery opt-in defaults off");
    Driver denied;denied.admit=false;denied.tick(100);
    check(denied.quest.failed()&&denied.packets.empty()&&denied.requests.empty(),"failed admission sends no revival");
    Driver send;send.send_ok=false;send.tick(100);send.tick(200);
    check(send.quest.failed()&&send.indeterminate==1&&send.packets.size()==1,"ambiguous send not retried");
    Driver interrupted;interrupted.tick(100);interrupted.quest.interrupted(interrupted.finish());interrupted.tick(200);
    check(interrupted.quest.failed()&&interrupted.indeterminate==1&&interrupted.packets.size()==1,"disconnect never replays revival");
    Driver stale;stale.tick(100);++stale.id.connection_generation;stale.bind(6,20);stale.tick(150);
    check(stale.quest.failed()&&stale.receipts.empty()&&stale.indeterminate==1&&stale.packets.size()==1,"new alive snapshot cannot confirm original unresolved revival");
    Driver timeout;timeout.tick(100);timeout.tick(3100);timeout.tick(3200);
    check(timeout.quest.failed()&&timeout.indeterminate==1&&timeout.packets.size()==1,"no-receipt timeout stays indeterminate");
    Driver late;late.bind(6,0);late.tick(100);late.revival();late.observed_at=110;late.tick(3100);
    check(late.quest.failed()&&late.receipts.empty()&&late.indeterminate==1,"old packet timestamp cannot bypass late host confirmation deadline");
    Driver late_entry;late_entry.tick(100);late_entry.revival();late_entry.transfer();late_entry.observed_at=125;
    check(!late_entry.enter(3100)&&late_entry.quest.failed()&&late_entry.indeterminate==1,"late region hook uses actual host clock instead of last packet clock");
    Driver money;money.tick(100);money.revival();money.transfer();money.receiver.world.character.role.set(41,1349);
    check(!money.enter()&&money.quest.failed()&&money.receipts.empty()&&money.indeterminate==1,"unexpected monetary change cannot pass free recovery context");
    Driver progress;progress.tick(100);progress.revival();progress.transfer();
    const std::string update="33:117:4:0:0";
    auto change=progress.receiver.world.receive({139,{update.begin(),update.end()}},*progress.schema,true);
    progress.quest.observe(139,change,progress.receiver.world,progress.id,123);
    check(!progress.enter()&&progress.quest.failed()&&progress.receipts.empty()&&progress.indeterminate==1,
          "changed active task progress cannot pass recovery checkpoint");
    Driver missing;missing.bind(6,20);missing.tick(100);missing.posture(110);missing.tick(10100);
    check(missing.quest.failed()&&missing.receipts.empty()&&missing.packets.size()==1,"posture plus elapsed time is not HP proof");
    Driver one;one.cfg.recovery_policy->max_revives=1;one.tick(100);one.revival();one.transfer();check(one.enter(),"first revival within budget");
    ++one.id.connection_generation;one.bind(35,0,150);one.tick(200);
    check(one.packets.size()==2,"configured revival budget persists across fresh binds");
    // Bot behavior: revival switch and a rolling one-hour limit, applied live.
    Driver off;c::Behavior no_revive;no_revive.revive=false;off.quest.set_behavior(no_revive);off.tick(100);
    check(off.packets.empty()&&!off.quest.failed(),"revival disabled by behavior sends nothing");
    c::Behavior on;off.quest.set_behavior(on);off.tick(200);
    check(off.packets.size()==1,"re-enabling revival applies at the next decision");
    Driver hourly;c::Behavior once;once.revive_per_hour=1;hourly.quest.set_behavior(once);hourly.tick(100);hourly.revival();hourly.transfer();
    check(hourly.enter(),"first revival inside the hourly limit");
    ++hourly.id.connection_generation;hourly.bind(35,0,150);hourly.tick(200);
    check(hourly.packets.size()==2,"second death in the same hour waits for the rolling window");
    hourly.tick(100+3600000);
    check(hourly.packets.size()==3,"revival resumes once the oldest one leaves the hour");
    Driver same;same.bind(6,0);same.tick(100);same.revival();
    check(same.tick(111)&&same.receipts.size()==1&&!same.quest.region_entry(),"same-map119 proves revival then requests fresh role without fake portal");
    Driver pending;pending.bind(35,100);pending.receiver.world.population.monsters[901]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{I(901)}},{6,{I(150)}},{7,{I(100)}},{9,{I(50)}},{11,{I(2201)}},{12,{I(2)}}});
    pending.tick(100);check(pending.packets.size()==1&&pending.packets[0].command==45009,"ordinary hunt has pending cast");
    pending.health(0,110);pending.tick(120);pending.tick(3100);
    check(pending.quest.failed()&&pending.indeterminate==1&&pending.packets.size()==1,"death cannot discard unresolved cast to start revival");
}

static void forced_map_failures(){
    Driver missing;missing.tick(100);missing.revival();missing.map_reply();missing.tick(121);
    check(missing.quest.failed()&&missing.indeterminate==1&&missing.packets.size()==1,
          "S123 cannot skip server162 and its one outgoing123 response");
    Driver once;once.tick(100);once.revival();once.notice();once.tick(116);once.tick(117);
    check(once.packets.size()==2&&once.requests.size()==1&&!once.quest.failed(),"repeated host ticks never repeat forced-map reply or journal admission");
    once.notice(118);once.tick(119);
    check(once.quest.failed()&&once.indeterminate==1&&once.packets.size()==2,"duplicate forced notice cannot replay transition");
    Driver send;send.tick(100);send.revival();send.notice();send.send_ok=false;send.tick(116);send.tick(117);
    check(send.quest.failed()&&send.indeterminate==1&&send.packets.size()==2,"ambiguous follow-up send remains one indeterminate intent");
    Driver stale;stale.tick(100);stale.revival();stale.notice();++stale.id.connection_generation;stale.bind(6,20);stale.tick(116);
    check(stale.quest.failed()&&stale.indeterminate==1&&stale.packets.size()==1,"notice cannot be consumed after generation changes");
    Driver late;late.tick(100);late.revival();late.notice();late.observed_at=115;late.tick(3100);
    check(late.quest.failed()&&late.indeterminate==1&&late.packets.size()==1,"actual late host clock blocks unsent forced response");
    Driver raw;raw.tick(100);raw.revival();raw.notice(115,"17:6:100:100:2:0",false);raw.tick(116);
    check(raw.quest.failed()&&raw.packets.size()==1,"typed event without original source notice cannot authorize reply");
    for(const char* notice:{"17:6:101:100:2:0","17:6:100:100:2:1"}){
        Driver bad;bad.tick(100);bad.revival();bad.notice(115,notice);bad.tick(116);
        check(bad.quest.failed()&&bad.packets.size()==1,"wrong destination or restore flag cannot trigger forced response");
    }
    Driver early;early.tick(100);early.notice();early.tick(116);
    check(early.quest.failed()&&early.packets.size()==1,"forced notice requires original own revival first");
    Driver disabled(false);disabled.notice();disabled.tick(100);
    check(disabled.packets.empty(),"unadmitted server notice never grants generic forced-map authority");
}

static void entry_settle_tests(){
    Driver waiting;waiting.cfg.recovery_policy->sit_entry_settle_ms=1000;waiting.bind(6,20);
    waiting.tick(100);
    check(waiting.packets.empty()&&waiting.requests.empty(),"entry settle precedes any sit admission or packet");
    check(waiting.quest.scene_pulse_allowed(),"entry waiting keeps ordinary scene pulses available");
    waiting.tick(1090);
    check(waiting.packets.empty()&&waiting.requests.empty(),"low-HP entry wait blocks unrelated gameplay too");
    waiting.tick(1100);
    check(waiting.requests.size()==1&&waiting.packets.size()==1&&waiting.packets[0].command==50008,
          "configured settle boundary admits exactly one ordinary sit");
    check(waiting.requests[0].deadline_monotonic_ms==11100,
          "sitting deadline starts at actual admission, not entry wait");
    waiting.health(100,1110);waiting.tick(1120);
    check(waiting.receipts.empty()&&waiting.packets.size()==1,
          "full HP after settle does not substitute for mandatory own posture receipt");
    waiting.tick(11100);waiting.tick(11200);
    check(waiting.quest.failed()&&waiting.indeterminate==1&&waiting.receipts.empty()&&waiting.packets.size()==1,
          "missing posture still times out once without retransmission");

    Driver proof;proof.cfg.recovery_policy->sit_entry_settle_ms=1000;proof.bind(6,20);
    proof.tick(100);proof.tick(1100);proof.health(100,1110);proof.posture(1120);proof.tick(1130);
    check(proof.receipts.size()==1&&!proof.quest.failed()&&proof.packets.size()==1,
          "real own health before posture confirms after the one settled request");

    Driver fresh;fresh.cfg.recovery_policy->sit_entry_settle_ms=1000;fresh.bind(6,20);fresh.tick(100);
    fresh.bind(6,20);fresh.tick(500);fresh.tick(1100);
    check(fresh.requests.empty(),"fresh role bind resets entry wait even with identical session and position");
    fresh.tick(1500);check(fresh.requests.size()==1,"newly bound role gets its full configured entry wait");
    for(int changed=0;changed<5;++changed){
        Driver authority;authority.cfg.recovery_policy->sit_entry_settle_ms=1000;authority.bind(6,20);authority.tick(100);
        if(changed==0)authority.id.bot_id="other-bot";
        if(changed==1)authority.id.world_id="other-world";
        if(changed==2)++authority.id.role_id;
        if(changed==3)++authority.id.lease_epoch;
        if(changed==4)++authority.id.connection_generation;
        authority.bind(6,20);authority.tick(500);authority.tick(1100);
        check(authority.requests.empty(),"entry wait is not inherited across any authority component");
        authority.tick(1500);
        check(authority.requests.size()==1&&c::same_authority(authority.requests[0].session,authority.id),
              "settled request journals the complete current authority");
    }
    Driver moved;moved.cfg.recovery_policy->sit_entry_settle_ms=1000;moved.bind(6,20);moved.tick(100);
    moved.receiver.world.character.role.set(13,101);moved.tick(500);moved.tick(1100);
    check(moved.requests.empty(),"changed authoritative position resets pre-admission settle");
    moved.tick(1500);check(moved.requests.size()==1,"stable updated position may admit after its full wait");
    Driver disconnected;disconnected.cfg.recovery_policy->sit_entry_settle_ms=1000;disconnected.bind(6,20);disconnected.tick(100);
    disconnected.quest.interrupted(disconnected.finish());disconnected.tick(500);disconnected.tick(1100);
    check(disconnected.requests.empty()&&!disconnected.quest.failed(),"pre-admission disconnect resets wait without inventing a pending intent");
    disconnected.tick(1500);check(disconnected.requests.size()==1,"restarted fresh wait can admit once");
    Driver future;future.cfg.recovery_policy->sit_entry_settle_ms=1000;future.bind(6,20);future.observed_at=500;
    future.tick(100);future.tick(500);future.tick(1100);
    check(future.requests.empty(),"future-dated view cannot start an entry timer before its actual clock");
    future.tick(1500);check(future.requests.size()==1,"valid observation starts the full entry wait");
    Driver dead;dead.cfg.recovery_policy->sit_entry_settle_ms=1000;dead.tick(100);
    check(dead.packets.size()==1&&dead.packets[0].command==50011,"sit delay does not postpone ordinary revival");
    Driver full;full.cfg.recovery_policy->sit_entry_settle_ms=1000;full.bind(6,100);full.tick(100);
    check(full.packets.size()==1&&full.packets[0].command==123,
          "already full HP follows the normal route without an unnecessary sit");
}

int main(){try{entry_settle_tests();complete_cycle();lifecycle_failures();forced_map_failures();
    std::cout<<"b1-recovery-session=PASS checks="<<checks<<" (synthetic MainQuest/core integration)\n";return 0;
}catch(const std::exception& e){std::cerr<<"b1-recovery-session=FAIL "<<e.what()<<'\n';return 1;}}
