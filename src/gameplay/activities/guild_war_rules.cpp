// Hàm thuần của Tranh đoạt lãnh thổ (KiemTheMobile#398, AGENTS.md mục cùng tên).
#include "contract/guild_war.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace ktmbot::gameplay::activities {
std::optional<std::int64_t> guild_war_open(const contracts::GuildWarDef& def, std::int64_t server_ms) {
    constexpr std::int64_t day_ms = 24 * 3600000LL;
    const auto today = server_ms / day_ms, total = std::int64_t(def.register_ms + def.war_ms + def.award_ms);
    for (const auto day : {today - 1, today, today + 1}) {
        if (std::find(def.days.begin(), def.days.end(), int(day % 7) + 1) == def.days.end()) continue;   // 1/1/0001 là thứ Hai
        const auto open = day * day_ms + (std::int64_t(def.open.first) * 60 + def.open.second) * 60000;
        if (server_ms >= open - kGuildWarEarlyMs && server_ms < open + total) return open;
    }
    return {};
}
GuildWarPhase guild_war_phase(const contracts::GuildWarDef& def, std::int64_t opened, std::int64_t server_ms) {
    const auto at = server_ms - opened, war = std::int64_t(def.register_ms), award = war + std::int64_t(def.war_ms);
    if (at < -kGuildWarEarlyMs || at >= award + std::int64_t(def.award_ms)) return GuildWarPhase::none;
    if (at < 0) return GuildWarPhase::soon;
    if (at < war) return GuildWarPhase::declare;
    if (at >= award) return GuildWarPhase::award;
    return at < award - std::int64_t(def.last_ms) ? GuildWarPhase::fight : GuildWarPhase::last;
}
// Chữ trong GuidWarManager.cs (OpenRegister, Event_Prosecc, BattleForceEnd).
GuildWarPhase guild_war_notice(const std::string& text) {
    const auto has = [&](const char* words) { return text.find(words) != std::string::npos; };
    if (has("Tranh đoạt lãnh thổ đã tới hồi kết thúc")) return GuildWarPhase::award;
    if (!has("Lãnh thổ chiến")) return GuildWarPhase::none;
    if (has("bước vào thời kỳ tuyên chiến")) return GuildWarPhase::declare;
    return has("bước vào thời kỳ Chinh Chiến") ? GuildWarPhase::fight : GuildWarPhase::none;
}
int guild_war_declared(const contracts::GuildWarDef& def, const std::string& text) {
    const std::string mark = "Tuyên Chiến Thành công với lãnh thổ [";
    const auto from = text.find(mark), to = from == std::string::npos ? from : text.find(']', from);
    if (to == std::string::npos) return 0;
    const auto name = guild_war_plain(text.substr(from + mark.size(), to - from - mark.size()));
    for (const auto& land : def.lands) if (land.name == name) return land.map;
    return 0;
}
int guild_war_rivals(const std::string& option) {
    const std::string mark = "Đã tuyên chiến:";
    const auto from = option.find(mark);
    int n = 0;
    if (from != std::string::npos) (void)std::from_chars(option.data() + from + mark.size(), option.data() + option.size(), n);
    return std::max(n, 0);
}
std::int64_t guild_war_turn(std::int64_t guild) { return guild > 0 ? guild % kGuildWarTurns * kGuildWarTurnMs : 0; }
int guild_war_choice(const std::vector<int>& order, const std::map<int, int>& offered, const std::set<int>& lost, std::int64_t guild) {
    std::vector<int> open, best;
    for (const bool again : {false, true}) {
        for (const int map : order) if (offered.contains(map) && (again || !lost.contains(map))) open.push_back(map);
        if (!open.empty()) break;
    }
    int least = std::numeric_limits<int>::max();
    for (const int map : open) least = std::min(least, offered.at(map));
    for (const int map : open) if (offered.at(map) == least) best.push_back(map);
    return best.empty() ? 0 : best[std::size_t(std::max<std::int64_t>(guild, 0)) % best.size()];
}
std::vector<int> guild_war_neighbours(const contracts::GuildWarDef& def, const std::set<int>& owned, const std::set<int>& held, std::int64_t turn) {
    std::set<int> reach;
    for (const auto& land : def.lands)
        if (const auto it = def.near.find(land.map); !land.village() && owned.contains(land.map) && it != def.near.end()) reach.insert(it->second.begin(), it->second.end());
    std::vector<int> out;
    for (const bool taken : {false, true}) {
        const auto first = std::ptrdiff_t(out.size());
        for (const auto& land : def.lands) if (reach.contains(land.map) && !owned.contains(land.map) && held.contains(land.map) == taken) out.push_back(land.map);
        if (const auto n = std::ptrdiff_t(out.size()) - first; n > 0) std::rotate(out.begin() + first, out.begin() + first + std::ptrdiff_t(turn % n), out.end());
    }
    return out;
}
std::optional<GuildWarTarget> guild_war_target(const std::vector<GuildWarPillar>& pillars, contracts::Point me, bool last) {
    const auto apart = [](contracts::Point a, contracts::Point b) { return std::hypot(double(a.x - b.x), double(a.y - b.y)); };
    const auto held = std::count_if(pillars.begin(), pillars.end(), [](const auto& p) { return p.mine; });
    const bool hold = held && (std::size_t(held) == pillars.size() || (last && held >= kGuildWarPillars));
    std::optional<GuildWarTarget> out;
    double least = 0;
    for (std::size_t i = 0; i < pillars.size(); ++i) {
        if (pillars[i].mine != hold) continue;
        double away = hold ? apart(pillars[i].at, me) : held ? std::numeric_limits<double>::infinity() : double(i);
        if (!hold) for (const auto& p : pillars) if (p.mine) away = std::min(away, apart(p.at, pillars[i].at));
        if (!out || away < least) { out = GuildWarTarget{i, hold}; least = away; }
    }
    return out;
}
std::string guild_war_plain(const std::string& text) {
    std::string out;
    bool tag = false;
    for (const char ch : text) {
        if (ch == '<') tag = true;
        if (!tag) out += ch;
        if (ch == '>') tag = false;
    }
    const auto from = out.find_first_not_of(" \t\r\n");
    return from == std::string::npos ? std::string{} : out.substr(from, out.find_last_not_of(" \t\r\n") - from + 1);
}
} // namespace ktmbot::gameplay::activities
