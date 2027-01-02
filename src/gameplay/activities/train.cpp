// Farm quái khi hết việc (KiemTheMobile#331, AGENTS.md mục "Farm quái"): phần tính toán của contract/train.hpp và hoạt động "train".
// Hoạt động chỉ chọn bãi, đếm bình và quyết định đổi bãi; đi, đánh, nhặt, chế đồ là việc của Mover, Hunter, Looter, Crafter.
#include "contract/train.hpp"
#include "../../../libs/gametypes/src/contract/activity.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace ktmbot::gameplay::activities {
int kill_exp(int me, int monster) {
    // MonsterDeadHelper.cs: khóa đầu tiên lớn hơn cấp quái.
    static constexpr std::pair<int, int> table[] = {{9, 50}, {19, 100}, {29, 150}, {39, 200}, {49, 300}, {59, 400}, {69, 500}, {79, 650},
        {89, 800}, {99, 850}, {109, 900}, {119, 950}, {129, 1000}, {139, 1100}, {150, 1250}};
    const auto* row = std::find_if(std::begin(table), std::end(table), [&](const auto& r) { return monster < r.first; });
    if (monster < 1 || row == std::end(table)) return 0;
    const int base = row->second, d = me - monster;
    if (me >= 100) return monster >= 90 ? base : 1;
    if (d < -13) return 1;
    if (d < -5) return std::max(1, base * (14 + d) / 10);
    if (d <= 5) return base;
    if (d <= 20) return std::max(1, base * (30 - d) / 25);
    return std::max(1, base * 2 / 5);
}

static double tier_points(const contracts::GameData& data, const contracts::EnergyDrop& drop, int monster) {
    const contracts::EnergyDropTier* tier = nullptr;
    for (const auto& t : drop.tiers) if (t.min_level <= monster) tier = &t;
    if (!tier || tier->items.empty()) return 0;
    double sum = 0;
    for (int id : tier->items) if (const auto* item = data.item(id)) sum += item->energy.gather + item->energy.make;
    return sum / double(tier->items.size());
}
double bottle_points(const contracts::GameData& data, int monster) { return tier_points(data, data.energy_drop(), monster); }

std::optional<TrainSpot> choose_spot(const contracts::GameData& data, const TrainView& view) {
    struct Option { TrainSpot spot; int level = 0; double hourly = 0, points = 0; bool held = false; };
    std::vector<Option> normal, elite;
    const auto drop = view.capped || view.rate <= 0 ? contracts::EnergyDrop{} : data.energy_drop();
    std::map<int, double> points;   // theo cấp quái
    for (int map : std::set<int>(view.maps.begin(), view.maps.end())) for (const auto& s : data.map_spawns(map)) {
        if (!s.ordinary || s.max_hp <= 0 || (view.max_monster > 0 && s.level > view.max_monster)) continue;
        Option o;
        o.level = s.level;
        const double exp = kill_exp(view.level, s.level);
        if (view.rate > 0) {
            const double ms = double(s.max_hp) / view.rate * 1000;
            if (ms > double(view.limit_ms)) continue;
            o.hourly = exp * 3600000 / (ms + double(kStepMs));
            const auto [it, fresh] = points.try_emplace(s.level, 0);
            if (fresh) it->second = tier_points(data, drop, s.level);
            if (ms * kLeaderLife <= double(view.limit_ms)) o.points = it->second;
        } else {
            if (s.level > view.level) continue;
            o.hourly = exp / double(s.max_hp);   // chưa có số đo: cùng cấp thì con ít máu cho kinh nghiệm nhanh hơn
        }
        for (std::size_t i = 0; i < s.areas.size(); ++i) {
            const AreaKey key{map, s.monster, int(i)};
            if (view.avoid.contains(key)) continue;
            o.spot = {map, s.monster, int(i), false};
            o.held = view.held.contains(key);
            normal.push_back(o);
            if (o.points > 0 && s.areas[i].count >= kEliteAreaCount && !o.held) { o.spot.elite = true; elite.push_back(o); }
        }
    }
    auto& all = elite.empty() ? normal : elite;
    if (all.empty()) return {};
    const auto level_first = [&](const Option& a, const Option& b) {
        if (!elite.empty() && a.points != b.points) return a.points < b.points;
        if (view.rate <= 0 && a.level != b.level) return a.level < b.level;
        return a.hourly < b.hourly;
    };
    const int level = std::max_element(all.begin(), all.end(), level_first)->level;
    std::erase_if(all, [&](const Option& o) { return o.level != level; });
    if (std::ranges::any_of(all, [](const Option& o) { return !o.held; })) std::erase_if(all, [](const Option& o) { return o.held; });
    const double best = std::ranges::max(all, {}, &Option::hourly).hourly;
    std::erase_if(all, [&](const Option& o) { return o.hourly != best; });
    std::ranges::sort(all, {}, [](const Option& o) { return AreaKey{o.spot.map, o.spot.monster, o.spot.area}; });
    return all[std::size_t(std::uint64_t(view.role) % all.size())].spot;
}

static constexpr std::int64_t kDayMs = 86400000;
BottleDay count_bottles(BottleDay had, std::int64_t server_ms, int dropped) {
    const auto day = server_ms / kDayMs;
    return {day, day == had.day ? had.count + dropped : dropped};
}

namespace {
// Các khoảng thời gian đã chốt ở AGENTS.md, mục "Chọn lại bãi khi nào".
constexpr std::uint64_t kAvoidMs = 3600000, kCrowdedMs = 600000, kIdleMs = 600000, kStateMs = 60000;
constexpr std::uint64_t kYieldMs = 10'000;      // tới giờ báo danh mà còn đánh dở một con nhiều máu: bỏ con đó, đi (KiemTheMobile#524)
// Mới tới bãi: bằng khoảng nhìn đòn của HuntTally::others, để thấy đủ người đang đánh ở đó.
constexpr std::uint64_t kSettleMs = 10000;

class Train final : public Activity {
    struct Around { int map = 0, level = 0; double x = 0, y = 0; std::int64_t exp = 0; bool dead = false; };
    std::shared_ptr<const contracts::GameData> data_;
    TrainPorts ports_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    const std::string id_{contracts::fallback_activity.id};
    contracts::EnergyDrop drop_;
    std::set<int> bottles_;                      // mọi món trong drop_.tiers

    bool active_ = false, hunting_ = false;
    std::uint64_t yield_since_ = 0;              // nhịp đầu tiên sau khi bị tắt
    std::optional<TrainSpot> spot_;
    int spot_level_ = 0;                         // cấp quái ở bãi
    bool from_held_ = false;                     // bãi này đã biết có con quá sức, vẫn tới vì hết bãi khác
    bool capped_ = false, measured_ = false;     // lúc chọn bãi: đã đủ bình, đã có số đo
    std::string leave_;                          // đang đánh nốt để đổi bãi vì lý do này
    bool prepare_ = false, crafting_ = false;    // việc của Crafter trước khi ra bãi
    std::uint64_t arrived_ = 0;
    bool settled_ = false;                       // đã xét xong người có mặt trong bãi
    int plain_from_ = 0, big_seen_ = 0;          // HuntTally::normal lúc con to gần nhất chết; số con to đã hạ lúc đó

    PowerState power_;
    bool stronger_ = false;                      // power_mark vừa đổi, chưa chọn lại bãi
    std::set<AreaKey> held_;
    std::map<AreaKey, std::uint64_t> avoid_;     // tới lúc nào
    std::set<int> strong_;                       // mã quái Hunter từ chối với sức hiện tại
    int max_monster_ = 0;
    std::vector<std::uint64_t> deaths_;
    bool dead_ = false;

    BottleDay day_;
    std::int64_t server_ms_ = 0;                 // nhịp tim gần nhất; 0 là chưa có
    int counted_ = 0;                            // số món Looter đã báo mà đã cộng vào day_
    int level_ = 0;std::int64_t exp_ = -1, gained_ = 0;

    std::uint64_t state_at_ = 0;
    std::array<int, 3> stated_{};                // Tinh Anh, Thủ Lĩnh, bình ở dòng STATE gần nhất
    std::string reason_;
    // ready() hỏi mỗi nhịp: nhớ kết quả, không chọn lại bãi mỗi lần.
    mutable std::uint64_t idle_until_ = 0, checked_until_ = 0;

    [[nodiscard]] bool capped() const { return drop_.tiers.empty() || day_.count >= drop_.daily_limit; }
    [[nodiscard]] static AreaKey key(const TrainSpot& s) { return {s.map, s.monster, s.area}; }
    [[nodiscard]] static Around around(const GameIo& io) {
        const auto& role = io.view.server_state->character.role;
        return {int(role.number(12)), int(role.number(5)), double(role.number(13)), double(role.number(14)), role.number(9),
                std::ranges::any_of(role.fields, [](const auto& f) { return f.first == 16; }) && role.number(16) <= 0};   // thiếu thẻ thì không coi là chết
    }
    [[nodiscard]] const contracts::MonsterSpawn* spawn(const std::vector<contracts::MonsterSpawn>& all, const TrainSpot& s) const {
        for (const auto& x : all) if (x.monster == s.monster && s.area >= 0 && std::size_t(s.area) < x.areas.size()) return &x;
        return nullptr;
    }
    // Map đi tới được từ chỗ đang đứng, cùng luật cạnh với đường đi của Mover (movement/contract/movement.hpp, plan_route): cổng và NPC dịch
    // chuyển, đủ cấp, không phải phụ bản. Chỗ nào Mover vẫn không đi được thì Hunter báo lúc tới.
    [[nodiscard]] std::vector<int> reachable(int from, int level) const {
        std::multimap<int, int> edges;
        for (const auto& g : data_->gates()) edges.emplace(g.from_map, g.to_map);
        if (config_->flag("route_travel")) for (const auto& s : data_->services(contracts::NpcServiceKind::travel))
            if (s.item == 0 && s.npc > 0 && s.price <= config_->integer("route_travel_max_price")) edges.emplace(s.map, s.to_map);
        std::vector<int> open{from}, out;
        std::set<int> seen{from};
        for (std::size_t i = 0; i < open.size(); ++i)
            for (auto [it, end] = edges.equal_range(open[i]); it != end; ++it) {
                const auto* m = data_->map(it->second);
                if (m && !m->copy_scene && m->level <= level && seen.insert(it->second).second) open.push_back(it->second);
            }
        for (int id : open) if (const auto* m = data_->map(id); m && !m->copy_scene && m->allow_attack) out.push_back(id);
        return out;
    }
    // Map không có cổng hay NPC nào đưa đi nơi khác: chỉ server đưa ra được.
    [[nodiscard]] bool sealed(int map) const {
        const auto* m = data_->map(map);
        if (m && m->copy_scene) return true;
        const auto leaves = [map](const auto& g) { return g.from_map == map; };
        const auto& travel = data_->services(contracts::NpcServiceKind::travel);
        return std::ranges::none_of(data_->gates(), leaves) && std::ranges::none_of(travel, [map](const auto& s) { return s.map == map && s.to_map != map; });
    }
    [[nodiscard]] std::optional<TrainSpot> choose(const GameIo& io) const {
        const auto me = around(io);
        TrainView v;
        v.level = me.level; v.role = io.view.session.role_id; v.rate = power_.rate;
        v.limit_ms = std::uint64_t(config_->integer("hunt_max_kill_ms"));
        v.capped = capped(); v.max_monster = max_monster_; v.held = held_;
        v.maps = reachable(me.map, me.level);
        for (const auto& [area, until] : avoid_) if (io.now_ms < until) v.avoid.insert(area);
        if (!strong_.empty()) for (int map : v.maps) for (const auto& s : data_->map_spawns(map))
            if (strong_.contains(s.monster)) for (std::size_t i = 0; i < s.areas.size(); ++i) v.avoid.insert({map, s.monster, int(i)});
        // #421: bãi có quái tự đánh với tới thì để sau cùng. Sức đánh không nói gì về việc sống được ở đó.
        auto calm = v;
        for (int map : v.maps) exposed(map, calm.avoid);
        if (auto spot = choose_spot(*data_, calm)) return spot;
        return choose_spot(*data_, v);
    }
    // Bãi mà một phần nằm trong tầm đuổi của quái không thường (hải tặc, boss), theo config: cả hai bên lệch tới góc hình vuông của vùng mình. Cùng
    // cách đo với mục "Tránh quái tự đánh" của combat, nhưng chỉ cần ra khỏi tầm, vì tới nơi Hunter còn xem con đang thấy.
    void exposed(int map, std::set<AreaKey>& out) const {
        const auto all = data_->map_spawns(map);
        for (const auto& foe : all) {
            const int seek = foe.ordinary ? 0 : data_->seek_range(foe.monster).value_or(0);
            if (seek <= 0) continue;
            for (const auto& at : foe.areas) for (const auto& s : all) if (s.ordinary) for (std::size_t i = 0; i < s.areas.size(); ++i) {
                const auto& a = s.areas[i];
                if (std::hypot(double(a.at.x - at.at.x), double(a.at.y - at.at.y)) < seek + std::sqrt(2.0) * (a.radius + at.radius)) out.insert({map, s.monster, int(i)});
            }
        }
    }
    void idle(std::uint64_t now) const {
        idle_until_ = now + kIdleMs; checked_until_ = 0;
        std::cout << "train=IDLE reason=no-spot retry-ms=" << kIdleMs << "\n" << std::flush;
    }
    void count_new() {
        int total = 0;
        for (int item : bottles_) total += ports_.looter.dropped(item);
        const int fresh = std::max(0, total - std::exchange(counted_, total));
        if (server_ms_) day_ = count_bottles(day_, server_ms_, fresh);
        else day_.count += fresh;   // chưa có giờ máy chủ thì chưa sang ngày
    }
    [[nodiscard]] std::string bottles_text() const { return std::to_string(day_.count) + "/" + std::to_string(drop_.daily_limit); }
    void take(const GameIo& io, const TrainSpot& to, const std::string& why) {
        spot_ = to; from_held_ = held_.contains(key(to)); capped_ = capped(); measured_ = power_.rate > 0; stronger_ = false;
        prepare_ = true; arrived_ = 0; settled_ = false; plain_from_ = big_seen_ = 0; gained_ = 0;
        const auto all = data_->map_spawns(to.map);
        const auto* s = spawn(all, to);
        spot_level_ = s ? s->level : 0;
        state_at_ = io.now_ms + kStateMs; stated_ = {0, 0, day_.count};
        std::cout << "train=SPOT map=" << to.map << " monster=" << to.monster << " level=" << spot_level_ << " area=" << to.area
                  << " mode=" << (to.elite ? "elite" : "normal") << " rate=" << std::llround(power_.rate) << " reason=" << why << "\n" << std::flush;
        reason_.clear();
    }
    void say_state(std::uint64_t now) {
        const auto t = ports_.hunter.tally();
        const std::array<int, 3> state{t.elite, t.leader, day_.count};
        if (state == stated_ && now < state_at_) return;
        stated_ = state; state_at_ = now + kStateMs;
        std::cout << "train=STATE map=" << spot_->map << " area=" << spot_->area << " normal=" << t.normal << " elite=" << t.elite << " leader=" << t.leader
                  << " bottles=" << day_.count << " limit=" << drop_.daily_limit << " exp=" << gained_ << "\n" << std::flush;
    }
    void see_role(const Around& me, std::uint64_t now) {
        if (exp_ >= 0 && me.level == level_ && me.exp > exp_) gained_ += me.exp - exp_;
        else if (exp_ >= 0 && me.level > level_) gained_ += me.exp;   // phần còn lại của cấp cũ không biết, nên số này có thể thiếu
        level_ = me.level; exp_ = me.exp;
        if (std::exchange(dead_, me.dead) || !me.dead || !active_ || !spot_) return;
        const auto limit = std::size_t(config_->integer("weak_deaths"));
        const auto window = std::uint64_t(config_->integer("weak_deaths_window_ms"));
        deaths_.push_back(now);
        std::erase_if(deaths_, [&](std::uint64_t at) { return now - at > window; });
        if (!limit || deaths_.size() < limit || spot_level_ <= 1) return;
        max_monster_ = spot_level_ - 1; deaths_.clear(); leave_ = "deaths";
    }
    // Trong bãi có người đang đánh lúc bot tới. Người đã ở đó trước thì bot đi; hai bên tới cùng lúc thì mã nhân vật lớn hơn đi.
    [[nodiscard]] bool crowded(const GameIo& io, const HuntTally& tally) {
        if (settled_) return false;
        const auto me = around(io);
        const auto all = data_->map_spawns(spot_->map);
        const auto* s = spawn(all, *spot_);
        if (!s || me.map != spot_->map) return false;
        const auto& area = s->areas[std::size_t(spot_->area)];
        const double reach = area.radius + double(config_->integer("arrival_tolerance"));
        const auto inside = [&](double x, double y) { return std::abs(x - area.at.x) <= reach && std::abs(y - area.at.y) <= reach; };
        if (!arrived_) {
            if (!inside(me.x, me.y)) return false;
            arrived_ = io.now_ms;
            if (tally.others > 0) return true;
        }
        settled_ = io.now_ms - arrived_ >= kSettleMs;
        if (tally.others <= 0) return false;
        settled_ = true;
        const auto& people = io.view.server_state->character;
        const auto smaller = [&](const auto& rows) {
            return std::ranges::any_of(rows, [&](const auto& row) {
                return row.second && row.first > 0 && row.first < io.view.session.role_id && inside(double(row.second->number(13)), double(row.second->number(14)));
            });
        };
        return smaller(people.peers) || smaller(people.bots);
    }
    // Lý do phải rời bãi này; rỗng là ở lại.
    [[nodiscard]] std::string must_leave(const GameIo& io) {
        const auto now = io.now_ms;
        const auto t = ports_.hunter.tally();
        if (t.held > 0 && !from_held_) { held_.insert(key(*spot_)); return "held"; }
        if (const int big = t.elite + t.leader; big != big_seen_) { big_seen_ = big; plain_from_ = t.normal; }
        if (spot_->elite && t.normal - plain_from_ >= kLeaderAfter) { avoid_[key(*spot_)] = now + kAvoidMs; return "no-elite"; }
        if (crowded(io, t)) { avoid_[key(*spot_)] = now + kCrowdedMs; return "others"; }
        return {};
    }
    // Có thứ đã đổi nên bãi khác có thể tốt hơn. Vẫn là loại quái đó, cách đánh đó thì ở lại.
    [[nodiscard]] std::string better(const GameIo& io) {
        const bool full = capped(), power = std::exchange(stronger_, false) || (!measured_ && power_.rate > 0);
        if (full == capped_ && !power) return {};
        const std::string why = full == capped_ ? "power" : full ? "capped" : "new-day";
        capped_ = full; measured_ = measured_ || power_.rate > 0;
        const auto to = choose(io);
        return to && to->monster == spot_->monster && to->elite == spot_->elite ? std::string{} : why;
    }
    // Đánh nốt con đang đánh, đóng ý định đang chờ rồi thôi săn. true: đã xong. Nhường việc khác thì đánh nốt tối đa kYieldMs.
    bool let_go(GameIo& io, TickResult& result) {
        if (!hunting_) return true;
        if (!active_ && !yield_since_) yield_since_ = io.now_ms;
        const bool overdue = !active_ && io.now_ms - yield_since_ >= kYieldMs;
        if (overdue || !ports_.hunter.fight_ms(io.now_ms)) {
            ports_.hunter.stop();   // còn đòn chờ server thì chưa có tác dụng, nhịp sau gọi lại
            if (ports_.hunter.status().busy && ports_.mover.walking()) ports_.mover.cancel();
            hunting_ = ports_.hunter.status().busy;
            if (!hunting_) return true;
        }
        result = ports_.hunter.tick(io);
        if (result == TickResult::failed) reason_ = ports_.hunter.status().reason;
        else result = TickResult::working;
        return false;
    }
    // Việc của Crafter: uống bình, chế sẵn, luyện nghề. false: hết việc.
    bool craft(GameIo& io) {
        if (!crafting_ && !(ports_.crafter && ports_.crafter->spare_work(io))) return false;
        crafting_ = true;
        const auto r = ports_.crafter->tick(io);
        if (r == TickResult::working || (r != TickResult::failed && ports_.crafter->status().busy)) return true;
        crafting_ = false;
        if (r == TickResult::done) return true;   // còn việc nữa không thì nhịp sau hỏi lại
        if (r == TickResult::failed) std::cout << "train=NO-CRAFT reason=" << ports_.crafter->status().reason << "\n" << std::flush;
        return false;
    }
    // Hunter không nhận hoặc bỏ mục tiêu.
    void refused(std::uint64_t now) {
        hunting_ = false;
        if (ports_.hunter.too_strong()) { strong_.insert(spot_->monster); leave_ = "held"; }
        else { avoid_[key(*spot_)] = now + kAvoidMs; leave_ = "unreachable"; }
    }

public:
    Train(std::shared_ptr<const contracts::GameData> data, TrainPorts ports) : data_(std::move(data)), ports_(ports) {
        if (!data_) return;
        drop_ = data_->energy_drop();
        for (const auto& t : drop_.tiers) bottles_.insert(t.items.begin(), t.items.end());
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        config_ = std::move(config); idle_until_ = checked_until_ = 0;   // người vận hành đổi khóa: xét lại ngay
    }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_active(bool active) override {
        active_ = active;
        if (active) yield_since_ = 0;
    }
    void set_power(const PowerState& power) override {
        const bool changed = power_.mark.level > 0 && power.mark.level > 0 && power.mark != power_.mark;
        const auto known = power.mark.level > 0 ? power.mark : power_.mark;
        power_ = power; power_.mark = known;
        if (!changed) return;
        held_.clear(); strong_.clear(); deaths_.clear(); max_monster_ = 0; idle_until_ = checked_until_ = 0; stronger_ = true;
    }
    [[nodiscard]] bool ready(const GameIo& io) const override {
        if (!config_ || !data_) return false;
        if (!io.view.fresh_for(io.view.session)) return spot_.has_value();
        const auto now = io.now_ms;
        if (now < idle_until_) return false;
        if (spot_ || now < checked_until_) return true;
        if (!choose(io)) {
            // Phụ bản, chiến trường: không có đường tự đi ra nên chưa biết gì về bãi ngoài kia. Không nghỉ kIdleMs, server đưa ra rồi thì xét ngay.
            if (!sealed(around(io).map)) idle(now);
            return false;
        }
        checked_until_ = now + kIdleMs;
        return true;
    }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!spot_ || (!active_ && !hunting_)) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    TickResult tick(GameIo& io) override {
        if (!config_ || !data_) return TickResult::idle;
        if (!io.view.fresh_for(io.view.session)) return hunting_ ? ports_.hunter.tick(io) : TickResult::idle;
        const auto now = io.now_ms;
        count_new();
        see_role(around(io), now);
        TickResult result = TickResult::working;
        if (!active_) {
            if (crafting_ && ports_.crafter->status().busy) { (void)ports_.crafter->tick(io); return result; }
            crafting_ = false;
            if (!let_go(io, result)) return result;
            spot_.reset(); leave_.clear(); checked_until_ = 0; reason_ = "tạm thôi farm";
            return TickResult::idle;
        }
        if (dead_ && !(hunting_ && ports_.hunter.status().busy)) return TickResult::idle;   // Sống sót lo hồi sinh, rồi Hunter tự quay lại bãi
        if (spot_ && !crafting_ && leave_.empty()) {
            if (hunting_) leave_ = must_leave(io);
            if (leave_.empty()) leave_ = better(io);
        }
        if (!spot_ && now < idle_until_) return TickResult::idle;
        if (!spot_ || !leave_.empty()) {
            if (!let_go(io, result)) return result;
            const auto why = std::exchange(leave_, std::string{});
            const auto to = choose(io);
            if (!to) { spot_.reset(); idle(now); reason_ = "hết bãi quái để farm, lát nữa xem lại"; return TickResult::idle; }
            take(io, *to, spot_ || !why.empty() ? why : "start");
        }
        if (prepare_) {
            if (craft(io)) return TickResult::working;
            prepare_ = false;
        }
        if (!hunting_) {
            HuntGoal goal;
            goal.map = spot_->map; goal.monster = spot_->monster; goal.why = id_; goal.area = spot_->area; goal.elite = spot_->elite;
            if (!ports_.hunter.hunt(goal)) { refused(now); return TickResult::working; }
            hunting_ = true;
        }
        result = ports_.hunter.tick(io);
        if (result == TickResult::failed) { reason_ = ports_.hunter.status().reason; return result; }
        if (result == TickResult::idle && !around(io).dead) refused(now);
        say_state(now);
        return TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent&, const GameIo& io) override {
        // Lúc chết thì Sống sót giữ lượt, tick không được gọi: xem máu ở từng gói.
        if (active_ && spot_ && config_ && io.view.fresh_for(io.view.session)) see_role(around(io), io.now_ms);
        if (frame.command != 23) return;
        const auto fields = ktmcore::serialization::decode_fields(frame.body);   // SCClientHeart: 3 là giờ máy chủ
        if (!fields) return;
        const auto ms = ktmcore::state::Entity(*fields).number(3);
        if (ms <= 0) return;
        if (!server_ms_) day_.day = ms / kDayMs;   // bình đếm trước gói đầu tiên là của hôm nay
        server_ms_ = ms;
        count_new();
    }
    void interrupted(const contracts::FinishIntent&) override { hunting_ = crafting_ = false; spot_.reset(); leave_.clear(); }
    [[nodiscard]] CapabilityStatus status() const override {
        const bool busy = (hunting_ && (!active_ || ports_.hunter.status().busy)) || (crafting_ && (!active_ || ports_.crafter->status().busy));
        if (!spot_ || !reason_.empty()) return {busy, reason_};
        std::string text;
        if (spot_->elite) text = "Farm Tinh Anh ở map " + std::to_string(spot_->map) + " (quái cấp " + std::to_string(spot_level_) + "), bình hôm nay " + bottles_text();
        else {
            text = "Farm quái cấp " + std::to_string(spot_level_) + " lấy kinh nghiệm";
            if (!drop_.tiers.empty()) text += capped() ? ", hôm nay đã đủ bình" : ", bình hôm nay " + bottles_text();
        }
        if (crafting_) text += ". Đang làm nghề trước khi ra bãi";
        return {busy, text};
    }
};
} // namespace

std::unique_ptr<Activity> make_train(std::shared_ptr<const contracts::GameData> data, TrainPorts ports) {
    return std::make_unique<Train>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
