// Hàm thuần của Tiêu Dao Cốc (KiemTheMobile#387, contract/xoyo.hpp): có nên đi không, được vào lại không, giờ hẹn. Không gửi gói, không đọc config.
#include "contract/xoyo.hpp"
#include <algorithm>
#include <cstddef>

namespace ktmbot::gameplay::activities {
std::int64_t xoyo_stage_hp(const contracts::XoyoStage& stage, int top_level) {
    std::int64_t total = 0;
    for (const auto& foe : stage.foes) total += foe.hp + foe.hp_per_level * top_level;
    return total;
}

int xoyo_pass_percent(const contracts::XoyoDef& def, int difficulty, int top_level, double team_rate) {
    int stages = 0, passed = 0;
    for (const auto& stage : def.maps) {
        if (stage.difficulty != difficulty) continue;
        ++stages;
        const double can = team_rate * double(stage.duration_ms + kXoyoExtraMs) / 1000;
        if (stage.kill_only && team_rate > 0 && double(xoyo_stage_hp(stage, top_level)) <= can) ++passed;
    }
    return stages ? passed * 100 / stages : 0;
}

int xoyo_people(const contracts::XoyoDef& def, int difficulty, int top_level, double rate, int min_percent) {
    if (rate <= 0) return 0;
    for (int people = 1; people <= kXoyoTeamMax; ++people)
        if (xoyo_pass_percent(def, difficulty, top_level, rate * people) >= min_percent) return people;
    return 0;
}

bool xoyo_may_retry(const std::optional<XoyoTeam>& lost, const XoyoTeam& now, int stronger_percent) {
    if (!lost || now.members.size() > lost->members.size()) return true;
    // Nhân trước rồi mới so, để vừa đủ phần trăm thì được (600 so với 500 cộng 20 %).
    if (double(now.members.size()) * now.rate * 100 >= double(lost->members.size()) * lost->rate * (100 + stronger_percent)) return true;
    const bool newcomer = std::any_of(now.members.begin(), now.members.end(), [&](std::int64_t role) {
        return std::find(lost->members.begin(), lost->members.end(), role) == lost->members.end();
    });
    return newcomer && now.levels > lost->levels;
}

bool xoyo_round_left(const contracts::XoyoDef& def, int difficulty, const XoyoDay& day, SecondRound rule) {
    if (day.rounds >= def.rounds_per_day) return false;
    if (day.rounds <= 0 || rule == SecondRound::always) return true;
    if (rule == SecondRound::never) return false;
    const auto it = def.rewards.find(difficulty);
    return it != def.rewards.end() && day.passed >= 0 && std::size_t(day.passed) < it->second.size() && it->second[std::size_t(day.passed)] > 0;
}

std::optional<std::uint64_t> xoyo_meeting(std::uint64_t now_ms, std::uint64_t every_ms, std::uint64_t offset_ms, std::uint64_t wait_ms) {
    if (!every_ms) return {};
    const auto passed = (now_ms % every_ms + every_ms - offset_ms % every_ms) % every_ms;   // từ mốc gần nhất tới giờ
    if (passed >= wait_ms) return {};
    return now_ms + (wait_ms - passed);
}
} // namespace ktmbot::gameplay::activities
