// Đòn báo trước và nội lực của chiêu cho mượn (KiemTheMobile#517, contract/blast.hpp). Hàm thuần.
#include "contract/blast.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace ktmbot::gameplay::combat {
using contracts::Point;
namespace {
double apart(Point a, Point b) { return std::hypot(double(a.x) - b.x, double(a.y) - b.y); }
}   // namespace

std::optional<Blast> read_blast(std::int64_t id, Point at, int radius, std::int64_t delay_ms, std::uint64_t now_ms) {
    if (radius <= 0 || delay_ms <= 0) return {};
    return Blast{id, at, radius, now_ms + std::uint64_t(delay_ms)};
}
bool blast_live(const Blast& blast, std::uint64_t now_ms) { return now_ms < blast.boom_ms + kBlastLateMs; }
bool in_blast(Point at, const std::vector<Blast>& blasts, std::uint64_t now_ms) { return crosses_blast(at, at, blasts, now_ms); }

std::optional<Point> blast_exit(Point me, const std::vector<Blast>& blasts, std::uint64_t now_ms, const std::function<bool(Point)>& open) {
    if (!in_blast(me, blasts, now_ms)) return me;
    constexpr int kAround = 36;
    std::optional<Point> best;
    for (const auto& b : blasts) {
        if (!blast_live(b, now_ms)) continue;
        const double out = std::atan2(double(me.y) - b.at.y, double(me.x) - b.at.x), reach = b.radius + kBlastMargin + 2;   // 2: bù làm tròn
        for (int i = 0; i < kAround; ++i) {
            const double angle = out + 2 * std::numbers::pi * i / kAround;
            const Point to{int(std::lround(b.at.x + reach * std::cos(angle))), int(std::lround(b.at.y + reach * std::sin(angle)))};
            if ((!best || apart(me, to) < apart(me, *best)) && !in_blast(to, blasts, now_ms) && open(to)) best = to;
        }
    }
    return best;
}

bool crosses_blast(Point from, Point to, const std::vector<Blast>& blasts, std::uint64_t now_ms) {
    const double dx = double(to.x) - from.x, dy = double(to.y) - from.y, length2 = dx * dx + dy * dy;
    return std::any_of(blasts.begin(), blasts.end(), [&](const Blast& b) {
        const double t = length2 > 0 ? std::clamp(((b.at.x - from.x) * dx + (b.at.y - from.y) * dy) / length2, 0., 1.) : 0;   // điểm trên đường gần tâm nhất
        return blast_live(b, now_ms) && std::hypot(from.x + t * dx - b.at.x, from.y + t * dy - b.at.y) <= b.radius + kBlastMargin;
    });
}

int trial_cost(const contracts::DojoDef& def, const contracts::DojoState* dojo, int skill, int lent, int cost, std::int64_t mp_max) {
    if (!dojo || lent <= 0 || std::none_of(def.kits.begin(), def.kits.end(), [&](const auto& k) {
            return k.faction == dojo->faction && k.route == dojo->route && std::find(k.skills.begin(), k.skills.end(), skill) != k.skills.end(); }))
        return cost;
    if (dojo->stage > 0) return 0;
    return int(std::min<std::int64_t>(cost, std::max<std::int64_t>(1, mp_max * def.max_mana_percent / 100)));
}
}   // namespace ktmbot::gameplay::combat
