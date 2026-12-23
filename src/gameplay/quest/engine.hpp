#pragma once
#include "catalog.hpp"
#include "../npc/dialogue.hpp"
#include "../../../libs/gametypes/src/contract/capability.hpp"
#include "../../../libs/gametypes/src/contract/budget.hpp"
#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::quest {
struct Active {
    int task_id=0, progress=0;
    std::int64_t db_id=-1;
};
struct SeenNpc {
    int template_id=-1;
    std::int64_t actor_id=-1;
    bool in_range=false;
    std::optional<npc::Dialog> dialog;
};
// All gameplay data MUST be projected from ktmcore::session::World / WorldEvent,
// not from the catalog or a local guessed copy of the authoritative game state.
struct Snapshot {
    contracts::SessionIdentity session;
    std::uint64_t observed_at_monotonic_ms=0;
    bool server_observed=false, fully_reconciled=false;
    int level=0, sex=-1, faction=-1, map=-1;
    std::vector<Active> active;
    std::set<int> completed, offered;
    std::vector<SeenNpc> npcs;
    // Only a server-observed delta / refreshed inventory can set these.
    bool reward_observed=false, inventory_capacity_verified=false, inventory_has_space=false;
};
struct Dependencies {
    contracts::CapabilityDescriptor npc, movement, combat, loot, inventory,
                                    shop, crafting, progression, activities;
};
enum class Step {
    none, approach_npc, interact_npc, choose_quest, choose_answer, choose_reward,
    fight, fight_and_loot, buy, use_item, transfer_item, collect_item,
    receive_item, gather, join_faction, craft, enhance, join_event, wait
};
struct Decision {
    contracts::CapabilityPhase phase=contracts::CapabilityPhase::blocked;
    Step step=Step::none;
    std::string reason;
    int task_id=0, npc_template=-1, target_template=-1, target_map=-1, remaining=0;
    std::int64_t npc_actor=-1, choice=0;
    std::optional<std::size_t> reward_index;
    std::optional<contracts::ProtocolRequest> request;
};
[[nodiscard]] inline std::optional<int> quiz_answer(std::string_view question) {
    const auto bar=question.find('|');
    if(bar==std::string_view::npos)return {};
    auto answers=question.substr(bar+1);
    int index=1,correct=0;
    while(!answers.empty()) {
        const auto end=answers.find('\n');
        auto answer=answers.substr(0,end);
        if(answer.find('#')!=std::string_view::npos) {
            if(correct) return {}; // ambiguity: require manual confirmation
            correct=index;
        }
        if(end==std::string_view::npos)break;
        answers.remove_prefix(end+1);++index;
    }
    return correct>0?std::optional<int>{correct}:std::nullopt;
}
[[nodiscard]] inline bool ready(const Task& task,const Active& active) {
    switch(task.target_type) {
        case 0: case 8: case 9:return active.progress>=1;
        case 1: case 2: case 3: case 4: case 5: case 6: case 7:
        case 10: case 11:return active.progress>=task.target_num;
        default:return false; // unknown / JoinEvent are NOT auto-claimable
    }
}
[[nodiscard]] inline bool eligible(const Task& task,const Snapshot& s) {
    if(!s.server_observed||s.level<task.min_level||s.level>task.max_level||
       (task.sex!=0&&s.sex!=task.sex)||(task.faction!=0&&s.faction!=task.faction))return false;
    if(task.prev>0&&!s.completed.contains(task.prev))return false;
    if((task.category==0||task.category==5)&&s.completed.contains(task.id))return false;
    if(std::any_of(s.active.begin(),s.active.end(),[&](const Active& a){return a.task_id==task.id;}))return false;
    // Repeatable classes need explicit server offer, checked again at GameServer.
    return s.offered.contains(task.id);
}
class Engine {
    const Catalog& catalog_;
    const Dependencies& deps_;
    static const SeenNpc* seen(const Snapshot& s,int code) {
        for(const auto& n:s.npcs)if(n.template_id==code&&n.actor_id>=0)return &n;
        return nullptr;
    }
public:
    explicit Engine(const Catalog& catalog,const Dependencies& deps):catalog_(catalog),deps_(deps){}

    template<class WorldState>
    [[nodiscard]] Decision plan(const Snapshot& s,
                    const contracts::ObservedStateView<WorldState>& view,
                    const contracts::WorkerBudget& budget,
                    std::string_view config_sha,std::string intent_id,
                    std::uint64_t deadline_ms,
                    std::optional<std::size_t> reward_index={})const {
        Decision d;
        const auto blocked=[&](std::string text)->Decision{d.reason=std::move(text);return d;};
        if(catalog_.source_sha()!=config_sha)return blocked("quest_config_sha_mismatch");
        if(!budget.can_dispatch(view)||!contracts::same_authority(s.session,budget.session)||
           s.observed_at_monotonic_ms!=view.observed_at_monotonic_ms||!s.server_observed)
            return blocked("stale_or_unowned_server_state");
        if(intent_id.empty()||deadline_ms==0)return blocked("missing_intent_or_deadline");
        const Task* task=nullptr;const Active* ongoing=nullptr;
        // Active main quest first; do not infer that a quest was accepted from XML.
        for(const auto& a:s.active) {
            const Task* row=catalog_.find(a.task_id);
            if(!row)continue;
            if(!task||(row->category==0&&task->category!=0)) {task=row;ongoing=&a;}
        }
        if(!task) {
            for(const auto& [id,row]:catalog_.all()) {
                if(!eligible(row,s))continue;
                if(!task||(row.category==0&&task->category!=0))task=&row;
            }
            if(!task) {
                d.phase=contracts::CapabilityPhase::waiting_for_server;
                d.step=Step::wait;d.reason="no_server_offered_eligible_quest";return d;
            }
        }
        d.task_id=task->id;
        const auto make=[&](Step step,const contracts::CapabilityDescriptor& cap,
                            std::string cap_id,bool effect)->Decision {
            d.step=step;
            if(!cap.plannable())return blocked("dependency_not_evidenced:"+cap_id);
            d.phase=contracts::CapabilityPhase::ready;
            d.reason="server_state_and_capability_verified";
            d.request=contracts::ProtocolRequest{s.session,std::move(cap_id),std::move(intent_id),deadline_ms,effect};
            return d;
        };
        const auto npc_step=[&](int target,std::optional<std::int64_t> choice={},
                                bool answer=false)->Decision {
            d.npc_template=target;
            if(target<=0)return blocked("unknown_npc_template");
            const SeenNpc* n=seen(s,target);
            if(!n||!n->in_range) {
                d.target_map=ongoing?task->destination_map:task->source_map;
                // A completed route changes the persisted server position. The
                // worker must journal and reconcile before reissuing this action.
                return make(Step::approach_npc,deps_.movement,"movement.travel",true);
            }
            d.npc_actor=n->actor_id;
            if(n->dialog) {
                if(n->dialog->select_reward && !deps_.inventory.plannable())
                    return blocked("dependency_not_evidenced:inventory.reward_choice");
                auto decision=npc::select(*n->dialog,s.session,target,n->actor_id,
                                          choice.value_or(task->id),reward_index);
                if(decision.kind==npc::Selection::Kind::none)return blocked(decision.reason);
                d.choice=decision.option;
                if(decision.kind==npc::Selection::Kind::reward) {
                    d.reward_index=reward_index;
                    return make(Step::choose_reward,deps_.npc,"quest.dialog_reward",true);
                }
                return make(answer?Step::choose_answer:Step::choose_quest,
                            deps_.npc,"quest.dialog_choice",true);
            }
            return make(Step::interact_npc,deps_.npc,"quest.npc_interact",true);
        };
        if(!ongoing)return npc_step(task->source_npc);
        if(ready(*task,*ongoing)) {
            // Never claim the reward client-side. For item-reward quest, B4 must
            // verify bag capacity before potentially irreversible turn-in.
            if((!task->reward_items.empty()||!task->other_rewards.empty()||
                !task->random_rewards.empty()) &&
               (!deps_.inventory.plannable()||!s.inventory_capacity_verified||!s.inventory_has_space))
                return blocked("reward_inventory_capacity_unverified");
            return npc_step(task->destination_npc);
        }
        d.target_template=task->target_npc;
        d.target_map=task->target_map;
        d.remaining=std::max(0,task->target_num-ongoing->progress);
        switch(task->target_type) {
        case 0:return npc_step(task->target_npc>0?task->target_npc:task->destination_npc);
        case 1:
            if(task->target_npc<=0)return blocked("invalid_kill_target_template");
            return make(Step::fight,deps_.combat,"combat.quest_kill",true);
        case 2:
            if(task->target_npc<=0)return blocked("invalid_drop_target_template");
            if(!deps_.loot.plannable())return blocked("dependency_not_evidenced:loot.quest_drop");
            return make(Step::fight_and_loot,deps_.combat,"combat.quest_drop",true);
        case 3:return make(Step::buy,deps_.shop,"economy.quest_buy",true);
        case 4:return make(Step::use_item,deps_.inventory,"inventory.quest_use",true);
        case 5:return make(Step::transfer_item,deps_.inventory,"inventory.quest_transfer",true);
        case 6:return make(Step::receive_item,deps_.inventory,"inventory.quest_receive",true);
        case 7:
            if(task->target_npc<=0)return blocked("invalid_collect_target_template");
            if(!deps_.inventory.plannable())return blocked("dependency_not_evidenced:inventory.quest_collect");
            return make(Step::gather,deps_.movement,"movement.quest_collect",true);
        case 8: {
            const auto answer=quiz_answer(task->question);
            if(!answer)return blocked("question_answer_not_unambiguous_in_config");
            return npc_step(task->target_npc>0?task->target_npc:task->destination_npc,*answer,true);
        }
        case 9:return make(Step::join_faction,deps_.progression,"progression.join_faction",true);
        case 10:return make(Step::craft,deps_.crafting,"crafting.quest",true);
        case 11:return make(Step::enhance,deps_.crafting,"crafting.enhance_quest",true);
        case 12:return make(Step::join_event,deps_.activities,"activities.quest",true);
        default:return blocked("unsupported_server_target_type");
        }
    }
};

// Single in-flight side-effect journal. Caller persists intent via BotStore and
// re-reads server task+reward state after ambiguous ACK; never blind-replays.
class Journal {
public:
    enum class Kind { accept, turn_in, progress };
private:
    std::optional<contracts::ProtocolRequest> pending_;
    Kind kind_=Kind::accept;
    int task_id_=0, previous_progress_=0;
    bool reward_expected_=false;
public:
    [[nodiscard]] bool begin(contracts::ProtocolRequest request,Kind kind,int task_id,
                             int previous_progress=0,bool reward_expected=false) {
        if(pending_||!request.valid()||!request.has_side_effect||task_id<=0)return false;
        pending_=std::move(request);kind_=kind;task_id_=task_id;
        previous_progress_=previous_progress;reward_expected_=reward_expected;return true;
    }
    [[nodiscard]] bool pending()const noexcept{return pending_.has_value();}
    void clear_after_reconciliation(){pending_.reset();}
    [[nodiscard]] contracts::CapabilityResult observe(const Snapshot& s,
                         const contracts::ProtocolOutcome& transport)const {
        using namespace contracts;
        if(!pending_||!same_authority(pending_->session,s.session)||
           !same_authority(pending_->session,transport.request.session)||
           pending_->intent_id!=transport.request.intent_id||!s.server_observed)
            return {CapabilityPhase::blocked,"stale_session_or_missing_intent",{}};
        if(transport.phase==RequestPhase::rejected)
            return {CapabilityPhase::failed,"server_rejected",transport};
        bool observed=false;
        const auto it=std::find_if(s.active.begin(),s.active.end(),[&](const Active& a){return a.task_id==task_id_;});
        if(kind_==Kind::accept)observed=it!=s.active.end()&&it->db_id>0;
        else if(kind_==Kind::turn_in)observed=it==s.active.end()&&s.completed.contains(task_id_)&&
                                                     (!reward_expected_||s.reward_observed);
        else observed=(it!=s.active.end()&&it->progress>previous_progress_)||s.completed.contains(task_id_);
        if(transport.phase==RequestPhase::indeterminate&&!s.fully_reconciled)
            return {CapabilityPhase::needs_reconciliation,"lost_ack_requires_server_refresh",transport};
        if(!observed) {
            if(transport.phase==RequestPhase::indeterminate)
                return {CapabilityPhase::needs_reconciliation,"side_effect_not_reconciled",transport};
            return {CapabilityPhase::waiting_for_server,"server_postcondition_not_observed",transport};
        }
        // Successful postcondition verified from actual GameServer state, not ACK alone.
        if(transport.phase!=RequestPhase::confirmed&&
           !(transport.phase==RequestPhase::indeterminate&&s.fully_reconciled))
            return {CapabilityPhase::waiting_for_server,"awaiting_server_ack",transport};
        auto verified=transport;
        verified.phase=RequestPhase::confirmed;
        verified.server_observed=true;
        verified.postcondition_verified=true;
        return {CapabilityPhase::confirmed,"quest_postcondition_server_verified",verified};
    }
};
} // namespace ktmbot::gameplay::quest
