// make_bai_hu_tang: hoạt động Bạch Hổ Đường (KiemTheMobile#394, AGENTS.md mục cùng tên). Ba đoạn: chờ đủ điều kiện (blocked), tới Đại Điện lập đội
// rồi báo danh (register_), trong trận tới khi server đưa ra (battle). Không có đường nào đánh người: chỉ giao quái cho Hunter.
#include "contract/bai_hu_tang.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <sstream>

namespace ktmbot::gameplay::activities {
using contracts::BaiHuDef;
using contracts::BaiHuDoor;
using contracts::BaiHuStage;

namespace {
constexpr std::int64_t kMinuteMs = 60000, kDayMs = 24 * 60 * kMinuteMs;
constexpr std::size_t kTeam = 6;
constexpr std::uint64_t kLastCallMs = 120000, kCalmMs = 10000, kGoneMs = 30000, kProbeMs = 20000, kProbeAgainMs = 120000;

// Đã trôi qua bao lâu từ mốc gần nhất trong at (phút trong ngày); nullopt khi quá length.
std::optional<std::uint64_t> since(const std::vector<int>& at, std::uint64_t length, std::int64_t server_ms) {
    std::optional<std::uint64_t> best;
    for (const int minute : at) {
        const auto passed = std::uint64_t(((server_ms - minute * kMinuteMs) % kDayMs + kDayMs) % kDayMs);
        if (passed < length && (!best || passed < *best)) best = passed;
    }
    return best;
}
} // namespace

std::optional<std::uint64_t> bai_hu_register_left(const BaiHuDef& def, std::int64_t server_ms) {
    const auto passed = since(def.register_at, def.register_ms, server_ms);
    return passed ? std::optional(def.register_ms - *passed) : std::nullopt;
}

const BaiHuDoor* bai_hu_door(const BaiHuDef& def, int level) {
    const BaiHuDoor* best = nullptr;
    for (const auto& d : def.doors) if (d.min_level <= level && level <= d.max_level && (!best || d.map < best->map)) best = &d;
    return best;
}

bool bai_hu_may_retry(const std::optional<BaiHuTeam>& lost, const BaiHuTeam& now, int stronger_percent) {
    if (!lost || now.people > lost->people) return true;
    if (lost->rate <= 0) return now.rate > 0;
    return now.rate >= lost->rate * (1 + stronger_percent / 100.0) * (1 - 1e-9);
}

contracts::Point bai_hu_retreat(const BaiHuStage& stage, contracts::Point attacker) {
    contracts::Point best = stage.exit;
    float far = -1;
    const auto weigh = [&](contracts::Point p) { if (const float d = ServerTrip::apart(p, attacker); d > far) { far = d; best = p; } };
    for (const auto& f : stage.foes) if (f.boss) weigh(f.at);
    weigh(stage.exit);
    return best;
}

namespace {
class BaiHuTang final : public Activity {
    struct Run {
        std::uint64_t at = 0;
        std::int64_t exp = 0;
        int passed = 0, people = 1, map = 0;
        double rate = 0;
        bool down = false;
        // Tầng đang đứng.
        bool beaten = false;                                // trùm tầng này đã chết
        std::int64_t boss = 0;                              // actor của trùm, 0: chưa thấy
        std::uint64_t boss_seen = 0, entered = 0;
        std::uint64_t probe_since = 0, probe_next = 0;      // thử ra cổng khi không thấy trùm mà tầng sau đã mở
        std::uint64_t attacked = 0;                         // lần cuối bị người đánh
        std::optional<contracts::Point> refuge;
    };
    const std::string id_ = "bai_hu_tang";
    BaiHuPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<BaiHuDef> def_;
    std::string bad_data_, reason_, skipped_;
    ServerTrip trip_{"bai_hu_tang"};
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false, seeking_ = false;
    std::uint64_t next_ = 0, reviewed_at_ = 0;
    std::optional<Run> run_;
    std::int64_t skip_close_ = 0;               // giờ đóng (giờ máy chủ) của lần báo danh đã thôi
    // ----- Trí nhớ -----
    std::int64_t day_ = -1;                     // ngày máy chủ; -1: chưa có giờ máy chủ
    bool entered_ = false;                      // hôm nay đã vào
    std::optional<BaiHuTeam> lost_;

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    [[nodiscard]] int stronger() const { return int(config_->integer("bai_hu_tang_stronger_percent")); }
    [[nodiscard]] double rate() const { const double boss = ports_.hunter.boss_rate(); return boss > 0 ? boss : ports_.hunter.usual_rate(); }
    [[nodiscard]] const BaiHuDoor* door(const GameIo& io) const { return bai_hu_door(*def_, int(ServerTrip::role(io, 5))); }
    [[nodiscard]] const BaiHuStage* stage(int map) const {
        for (const auto& s : def_->stages) if (s.map == map) return &s;
        return nullptr;
    }
    [[nodiscard]] std::optional<std::uint64_t> left(std::uint64_t now) const {
        const auto at = trip_.server_ms(now);
        const auto out = at ? bai_hu_register_left(*def_, at) : std::nullopt;
        return out && std::abs(at + std::int64_t(*out) - skip_close_) > kMinuteMs ? out : std::nullopt;
    }
    [[nodiscard]] std::optional<contracts::Point> guard(const BaiHuDoor& d) const {
        for (const auto& s : data_->npcs(d.npc)) if (s.map == d.hall_map) return s.at;
        return {};
    }

    // Vì sao chưa đi được; rỗng là đi được (AGENTS.md, "Khi nào đi"). Không gồm giờ báo danh.
    // today: chỉ xét hôm nay còn đi được nữa không.
    [[nodiscard]] std::string blocked(const GameIo& io, bool today = false) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!bad_data_.empty()) return bad_data_;
        if (day_ < 0) return "chờ giờ máy chủ";
        const auto* d = door(io);
        if (!d || !guard(*d)) return "không có cửa cho cấp " + std::to_string(ServerTrip::role(io, 5));
        if (!today && io.view.server_state->team.id() >= 0 && !ports_.squad.view(io).in_team) return "đang ở đội khác";
        if (entered_) return "hôm nay đã đi rồi";
        if (!bai_hu_may_retry(lost_, {rate(), int(kTeam)}, stronger())) return "lần trước thua, chưa mạnh hơn " + std::to_string(stronger()) + "%";
        return {};
    }
    // Đứng yên trong map server đưa vào vì không đi hay không đánh được: một dòng log khi lý do đổi.
    TickResult stuck(std::string why) {
        reason_ = std::move(why);
        if (reason_ != stuck_) { stuck_ = reason_; std::cout << "bai_hu_tang=WAIT reason=" << stuck_ << "\n" << std::flush; }
        return TickResult::idle;
    }
    std::string stuck_;
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "bai_hu_tang=FAIL reason=" << why << "\n" << std::flush; }
    TickResult broken(const std::string& why) { fail(why); return TickResult::failed; }

    // ----- Trong trận -----
    void enter(const GameIo& io) {
        const int map = ServerTrip::here(io);
        const auto* s = stage(map);
        if (!run_) {
            run_.emplace();
            run_->at = io.now_ms;
            seeking_ = false;
            std::cout << "bai_hu_tang=ENTER map=" << map << " size=" << std::max<std::size_t>(1, ports_.squad.view(io).members.size()) << "\n" << std::flush;
        } else if (!run_->beaten) pass(run_->map);          // cổng chỉ mở khi trùm đã chết: đi qua được là đã qua tầng
        auto old = *run_;
        *run_ = {};
        run_->at = old.at; run_->exp = old.exp; run_->passed = old.passed; run_->people = old.people; run_->rate = old.rate;
        run_->map = map;
        run_->entered = io.now_ms;
        stuck_.clear();
        std::cout << "bai_hu_tang=STAGE round=" << s->round << " map=" << map << "\n" << std::flush;
    }
    void pass(int map) {
        run_->beaten = true;
        ++run_->passed;
        lost_.reset();
        const auto* s = stage(map);
        std::cout << "bai_hu_tang=PASS round=" << (s ? s->round : 0) << "\n" << std::flush;
    }
    void finish(const GameIo& io) {
        std::cout << "bai_hu_tang=END passed=" << run_->passed << " minutes=" << (io.now_ms - run_->at) / 60000 << " exp=" << run_->exp << "\n" << std::flush;
        if (!run_->passed) {
            lost_ = BaiHuTeam{std::max(run_->rate, rate()), run_->people};
            std::cout << "bai_hu_tang=LOSE rate=" << lost_->rate << " people=" << lost_->people << "\n" << std::flush;
        }
        run_.reset();
        drop(io.now_ms);
    }
    TickResult battle(GameIo& io) {
        auto& run = *run_;
        const auto* s = stage(ServerTrip::here(io));
        if (!s) return rest(io);
        const auto now = io.now_ms;
        const auto where = "tầng " + std::to_string(s->round);
        if (ServerTrip::role(io, 16) <= 0) {
            if (halt(io)) return TickResult::working;
            reason_ = "đã ngã ở " + where + ", về Đại Điện";
            return trip_.revive(io) ? TickResult::working : TickResult::idle;
        }
        run.rate = std::max(run.rate, rate());
        if (run.refuge && now - run.attacked >= kCalmMs) { run.refuge.reset(); if (halt(io)) return TickResult::working; }
        if (run.refuge) {
            reason_ = "bị người chơi đánh, đang chạy";
            return walk(io, *s, *run.refuge);
        }
        const auto played = since(s->starts, s->duration_ms, trip_.server_ms(now));
        if (!played) { reason_ = "chờ " + where + " bắt đầu"; return halt(io) ? TickResult::working : TickResult::idle; }
        const auto* after = stage(s->next_map);
        const bool open = !after || since(after->starts, after->duration_ms, trip_.server_ms(now)).has_value();
        const bool sees = run.boss && now - run.boss_seen < kGoneMs;
        if (!run.beaten && !sees && after && open && now - run.entered >= kGoneMs && now >= run.probe_next) {   // trùm có thể đã bị người khác hạ
            if (!run.probe_since) run.probe_since = now;
            const auto spent = now - run.probe_since;
            const bool at_exit = ServerTrip::apart(ServerTrip::position(io), s->exit) <= tolerance();
            if (!at_exit) run.probe_since = now;
            if (!at_exit || spent < kProbeMs) { reason_ = where + ": không thấy trùm, thử ra cổng"; return walk(io, *s, s->exit); }
            run.probe_since = 0;
            run.probe_next = now + kProbeAgainMs;
        }
        if (run.beaten) {
            reason_ = open ? "đã qua " + where + ", ra cổng" : "đã qua " + where + ", chờ cổng mở";
            return walk(io, *s, s->exit);
        }
        if (moving_ && halt(io)) return TickResult::working;
        const bool boss = sees || *played >= s->boss_after_ms;
        const auto foe = std::find_if(s->foes.begin(), s->foes.end(), [&](const auto& f) { return f.boss == boss; });
        if (foe == s->foes.end()) { (void)stuck(where + ": không có quái để đánh"); return rest(io); }
        const auto squad = ports_.squad.view(io);
        const int here = int(std::count_if(squad.members.begin(), squad.members.end(), [&](const auto& m) { return m.map == s->map && m.hp > 0; }));
        if (boss) run.people = std::max(run.people, here);
        HuntGoal goal{s->map, foe->monster, 0, 0, 0, id_, boss};
        if (boss) goal.party = std::max(1, here);
        for (const auto& f : s->foes) if (f.boss == boss && f.monster == foe->monster) goal.areas.push_back({f.at, 0, 1});
        reason_ = where + (boss ? ": đánh trùm" : ": đánh quái chờ trùm");
        if (!ports_.hunter.hunt(goal) && !ports_.hunter.status().busy) {
            const auto why = reason_ + ", " + ports_.hunter.status().reason;
            ports_.hunter.stop();
            return stuck(why);
        }
        hunting_ = true;
        return drive_hunter(io);
    }
    TickResult drive_hunter(GameIo& io) {
        return ports_.hunter.tick(io) == TickResult::failed ? broken("hunt: " + ports_.hunter.status().reason) : TickResult::working;
    }
    // Thôi đánh; đòn đang chờ server thì làm nốt.
    TickResult rest(GameIo& io) {
        if (!hunting_) return TickResult::idle;
        ports_.hunter.stop();
        hunting_ = ports_.hunter.status().busy;
        return hunting_ ? drive_hunter(io) : TickResult::idle;
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) return broken("movement: " + ports_.mover.status().reason);
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    // Đứng yên: thôi đánh, thôi đi. true: còn việc dở, nhịp này đã dùng.
    bool halt(GameIo& io) {
        if (moving_) { ports_.mover.cancel(); (void)drive_mover(io); if (moving_ || failed_) return true; }
        return rest(io) != TickResult::idle;
    }
    // Đi bộ trong map đang đứng.
    TickResult walk(GameIo& io, const BaiHuStage& s, contracts::Point to) {
        if (hunting_) if (const auto r = rest(io); r != TickResult::idle) return r;
        if (moving_) return drive_mover(io);
        if (ServerTrip::apart(ServerTrip::position(io), to) <= tolerance()) return TickResult::idle;
        if (!ports_.mover.go({s.map, to, 0, id_ + " walk"})) return stuck(reason_ + ", không đi được: " + ports_.mover.status().reason);
        moving_ = true;
        return drive_mover(io);
    }

    // ----- Báo danh -----
    void drop(std::uint64_t now) {
        ports_.squad.leave();
        trip_.reset_talk();
        seeking_ = false;
        const auto at = trip_.server_ms(now);
        if (const auto out = at ? bai_hu_register_left(*def_, at) : std::nullopt) skip_close_ = at + std::int64_t(*out);
    }
    TickResult give_up(const GameIo& io, const std::string& why) {
        std::cout << "bai_hu_tang=SKIP reason=" << why << "\n" << std::flush;
        drop(io.now_ms);
        reason_ = "thôi lần này: " + why;
        return TickResult::idle;
    }
    TickResult register_(GameIo& io, std::uint64_t remains) {
        const auto& d = *door(io);
        const auto at = *guard(d);
        if (!seeking_) {
            seeking_ = true;
            std::cout << "bai_hu_tang=SEEK door=" << d.map << " left=" << remains / 1000 << "\n" << std::flush;
        }
        reason_ = "đang tới Đại Điện báo danh";
        if (ServerTrip::here(io) != d.hall_map || ServerTrip::apart(ServerTrip::position(io), at) > tolerance()) {
            if (!ports_.mover.go({d.hall_map, at, 0, "bai_hu_tang register"})) return give_up(io, "không tới được Đại Điện: " + ports_.mover.status().reason);
            moving_ = true;
            return drive_mover(io);
        }
        const auto squad = ports_.squad.view(io);
        if (remains > kLastCallMs && squad.members.size() < kTeam) {
            reason_ = "chờ đồng đội ở cửa, " + std::to_string(squad.members.size()) + " người";
            // Không gom được thì vẫn chờ: tới giờ tự vào một mình.
            if (squad.complete || ports_.squad.gather({d.hall_map, at, d.min_level, d.max_level, 2, io.now_ms + remains - kLastCallMs, id_})) (void)ports_.squad.tick(io);
            return TickResult::working;
        }
        const BaiHuTeam team{rate(), std::max(1, int(squad.members.size()))};
        if (!bai_hu_may_retry(lost_, team, stronger())) return give_up(io, "chưa mạnh hơn lần thua, đội " + std::to_string(team.people) + " người");
        return ask(io);
    }
    TickResult ask(GameIo& io) {
        const auto* d = door(io);
        const auto at = d ? guard(*d) : std::nullopt;
        if (!at) return trip_.expire(io) ? TickResult::working : broken(trip_.broken());
        reason_ = "đang báo danh";
        switch (trip_.converse(io, d->npc, *at, d->selections, tolerance())) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::unseen: reason_ = "chờ thấy Hộ Vệ ở cửa"; return TickResult::idle;
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::refused:
                std::cout << "bai_hu_tang=REFUSED text=" << trip_.text() << "\n" << std::flush;
                entered_ = true;
                return give_up(io, "refused");
            case ServerTrip::Talk::silent: break;
        }
        return give_up(io, "npc-silent");
    }

public:
    BaiHuTang(std::shared_ptr<const contracts::GameData> data, BaiHuPorts ports) : ports_(ports), data_(std::move(data)) {
        if (data_) def_ = data_->bai_hu_tang();
        if (!def_) bad_data_ = "config server không có Bạch Hổ Đường";
    }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        const bool known = config_ != nullptr;
        const int before = known ? stronger() : 0;
        config_ = std::move(config);
        if (!config_) return;
        trip_.configure(ms("reply_ms"));
        if (known && stronger() != before) lost_.reset();
    }
    void set_active(bool active) override { active_ = active; }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    // KiemTheMobile#388: món do quái, trùm rơi ra ở tầng của cửa hợp cấp và các tầng sau nó.
    [[nodiscard]] std::string gives(int item, const GameIo& io) const override {
        if (!run_ && !blocked(io, true).empty()) return {};
        const auto* d = def_ && io.view.server_state ? door(io) : nullptr;
        if (!d) return {};
        const auto from = data_->droppers(item);
        std::set<int> seen;
        for (const auto* s = stage(d->map); s && seen.insert(s->map).second; s = stage(s->next_map))
            if (std::any_of(s->foes.begin(), s->foes.end(), [&](const auto& f) { return std::binary_search(from.begin(), from.end(), f.monster); })) return "Bạch Hổ Đường";
        return {};
    }
    [[nodiscard]] bool ready(const GameIo& io) const override {
        if (failed_ || !config_) return false;
        if (run_ || trip_.moving()) return true;
        return blocked(io).empty() && left(io.now_ms).has_value();
    }
    // Tắt công tắc thì không hẹn ai. Trận đang đánh thì đánh nốt.
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io) && (run_ || trip_.moving() || config_->flag("activity_bai_hu_tang")); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (run_ || trip_.moving() || trip_.pending() || moving_ || (hunting_ && ports_.hunter.status().busy) || ports_.squad.status().busy ||
                             (!active_ && seeking_)), reason_};
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) return broken("chưa nhận config hành vi (set_behavior_config)");
        if (!io.view.server_state) return TickResult::idle;
        if (trip_.failed()) return broken(trip_.broken());
        if (trip_.moving()) { if (hunting_) ports_.hunter.stop(); if (moving_) ports_.mover.cancel(); }
        if (auto r = trip_.answer(io)) return *r;
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (run_) return battle(io);
        if (hunting_) return rest(io);
        if (moving_) return drive_mover(io);
        if (trip_.pending()) return ask(io);                // chờ NPC: không đợi decision_ms
        if (ports_.squad.status().busy) { (void)ports_.squad.tick(io); return TickResult::working; }
        if (io.now_ms < next_) return TickResult::idle;
        next_ = io.now_ms + ms("decision_ms");
        if (!active_) return seeking_ ? give_up(io, "switched-off") : TickResult::idle;
        if (ServerTrip::role(io, 16) <= 0) { reason_ = "đang ngã"; return TickResult::idle; }
        if (auto why = blocked(io); !why.empty()) {
            if (seeking_) (void)give_up(io, why);
            reason_ = std::move(why);
            return TickResult::idle;
        }
        const auto remains = left(io.now_ms);
        if (!remains) {
            if (seeking_) return give_up(io, "too-late");
            reason_ = "chờ giờ báo danh";
            return TickResult::idle;
        }
        return register_(io, *remains);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!bad_data_.empty() || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        const auto seen = trip_.observe(frame, ev, io, [&](int map) { return run_ || stage(map); });
        if (const auto at = trip_.server_ms(now)) {
            const auto day = at / kDayMs;
            if (day_ >= 0 && day != day_) entered_ = false;
            day_ = day;
        }
        const int here = ServerTrip::here(io);
        if (seen == ServerTrip::Seen::arrived) {
            moving_ = false;
            if (stage(here)) { if (!run_) entered_ = true; enter(io); }
            else if (run_) finish(io);
        } else if (!run_ && stage(here) && !trip_.moving() && io.view.fresh_for(io.view.session)) {   // bật bot lên thấy mình ở trong: đánh tiếp
            entered_ = true;
            enter(io);
        }
        if (run_) { watch(ev, io); return; }
        // Lý do chưa đi hiện trên dashboard cả khi hoạt động không được chọn.
        if (now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!config_->flag("activity_bai_hu_tang")) return;
        const auto why = blocked(io);
        if (why != skipped_) {
            skipped_ = why;
            std::cout << "bai_hu_tang=SKIP reason=" << (why.empty() ? "chờ giờ báo danh" : why) << "\n" << std::flush;   // hết bị chặn cũng ghi, để dashboard không giữ lý do cũ
        }
        if (!why.empty()) reason_ = why;
        else if (!seeking_ && !left(now)) reason_ = "chờ giờ báo danh";
    }
    void watch(const ktmcore::session::WorldEvent& ev, const GameIo& io) {
        auto& run = *run_;
        const auto now = io.now_ms;
        const auto* s = stage(ServerTrip::here(io));
        for (const auto& [gain, value] : ev.changes.gains) if (gain == ktmcore::state::Gain::experience && value > 0) run.exp += value;
        const bool down = ServerTrip::role(io, 16) <= 0;
        if (down && !run.down) std::cout << "bai_hu_tang=DOWN round=" << (s ? s->round : 0) << "\n" << std::flush;
        run.down = down;
        if (!s) return;
        bool died = false;
        const auto& world = *io.view.server_state;
        if (!run.beaten) for (const auto& [actor, mob] : world.population.monsters) {
            if (!mob || std::none_of(s->foes.begin(), s->foes.end(), [&](const auto& f) { return f.boss && f.monster == mob->number(11); })) continue;
            if (mob->number(9) <= 0) { died = died || actor == run.boss; continue; }
            if (actor != run.boss) std::cout << "bai_hu_tang=BOSS round=" << s->round << " hp=" << mob->number(9) << "\n" << std::flush;
            run.boss = actor;
            run.boss_seen = now;
        }
        const auto& peers = world.character.peers;
        for (const auto& row : ev.combat.hits) {
            if (run.boss && row.hit.target == run.boss && row.hit.hp <= 0) died = true;
            if (row.hit.target != io.view.session.role_id || row.hit.source == row.hit.target) continue;
            const auto who = peers.find(row.hit.source);
            if (who == peers.end() || !who->second) continue;
            run.attacked = now;
            if (run.refuge) continue;
            run.refuge = bai_hu_retreat(*s, {int(who->second->number(13)), int(who->second->number(14))});
            std::cout << "bai_hu_tang=ATTACKED by=" << row.hit.source << "\n" << std::flush;
        }
        if (died && !run.beaten) pass(s->map);
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        trip_.interrupted(finish);
        run_.reset();
        moving_ = hunting_ = seeking_ = false;
    }

    [[nodiscard]] std::string memory() const override {
        if (day_ < 0) return {};
        std::ostringstream out;
        out << "1 " << day_ << " " << int(entered_);
        if (lost_) out << " " << lost_->rate << " " << lost_->people;
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0, entered = 0;
        std::int64_t day = -1;
        if (!(in >> version >> day >> entered) || version != 1 || day < 0 || entered < 0 || entered > 1) return false;
        BaiHuTeam lost;
        if (in >> lost.rate) { if (!(in >> lost.people) || lost.rate < 0 || lost.people < 1) return false; lost_ = lost; }
        if (day_ < 0) day_ = day;               // gói nhịp tim tới sau sẽ tự sang ngày
        if (day_ == day && entered) entered_ = true;
        std::cout << "bai_hu_tang=RECALL entered=" << int(entered_) << " lost=" << int(lost_.has_value()) << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_bai_hu_tang(std::shared_ptr<const ktmbot::contracts::GameData> data, BaiHuPorts ports) {
    return std::make_unique<BaiHuTang>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
