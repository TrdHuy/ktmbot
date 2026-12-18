#include "../../src/gameplay/activities/eligibility.hpp"
#include "../../src/gameplay/pvp/eligibility.hpp"
#include <cstdlib>
#include <iostream>

namespace a = ktmbot::gameplay::activities;
namespace p = ktmbot::gameplay::pvp;
namespace c = ktmbot::contracts;
struct WorldStub {};

int main() {
    WorldStub world;
    c::SessionIdentity id{"bot-A", "qa-world", 200003, 11, 2};
    c::ObservedStateView<WorldStub> state{id, &world, 10000, false};
    c::WorkerBudget budget{id, 2, 0, 2048, 1, true, true, true};
    a::Rule rule;
    rule.activity_id = "xoyo";
    rule.game_server_sha = "gs-sha";
    rule.config_sha = "config-sha";
    rule.config_verified = true;
    rule.requirements.minimum_level = 50;
    rule.requirements.require_party = true;
    rule.requirements.minimum_party_size = 3;
    rule.requirements.require_leader = true;
    rule.requirements.check_all_party_levels = true;
    rule.requirements.check_all_party_quotas = true;
    rule.requirements.check_quota = true;
    rule.requirements.maximum_entries = 2;
    rule.requirements.quota_period = a::Period::daily;
    rule.requirements.check_registration_window = true;
    rule.requirements.check_instance_capacity = true;
    rule.requirements.check_party_colocated = true;
    rule.capability = {"activity.xoyo", {}, c::Support::partial, ""};

    a::Observation obs;
    obs.session = id;
    obs.activity_id = "xoyo";
    obs.config_sha = "config-sha";
    obs.observed_at_monotonic_ms = 10000;
    obs.level = 51;
    obs.party_size = 3;
    obs.is_party_leader = true;
    obs.entries_in_period = 1;
    obs.registration_open = true;
    obs.instance_capacity_available = true;
    obs.all_party_same_map = true;
    obs.party_members = std::vector<a::PartyMember>{{200003,51,1},{200004,60,0},{200005,65,1}};

    int checks=0;
#define EXPECT(condition) do { \
        if (!(condition)) { std::cerr << "FAIL: " << #condition << " at line " << __LINE__ << "\n"; return 1; } \
        ++checks; \
    } while (false)
    auto assert_status = [&](a::Eligibility expected) {
        auto actual = a::evaluate(rule,obs,state,id);
        if (actual.status != expected) std::cerr << "check=" << checks << " actual=" << int(actual.status) << " expected=" << int(expected) << " reason=" << actual.reason << "\n";
        if (actual.status != expected) std::exit(1);
        ++checks;
    };
    assert_status(a::Eligibility::eligible);
    EXPECT(a::prepare(rule,obs,state,budget).phase == c::CapabilityPhase::blocked);
    rule.capability.support = c::Support::supported;
    EXPECT(a::prepare(rule,obs,state,budget).phase == c::CapabilityPhase::blocked); // no evidence
    rule.capability.evidence_ref = "qa-evidence-reference";
    EXPECT(a::prepare(rule,obs,state,budget).phase == c::CapabilityPhase::ready);
    budget.worker_owns_lease = false;
    EXPECT(a::prepare(rule,obs,state,budget).phase == c::CapabilityPhase::blocked);
    budget.worker_owns_lease = true;

    obs.level = 49;
    assert_status(a::Eligibility::denied);
    obs.level = 51;
    obs.entries_in_period = 2;
    assert_status(a::Eligibility::denied);
    obs.entries_in_period = 1;
    obs.party_members->at(1).entries_in_period = 2;
    assert_status(a::Eligibility::denied);
    obs.party_members->at(1).entries_in_period = 0;
    obs.party_members->at(2).level.reset();
    assert_status(a::Eligibility::unknown);
    obs.party_members->at(2).level = 65;
    obs.party_members->pop_back();
    assert_status(a::Eligibility::unknown);
    obs.party_members->push_back({200005,65,1});
    obs.party_size = 2;
    assert_status(a::Eligibility::denied);
    obs.party_size = 3;
    obs.is_party_leader = false;
    assert_status(a::Eligibility::denied);
    obs.is_party_leader = true;
    obs.registration_open = false;
    assert_status(a::Eligibility::denied);
    obs.registration_open = true;
    obs.all_party_same_map = false;
    assert_status(a::Eligibility::denied);
    obs.all_party_same_map = true;
    obs.instance_capacity_available.reset();
    assert_status(a::Eligibility::unknown);
    obs.instance_capacity_available = true;
    obs.config_sha = "different-config";
    assert_status(a::Eligibility::unknown);
    obs.config_sha = "config-sha";
    rule.config_verified = false;
    assert_status(a::Eligibility::unknown);
    rule.config_verified = true;
    obs.observed_at_monotonic_ms = 9999;
    assert_status(a::Eligibility::blocked);
    obs.observed_at_monotonic_ms = 10000;
    auto new_id = id;
    new_id.connection_generation++;
    EXPECT(a::evaluate(rule,obs,state,new_id).status == a::Eligibility::blocked);

    // Unknown ticket inventory must not be mistaken for zero or an available ticket.
    rule.requirements.check_ticket = true;
    rule.requirements.ticket_item_id = 123;
    rule.requirements.ticket_count = 1;
    assert_status(a::Eligibility::unknown);
    obs.items_in_bag[123] = 0;
    assert_status(a::Eligibility::denied);
    obs.items_in_bag[123] = 1;
    assert_status(a::Eligibility::eligible);

    p::Requirements pvp_rule;
    pvp_rule.check_faction = true;
    pvp_rule.required_faction = 3;
    pvp_rule.check_pk_permission = true;
    p::Observation pvp_obs;
    EXPECT(p::evaluate(pvp_rule,pvp_obs,a::evaluate(rule,obs,state,id)).status == a::Eligibility::unknown);
    pvp_obs.faction = 2;
    EXPECT(p::evaluate(pvp_rule,pvp_obs,a::evaluate(rule,obs,state,id)).status == a::Eligibility::denied);
    pvp_obs.faction = 3;
    pvp_obs.pk_permitted = false;
    EXPECT(p::evaluate(pvp_rule,pvp_obs,a::evaluate(rule,obs,state,id)).status == a::Eligibility::denied);
    pvp_obs.pk_permitted = true;
    EXPECT(p::evaluate(pvp_rule,pvp_obs,a::evaluate(rule,obs,state,id)).status == a::Eligibility::eligible);

    c::ProtocolOutcome outcome;
    outcome.request = {id, "activity.xoyo", "intent-1", 12000, true};
    outcome.phase = c::RequestPhase::confirmed;
    outcome.server_observed = true;
    EXPECT(!a::observe_outcome(outcome,id).succeeded_for(id)); // ACK-only is not success
    outcome.postcondition_verified = true;
    EXPECT(a::observe_outcome(outcome,id).succeeded_for(id));
    EXPECT(!a::observe_outcome(outcome,new_id).succeeded_for(new_id));
    outcome.phase = c::on_lost_ack(true);
    EXPECT(a::observe_outcome(outcome,id).phase == c::CapabilityPhase::needs_reconciliation);
    outcome.phase = c::RequestPhase::rejected;
    EXPECT(a::observe_outcome(outcome,id).phase == c::CapabilityPhase::failed);
    std::cout << "b5-eligibility=PASS checks=" << checks << " (pure deterministic preflight; no live GameServer E2E)\n";
}
