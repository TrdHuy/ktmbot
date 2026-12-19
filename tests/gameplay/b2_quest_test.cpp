#include "../../src/gameplay/quest/engine.hpp"
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using namespace ktmbot;
using namespace ktmbot::gameplay::quest;
namespace c=ktmbot::contracts;
namespace npc=ktmbot::gameplay::npc;
void test(bool ok,const char* label) { if(!ok)throw std::runtime_error(label);std::cout<<"PASS "<<label<<"\n"; }
static constexpr const char* xml=R"XML(<?xml version="1.0"?><Config><Tasks>
<Task ID="100" TaskClass="0" Title="Sồ Phượng &amp; Thanh Minh" PrevTask="-1" NextTask="101" MinLevel="1" MaxLevel="150" SexCondition="0" OccupCondition="0" SourceNPC="6786" DestNPC="6786" TargetType="0" TargetNPC="6786" TargetNum="15" Experienceaward="500" />
<Task ID="101" TaskClass="0" Title="Bái Kiến Long Ngũ" PrevTask="100" NextTask="102" MinLevel="1" MaxLevel="150" SexCondition="0" OccupCondition="0" SourceNPC="6786" DestNPC="3571" TargetType="0" TargetNPC="3571" TargetNum="0" Experienceaward="500" />
<Task ID="102" TaskClass="0" Title="Thỉnh Giáo Thu Di" PrevTask="101" NextTask="103" MinLevel="2" MaxLevel="150" SexCondition="0" OccupCondition="0" SourceNPC="3571" DestNPC="6786" TargetType="0" TargetNPC="6786" TargetNum="0" />
<Task ID="103" TaskClass="0" Title="Trả Lời &quot;Câu Hỏi&quot;" PrevTask="102" NextTask="-1" MinLevel="2" MaxLevel="150" SexCondition="0" OccupCondition="0" SourceNPC="6786" DestNPC="6786" TargetType="8" TargetNPC="6786" TargetNum="0" QuestionTable="Hỏi?|Sai&#xA;#Đúng&#xA;Sai nữa" Taskaward="3141,1" />
</Tasks></Config>)XML";
static c::SessionIdentity who(){return {"bot-qa","world-qa",1234,9,8};}
static c::CapabilityDescriptor cap(const char* id){return {id,{1,0},c::Support::supported,"unit-fixture-only"};}
static Dependencies ready_deps(){Dependencies x; x.npc=cap("npc");x.movement=cap("movement");x.combat=cap("combat");x.loot=cap("loot");x.inventory=cap("inventory");x.shop=cap("shop");x.crafting=cap("crafting");x.progression=cap("progression");x.activities=cap("activities");return x;}
struct Dummy{};
struct Harness {
    Snapshot snap;Dummy dummy{};c::ObservedStateView<Dummy> view; c::WorkerBudget budget;
    Harness(){snap.session=who();snap.observed_at_monotonic_ms=500;snap.server_observed=true;snap.fully_reconciled=true;snap.level=1;snap.sex=1;snap.faction=0;snap.map=6;
        view.session=who();view.server_state=&dummy;view.observed_at_monotonic_ms=500;view.resync_required=false;
        budget.session=who();budget.policy_revision=1;budget.max_queued_bytes=2048;budget.decision_tokens=8;budget.worker_owns_lease=true;budget.online=true;budget.policy_allows=true;}
    Decision go(const Engine& e,std::string_view sha="actual-config",std::optional<std::size_t> reward={}){
        return e.plan(snap,view,budget,sha,"intent-qa",1000,reward);}
};
static npc::Dialog dialogue(int task,int tmpl,std::int64_t actor,std::initializer_list<int> opts) {
    npc::Dialog d;d.session=who();d.conversation_id=task+99;d.template_id=tmpl;d.actor_id=actor;d.observed_at_monotonic_ms=500;d.choices.insert(opts.begin(),opts.end());return d;
}
int main(){try{
    std::string err;auto loaded=Catalog::load(xml,"actual-config",err);
    test(loaded.has_value()&&loaded->size()==4&&loaded->find(100)->experience==500,"real_shape_metadata_exp_is_readonly");
    test(loaded->find(100)->title=="Sồ Phượng & Thanh Minh"&&loaded->find(103)->question.find('\n')!=std::string::npos,"xml_entities_and_unicode");
    test(loaded->chain(100)==std::vector<int>({100,101,102,103}),"linked_quest_chain");
    test(!Catalog::load(xml,"",err)&&err=="missing_config_sha","unversioned_config_rejected");
    auto dup=std::string(xml);auto p=dup.find("</Tasks>");dup.insert(p,"<Task ID=\"101\" TaskClass=\"0\" PrevTask=\"100\" NextTask=\"-1\" MinLevel=\"1\" MaxLevel=\"150\" SourceNPC=\"1\" DestNPC=\"1\" TargetType=\"0\"/>");
    test(!Catalog::load(dup,"sha",err)&&err=="duplicate_task_id","duplicate_task_id_fail_closed");
    auto skew=std::string(xml);skew.replace(skew.find("NextTask=\"102\""),14,"NextTask=\"900\"");auto invalid=Catalog::load(skew,"sha",err);
    test(invalid.has_value()&&invalid->chain(100).empty(),"broken_chain_not_traversed");
    test(quiz_answer("Hỏi?|Sai\n#Đúng\nSai") == std::optional<int>{2} &&
         !quiz_answer("Hỏi?|#A\n#B") && !quiz_answer("Hỏi?|A\nB"),"quiz_answers_only_unique_config_marker");
    Harness h;auto deps=ready_deps();Engine e(*loaded,deps);
    test(h.go(e,"wrong").reason=="quest_config_sha_mismatch","fail_closed_on_config_skew");
    test(h.go(e).phase==c::CapabilityPhase::waiting_for_server,"level1_no_offered_quest_never_fabricated");
    h.snap.active={{100,0,80}};h.snap.npcs={{6786,11,true,{}}};
    test(h.go(e).step==Step::interact_npc,"first_quest_from_active_server_task");
    h.snap.npcs.front().dialog=dialogue(100,6786,11,{100});
    auto select=h.go(e);
    test(select.step==Step::choose_quest && select.request && select.request->has_side_effect && select.choice==100,"npc_choice_only_if_offered_by_server");
    h.snap.npcs.front().dialog->choices={999};
    test(h.go(e).reason=="quest_choice_not_offered","cannot_invent_dialog_option");
    h.snap.npcs.front().dialog->session.connection_generation=7;
    test(h.go(e).reason=="stale_or_other_dialog","reject_stale_dialog_generation");
    h.snap.npcs.front().dialog.reset();h.snap.npcs.front().in_range=false;
    const auto travel=h.go(e);
    test(travel.step==Step::approach_npc&&travel.request&&travel.request->has_side_effect&&
         c::on_lost_ack(travel.request->has_side_effect)==c::RequestPhase::indeterminate,
         "travel_via_b1_requires_lost_receipt_reconciliation");
    deps.movement.support=c::Support::blocked;
    test(h.go(e).phase==c::CapabilityPhase::blocked,"unverified_b1_dependency_blocked");
    deps.movement=cap("movement");h.snap.active.clear();h.snap.completed={100};h.snap.offered={101};
    h.snap.npcs={{6786,11,true,dialogue(101,6786,11,{101})}};
    test(h.go(e).step==Step::choose_quest&&h.go(e).task_id==101,"next_quest_only_after_prev_and_server_offer");
    h.snap.completed.clear();test(h.go(e).phase==c::CapabilityPhase::waiting_for_server,"prev_task_server_gate");
    h.snap.completed={100,101};h.snap.offered={102};h.snap.level=1;
    test(h.go(e).phase==c::CapabilityPhase::waiting_for_server,"min_level_gate_not_seed_exp");
    h.snap.level=2;h.snap.active={{103,0,95}};h.snap.npcs={{6786,22,true,dialogue(103,6786,22,{1,2,3})}};
    test(h.go(e).step==Step::choose_answer&&h.go(e).choice==2,"quiz_next_step_from_config_and_live_dialog");
    h.snap.npcs.front().dialog->choices={1,3};
    test(h.go(e).phase==c::CapabilityPhase::blocked,"quiz_answer_not_offered");
    h.snap.active={{103,1,95}};h.snap.npcs.front().dialog.reset();
    test(h.go(e).reason=="reward_inventory_capacity_unverified","quest_turnin_requires_b4_capacity");
    h.snap.inventory_capacity_verified=true;h.snap.inventory_has_space=true;
    test(h.go(e).step==Step::interact_npc,"turnin_npc_after_server_progress_only");
    h.snap.npcs.front().dialog=dialogue(103,6786,22,{});h.snap.npcs.front().dialog->select_reward=true;h.snap.npcs.front().dialog->reward_count=2;
    test(h.go(e).reason=="reward_choice_requires_b4","no_implicit_reward_selection");
    test(h.go(e,"actual-config",1).step==Step::choose_reward,"explicit_valid_reward_choice");
    deps.inventory.support=c::Support::partial;
    test(h.go(e,"actual-config",1).phase==c::CapabilityPhase::blocked,"partial_b4_capability_not_plannable");
    deps.inventory=cap("inventory");
    h.budget.worker_owns_lease=false;
    test(h.go(e).reason=="stale_or_unowned_server_state","owner_fencing_gate");
    h.budget.worker_owns_lease=true;h.view.resync_required=true;
    test(h.go(e).phase==c::CapabilityPhase::blocked,"stale_projection_reconnect_gate");
    h.view.resync_required=false;
    // GameServer enum target types 0..12; none may be silently treated as completed.
    for(int kind=0;kind<=12;++kind){
        const Task* base=loaded->find(100);Task t=*base;t.target_type=kind;t.target_num=2;
        Active a{100,0,90};test(!ready(t,a),"incomplete_target_not_complete");
        a.progress=2;
        if(kind!=12)test(ready(t,a),"server_reported_progress_ready");
        else test(!ready(t,a),"join_event_needs_explicit_semantics");
    }
    // Combat/drop/collect mutate server state: ambiguous ACK must NEVER mean blind retry.
    for (const auto& entry : std::vector<std::pair<int,Step>>{{1,Step::fight},
                                      {2,Step::fight_and_loot},{7,Step::gather}}) {
        auto input=std::string(xml);
        const auto start=input.find("TargetType=\"0\"");
        input.replace(start,14,"TargetType=\""+std::to_string(entry.first)+"\"");
        auto alt=Catalog::load(input,"effects-sha",err);
        test(alt.has_value(),"target_variant_catalog_loaded");
        Harness sample;sample.snap.active={{100,0,70}};
        auto capabilities=ready_deps();Engine alternate(*alt,capabilities);
        const auto action=sample.go(alternate,"effects-sha");
        test(action.step==entry.second&&action.request.has_value()&&
             action.request->has_side_effect,"side_effecting_target_not_retry_safe");
        test(c::on_lost_ack(action.request->has_side_effect)==c::RequestPhase::indeterminate,
             "side_effect_lost_ack_reconciliation_gate");
    }
    Journal journal;c::ProtocolRequest req{who(),"quest.dialog_choice","unique-42",1000,true};
    test(journal.begin(req,Journal::Kind::turn_in,103,0,true)&&!journal.begin(req,Journal::Kind::turn_in,103),"one_pending_side_effect_only");
    c::ProtocolOutcome ack{req,c::RequestPhase::confirmed,false,false};
    auto res=journal.observe(h.snap,ack);
    test(res.phase==c::CapabilityPhase::waiting_for_server,"ack_not_quest_success");
    h.snap.active.clear();h.snap.completed.insert(103);h.snap.reward_observed=false;
    test(journal.observe(h.snap,ack).phase==c::CapabilityPhase::waiting_for_server,"turnin_without_reward_unconfirmed");
    h.snap.reward_observed=true;
    res=journal.observe(h.snap,ack);
    test(res.succeeded_for(who()),"postcondition_and_reward_verified_from_server");
    ack.phase=c::RequestPhase::indeterminate;h.snap.fully_reconciled=false;
    test(journal.observe(h.snap,ack).phase==c::CapabilityPhase::needs_reconciliation,"lost_ack_requires_server_refresh");
    h.snap.fully_reconciled=true;
    test(journal.observe(h.snap,ack).succeeded_for(who()),"lost_ack_refresh_verifies_without_resend");
    ack.request.session.connection_generation=100;
    test(journal.observe(h.snap,ack).phase==c::CapabilityPhase::blocked,"wrong_connection_ack_rejected");
    journal.clear_after_reconciliation();test(!journal.pending(),"journal_clear_after_reconciliation");
    std::cout<<"b2-quest-test=PASS\n";return EXIT_SUCCESS;
}catch(const std::exception& e){std::cerr<<"b2-quest-test=FAIL "<<e.what()<<"\n";return EXIT_FAILURE;}}
