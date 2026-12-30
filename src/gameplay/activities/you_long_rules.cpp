// Phần tính thuần của Du Long Các (contract/you_long.hpp).
#include "contract/you_long.hpp"
#include <algorithm>

namespace ktmbot::gameplay::activities {
std::int64_t you_long_boss_hp(const contracts::YouLongDef& def, int level) { return def.boss_hp + def.boss_hp_per_level * level; }

bool you_long_can_win(const contracts::YouLongDef& def, int level, double rate, std::uint64_t max_kill_ms) {
    return rate > 0 && double(you_long_boss_hp(def, level)) * 1000 <= rate * double(std::min(max_kill_ms, def.idle_kick_ms));
}

YouLongAsk you_long_next(const contracts::YouLongDef& def, const YouLongState& now) {
    if (!now.may_go_on || now.tickets <= 0 || now.fights_today >= def.fights_per_day) return YouLongAsk::leave;
    return now.again_used < def.again_max ? YouLongAsk::again : YouLongAsk::fresh;
}
} // namespace ktmbot::gameplay::activities
