#include "../../src/gameplay/activities/eligibility.hpp"
#include "../../src/gameplay/activities/profiles.hpp"
#include "../../src/gameplay/pvp/eligibility.hpp"
#include "../../src/contracts/activity.hpp"
#include "../../src/gameplay/activities/priority.hpp"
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
    obs.has_party = true;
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
    obs.has_party = false;
    assert_status(a::Eligibility::denied);
    obs.has_party.reset();
    assert_status(a::Eligibility::unknown);
    obs.has_party = true;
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

    // Source-derived profiles are deterministic wiring, never proof of deployed XML.
    a::SourceValues fake_xml;
    fake_xml.game_server_sha = "source-fixture";
    fake_xml.config_sha = "deployed-xml-fixture";
    fake_xml.config_verified = true; // fixture ONLY, not a claim of real config.
    fake_xml.minimum_level = 50;
    fake_xml.minimum_party_size = 3;
    fake_xml.maximum_entries = 2;
    fake_xml.entry_ticket_id = 123;
    fake_xml.entry_ticket_count = 1;
    fake_xml.exact_team_size = 4;
    fake_xml.instance_variant = "FootHills";
    const auto xoyo = a::profile(a::Kind::xoyo, fake_xml);
    EXPECT(xoyo.requirements.require_leader && xoyo.requirements.check_all_party_quotas);
    EXPECT(xoyo.requirements.check_registration_window && xoyo.requirements.quota_period == a::Period::daily);
    EXPECT(xoyo.capability.support == c::Support::partial && !xoyo.capability.plannable());
    const auto mi_jing = a::profile(a::Kind::mi_jing, fake_xml);
    EXPECT(mi_jing.requirements.check_ticket && mi_jing.requirements.require_party);
    EXPECT(!mi_jing.requirements.check_registration_window && mi_jing.requirements.minimum_party_size == 1);
    const auto you_long = a::profile(a::Kind::you_long, fake_xml);
    EXPECT(you_long.requirements.check_ticket && !you_long.requirements.require_party);
    EXPECT(you_long.requirements.quota_period == a::Period::daily);
    const auto military = a::profile(a::Kind::military_camp, fake_xml);
    EXPECT(military.requirements.quota_period == a::Period::weekly);
    EXPECT(military.requirements.require_leader && military.requirements.check_all_party_levels);
    EXPECT(military.activity_id == "military_camp.FootHills" && military.config_verified);
    auto no_subtype = fake_xml;
    no_subtype.instance_variant.clear();
    EXPECT(!a::profile(a::Kind::military_camp, no_subtype).config_verified);
    const auto tomb = a::profile(a::Kind::emperor_tomb, fake_xml);
    EXPECT(tomb.requirements.check_registration_window && tomb.requirements.check_remaining_budget);
    const auto faction = a::profile(a::Kind::faction_arena, fake_xml);
    EXPECT(faction.requirements.require_solo && faction.requirements.check_faction);
    const auto duel = a::profile(a::Kind::team_battle, fake_xml);
    EXPECT(duel.requirements.minimum_party_size == 4 && duel.requirements.maximum_party_size == 4);
    EXPECT(!duel.requirements.check_quota && duel.requirements.check_registration_window);

    // Source profiles cannot activate a capability just by having valid fixture values.
    auto tomb_obs = obs;
    tomb_obs.activity_id = tomb.activity_id;
    tomb_obs.config_sha = tomb.config_sha;
    tomb_obs.remaining_event_budget.reset();
    EXPECT(a::evaluate(tomb,tomb_obs,state,id).status == a::Eligibility::unknown);
    tomb_obs.remaining_event_budget = 0;
    EXPECT(a::evaluate(tomb,tomb_obs,state,id).status == a::Eligibility::denied);
    tomb_obs.remaining_event_budget = 3600000;
    EXPECT(a::evaluate(tomb,tomb_obs,state,id).status == a::Eligibility::eligible);
    EXPECT(a::prepare(tomb,tomb_obs,state,budget).phase == c::CapabilityPhase::blocked);

    auto duel_obs = obs;
    duel_obs.activity_id = duel.activity_id;
    duel_obs.config_sha = duel.config_sha;
    duel_obs.party_size = 3;
    EXPECT(a::evaluate(duel,duel_obs,state,id).status == a::Eligibility::denied);
    duel_obs.party_size = 4;
    EXPECT(a::evaluate(duel,duel_obs,state,id).status == a::Eligibility::eligible);

    auto faction_obs = obs;
    faction_obs.activity_id = faction.activity_id;
    faction_obs.config_sha = faction.config_sha;
    faction_obs.faction_id = 3;
    EXPECT(a::evaluate(faction,faction_obs,state,id).status == a::Eligibility::denied); // team must leave
    faction_obs.has_party = false;
    EXPECT(a::evaluate(faction,faction_obs,state,id).status == a::Eligibility::eligible);

    auto unknown_xml = fake_xml;
    unknown_xml.minimum_level.reset();
    auto unknown_profile = a::profile(a::Kind::you_long, unknown_xml);
    auto missing_cfg_obs = obs;
    missing_cfg_obs.activity_id = unknown_profile.activity_id;
    missing_cfg_obs.config_sha = unknown_profile.config_sha;
    EXPECT(a::evaluate(unknown_profile, missing_cfg_obs, state,id).status == a::Eligibility::unknown);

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
    // Two activities ready together: the operator's rank decides, but only between two actions.
    using Ids = std::vector<std::string>;
    auto both = [](const std::string&) { return true; };
    auto only_b = [](const std::string& id) { return id == "B"; };
    auto nothing = [](const std::string&) { return false; };
    EXPECT(a::choose_activity(Ids{"A", "B"}, "", true, both) == "A");
    EXPECT(a::choose_activity(Ids{"B", "A"}, "", true, both) == "B");
    EXPECT(a::choose_activity(Ids{"B", "A"}, "A", false, both) == "A");
    EXPECT(a::choose_activity(Ids{"B", "A"}, "A", true, both) == "B");
    EXPECT(a::choose_activity(Ids{"A", "B"}, "", true, only_b) == "B");
    EXPECT(a::choose_activity(Ids{"A", "B"}, "A", true, only_b) == "B"); // A closed
    EXPECT(a::choose_activity(Ids{"A", "B"}, "B", true, nothing).empty());
    EXPECT(a::choose_activity(Ids{}, "A", false, both) == "A");          // switched off: finish first
    EXPECT(a::choose_activity(Ids{}, "A", true, both).empty());
    Ids order;
    EXPECT(c::parse_activity_order("pirate,main_quest", order) && order.size() == 2);
    EXPECT(!c::parse_activity_order("pirate,pirate", order) && !c::parse_activity_order("revive", order) &&
           !c::parse_activity_order("", order) && !c::parse_activity_order("pirate,", order));
    const auto ranked = c::activity_order({{"activity_order", "pirate,main_quest"}});
    EXPECT(ranked.size() == c::activities.size() && ranked[0] == "pirate" && ranked[1] == "main_quest" && ranked[2] == "army");
    EXPECT(c::enabled_activities({}).empty());
    EXPECT(c::enabled_activities({{"main_quest", "disabled"}}).empty());
    EXPECT((c::enabled_activities({{"main_quest", "enabled"}, {"pirate", "enabled"}}) == Ids{"main_quest"}));
    std::cout << "b5-eligibility=PASS checks=" << checks << " (pure deterministic preflight; no live GameServer E2E)\n";
}
