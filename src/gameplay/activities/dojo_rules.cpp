// Hàm thuần của Thiên Võ Đường (KiemTheMobile#517, contract/dojo.hpp).
#include "contract/dojo.hpp"
#include <algorithm>

namespace ktmbot::gameplay::activities {
using namespace contracts;

std::string dojo_request(DojoAction action, int faction, int route) {
    return std::to_string(int(action)) + ":" + std::to_string(faction) + ":" + std::to_string(route);
}

std::vector<FactionPick> dojo_kits(const DojoDef& def, const std::vector<FactionDef>& factions, int sex) {
    std::vector<FactionPick> out;
    for (const auto& k : def.kits)
        if (std::any_of(factions.begin(), factions.end(), [&](const auto& f) {
                return f.id == k.faction && (f.sex_limit < 0 || f.sex_limit == sex) &&
                       std::any_of(f.routes.begin(), f.routes.end(), [&](const auto& r) { return r.id == k.route; }); }))
            out.push_back({k.faction, k.route});
    return out;
}

DojoTask dojo_task(const DojoDef& def, const DojoState& state) {
    if (!state.stage) return {};
    const auto stage = std::find_if(def.stages.begin(), def.stages.end(), [&](const auto& s) { return s.id == state.stage; });
    int total = 0;
    if (stage != def.stages.end()) for (const auto& s : stage->steps) total += s.count();
    if (stage == def.stages.end() || total != state.total) return {DojoJob::unknown};
    switch (state.next) {
        case DojoNext::choose: return {DojoJob::choose};
        case DojoNext::go: return {DojoJob::go};
        case DojoNext::join: return {DojoJob::join};
        case DojoNext::none: break;
    }
    int before = 0;
    for (const auto& s : stage->steps) {
        if (state.done < before + s.count()) return {s.kind == DojoStepKind::reach ? DojoJob::reach : DojoJob::kill, &s, state.done - before};
        before += s.count();
    }
    return {};
}

std::optional<DojoPrey> dojo_prey(const DojoDef& def, const DojoStep& step, int done, const std::set<int>& seen) {
    const auto count = int(step.foes.size());
    if (done >= count) return {};
    const auto prey = [](auto from, auto to, int monster) {
        DojoPrey out{monster, 0, {}};
        for (; from != to; ++from) if (from->monster == monster) { ++out.kills; out.areas.push_back({from->at, 0, 1}); }
        return out;
    };
    const auto first_seen = [&](auto from, auto to) { return std::find_if(from, to, [&](const auto& f) { return seen.contains(f.monster); }); };
    const auto begin = step.foes.begin(), end = step.foes.end(), left = begin + std::max(done, 0);
    if (def.boss && std::any_of(begin, end, [&](const auto& f) { return f.monster == def.boss; }))
        if (const auto call = first_seen(def.calls.begin(), def.calls.end()); call != def.calls.end()) return prey(def.calls.begin(), def.calls.end(), call->monster);
    if (const auto foe = first_seen(left, end); foe != end) return prey(left, end, foe->monster);
    if (const auto foe = first_seen(begin, end); foe != end) {
        auto out = prey(begin, end, foe->monster);
        out.kills = 1;
        return out;
    }
    return prey(left, end, left->monster);
}
} // namespace ktmbot::gameplay::activities
