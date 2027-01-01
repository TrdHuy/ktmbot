// Hàm thuần của contract Quân doanh (KiemTheMobile#396).
#include "contract/military_camp.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <numeric>
#include <queue>

namespace ktmbot::gameplay::activities {
namespace c = ktmbot::contracts;

std::int64_t military_camp_week(std::int64_t server_ms) { return server_ms / (7 * 24 * 3600000LL); }

bool military_camp_left(const c::MilitaryCampDef& def, const c::CampEvent& event, const MilitaryCampWeek& week) {
    const auto used = week.rounds.find(event.map);
    return !week.lost.contains(event.map) && (used == week.rounds.end() || used->second < def.rounds_per_week);
}
std::int64_t military_camp_hp(const c::CampEvent& event, int level) {
    std::int64_t sum = 0;
    for (const auto& stage : event.stages) for (const auto& task : stage.tasks) for (const auto& f : task.foes) sum += f.hp + f.hp_per_level * level;
    return sum;
}
int military_camp_people(const c::MilitaryCampDef& def, int min_people) { return std::max(min_people, def.min_members); }
bool military_camp_fit(const c::CampEvent& event, int level, double rate, int people) {
    const double limit = double(event.duration_ms) * kMilitaryCampFightPercent / 100;
    return rate > 0 && people > 0 && double(military_camp_hp(event, level)) * 1000 <= rate * people * limit * (1 + 1e-9);
}
std::vector<int> military_camp_choices(const c::MilitaryCampDef& def, const MilitaryCampWeek& week, int level, double rate, int people) {
    std::vector<int> out;
    for (std::size_t i = 0; i < def.events.size(); ++i)
        if (military_camp_left(def, def.events[i], week) && military_camp_fit(def.events[i], level, rate, people)) out.push_back(int(i));
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) { return def.events[std::size_t(a)].exp > def.events[std::size_t(b)].exp; });
    return out;
}

namespace {
// Số nguyên không âm bắt đầu ở pos; pos ra sau số. -1: không có số.
int number_at(const std::string& text, std::size_t& pos) {
    int n = -1;
    const auto [end, error] = std::from_chars(text.data() + pos, text.data() + text.size(), n);
    if (error != std::errc{} || n < 0) return -1;
    pos = std::size_t(end - text.data());
    return n;
}
} // namespace

std::optional<std::pair<int, int>> military_camp_count(const std::string& progress) {
    for (auto slash = progress.rfind('/'); slash != std::string::npos && slash > 0; slash = progress.rfind('/', slash - 1)) {
        auto start = slash;
        while (start > 0 && progress[start - 1] >= '0' && progress[start - 1] <= '9') --start;
        auto after = slash + 1;
        const int whole = number_at(progress, after);
        if (start < slash && whole >= 0) return std::pair{number_at(progress, start), whole};
    }
    return {};
}
CampBoard military_camp_board(const c::CampEvent& event, const std::vector<std::string>& lines) {
    CampBoard out;
    if (lines.empty()) return out;
    const std::string head = "Tầng ";
    if (lines.front().starts_with("Đã hoàn thành")) { out.done = true; return out; }
    const auto n = lines.front().starts_with(head) ? military_camp_count(lines.front()) : std::nullopt;
    if (!n || n->first < 1 || std::size_t(n->first) > event.stages.size()) return out;
    out.stage = n->first - 1;
    const auto& tasks = event.stages[std::size_t(out.stage)].tasks;
    for (std::size_t l = 1; l < lines.size(); ++l)
        for (std::size_t i = 0; i < tasks.size(); ++i) {
            const auto& name = tasks[i].name;
            if (lines[l] == name) out.tasks[int(i)] = "";
            else if (lines[l].starts_with(name + ": ")) out.tasks[int(i)] = lines[l].substr(name.size() + 2);
        }
    return out;
}
std::optional<CampGuess> military_camp_guess(const std::string& progress) {
    const std::string from = "từ ", to = " đến ", turn = ", lượt của [", last = "], ";
    CampGuess g;
    auto pos = from.size();
    if (!progress.starts_with(from) || (g.from = number_at(progress, pos)) < 0 || progress.compare(pos, to.size(), to) != 0) return {};
    pos += to.size();
    if ((g.to = number_at(progress, pos)) < 0 || progress.compare(pos, turn.size(), turn) != 0) return {};
    pos += turn.size();
    const auto end = progress.rfind(last);
    if (end == std::string::npos || end < pos) return {};
    g.who = progress.substr(pos, end - pos);
    return g;
}
CampSeat military_camp_seat(std::int64_t me, const std::set<std::int64_t>& inside) {
    auto all = inside;
    all.insert(me);
    return {int(std::distance(all.begin(), all.find(me))), int(all.size())};
}

CampPaths::CampPaths(const c::MapInfo& map, const std::vector<c::CampPortal>& portals, const std::vector<c::SpawnArea>& traps) : cell_(map.cell), cols_(map.cols), rows_(map.rows) {
    if (cell_ <= 0 || map.walkable.size() != std::size_t(cols_) * std::size_t(rows_)) { cols_ = rows_ = 0; return; }
    auto open = map.walkable;
    const auto each = [&](c::Point at, int radius, auto&& f) {   // các ô có tâm trong bán kính
        for (int x = std::max(0, (at.x - radius) / cell_); x <= std::min(cols_ - 1, (at.x + radius) / cell_); ++x)
            for (int y = std::max(0, (at.y - radius) / cell_); y <= std::min(rows_ - 1, (at.y + radius) / cell_); ++y)
                if (std::hypot((x + 0.5) * cell_ - at.x, (y + 0.5) * cell_ - at.y) < radius) f(std::size_t(x) * std::size_t(rows_) + std::size_t(y));
    };
    for (const auto& p : portals) each(p.at, c::kCampPortalRadius + kMargin, [&](std::size_t i) { open[i] = 0; });
    for (const auto& t : traps) each(t.at, t.radius + kMargin, [&](std::size_t i) { open[i] = 0; });
    zones_.assign(open.size(), 0);
    int count = 0;
    std::vector<std::size_t> todo;
    for (std::size_t start = 0; start < open.size(); ++start) {
        if (open[start] != 1 || zones_[start]) continue;
        zones_[start] = ++count;
        todo.assign(1, start);
        while (!todo.empty()) {
            const auto at = todo.back(); todo.pop_back();
            const int x = int(at / std::size_t(rows_)), y = int(at % std::size_t(rows_));
            for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
                if (x + dx < 0 || y + dy < 0 || x + dx >= cols_ || y + dy >= rows_) continue;
                const auto next = std::size_t(x + dx) * std::size_t(rows_) + std::size_t(y + dy);
                if (open[next] == 1 && !zones_[next]) { zones_[next] = count; todo.push_back(next); }
            }
        }
    }
    for (const auto& p : portals) {
        Door d;
        each(p.at, c::kCampPortalRadius + kMargin + 2 * cell_, [&](std::size_t i) { if (zones_[i]) d.from.insert(zones_[i]); });
        d.to = zone(p.to);
        doors_.push_back(std::move(d));
    }
}
int CampPaths::zone(c::Point at) const {
    if (cell_ <= 0) return 0;
    const int col = at.x / cell_, row = at.y / cell_;
    constexpr int kNear = 15;   // chỗ đứng có thể nằm trong vùng chừa quanh cổng hoặc sát tường
    for (int r = 0; r <= kNear; ++r) {
        int best = 0; double far = 0;
        for (int x = col - r; x <= col + r; ++x) for (int y = row - r; y <= row + r; ++y) {
            if (std::max(std::abs(x - col), std::abs(y - row)) != r || x < 0 || y < 0 || x >= cols_ || y >= rows_) continue;
            const int z = zones_[std::size_t(x) * std::size_t(rows_) + std::size_t(y)];
            const double d = std::hypot(x - col, y - row);
            if (z && (!best || d < far)) { best = z; far = d; }
        }
        if (best) return best;
    }
    return 0;
}
std::optional<int> CampPaths::next(c::Point from, c::Point to) const {
    const int start = zone(from), goal = zone(to);
    if (!start || !goal) return {};
    if (start == goal) return -1;
    std::map<int, int> first;   // vùng -> cổng đầu tiên phải vào
    std::queue<int> todo;
    todo.push(start);
    first[start] = -1;
    while (!todo.empty()) {
        const int at = todo.front(); todo.pop();
        for (std::size_t i = 0; i < doors_.size(); ++i) {
            const auto& d = doors_[i];
            if (!d.to || !d.from.contains(at) || first.contains(d.to)) continue;
            first[d.to] = at == start ? int(i) : first[at];
            if (d.to == goal) return first[goal];
            todo.push(d.to);
        }
    }
    return {};
}
} // namespace ktmbot::gameplay::activities
