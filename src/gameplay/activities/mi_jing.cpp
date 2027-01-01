// make_mi_jing: hoạt động Bí Cảnh (KiemTheMobile#392, AGENTS.md mục "Bí Cảnh"). Ba đoạn: chờ đủ điều kiện (blocked), lập đội ở chỗ Quan Quân Nhu
// (gather, together), farm tới khi server đưa ra (farm). Phần bấm NPC, đổi map, hồi sinh ở server_trip.hpp.
#include "contract/mi_jing.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <climits>
#include <deque>
#include <sstream>

namespace ktmbot::gameplay::activities {
using contracts::MiJingDef;

bool mi_jing_left(const MiJingDef& def, const MiJingDay& day) { return day.rounds < def.rounds_per_day && day.misses < kMiJingMisses; }

bool mi_jing_fit(const MiJingDef& def, int level, double rate, std::uint64_t limit_ms) {
    std::int64_t most = 0;
    for (const auto& f : def.foes) if (!f.boss) most = std::max(most, f.hp + f.hp_per_level * level);
    return rate > 0 && most > 0 && double(most) * 1000 <= rate * double(limit_ms) * (1 + 1e-9);
}

std::vector<contracts::SpawnArea> mi_jing_share(const MiJingDef& def, int index, int count) {
    std::vector<contracts::SpawnArea> all;
    for (const auto& f : def.foes) if (!f.boss) all.push_back({f.at, 0, 1});
    const auto size = std::ptrdiff_t(all.size());
    if (index < 0 || index >= count || count > size) return all;
    return {all.begin() + size * index / count, all.begin() + size * (index + 1) / count};
}

namespace {
constexpr std::uint64_t kHourMs = 3600000;

class MiJing final : public Activity {
    struct Run {
        std::uint64_t at = 0;
        std::int64_t exp = 0;
        int kills = 0, tally = 0, downs = 0;    // tally: HuntTally::normal lần đọc trước
        bool down = false;
        std::string sharing;                    // ai đang ở trong map, để biết lúc chia lại
        std::vector<contracts::SpawnArea> areas;
    };
    struct Outing {
        bool gathering = false, formed = false, declined = false, led = false, handed = false;
        std::uint64_t until = 0, steady_since = 0, hand_since = 0, wait_until = 0;
        std::int64_t leader = 0;
        std::set<std::int64_t> members;
    };

    const std::string id_ = "mi_jing";
    MiJingPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<MiJingDef> def_;
    std::string bad_data_, reason_, skipped_;
    ServerTrip trip_{"mi_jing"};
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false;
    std::uint64_t next_ = 0, reviewed_at_ = 0;
    std::optional<Run> run_;
    Outing outing_;
    std::optional<std::uint64_t> skip_until_;   // giờ hẹn đã thôi (mốc hết giờ gom)
    std::deque<std::uint64_t> downs_;           // các lần ngã trong một giờ qua
    // ----- Trí nhớ -----
    std::int64_t day_ = -1;                     // ngày máy chủ của today_; -1: chưa có giờ máy chủ
    MiJingDay today_;

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    [[nodiscard]] std::optional<std::uint64_t> meeting_now(std::uint64_t now) const {
        return xoyo_meeting(now, ms("mi_jing_party_every_ms"), ms("mi_jing_party_offset_ms"), ms("mi_jing_party_wait_ms"));
    }
    [[nodiscard]] std::optional<std::uint64_t> meeting_until(std::uint64_t now) const {
        const auto until = meeting_now(now);
        return until && until != skip_until_ ? until : std::nullopt;
    }
    [[nodiscard]] int tickets() const { return ports_.buyer.count_in_bag(def_->ticket); }
    [[nodiscard]] bool fit(int level) const { return mi_jing_fit(*def_, level, ports_.hunter.usual_rate(), ms("hunt_max_kill_ms")); }

    // Vì sao chưa đi được; rỗng là đi được (AGENTS.md, "Khi nào đi"). Không gồm giờ hẹn.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!bad_data_.empty()) return bad_data_;
        if (day_ < 0) return "chờ giờ máy chủ";
        const int level = int(ServerTrip::role(io, 5));
        if (level < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        if (io.view.server_state->team.id() >= 0 && !ports_.squad.view(io).in_team) return "đang ở đội khác";
        if (today_.rounds >= def_->rounds_per_day) return "hết lượt hôm nay";
        if (!mi_jing_left(*def_, today_)) return "hôm nay hẹn " + std::to_string(today_.misses) + " lần không vào được";
        if (ports_.hunter.usual_rate() <= 0) return "chưa đo được sức đánh";
        if (!fit(level)) return "quái Bí Cảnh quá sức";
        return {};
    }
    // Đứng yên trong map server đưa vào vì không đi hay không đánh được: một dòng log khi lý do đổi.
    TickResult stuck(std::string why) {
        reason_ = std::move(why);
        if (reason_ != stuck_) { stuck_ = reason_; std::cout << "mi_jing=WAIT reason=" << stuck_ << "\n" << std::flush; }
        return TickResult::idle;
    }
    std::string stuck_;
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "mi_jing=FAIL reason=" << why << "\n" << std::flush; }
    TickResult broken(const std::string& why) { fail(why); return TickResult::failed; }

    // ----- Trong lượt -----
    void begin(const GameIo& io, bool count) {
        run_.emplace();
        run_->at = io.now_ms;
        stuck_.clear();
        run_->tally = ports_.hunter.tally().normal;
        if (count) ++today_.rounds;
        outing_.gathering = false;
        std::cout << "mi_jing=ENTER round=" << today_.rounds << " size=" << ports_.squad.view(io).members.size() << "\n" << std::flush;
    }
    void finish(const GameIo& io) {
        std::cout << "mi_jing=END minutes=" << (io.now_ms - run_->at) / 60000 << " exp=" << run_->exp << " kills=" << run_->kills << " downs=" << run_->downs
                  << "\n" << std::flush;
        run_.reset();
        drop(io.now_ms);
    }
    TickResult farm(GameIo& io) {
        if (ServerTrip::role(io, 16) <= 0) return fallen(io);
        const auto squad = ports_.squad.view(io);
        const auto me = io.view.session.role_id;
        std::set<std::int64_t> inside{me};
        for (const auto& m : squad.members) if (m.map == def_->map) inside.insert(m.role);
        std::string sharing;
        for (const auto role : inside) sharing += std::to_string(role) + ",";
        if (sharing != run_->sharing) {
            run_->sharing = sharing;
            run_->areas = mi_jing_share(*def_, int(std::distance(inside.begin(), inside.find(me))), int(inside.size()));
        }
        HuntGoal goal{def_->map, foe(), 0, 0, 0, "mi_jing"};
        goal.areas = run_->areas;
        if (!ports_.hunter.hunt(goal) && !ports_.hunter.status().busy) {
            const auto why = "trong Bí Cảnh: " + ports_.hunter.status().reason;
            ports_.hunter.stop();
            return stuck(why);
        }
        hunting_ = true;
        const auto left = def_->duration_ms > io.now_ms - run_->at ? (def_->duration_ms - (io.now_ms - run_->at)) / 60000 : 0;
        reason_ = "farm trong Bí Cảnh, còn khoảng " + std::to_string(left) + " phút";
        return drive_hunter(io);
    }
    // Quái thường: mọi con cùng một mã trong file; nhiều mã thì lấy mã của chỗ đầu tiên trong phần của mình.
    [[nodiscard]] int foe() const {
        for (const auto& f : def_->foes) if (!f.boss && (run_->areas.empty() || (f.at.x == run_->areas.front().at.x && f.at.y == run_->areas.front().at.y))) return f.monster;
        return 0;
    }
    TickResult fallen(GameIo& io) {
        if (hunting_) if (const auto r = rest(io); r != TickResult::idle) return r;
        while (!downs_.empty() && io.now_ms - downs_.front() >= kHourMs) downs_.pop_front();
        if (!config_->flag("revive") || std::int64_t(downs_.size()) > config_->integer("revive_per_hour")) {
            return stuck("ngã quá nhiều trong Bí Cảnh, nằm chờ");
        }
        reason_ = "đã ngã, hồi sinh trong Bí Cảnh";
        return trip_.revive(io) ? TickResult::working : TickResult::idle;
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

    // ----- Lập đội -----
    void drop(std::uint64_t now) {
        ports_.squad.leave();
        trip_.reset_talk();
        outing_ = {};
        if (const auto until = meeting_now(now)) skip_until_ = until;
    }
    TickResult disband(const GameIo& io, const std::string& why, bool miss = true) {
        if (miss) ++today_.misses;
        std::cout << "mi_jing=DISBAND reason=" << why << " size=" << outing_.members.size() << " misses=" << today_.misses << "\n" << std::flush;
        drop(io.now_ms);
        reason_ = "thôi chuyến này: " + why;
        return TickResult::idle;
    }
    [[nodiscard]] std::optional<contracts::NpcSpot> npc() const {
        for (const auto& s : data_->npcs(def_->gate_npc)) if (s.map == def_->gate_map) return s;
        return {};
    }
    // Đi tới Quan Quân Nhu, cũng là chỗ hẹn; nullopt là đang đứng đó.
    std::optional<TickResult> go_meeting(GameIo& io) {
        const auto spot = *npc();
        if (ServerTrip::here(io) == spot.map && ServerTrip::apart(ServerTrip::position(io), spot.at) <= tolerance()) return {};
        if (!ports_.mover.go({spot.map, spot.at, 0, "mi_jing meet"})) return disband(io, "không tới được Quan Quân Nhu: " + ports_.mover.status().reason);
        moving_ = true;
        return drive_mover(io);
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) return broken("movement: " + ports_.mover.status().reason);
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    TickResult gather(GameIo& io, std::uint64_t until) {
        if (!outing_.gathering) {
            outing_ = {};
            outing_.gathering = true;
            outing_.until = until;
            std::cout << "mi_jing=SEEK until=" << until << " tickets=" << tickets() << "\n" << std::flush;
        }
        reason_ = "đang lập đội ở chỗ Quan Quân Nhu";
        if (auto r = go_meeting(io)) return *r;
        SquadGoal goal{ServerTrip::here(io), ServerTrip::position(io), def_->min_level, INT_MAX, 2, outing_.until, id_};
        goal.title = "Bí Cảnh";
        goal.leave_server_ms = trip_.server_at(io.now_ms, outing_.until);
        if (!ports_.squad.gather(goal)) return disband(io, "không gom được đội: " + ports_.squad.status().reason);
        (void)ports_.squad.tick(io);
        reason_ = ServerTrip::with_squad("đang lập đội ở chỗ Quan Quân Nhu", ports_.squad);
        return TickResult::working;
    }
    TickResult together(GameIo& io, const SquadView& squad) {
        const auto now = io.now_ms;
        std::set<std::int64_t> members;
        int levels = 0;
        for (const auto& m : squad.members) { members.insert(m.role); levels += m.level; }
        const auto lead = squad.leader ? io.view.session.role_id : io.view.server_state->team.leader();
        if (members != outing_.members || lead != outing_.leader) {
            if (lead != outing_.leader) outing_.handed = false;
            outing_.members = std::move(members);
            outing_.leader = lead;
            outing_.steady_since = now;
        }
        if (!outing_.formed) {
            if (!squad.complete) {
                if (now >= outing_.until) return disband(io, "not-enough-people");
                if (auto r = go_meeting(io)) return *r;
                (void)ports_.squad.tick(io);
                reason_ = ServerTrip::with_squad("đang lập đội ở chỗ Quan Quân Nhu", ports_.squad);
                return TickResult::working;
            }
            outing_.formed = true;
            outing_.wait_until = now + ms("mi_jing_party_wait_ms");
            std::cout << "mi_jing=SQUAD size=" << squad.members.size() << " leader=" << int(squad.leader) << " level=" << levels / int(squad.members.size())
                      << " tickets=" << tickets() << "\n" << std::flush;
        }
        if (squad.members.size() < 2) return disband(io, "too-few");
        if (now >= outing_.wait_until) return disband(io, "nobody-starts");
        if (auto r = go_meeting(io)) return *r;
        if (!squad.leader) { outing_.led = false; reason_ = "chờ người có Bản Đồ Bí Cảnh mở cửa"; return TickResult::idle; }
        if (tickets() <= 0 || !fit(levels / int(squad.members.size()))) return hand_over(io, squad);
        if (now < outing_.steady_since + ms("reply_ms")) { reason_ = "đội vừa đổi người, chờ chắc không ai rời"; return TickResult::idle; }
        if (!std::all_of(squad.members.begin(), squad.members.end(), [&](const auto& m) { return m.map == ServerTrip::here(io); })) {
            reason_ = "chờ đồng đội tới chỗ hẹn";
            return TickResult::idle;
        }
        return ask(io);
    }
    TickResult ask(GameIo& io) {
        reason_ = "đang xin vào Bí Cảnh";
        switch (trip_.converse(io, def_->gate_npc, npc()->at, def_->selections, tolerance())) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::unseen: reason_ = "chờ thấy Quan Quân Nhu"; return TickResult::idle;
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::refused: std::cout << "mi_jing=REFUSED text=" << trip_.text() << "\n" << std::flush; return disband(io, "refused");
            case ServerTrip::Talk::silent: break;
        }
        return disband(io, "npc-silent");
    }
    // Không có bản đồ, hoặc đội quá sức mình: nhường người kế. Quay lại mình lần nữa là không ai mở được.
    TickResult hand_over(GameIo& io, const SquadView& squad) {
        const auto me = io.view.session.role_id;
        if (outing_.declined && !outing_.led) return disband(io, "nobody-has-ticket");
        if (!outing_.led) outing_.hand_since = io.now_ms;
        outing_.declined = outing_.led = true;
        const auto* map = data_->map(ServerTrip::here(io));
        if (!map || !map->team.change_leader || io.now_ms - outing_.hand_since >= 2 * ms("reply_ms")) return disband(io, "cannot-hand-over");
        reason_ = "không có Bản Đồ Bí Cảnh, nhường đội trưởng";
        if (!outing_.handed) {
            std::int64_t next = 0, least = 0;
            for (const auto& m : squad.members) {
                if (m.role == me) continue;
                if (m.role > me && (!next || m.role < next)) next = m.role;
                if (!least || m.role < least) least = m.role;
            }
            const auto to = next ? next : least;
            if (ports_.squad.promote(to)) {
                outing_.handed = true;
                std::cout << "mi_jing=HANDOVER to=" << to << "\n" << std::flush;
            }
        }
        (void)ports_.squad.tick(io);
        return TickResult::working;
    }

public:
    MiJing(std::shared_ptr<const contracts::GameData> data, MiJingPorts ports) : ports_(ports), data_(std::move(data)) {
        if (data_) def_ = data_->mi_jing();
        if (!def_) bad_data_ = "config server không có MiJing.xml";
        else if (def_->selections.empty() || !npc()) bad_data_ = "không đọc được NPC mở Bí Cảnh";
    }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        config_ = std::move(config);
        if (config_) trip_.configure(ms("reply_ms"));
        skip_until_.reset();
    }
    void set_active(bool active) override { active_ = active; }
    // Trong lượt là đang săn, để Sống sót ăn và uống như lúc train.
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    [[nodiscard]] bool ready(const GameIo& io) const override {
        if (failed_ || !config_) return false;
        if (run_ || trip_.moving()) return true;
        return blocked(io).empty() && (outing_.gathering || outing_.formed || meeting_until(io.now_ms));
    }
    // Tắt công tắc thì không hẹn ai: bộ não hỏi cả hoạt động không được xếp hạng. Lượt đang chơi thì chơi nốt.
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io) && (run_ || trip_.moving() || config_->flag("activity_mi_jing")); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (run_ || trip_.moving() || trip_.pending() || moving_ || (hunting_ && ports_.hunter.status().busy) || ports_.squad.status().busy ||
                             (!active_ && (outing_.gathering || outing_.formed))), reason_};
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) return broken("chưa nhận config hành vi (set_behavior_config)");
        if (!io.view.server_state) return TickResult::idle;
        if (trip_.failed()) return broken(trip_.broken());
        if (trip_.moving() && hunting_) ports_.hunter.stop();
        if (auto r = trip_.answer(io)) return *r;
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (run_) {
            if (moving_) { ports_.mover.cancel(); moving_ = false; }
            return farm(io);
        }
        if (hunting_) return rest(io);
        if (moving_) return drive_mover(io);
        if (!trip_.pending() && ports_.squad.status().busy) { (void)ports_.squad.tick(io); return TickResult::working; }
        const auto squad = ports_.squad.view(io);
        if (trip_.pending()) return outing_.formed ? ask(io) : trip_.expire(io) ? TickResult::working : broken(trip_.broken());   // chờ NPC: không đợi decision_ms
        if (io.now_ms < next_) return TickResult::idle;
        next_ = io.now_ms + ms("decision_ms");
        if (!active_ || ServerTrip::role(io, 16) <= 0) {
            if (active_) { reason_ = "đang ngã"; return TickResult::idle; }
            if (outing_.gathering || outing_.formed) return disband(io, "switched-off", false);
            return TickResult::idle;
        }
        if (auto why = blocked(io); !why.empty()) {
            if (outing_.gathering || outing_.formed) (void)disband(io, why);
            reason_ = std::move(why);
            return TickResult::idle;
        }
        if (squad.gave_seat && (outing_.gathering || outing_.formed)) {
            (void)disband(io, "gave-seat", false);
            reason_ = "đã nhường chỗ cho người chơi xin vào, thôi chuyến này";
            return TickResult::idle;
        }
        if (squad.in_team && !outing_.gathering && !outing_.formed) { reason_ = "chờ rời đội cũ"; (void)ports_.squad.tick(io); return TickResult::idle; }
        if (squad.in_team) return together(io, squad);
        if (outing_.formed) return disband(io, "team-gone");
        const auto until = meeting_until(io.now_ms);
        if (outing_.gathering && io.now_ms >= outing_.until) return disband(io, "not-enough-people");
        if (!until) { reason_ = "chờ giờ hẹn"; return TickResult::idle; }
        return gather(io, *until);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!bad_data_.empty() || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        // Ngoài lượt chỉ nhận lần đưa vào Bí Cảnh: đi NPC, qua cổng, hồi sinh về thành có Mover và Sống sót trả lời.
        const auto seen = trip_.observe(frame, ev, io, [&](int map) { return run_ || map == def_->map; });
        if (const auto at = trip_.server_ms(now)) {
            const auto day = at / ServerTrip::kDayMs;
            if (day_ >= 0 && day != day_) today_ = {};
            day_ = day;
        }
        const bool inside = ServerTrip::here(io) == def_->map;
        if (seen == ServerTrip::Seen::arrived) {
            if (inside && !run_) begin(io, true);
            else if (!inside && run_) finish(io);
        } else if (inside && !run_ && !trip_.moving() && io.view.fresh_for(io.view.session)) begin(io, false);   // bật bot lên thấy mình ở trong: farm tiếp
        if (run_) {
            for (const auto& [gain, value] : ev.changes.gains) if (gain == ktmcore::state::Gain::experience && value > 0) run_->exp += value;
            const int normal = ports_.hunter.tally().normal;
            run_->kills += normal >= run_->tally ? normal - run_->tally : normal;   // tally đếm lại từ đầu khi đổi mục tiêu
            run_->tally = normal;
            const bool down = ServerTrip::role(io, 16) <= 0;
            if (down && !run_->down) {
                ++run_->downs;
                downs_.push_back(now);
                std::cout << "mi_jing=DOWN count=" << run_->downs << "\n" << std::flush;
            }
            run_->down = down;
            return;
        }
        // Lý do chưa đi hiện trên dashboard cả khi hoạt động không được chọn.
        if (now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!config_->flag("activity_mi_jing")) return;
        const auto why = blocked(io);
        if (why != skipped_) {
            skipped_ = why;
            std::cout << "mi_jing=SKIP reason=" << (why.empty() ? "chờ giờ hẹn" : why) << "\n" << std::flush;   // hết bị chặn cũng ghi, để dashboard không giữ lý do cũ
        }
        if (!why.empty()) reason_ = why;
        else if (!outing_.gathering && !outing_.formed && !meeting_until(now)) reason_ = "chờ giờ hẹn";
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        trip_.interrupted(finish);
        run_.reset();
        outing_ = {};
        moving_ = hunting_ = false;
    }

    [[nodiscard]] std::string memory() const override {
        if (day_ < 0) return {};
        return "1 " + std::to_string(day_) + " " + std::to_string(today_.rounds) + " " + std::to_string(today_.misses);
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0;
        std::int64_t day = -1;
        MiJingDay today;
        std::string more;
        if (!(in >> version >> day >> today.rounds >> today.misses) || version != 1 || in >> more || day < 0 || today.rounds < 0 || today.misses < 0) return false;
        if (day_ < 0) day_ = day;               // gói nhịp tim tới sau sẽ tự sang ngày
        if (day_ == day) { today_.rounds += today.rounds; today_.misses += today.misses; }
        std::cout << "mi_jing=RECALL rounds=" << today_.rounds << " misses=" << today_.misses << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_mi_jing(std::shared_ptr<const ktmbot::contracts::GameData> data, MiJingPorts ports) {
    return std::make_unique<MiJing>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
