#pragma once
#include "model.hpp"
#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace ktmbot::gameplay::progression {
enum class ChangeKind {faction,skills,attributes};
// B2 must produce this after observing a real server NPC/quest choice.
struct QuestEvidence {
    contracts::SessionIdentity session;
    int npc_id=0, faction=0;
    std::uint64_t server_dialog_at_ms=0;
};
struct Target {
    ChangeKind kind=ChangeKind::skills;
    std::optional<int> faction,route,skill_points_after;
    std::optional<std::int64_t> attribute_points_after;
    // Absolute (server) invested levels, never deltas inferred as success.
    std::vector<std::pair<int,int>> invested_levels;
    std::optional<QuestEvidence> join_via_npc;
    // Current attributes can include buff/gear: these are lower bounds only.
    std::optional<std::array<std::int64_t,4>> minimum_attributes;
};
enum class Reconciliation {not_needed,applied_after_reconnect,unresolved,role_mismatch,awaiting_full_snapshot};

class Journal {
    struct Pending {
        contracts::ProtocolRequest request;
        Target target;
        std::uint64_t sent_at_ms=0;
        bool sent=false, accepted_ack=false, disconnected=false, rejected=false;
    };
    std::optional<Pending> pending_;
    std::optional<Reconciliation> last_reconciliation_;

    static bool target_has_evidence(const Target& t,const Snapshot& s,std::uint64_t after) {
        if (t.faction && s.faction!=*t.faction) return false;
        if (t.route && s.route!=*t.route) return false;
        if (t.kind==ChangeKind::faction) return t.faction && s.faction_event_at_ms>after;
        if (t.kind==ChangeKind::skills) {
            if (!s.skills_loaded || !s.skill_points ||
                s.skill_event_at_ms<=after || !t.skill_points_after ||
                *s.skill_points!=*t.skill_points_after || t.invested_levels.empty()) return false;
            for (auto [id,level]:t.invested_levels) {
                const auto* skill=s.skill(id);
                if (!skill || skill->invested<level) return false;
            }
            return true;
        }
        if (!s.attributes || s.attribute_event_at_ms<=after ||
            !t.attribute_points_after || s.attributes->remaining!=*t.attribute_points_after)
            return false;
        if (t.minimum_attributes) for (std::size_t i=0;i<4;i++)
            if (s.attributes->current[i]<(*t.minimum_attributes)[i]) return false;
        return true;
    }
    [[nodiscard]] contracts::CapabilityResult current_result(const Snapshot* observed=nullptr) const {
        using namespace contracts;
        if (!pending_) return {CapabilityPhase::blocked,"no B3 action reserved",{}};
        const auto& p=*pending_;
        ProtocolOutcome outcome{p.request,p.rejected?RequestPhase::rejected:
            p.disconnected?RequestPhase::indeterminate:p.sent?RequestPhase::pending:RequestPhase::not_sent,
            false,false};
        if (p.rejected) return {CapabilityPhase::failed,"GameServer rejected B3 action",outcome};
        if (p.disconnected) return {CapabilityPhase::needs_reconciliation,"side effect may have committed before disconnect",outcome};
        if (!p.sent) return {CapabilityPhase::ready,"B3 action reserved; not sent",outcome};
        if (observed && observed->fresh_for(p.request.session) &&
            (p.target.kind!=ChangeKind::attributes || p.accepted_ack) &&
            target_has_evidence(p.target,*observed,p.sent_at_ms)) {
            outcome.phase=RequestPhase::confirmed;
            outcome.server_observed=true;
            outcome.postcondition_verified=true;
            return {CapabilityPhase::confirmed,"server observed expected B3 state",outcome};
        }
        return {CapabilityPhase::waiting_for_server,"packet send/ACK alone is not gameplay success",outcome};
    }
public:
    [[nodiscard]] bool busy() const noexcept{return pending_.has_value();}
    [[nodiscard]] std::optional<Reconciliation> last_reconciliation() const noexcept{return last_reconciliation_;}
    // Caller must check the worker lease gate and deliver a fresh server view.
    // A reservation does NOT dispatch a packet or mutate local player state.
    [[nodiscard]] bool reserve(contracts::ProtocolRequest request,Target target,
                               const contracts::WorkerBudget& gate,const Snapshot& observed,
                               std::uint64_t now_ms) {
        if (pending_ || !request.valid() || !request.has_side_effect ||
            !observed.fresh_for(request.session) || !contracts::same_authority(gate.session,request.session) ||
            now_ms==0 || now_ms>=request.deadline_monotonic_ms) return false;
        contracts::ObservedStateView<Snapshot> view{observed.session,&observed,
                                                     observed.observed_at_ms,observed.resync_required};
        if (!gate.can_dispatch(view)) return false;
        switch(target.kind) {
        case ChangeKind::faction:
            if (!target.faction || *target.faction<=0 || observed.faction!=0 ||
                !target.join_via_npc || target.join_via_npc->npc_id<=0 ||
                target.join_via_npc->faction!=*target.faction ||
                !contracts::same_authority(target.join_via_npc->session,request.session) ||
                target.join_via_npc->server_dialog_at_ms==0 ||
                target.join_via_npc->server_dialog_at_ms>observed.observed_at_ms) return false;
            break;
        case ChangeKind::skills:
            if (!observed.skills_loaded || !observed.skill_points || *observed.skill_points<=0 ||
                !target.route || *target.route<=0 || target.invested_levels.empty() ||
                !target.skill_points_after || *target.skill_points_after<0 ||
                *target.skill_points_after>=*observed.skill_points) return false;
            break;
        case ChangeKind::attributes:
            if (!observed.attributes || observed.attribute_event_at_ms==0 ||
                !target.attribute_points_after || *target.attribute_points_after<0 ||
                *target.attribute_points_after>=observed.attributes->remaining) return false;
            break;
        }
        pending_=Pending{std::move(request),std::move(target)};
        last_reconciliation_.reset();
        return true;
    }
    [[nodiscard]] bool sent(const contracts::SessionIdentity& sender,std::uint64_t at_ms) {
        if (!pending_ || pending_->sent || pending_->disconnected ||
            !contracts::same_authority(sender,pending_->request.session) || at_ms==0 ||
            at_ms>=pending_->request.deadline_monotonic_ms) return false;
        pending_->sent=true;
        pending_->sent_at_ms=at_ms;
        return true;
    }
    // Only for a matching, decoded GameServer response. 516 ACK alone is not success.
    void attribute_ack(const contracts::SessionIdentity& identity,bool accepted) {
        if (!pending_ || !pending_->sent || pending_->disconnected ||
            pending_->target.kind!=ChangeKind::attributes ||
            !contracts::same_authority(identity,pending_->request.session)) return;
        pending_->accepted_ack=accepted;
        pending_->rejected=!accepted;
    }
    void server_rejected(const contracts::SessionIdentity& identity) {
        if (pending_ && pending_->sent && !pending_->disconnected &&
            contracts::same_authority(identity,pending_->request.session)) pending_->rejected=true;
    }
    [[nodiscard]] contracts::CapabilityResult observe(const Snapshot& snapshot) const {
        return current_result(&snapshot);
    }
    [[nodiscard]] bool complete_confirmed(const Snapshot& observation) {
        if (!current_result(&observation).succeeded_for(observation.session)) return false;
        pending_.reset();
        return true;
    }
    void on_disconnect() noexcept {
        if (pending_) {
            if (!pending_->sent) pending_.reset();
            else pending_->disconnected=true; // never auto replay side effects
        }
    }
    // A fresh, fully-reloaded role + skill/attribute observation can establish
    // persistence after reconnect. This resolves the historical action, but
    // DOES NOT forge committed_for(new_generation) for the old wire request.
    [[nodiscard]] Reconciliation reconcile(const Snapshot& fresh) {
        if (!pending_ || !pending_->disconnected) return Reconciliation::not_needed;
        const auto& p=*pending_;
        if (fresh.session.bot_id!=p.request.session.bot_id ||
            fresh.session.world_id!=p.request.session.world_id ||
            fresh.session.role_id!=p.request.session.role_id || !fresh.session.valid())
            return last_reconciliation_=Reconciliation::role_mismatch,*last_reconciliation_;
        if (contracts::same_authority(fresh.session,p.request.session) ||
            !fresh.fresh_for(fresh.session) || !fresh.reloaded_from_server)
            return last_reconciliation_=Reconciliation::awaiting_full_snapshot,*last_reconciliation_;
        // The new generation's data must be freshly read from the server.
        const bool has_required_report=p.target.kind==ChangeKind::faction ||
            (p.target.kind==ChangeKind::skills && fresh.skills_loaded && fresh.skill_event_at_ms>0) ||
            (p.target.kind==ChangeKind::attributes && fresh.attributes && fresh.attribute_event_at_ms>0);
        if (!has_required_report) return last_reconciliation_=Reconciliation::awaiting_full_snapshot,*last_reconciliation_;
        // A new role load counts as evidence, not the timestamp of the old action.
        const bool applied=p.target.kind==ChangeKind::faction ?
            p.target.faction && fresh.faction==*p.target.faction &&
            (!p.target.route || fresh.route==*p.target.route) :
            target_has_evidence(p.target,fresh,0);
        if (applied) {
            pending_.reset();
            last_reconciliation_=Reconciliation::applied_after_reconnect;
            return *last_reconciliation_;
        }
        last_reconciliation_=Reconciliation::unresolved;
        return *last_reconciliation_; // manual reconciliation; no automatic retry
    }
    // Only operator/Chat 0 can explicitly abandon an unresolved side effect.
    void abandon_after_operator_reconciliation() noexcept {pending_.reset();}
};
} // namespace ktmbot::gameplay::progression
