// Hàm thuần của Tần Lăng (contract/emperor_tomb.hpp, KiemTheMobile#397).
#include "contract/emperor_tomb.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace ktmbot::gameplay::activities {
using ktmbot::contracts::EmperorTombDef;
using ktmbot::contracts::SpawnArea;
namespace {
constexpr std::int64_t kMinute = 60000, kDay = 24 * 60 * kMinute;
}

std::optional<TombCycle> emperor_tomb_cycle(const EmperorTombDef& def, std::int64_t server_ms) {
    if (server_ms <= 0 || !def.open_ms) return {};
    const auto start = def.opens_at * kMinute;
    auto from = server_ms / kDay * kDay + start;
    if (from > server_ms) from -= kDay;         // chu kỳ mở từ hôm qua
    const auto past = std::uint64_t(server_ms - from);
    if (past >= def.open_ms) return {};
    return TombCycle{from, def.open_ms - past};
}

std::uint64_t emperor_tomb_left(const EmperorTombDef& def, std::int64_t minutes, std::uint64_t used_ms) {
    const auto all = minutes > 0 ? std::min(def.duration_ms, std::uint64_t(minutes) * std::uint64_t(kMinute)) : def.duration_ms;
    return all > used_ms ? all - used_ms : 0;
}

std::optional<std::uint64_t> emperor_tomb_seconds(std::string_view detail) {
    constexpr std::string_view head = "TIME|";
    if (!detail.starts_with(head)) return {};
    detail.remove_prefix(head.size());
    std::uint64_t out = 0;
    const auto* end = detail.data() + detail.size();
    const auto [at, error] = std::from_chars(detail.data(), end, out);
    if (error != std::errc{} || at != end || out > std::numeric_limits<std::uint64_t>::max() / 1000) return {};
    return out;
}

bool emperor_tomb_fit(const EmperorTombDef& def, double rate, std::uint64_t limit_ms) {
    std::int64_t most = 0;
    for (const auto& f : def.foes) if (!f.boss) most = std::max(most, f.hp + f.hp_per_level * def.monster_level);
    return rate > 0 && most > 0 && double(most) * 1000 <= rate * double(limit_ms);
}

std::vector<SpawnArea> emperor_tomb_spots(const EmperorTombDef& def, int monster, const std::vector<SpawnArea>& keep_out) {
    std::vector<SpawnArea> out;
    for (const auto& f : def.foes) {
        if (f.boss || f.monster != monster) continue;
        if (std::any_of(keep_out.begin(), keep_out.end(), [&](const auto& k) { return std::hypot(double(f.at.x - k.at.x), double(f.at.y - k.at.y)) < k.radius; })) continue;
        out.push_back({f.at, 0, 1});
    }
    return out;
}
} // namespace ktmbot::gameplay::activities
