#pragma once

#include "inventory/observed.hpp"
#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace ktmbot::gameplay::economy {
using inventory::Assets;
using contracts::ProtocolRequest;
using contracts::SessionIdentity;

enum class Action : std::uint8_t {
    equip, unequip, shop_buy, shop_sell, trade_commit, craft, enhance
};
struct Debit {
    std::map<std::int64_t,std::int64_t> currency;
    std::map<std::int64_t,std::int64_t> materials; // Template IDs; only bag items count.
    std::map<std::int64_t,std::int64_t> energy;
    std::map<std::int64_t,std::int64_t> unbound_materials; // Separate per-item binding constraints.
};
struct Policy {
    bool permitted = false; // Hard-deny is enforced by the parent WorkerBudget too.
    std::map<std::int64_t,std::int64_t> spending_limit;
    std::uint32_t max_retry_after_explicit_no_effect = 0;
};
struct Quote {
    Action action = Action::shop_buy;
    std::string config_sha;        // SHA of real GameServer config, never a made-up price.
    std::string server_offer_key;  // Shop/tab, trade ticket, recipe, forge target, etc.
    bool server_offer_observed = false;
    Debit debit;
    std::int64_t target_db = 0, target_template = 0, target_slot = -1, target_count = 0;
    std::int64_t minimum_free_slots = 0;
    bool allow_bound_sale = false; // Only when verified GameServer rules allow locked-silver sale.
    std::map<std::int64_t,std::int64_t> transfer_db; // Trade: exact owned DB items/counts.
};
struct Admission { bool allowed = false; std::string reason; };

[[nodiscard]] inline Admission afford(const Assets& before, const SessionIdentity& current,
                                      const Quote& quote, const Policy& policy) {
    if (!before.complete_for(current)) return {false,"server inventory/wallet resync required"};
    if (!policy.permitted) return {false,"world/group/bot policy denies transaction"};
    if (quote.config_sha.empty() || quote.server_offer_key.empty() || !quote.server_offer_observed)
        return {false,"missing verified server offer or GameServer config SHA"};
    if (!before.has_bag_slots(quote.minimum_free_slots)) return {false,"insufficient bag slots"};
    for (const auto& [currency,amount] : quote.debit.currency) {
        if (currency < 0 || amount < 0) return {false,"invalid currency debit"};
        const auto it = before.money.find(currency);
        if (it == before.money.end()) return {false,"unknown server currency balance"};
        if (it->second < amount) return {false,"insufficient server currency"};
        const auto cap = policy.spending_limit.find(currency);
        if (cap == policy.spending_limit.end() || cap->second < amount)
            return {false,"unapproved currency spending budget"};
    }
    for (const auto& [id,amount] : quote.debit.materials) {
        if (id <= 0 || amount <= 0) return {false,"invalid ingredient"};
        if (before.bag_count(id,false) < amount)
            return {false,"insufficient server-observed material"};
    }
    for (const auto& [id,amount] : quote.debit.unbound_materials) {
        if (id<=0 || amount<=0 || before.bag_count(id,true)<amount ||
            !quote.debit.materials.contains(id) || quote.debit.materials.at(id)<amount)
            return {false,"insufficient unbound server-observed material"};
    }
    for (const auto& [id,amount] : quote.debit.energy) {
        if (id < 0 || amount < 0) return {false,"invalid energy debit"};
        const auto it = before.energy.find(id);
        if (it == before.energy.end() || it->second < amount)
            return {false,"insufficient server-observed energy"};
    }
    if (quote.action == Action::equip || quote.action == Action::unequip ||
        quote.action == Action::shop_sell || quote.action == Action::enhance) {
        const auto* target = before.find(quote.target_db);
        if (!target || target->site != 0 || target->count <= 0)
            return {false,"target database item missing from bag/equipment"};
        if (quote.action == Action::equip && (target->slot >= 0 || !target->equipment || quote.target_slot < 0))
            return {false,"equipment precondition not met"};
        if (quote.action == Action::unequip && target->slot < 0)
            return {false,"item is not equipped"};
        if (quote.action == Action::shop_sell &&
            (target->slot >= 0 || (target->binding != 0 && !quote.allow_bound_sale)))
            return {false,"bound/worn item sale disallowed by verified policy"};
        if (quote.action == Action::enhance && !target->equipment)
            return {false,"target is not equipment"};
    }
    if (quote.action == Action::trade_commit) {
        for (const auto& [db,count] : quote.transfer_db) {
            const auto* item=before.find(db);
            if (count<=0 || !item || item->site!=0 || item->slot>=0 ||
                item->count<count || item->binding!=0)
                return {false,"trade item no longer available/unbound"};
        }
    }
    if (quote.action == Action::shop_buy && (quote.target_template <= 0 || quote.target_count <= 0))
        return {false,"no offered item template"};
    if ((quote.action == Action::craft || quote.action == Action::enhance) &&
        quote.debit.materials.empty() && quote.debit.energy.empty() && quote.debit.currency.empty())
        return {false,"missing server-cost quote"};
    return {true,{}};
}

[[nodiscard]] inline bool same_actor(const SessionIdentity& lhs,
                                     const SessionIdentity& rhs) noexcept {
    return lhs.valid() && rhs.valid() && lhs.bot_id == rhs.bot_id &&
           lhs.world_id == rhs.world_id && lhs.role_id == rhs.role_id;
}
[[nodiscard]] inline bool assets_changed(const Assets& before, const Assets& after) noexcept {
    if (before.money != after.money || before.energy != after.energy ||
        before.items.size() != after.items.size()) return true;
    auto a=before.items.begin(), b=after.items.begin();
    while (a != before.items.end()) {
        const auto& x=a->second; const auto& y=b->second;
        if (a->first!=b->first || x.db_id!=y.db_id || x.template_id!=y.template_id ||
            x.count!=y.count || x.site!=y.site || x.slot!=y.slot ||
            x.binding!=y.binding || x.forge!=y.forge || x.index!=y.index) return true;
        ++a; ++b;
    }
    return false;
}

// A trusted host must produce this only from a GameServer terminal outcome,
// linked by a real server ticket/recipe/DB-item and observed packet ordering.
// Local inference from a mere wallet delta is NOT a terminal proof.
enum class ServerVerdict : std::uint8_t { unknown, committed, failed, explicitly_not_executed };
struct ServerProof {
    ServerVerdict verdict = ServerVerdict::unknown;
    bool authoritative = false, action_correlated = false;
    std::string server_evidence_ref;
    std::string offer_key;
};
enum class Phase : std::uint8_t {
    ready, sent, needs_reconciliation, confirmed, failed, retry_permitted
};
struct JournalEntry {
    ProtocolRequest request;
    Quote quote;
    Assets before;
    Phase phase = Phase::ready;
    std::uint32_t attempt = 1;
    std::string reason;
    std::string evidence_ref;
};

// Exactly one uncommitted side effect per role. Host persists this intent BEFORE
// invoking ktmcore packet send; it must reload the journal on worker recovery.
class Journal {
    std::optional<JournalEntry> current_;
public:
    [[nodiscard]] const std::optional<JournalEntry>& active() const noexcept { return current_; }
    [[nodiscard]] bool prepare(ProtocolRequest request, Quote quote, Assets before,
                               const Policy& policy, std::string* reason = nullptr) {
        if (current_) { if(reason) *reason="previous transaction not archived"; return false; }
        const auto check=afford(before,request.session,quote,policy);
        if (!request.valid() || !request.has_side_effect || request.capability_id.empty() || !check.allowed) {
            if(reason) *reason=check.allowed?"invalid side-effect request":check.reason;
            return false;
        }
        current_=JournalEntry{std::move(request),std::move(quote),std::move(before),Phase::ready,1,{},{}};
        return true;
    }
    [[nodiscard]] bool mark_sent(const SessionIdentity& owner) noexcept {
        if (!current_ || current_->phase != Phase::ready ||
            !contracts::same_authority(current_->request.session,owner)) return false;
        current_->phase=Phase::sent;
        return true;
    }
    void lost_ack() noexcept {
        if (current_ && current_->phase == Phase::sent) {
            current_->phase=Phase::needs_reconciliation;
            current_->reason="ACK lost; reconcile GameServer before any retry";
        }
    }
    // After a reconnect, generation or lease may change. The new worker must
    // first own the role and provide a complete newer server snapshot.
    [[nodiscard]] bool reconcile(const Assets& after, const ServerProof& proof,
                                 const SessionIdentity& current_owner,
                                 const Policy& policy) {
        if (!current_ || (current_->phase!=Phase::sent &&
                          current_->phase!=Phase::needs_reconciliation)) return false;
        auto& e=*current_;
        if (!after.complete_for(current_owner) || !same_actor(e.before.session,current_owner) ||
            !same_actor(e.request.session,current_owner) ||
            current_owner.lease_epoch < e.request.session.lease_epoch ||
            after.sequence <= e.before.sequence) {
            e.phase=Phase::needs_reconciliation;
            e.reason="invalid/stale server resync or actor ownership";
            return false;
        }
        const bool changed=assets_changed(e.before,after);
        if (!proof.authoritative || !proof.action_correlated || proof.server_evidence_ref.empty() ||
            proof.offer_key!=e.quote.server_offer_key || proof.verdict==ServerVerdict::unknown) {
            e.phase=Phase::needs_reconciliation;
            e.reason=changed?"asset delta exists but is not attributable":"unchanged snapshot does not prove non-execution";
            return false;
        }
        e.evidence_ref=proof.server_evidence_ref;
        switch (proof.verdict) {
        case ServerVerdict::committed:
            if (!changed) break;
            if (e.quote.action==Action::equip || e.quote.action==Action::unequip) {
                auto* item=after.find(e.quote.target_db);
                if (!item || (e.quote.action==Action::equip && item->slot!=e.quote.target_slot) ||
                    (e.quote.action==Action::unequip && item->slot>=0)) break;
            }
            e.phase=Phase::confirmed;
            e.reason="verified server completion and fresh asset/equipment change";
            return true;
        case ServerVerdict::failed:
            // Failed enhancements may still consume stones/money; never replay.
            e.phase=Phase::failed;
            e.reason=changed?"server-confirmed failure with asset consumption":"server-confirmed rejection";
            return true;
        case ServerVerdict::explicitly_not_executed:
            if (!changed && e.attempt <= policy.max_retry_after_explicit_no_effect) {
                e.phase=Phase::retry_permitted;
                e.reason="server explicitly proved no execution; fresh retry requires new intent";
                return true;
            }
            break;
        case ServerVerdict::unknown: break;
        }
        e.phase=Phase::needs_reconciliation;
        e.reason="server evidence does not match observed postcondition";
        return false;
    }
    // Create a distinct intent, correlation and deadline; never retransmit stale wire bytes.
    [[nodiscard]] bool retry_with(ProtocolRequest request, Assets before,
                                  const Policy& policy) {
        if (!current_ || current_->phase!=Phase::retry_permitted ||
            request.intent_id==current_->request.intent_id ||
            request.capability_id!=current_->request.capability_id || !request.has_side_effect ||
            !request.valid() || !afford(before,request.session,current_->quote,policy).allowed ||
            !same_actor(request.session,current_->request.session)) return false;
        current_->request=std::move(request);
        current_->before=std::move(before);
        ++current_->attempt;
        current_->phase=Phase::ready;
        current_->evidence_ref.clear();
        return true;
    }
    // Archiving is performed by the owner after persisting an immutable audit.
    [[nodiscard]] bool archive_terminal() noexcept {
        if (!current_ || (current_->phase!=Phase::confirmed && current_->phase!=Phase::failed)) return false;
        current_.reset();
        return true;
    }
};
} // namespace ktmbot::gameplay::economy
