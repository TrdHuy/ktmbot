// Hàm thuần của Tần Lăng (contract/emperor_tomb.hpp, KiemTheMobile#397).
#include "contract/emperor_tomb.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace ktmbot::gameplay::activities {
using ktmbot::contracts::EmperorTombDef;
using ktmbot::contracts::EmperorTombStage;
using ktmbot::contracts::MapInfo;
using ktmbot::contracts::Point;
using ktmbot::contracts::SpawnArea;
namespace {
constexpr std::int64_t kMinute = 60000, kDay = 24 * 60 * kMinute;
double apart(Point a, Point b) { return std::hypot(double(a.x - b.x), double(a.y - b.y)); }
bool inside(Point p, const SpawnArea& ring) { return apart(p, ring.at) < ring.radius; }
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

bool emperor_tomb_fit(const EmperorTombDef& def, const EmperorTombStage& stage, double rate, std::uint64_t limit_ms) {
    std::int64_t most = 0;
    for (const auto& f : stage.foes) if (!f.boss) most = std::max(most, f.hp + f.hp_per_level * def.monster_level);
    return rate > 0 && most > 0 && double(most) * 1000 <= rate * double(limit_ms);
}

std::vector<SpawnArea> emperor_tomb_spots(const EmperorTombStage& stage, int monster, const std::vector<SpawnArea>& keep_out) {
    std::vector<SpawnArea> out;
    for (const auto& f : stage.foes)
        if (!f.boss && f.monster == monster && std::none_of(keep_out.begin(), keep_out.end(), [&](const auto& k) { return inside(f.at, k); })) out.push_back({f.at, 0, 1});
    return out;
}

int emperor_tomb_pearls(const EmperorTombStage& stage, std::int64_t wealth) {
    constexpr std::pair<std::int64_t, int> kBands[] = {{300000, 9}, {120000, 5}, {60000, 3}, {24000, 2}};   // vạn; EmperorTomb_ActivityScript.GetMultiplyNightPearl cộng 1
    for (const auto& [from, times] : kBands) if (wealth / 10000 >= from) return stage.pearls * times;
    return stage.pearls;
}

int emperor_tomb_pack(const EmperorTombStage& stage, int reach) {
    std::ptrdiff_t most = 0;
    for (const auto& a : stage.foes) if (!a.boss)
        most = std::max(most, std::count_if(stage.foes.begin(), stage.foes.end(), [&](const auto& b) { return !b.boss && apart(a.at, b.at) <= reach; }));
    return int(most);
}

bool emperor_tomb_fast(int pack, std::uint64_t respawn_ms, std::uint64_t since, std::uint64_t now, std::span<const std::uint64_t> kills) {
    const auto window = respawn_ms * kTombRounds;
    if (pack <= 0 || !window || now < since + window) return false;
    return std::count_if(kills.begin(), kills.end(), [&](auto at) { return at > now - window && at <= now; }) >= std::ptrdiff_t(pack) * kTombRounds;
}

std::string emperor_tomb_stay(const TombClimb& c) {
    if (!c.fast) return "chưa dọn nhanh tầng đang đứng";
    if (!c.fit) return "quái tầng trên quá sức";
    if (c.pearls_have < c.pearls_need) return "thiếu Dạ Minh Châu: có " + std::to_string(c.pearls_have) + ", cần " + std::to_string(c.pearls_need);
    if (!c.road_ms) return "không có đường tới cổng mà tránh được trùm";
    if (c.left_ms < *c.road_ms + kTombMinStayMs) return "không còn đủ giờ";
    return {};
}

// ----- Đường trong tầng -----
namespace {
// Lưới của map từ một chỗ đứng: giá từng ô và đường rẻ nhất tới mọi ô tới được (Dijkstra, 8 hướng, không cắt góc vật cản).
class Walks {
    const MapInfo& map_;
    std::vector<SpawnArea> walls_, dear_;
    int start_ = -1;
    std::vector<double> cost_;
    std::vector<int> from_;

    [[nodiscard]] int id(int col, int row) const { return col * map_.rows + row; }
    [[nodiscard]] double price(int at) const {          // 0: không đi được
        if (map_.walkable[std::size_t(at)] != 1) return 0;
        const auto here = centre(at);
        const auto in = [&](const auto& rings) { return std::any_of(rings.begin(), rings.end(), [&](const auto& r) { return inside(here, r); }); };
        return in(walls_) ? 0 : in(dear_) ? kTombDear : 1;
    }
    // Đi thẳng từ a tới b mà không vào ô đắt hơn most.
    [[nodiscard]] bool straight(Point a, Point b, double most) const {
        const int steps = std::max(1, int(std::ceil(apart(a, b) / 2)));
        for (int i = 0; i <= steps; ++i) {
            const int at = cell({int(a.x + double(b.x - a.x) * i / steps), int(a.y + double(b.y - a.y) * i / steps)});
            const double p = at < 0 ? 0 : price(at);
            if (p <= 0 || p > most) return false;
        }
        return true;
    }

public:
    Walks(const MapInfo& map, Point from, const std::vector<SpawnArea>& walls, const std::vector<SpawnArea>& wary) : map_(map), dear_(wary) {
        if (map.cell <= 0 || map.cols <= 0 || map.rows <= 0 || map.walkable.size() != std::size_t(map.cols) * std::size_t(map.rows)) return;
        for (const auto& w : walls) (inside(from, w) ? dear_ : walls_).push_back(w);
        cost_.assign(map.walkable.size(), std::numeric_limits<double>::infinity());
        from_.assign(map.walkable.size(), -1);
        // Vị trí dự tính có thể lệch vào mép vật cản: lấy ô đi được gần nhất.
        double best = kNear + 1;
        each_near(from, kNear, [&](int at, double far) { if (far < best && price(at) > 0) { best = far; start_ = at; } });
        if (const int at = cell(from); at >= 0 && price(at) > 0) start_ = at;
        if (start_ < 0) return;
        std::vector<double> prices(map.walkable.size(), -1);
        const auto priced = [&](int at) { auto& p = prices[std::size_t(at)]; if (p < 0) p = price(at); return p; };
        std::priority_queue<std::pair<double, int>, std::vector<std::pair<double, int>>, std::greater<>> todo;
        cost_[std::size_t(start_)] = 0;
        todo.push({0, start_});
        while (!todo.empty()) {
            const auto [cost, at] = todo.top();
            todo.pop();
            if (cost > cost_[std::size_t(at)]) continue;
            const int col = at / map.rows, row = at % map.rows;
            for (int dc = -1; dc <= 1; ++dc) for (int dr = -1; dr <= 1; ++dr) {
                const int c = col + dc, r = row + dr;
                if ((!dc && !dr) || c < 0 || r < 0 || c >= map.cols || r >= map.rows) continue;
                const double p = priced(id(c, r));
                if (p <= 0 || (dc && dr && (priced(id(c, row)) <= 0 || priced(id(col, r)) <= 0))) continue;
                const double next = cost + p * map.cell * (dc && dr ? std::sqrt(2.0) : 1.0);
                if (next < cost_[std::size_t(id(c, r))]) { cost_[std::size_t(id(c, r))] = next; from_[std::size_t(id(c, r))] = at; todo.push({next, id(c, r)}); }
            }
        }
    }
    static constexpr int kNear = 200;
    [[nodiscard]] int cell(Point p) const {             // -1: ngoài map
        if (p.x < 0 || p.y < 0 || p.x >= map_.cols * map_.cell || p.y >= map_.rows * map_.cell) return -1;
        return id(p.x / map_.cell, p.y / map_.cell);
    }
    [[nodiscard]] Point centre(int at) const { return {at / map_.rows * map_.cell + map_.cell / 2, at % map_.rows * map_.cell + map_.cell / 2}; }
    [[nodiscard]] double cost(int at) const { return cost_.empty() ? std::numeric_limits<double>::infinity() : cost_[std::size_t(at)]; }
    [[nodiscard]] bool reached(int at) const { return std::isfinite(cost(at)); }
    [[nodiscard]] int cells() const { return int(cost_.size()); }
    template<class F> void each_near(Point p, int reach, F&& f) const {
        for (int c = std::max(0, (p.x - reach) / map_.cell); c <= std::min(map_.cols - 1, (p.x + reach) / map_.cell); ++c)
            for (int r = std::max(0, (p.y - reach) / map_.cell); r <= std::min(map_.rows - 1, (p.y + reach) / map_.cell); ++r)
                if (const auto far = apart(centre(id(c, r)), p); far <= reach) f(id(c, r), far);
    }
    // Đường tới ô at, bỏ bớt điểm khi đi thẳng được mà không đắt hơn. end: đứng đúng chỗ này thay cho tâm ô cuối, nếu nó ở trong ô đó.
    [[nodiscard]] TombRoad road(Point from, int at, std::optional<Point> end = {}) const {
        std::vector<int> cells;
        for (int c = at; c >= 0; c = from_[std::size_t(c)]) cells.push_back(c);
        std::reverse(cells.begin(), cells.end());
        std::vector<Point> path;
        for (const int c : cells) path.push_back(centre(c));
        if (end && cell(*end) == at) path.back() = *end;
        TombRoad out;
        for (std::size_t i = 0; i + 1 < path.size();) {
            // Xa nhất đi thẳng được: tăng gấp đôi rồi thu lại, không thử mọi điểm.
            const auto fits = [&](std::size_t to) {
                double most = 0;
                for (std::size_t k = i; k <= to; ++k) most = std::max(most, price(cells[k]));
                return straight(path[i], path[to], most);
            };
            std::size_t good = i + 1, step = 1;
            while (good + step < path.size() && fits(good + step)) { good += step; step *= 2; }
            for (; step; step /= 2) if (good + step < path.size() && fits(good + step)) good += step;
            out.points.push_back(path[good]);
            i = good;
        }
        if (out.points.empty() && end && apart(from, path.back()) > 0) out.points.push_back(path.back());
        for (auto at_point = from; const auto& p : out.points) { out.length += apart(at_point, p); at_point = p; }
        return out;
    }
};
} // namespace

std::optional<TombRoad> emperor_tomb_road(const MapInfo& map, Point from, Point to, const std::vector<SpawnArea>& walls, const std::vector<SpawnArea>& wary) {
    const Walks walks(map, from, walls, wary);
    int goal = -1;
    double best = kTombGateReach + 1;
    if (walks.cells()) walks.each_near(to, kTombGateReach, [&](int at, double far) { if (far < best && walks.reached(at)) { best = far; goal = at; } });
    if (const int at = walks.cells() ? walks.cell(to) : -1; at >= 0 && walks.reached(at)) goal = at;   // đứng đúng chỗ được thì đứng đúng chỗ
    if (goal < 0) return {};
    return walks.road(from, goal, to);
}

std::optional<TombRoad> emperor_tomb_refuge(const MapInfo& map, Point from, const std::vector<SpawnArea>& away) {
    if (std::none_of(away.begin(), away.end(), [&](const auto& a) { return inside(from, a); })) return TombRoad{};
    const Walks walks(map, from, {}, away);
    int goal = -1;
    for (int at = 0; at < walks.cells(); ++at)
        if (walks.reached(at) && (goal < 0 || walks.cost(at) < walks.cost(goal)) &&
            std::none_of(away.begin(), away.end(), [&](const auto& a) { return inside(walks.centre(at), a); })) goal = at;
    if (goal < 0) return {};
    return walks.road(from, goal);
}

std::vector<SpawnArea> emperor_tomb_field(const MapInfo& map, Point from, const std::vector<SpawnArea>& spots, const std::vector<SpawnArea>& walls) {
    const Walks walks(map, from, walls, {});
    std::vector<SpawnArea> out;
    if (walks.cells()) for (const auto& s : spots) {
        bool near = false;
        walks.each_near(s.at, Walks::kNear, [&](int at, double) { near = near || walks.reached(at); });
        if (near) out.push_back(s);
    }
    return out;
}
} // namespace ktmbot::gameplay::activities
