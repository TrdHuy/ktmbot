#include "../../src/gameplay/build/attributes.hpp"
#include "../../src/gameplay/build/config.hpp"
#include "../../src/gameplay/skills/plan.hpp"
#include "../../src/gameplay/progression/journal.hpp"
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace p=ktmbot::gameplay::progression;
namespace b=ktmbot::gameplay::build;
namespace s=ktmbot::gameplay::skills;
namespace c=ktmbot::contracts;
static int checks=0;
static void require(bool result,std::string_view message) {
    ++checks;
    if (!result) {std::cerr << "FAIL " << message << '\n'; std::exit(1);}
}
static c::SessionIdentity first(){return {"botB3","QA-world-1",123,5,1};}
static p::Snapshot observed() {
    p::Snapshot v;
    v.session=first();v.observed_at_ms=110;v.role_loaded=true;v.level=12;
    v.faction=2;v.route=0;v.experience=321;v.resync_required=false;
    v.skill_points=3;v.skills_loaded=true;v.skill_event_at_ms=105;
    v.skills={{101,0,0,true},{102,1,0,true},{103,0,0,false}};
    v.attributes=p::Attributes{{8,7,6,5},5};v.attribute_event_at_ms=108;
    return v;
}
static b::Catalog catalog() {
    b::Catalog v;v.config_sha="sha-of-verified-GS-Faction-xml";
    v.factions.emplace(2,b::Faction{2,-1,3,{{7,true,{101,102,103}},{8,false,{201}}}});
    v.factions.emplace(3,b::Faction{3,1,2,{{9,true,{301}}}});
    return v;
}
static c::WorkerBudget budget() {
    c::WorkerBudget x;
    x.session=first();x.policy_revision=3;x.max_queued_bytes=1000;x.queued_bytes=10;
    x.decision_tokens=1;x.worker_owns_lease=true;x.online=true;x.policy_allows=true;
    return x;
}
static c::ProtocolRequest req(std::string_view kind,int sequence=1) {
    return {first(),std::string(kind),std::to_string(sequence),900,true};
}
static void selection_and_build() {
    auto state=observed();auto cfg=catalog();
    b::Preference policy;policy.faction=2;policy.branch=7;
    require(b::decide(state,cfg,policy,{}).step==b::Next::choose_branch_with_skill,"initial route via 45001");
    state.route=7;
    require(b::decide(state,cfg,policy,{}).step==b::Next::ready,"existing branch ready");
    auto read=b::export_read_model(state,cfg);
    require(read && read->element==3 && read->physical && read->route==7 &&
            read->route_skill_ids.size()==3 && read->server_skills.size()==3,"B1/B4 read model");
    state.route=8;
    require(b::decide(state,cfg,policy,{}).step==b::Next::blocked,"route switch blocked");
    state.route=0;state.faction=0;
    require(b::decide(state,cfg,policy,{}).step==b::Next::join_via_quest,"joining requires B2");
    policy.faction=3;policy.branch=9;
    require(b::decide(state,cfg,policy,{}).step==b::Next::blocked,"gender unknown blocks restricted faction");
    require(b::decide(state,cfg,policy,0).step==b::Next::blocked,"gender mismatch");
    require(b::decide(state,cfg,policy,1).step==b::Next::join_via_quest,"eligible gender requires real quest");
    cfg.config_sha.clear();
    require(b::decide(state,cfg,policy,1).step==b::Next::blocked,"no config SHA no choice");
}
static void skills_and_attributes() {
    auto state=observed();auto cfg=catalog();
    auto order=s::validate(state,cfg,7,{{101,2}});
    require(order && order->points_after==1,"skill addition with server budget");
    require(!s::validate(state,cfg,7,{{101,-1}}),"no negative skill points");
    require(!s::validate(state,cfg,7,{{101,4}}),"cannot overspend skill points");
    require(!s::validate(state,cfg,7,{{101,1},{101,1}}),"duplicate IDs disallowed");
    require(!s::validate(state,cfg,7,{{103,1}}),"server forbidden skill");
    require(!s::validate(state,cfg,8,{{101,1}}),"cross route skill");
    state.route=8;
    require(!s::validate(state,cfg,7,{{101,1}}),"cannot silently change branch");
    state=observed();state.skills_loaded=false;
    require(!s::validate(state,cfg,7,{{101,1}}),"no observed list cannot allocate");
    state=observed();state.skill_points.reset();
    require(!s::validate(state,cfg,7,{{101,1}}),"no seeded skill points");
    state=observed();b::Preference policy;policy.attribute_weights={2,1,1,0};
    auto stats=b::plan_attributes(state,policy,4);
    require(stats && stats->total==4 && stats->increase==std::array<std::int64_t,4>{2,1,1,0},"fractional attribute split");
    policy.attribute_weights={1,1,1,1};
    stats=b::plan_attributes(state,policy,3);
    require(stats && stats->increase==std::array<std::int64_t,4>{1,1,1,0},"deterministic tie");
    state.attributes.reset();
    require(!b::plan_attributes(state,policy,3),"unknown potential never seeded");
    state=observed();state.attribute_event_at_ms=0;
    require(!b::plan_attributes(state,policy,3),"stale attribute packet cannot spend");
    state=observed();policy.attribute_weights={-1,1,1,1};
    require(!b::plan_attributes(state,policy,3),"invalid weights denied");
}
static void journal_skills() {
    p::Journal book;auto state=observed();auto gate=budget();
    p::Target target;target.kind=p::ChangeKind::skills;target.route=7;
    target.skill_points_after=1;target.invested_levels={{101,2}};
    auto request=req("b3.skill.allocate");
    require(book.reserve(request,target,gate,state,120),"reserve skill");
    require(book.busy() && !book.reserve(request,target,gate,state,121),"single in flight");
    require(!book.observe(state).succeeded_for(first()),"reserve is not confirmed");
    require(book.sent(first(),125),"record send");
    require(book.observe(state).phase==c::CapabilityPhase::waiting_for_server,"send is not success");
    auto forged=state;forged.skills[0].invested=2;forged.skill_points=1;forged.route=7;
    require(!book.observe(forged).succeeded_for(first()),"changed local state without new server event");
    forged.skill_event_at_ms=130;forged.observed_at_ms=131;
    auto result=book.observe(forged);
    require(result.succeeded_for(first()),"new server skills + points confirm");
    auto stale=forged;stale.session.connection_generation++;
    require(!book.observe(stale).succeeded_for(first()),"foreign generation never confirms");
    book.on_disconnect();
    require(book.observe(forged).phase==c::CapabilityPhase::needs_reconciliation,"disconnect makes old action indeterminate");
    stale.reloaded_from_server=false;
    require(book.reconcile(stale)==p::Reconciliation::awaiting_full_snapshot,"no cached reconnect evidence");
    stale.reloaded_from_server=true;stale.skill_event_at_ms=141;stale.observed_at_ms=144;
    require(book.reconcile(stale)==p::Reconciliation::applied_after_reconnect,"persisted result read from new connection");
    require(!book.busy(),"no side effect replay after successful reconciliation");
    require(!result.succeeded_for(stale.session),"old outcome cannot be forged onto new authority");
}
static void faction_quest_gate() {
    auto state=observed();state.faction=0;state.route=0;auto gate=budget();
    p::Target target;target.kind=p::ChangeKind::faction;target.faction=2;
    p::Journal journal;auto req_faction=req("b3.faction.join",12);
    require(!journal.reserve(req_faction,target,gate,state,120),"no direct faction join without B2 evidence");
    target.join_via_npc=p::QuestEvidence{first(),77,2,110};
    require(journal.reserve(req_faction,target,gate,state,120),"B2 server NPC evidence authorizes observation");
    require(journal.sent(first(),125),"B2 quest step dispatched");
    auto accepted=state;accepted.faction=2;accepted.faction_event_at_ms=130;accepted.observed_at_ms=132;
    require(journal.observe(accepted).succeeded_for(first()),"faction server event confirms");
    require(journal.complete_confirmed(accepted) && !journal.busy(),"confirmed faction released for next action");
    p::Journal lost;
    require(lost.reserve(req_faction,target,gate,state,120),"reserve B2 reconnect observation");
    require(lost.sent(first(),125),"B2 quest sent before loss");
    lost.on_disconnect();
    accepted.session.connection_generation++;accepted.reloaded_from_server=true;
    accepted.faction_event_at_ms=0; // reconnect may have only a fresh role snapshot, no new 50003
    require(lost.reconcile(accepted)==p::Reconciliation::applied_after_reconnect,"fresh faction role persistence");
}
static void journal_attributes() {
    auto state=observed();auto gate=budget();
    p::Target expected;expected.kind=p::ChangeKind::attributes;expected.attribute_points_after=2;
    expected.minimum_attributes=std::array<std::int64_t,4>{9,8,7,5};
    p::Journal book;
    require(book.reserve(req("b3.attributes.allocate",2),expected,gate,state,120),"reserve attribute points");
    require(book.sent(first(),125),"send attribute");
    auto confirmed=state;
    confirmed.attributes->remaining=2;
    confirmed.attributes->current={9,8,7,5};
    confirmed.attribute_event_at_ms=132;confirmed.observed_at_ms=133;
    require(book.observe(confirmed).phase==c::CapabilityPhase::waiting_for_server,"server stat event without 516 ACK not enough");
    auto wrong=first();wrong.connection_generation++;
    book.attribute_ack(wrong,true);
    require(book.observe(confirmed).phase==c::CapabilityPhase::waiting_for_server,"wrong generation 516 ACK discarded");
    book.attribute_ack(first(),true);
    require(book.observe(confirmed).succeeded_for(first()),"516 ACK and server attributes confirmed");
    p::Journal rejected;
    require(rejected.reserve(req("b3.attributes.allocate",3),expected,gate,state,120),"reserve rejection test");
    require(rejected.sent(first(),125),"sent rejection test");
    rejected.attribute_ack(first(),false);
    require(rejected.observe(confirmed).phase==c::CapabilityPhase::failed,"516 error denied");
    p::Journal lost;
    require(lost.reserve(req("b3.attributes.allocate",4),expected,gate,state,120),"reserve reconnect test");
    require(lost.sent(first(),125),"send reconnect test");
    lost.on_disconnect();
    auto reconnect=confirmed;reconnect.session.connection_generation=2;reconnect.reloaded_from_server=true;
    require(lost.reconcile(reconnect)==p::Reconciliation::applied_after_reconnect,"attribute persistence through reconnect");
    require(!lost.busy(),"no automatic replay");
}
static void stale_gating() {
    auto state=observed();auto gate=budget();
    p::Target t;t.kind=p::ChangeKind::skills;t.route=7;t.skill_points_after=2;t.invested_levels={{101,1}};
    p::Journal j;
    gate.policy_allows=false;
    require(!j.reserve(req("b3.skill.allocate",5),t,gate,state,115),"worker policy denied");
    gate=budget();gate.worker_owns_lease=false;
    require(!j.reserve(req("b3.skill.allocate",5),t,gate,state,115),"lease denied");
    gate=budget();state.resync_required=true;
    require(!j.reserve(req("b3.skill.allocate",5),t,gate,state,115),"map resync denied");
    state=observed();state.session.connection_generation++;
    require(!j.reserve(req("b3.skill.allocate",5),t,gate,state,115),"authority fencing denied");
    state=observed();state.level=0;
    require(!j.reserve(req("b3.skill.allocate",5),t,gate,state,115),"level is not seeded");
    state=observed();state.level=1;state.skill_points=0;state.attributes->remaining=0;
    require(!s::validate(state,catalog(),7,{{101,1}}),"level-1 bot has no invented skill points");
    b::Preference policy;policy.attribute_weights={1,1,1,1};
    require(!b::plan_attributes(state,policy,5),"level-1 bot has no invented potential");
}
static bool rejected_policy(std::string_view text){
    try{(void)b::ProgressionPolicy::parse(text);}catch(const std::exception&){return true;}
    return false;
}
// Policy và Faction.xml là nguồn duy nhất cho phái/nhánh/ưu tiên kỹ năng (không viết cứng).
static void policy_and_catalog() {
    auto policy=b::ProgressionPolicy::parse("# ghi chú\nfaction=1\nbranch=2\nnpc=3512\nchoice=1\n"
                                             "attempts=2\nwait_ms=5000\nmin_level=10\nskill=29:3\nskill=30:1\n");
    require(policy.preference.faction==1&&policy.preference.branch==2&&policy.npc==3512&&policy.choice==1,"policy ids");
    require(policy.attempts==2&&policy.wait_ms==5000&&policy.min_level==10,"policy limits");
    require(policy.preference.skills.size()==2&&policy.preference.skills[0].id==29&&
            policy.preference.skills[0].target_invested_level==3&&policy.preference.skills[1].id==30,"skill order is policy order");
    auto defaults=b::ProgressionPolicy::parse("faction=5\nbranch=1\n");
    require(defaults.attempts==1&&defaults.wait_ms==30000&&defaults.preference.skills.empty(),"conservative defaults");
    require(rejected_policy("branch=1\n")&&rejected_policy("faction=1\n"),"faction and branch required");
    require(rejected_policy("faction=1\nfaction=2\nbranch=1\n"),"duplicate key rejected");
    require(rejected_policy("faction=1\nbranch=1\nlucky=7\n"),"unknown key rejected");
    require(rejected_policy("faction=1\nbranch=1\nattempts=0\n")&&rejected_policy("faction=1\nbranch=1\nattempts=6\n"),"attempt bound");
    require(rejected_policy("faction=1\nbranch=1\nwait_ms=10\n"),"wait bound");
    require(rejected_policy("faction=1\nbranch=1\nskill=9\n")&&rejected_policy("faction=1\nbranch=1\nskill=9:1\nskill=9:2\n"),"skill format and duplicate");
    require(rejected_policy("faction=x\nbranch=1\n")&&rejected_policy("faction 1\nbranch=1\n"),"malformed lines");

    const char* xml=R"(<?xml version="1.0"?><Factions>
<!-- ghi chú --><Faction ID="0" Name="Tân thủ" Elemental="0" Gender="-1"></Faction>
<Faction ID="1" Name="A &amp; B" Elemental="1" Gender="0">
 <Sub ID="1" Name="x" IsPhysical="1" UseAS="true"><Skill ID="21"/><Skill ID="22" /></Sub>
 <Sub ID="2" Name="y" IsPhysical="0" UseAS="false"><Skill ID="29"/></Sub></Faction></Factions>)";
    std::string error;
    auto catalog=b::load_faction_catalog(xml,"sha-x",error);
    require(catalog&&catalog->config_sha=="sha-x"&&catalog->find(1)&&catalog->find(1)->gender_limit==0,"catalog loads gender");
    require(catalog->find(1)->branches.size()==2&&catalog->find(1)->branches[0].physical&&!catalog->find(1)->branches[1].physical,"catalog loads branches");
    require(catalog->find(1)->branches[0].skill_ids==std::vector<int>({21,22})&&catalog->find(0)->branches.empty(),"catalog loads skills");
    require(!b::load_faction_catalog(xml,"",error)&&error=="missing_config_sha","catalog needs SHA");
    require(!b::load_faction_catalog("<Factions><Sub ID=\"1\" IsPhysical=\"1\"/></Factions>","s",error),"Sub outside Faction rejected");
    require(!b::load_faction_catalog("<Factions><Faction ID=\"1\" Elemental=\"1\" Gender=\"0\"><Faction ID=\"1\" Elemental=\"1\" Gender=\"0\"/></Faction></Factions>","s",error),"duplicate faction rejected");
    require(!b::load_faction_catalog("<Factions><Faction ID=\"1\" Gender=\"0>","s",error),"unterminated tag rejected");
    // Cổng giới tính lấy từ Faction.xml: Gender=0 chỉ nhận role có giới tính 0.
    p::Snapshot role=observed();role.faction=0;role.route=0;
    b::Preference want;want.faction=1;want.branch=1;
    require(b::decide(role,*catalog,want,1).step==b::Next::blocked,"gender mismatch blocked by config");
    require(b::decide(role,*catalog,want,0).step==b::Next::join_via_quest,"gender match joins via NPC");
    require(b::decide(role,*catalog,want,{}).step==b::Next::blocked,"unknown gender never assumed");
}
int main() {
    selection_and_build();skills_and_attributes();journal_skills();faction_quest_gate();journal_attributes();stale_gating();policy_and_catalog();
    std::cout << "b3-unit=PASS checks=" << checks << " (no GameServer E2E)\n";
}
