// make_family_fuben: hoạt động Vượt ải gia tộc (KiemTheMobile#395, AGENTS.md mục "Vượt ải gia tộc"). Ba đoạn: chờ đủ điều kiện (blocked), hẹn nhau ở
// Mã Xuyên Sơn (meet), hạ từng trùm rồi ra (play). Phần bấm NPC, đổi map, hồi sinh ở server_trip.hpp.
#include "contract/family_fuben.hpp"
#include "bag_tidy.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <climits>
#include <deque>
#include <map>
#include <sstream>

namespace ktmbot::gameplay::activities {
using contracts::FamilyFubenDef;

std::int64_t family_fuben_week(std::int64_t server_ms) { return server_ms / ServerTrip::kDayMs / 7; }   // ngày 0 (01/01/0001) là thứ Hai

bool family_fuben_left(const FamilyFubenDef& def, const FamilyFubenWeek& week) { return week.rounds < def.rounds_per_week; }
bool family_fuben_may_retry(const std::optional<FamilyFubenLoss>& lost, std::int64_t day, double rate, int stronger_percent) {
    if (!lost || day > lost->day) return true;
    return lost->rate > 0 && rate * 100 >= lost->rate * (100 + stronger_percent) * (1 - 1e-9);
}

bool family_fuben_fit(const FamilyFubenDef& def, double rate, int people, std::uint64_t limit_ms) {
    std::int64_t most = 0;
    for (const auto& b : def.bosses) most = std::max(most, b.hp + b.hp_per_level * people);
    return rate > 0 && people > 0 && most > 0 && double(most) * 1000 <= rate * people * double(limit_ms) * (1 + 1e-9);
}

namespace {
constexpr std::uint64_t kHourMs = 3600000;
constexpr std::uint64_t kLootMaxMs = 30000;     // món ở chỗ không tới được thì không đứng mãi
constexpr std::uint64_t kGoneMs = 10000;        // đứng ở chỗ trùm chừng này mà không thấy con nào sống: người khác đã hạ
constexpr float kSpotNear = 800;                // gần chừng này là chắc chắn thấy được trùm
constexpr std::int64_t kMaster = 1;             // FamilyRank.Master

class FamilyFuben final : public Activity {
    struct Spot { bool done = false; std::int64_t actor = 0; contracts::Point at; };   // actor: trùm sống của chỗ này, 0 là chưa thấy
    struct Run {
        std::uint64_t at = 0;
        std::int64_t exp = 0;
        int downs = 0, coins = 0, people = 1;   // coins: Looter::dropped lúc vào; people: nhiều nhất từng thấy, để mục tiêu của Hunter không đổi hoài
        bool down = false, lost = false;
        std::vector<Spot> spots;
        std::optional<std::uint64_t> alone_since, fight_since, loot_since;
        contracts::Point loot_at;
    };
    struct Outing { bool on = false, counted = false; std::uint64_t until = 0; std::optional<std::uint64_t> short_since; };

    const std::string id_ = "family_fuben";
    FamilyFubenPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<FamilyFubenDef> def_;
    std::string bad_data_, reason_, skipped_, stuck_;
    ServerTrip trip_{"family_fuben"};
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false;
    std::uint64_t next_ = 0, reviewed_at_ = 0;
    std::optional<Run> run_;
    Outing outing_;
    BagTidy tidy_;
    int room_ = 0;                              // bag_slots()
    std::optional<std::uint64_t> skip_until_;   // giờ hẹn đã thôi (mốc hết giờ gom)
    std::deque<std::uint64_t> downs_;           // các lần ngã trong một giờ qua
    // ----- Trí nhớ -----
    std::int64_t week_no_ = -1, day_ = -1;      // theo giờ máy chủ; -1: chưa có
    FamilyFubenWeek week_;
    std::optional<FamilyFubenLoss> lost_;       // lần thua gần nhất
    int misses_ = 0;                            // số lần hẹn hỏng trong day_

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    [[nodiscard]] static std::int64_t role(const GameIo& io, int tag) { return ServerTrip::role(io, tag); }
    [[nodiscard]] double rate() const { return ports_.hunter.boss_rate() > 0 ? ports_.hunter.boss_rate() : ports_.hunter.usual_rate(); }
    [[nodiscard]] std::optional<std::uint64_t> meeting_now(std::uint64_t now) const {
        return xoyo_meeting(now, ms("family_fuben_party_every_ms"), ms("family_fuben_party_offset_ms"), ms("family_fuben_party_wait_ms"));
    }
    [[nodiscard]] std::optional<std::uint64_t> meeting_until(std::uint64_t now) const {
        const auto until = meeting_now(now);
        return until && until != skip_until_ ? until : std::nullopt;
    }
    // Người cùng gia tộc đang thấy ở map này, không kể mình.
    template<class F> void each_kin(const GameIo& io, F&& f) const {
        const auto family = role(io, 8);
        for (const auto& [who, p] : io.view.server_state->character.peers)
            if (p && who != io.view.session.role_id && family > 0 && p->number(8) == family && p->number(12) == role(io, 12)) f(*p);
    }

    [[nodiscard]] static std::int64_t room(const GameIo& io) { return free_slots(*io.view.server_state); }

    // Vì sao chưa đi được; rỗng là đi được (AGENTS.md, "Khi nào đi"). Không gồm giờ hẹn.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!bad_data_.empty()) return bad_data_;
        if (day_ < 0) return "chờ giờ máy chủ";
        const auto level = role(io, 5), most = config_->integer("family_fuben_max_level");
        if (level < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        if (most > 0 && level > most) return "quá cấp " + std::to_string(most) + ", trùm không còn cho kinh nghiệm";
        if (role(io, 8) <= 0) return "chưa có gia tộc";
        if (io.view.server_state->team.id() >= 0 && !ports_.squad.view(io).in_team) return "đang ở đội khác";
        if (!family_fuben_left(*def_, week_)) return "hết lượt tuần này";
        if (const int more = int(config_->integer("family_fuben_stronger_percent")); !family_fuben_may_retry(lost_, day_, rate(), more))
            return "hôm nay đã thua, nghỉ tới ngày mai hoặc tới khi mạnh hơn " + std::to_string(more) + "%";
        if (misses_ >= kFamilyFubenMisses) return "hôm nay hẹn " + std::to_string(misses_) + " lần không vào được";
        if (rate() <= 0) return "chưa đo được sức đánh";
        if (!family_fuben_fit(*def_, rate(), kFamilyFubenPeople, ms("family_fuben_kill_ms"))) return "trùm Vượt ải quá sức";
        // Đã hẹn rồi thì vẫn vào cho đủ người, nhặt thiếu còn hơn cả đội mất lượt.
        if (!outing_.on && room(io) < kFamilyFubenBagFloor) return BagTidy::lacking(kFamilyFubenBagFloor);
        return {};
    }
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "family_fuben=FAIL reason=" << why << "\n" << std::flush; }
    TickResult broken(const std::string& why) { fail(why); return TickResult::failed; }
    // Đứng yên trong phó bản: một dòng log khi lý do đổi.
    TickResult stuck(std::string why) {
        reason_ = std::move(why);
        if (reason_ != stuck_) { stuck_ = reason_; std::cout << "family_fuben=WAIT reason=" << stuck_ << "\n" << std::flush; }
        return TickResult::idle;
    }

    // ----- Trong lượt -----
    void begin(const GameIo& io, bool count) {
        run_.emplace();
        run_->at = io.now_ms;
        run_->coins = ports_.looter.dropped(def_->coin);
        run_->spots.resize(def_->bosses.size());
        stuck_.clear();
        if (count) ++week_.rounds;
        outing_ = {};
        std::cout << "family_fuben=ENTER round=" << week_.rounds << " size=" << ports_.squad.view(io).members.size() << "\n" << std::flush;
    }
    void finish(const GameIo& io) {
        std::cout << "family_fuben=END killed=" << std::count_if(run_->spots.begin(), run_->spots.end(), [](const auto& s) { return s.done; }) << "/" << run_->spots.size()
                  << " minutes=" << (io.now_ms - run_->at) / 60000 << " exp=" << run_->exp << " coins=" << ports_.looter.dropped(def_->coin) - run_->coins
                  << " downs=" << run_->downs << "\n" << std::flush;
        run_.reset();
        drop(io.now_ms);
    }
    void lose(const std::string& why) {
        if (std::exchange(run_->lost, true)) return;
        lost_ = FamilyFubenLoss{day_, rate()};
        std::cout << "family_fuben=LOSE why=" << why << " rate=" << std::int64_t(lost_->rate) << "\n" << std::flush;
    }
    void beaten(std::size_t i, contracts::Point at, bool seen, std::uint64_t now) {
        auto& spot = run_->spots[i];
        if (std::exchange(spot.done, true)) return;
        run_->alone_since.reset();
        run_->fight_since.reset();
        run_->loot_since = now;
        run_->loot_at = at;
        std::cout << "family_fuben=KILL index=" << i + 1 << " seen=" << int(seen) << "\n" << std::flush;
    }
    // Hai trùm có thể cùng mã: con nào thấy lần đầu ở gần chỗ nào thì tính cho chỗ đó tới khi nó chết.
    void watch(const ktmcore::session::WorldEvent& ev, const GameIo& io) {
        auto& run = *run_;
        const auto& monsters = io.view.server_state->population.monsters;
        for (const auto& [actor, mob] : monsters) {
            if (!mob) continue;
            const contracts::Point at{int(mob->number(6)), int(mob->number(7))};
            const bool alive = mob->number(9) > 0;
            auto mine = std::find_if(run.spots.begin(), run.spots.end(), [&](const auto& s) { return s.actor == actor; });
            if (mine == run.spots.end()) {
                float best = 0;
                for (std::size_t i = 0; alive && i < run.spots.size(); ++i) {
                    const auto& boss = def_->bosses[i];
                    if (boss.monster != mob->number(11) || run.spots[i].done || (run.spots[i].actor && monsters.contains(run.spots[i].actor))) continue;
                    if (const auto far = ServerTrip::apart(boss.at, at); mine == run.spots.end() || far < best) { best = far; mine = run.spots.begin() + std::ptrdiff_t(i); }
                }
                if (mine == run.spots.end()) continue;
                mine->actor = actor;
                std::cout << "family_fuben=BOSS index=" << mine - run.spots.begin() + 1 << " hp=" << mob->number(9) << "\n" << std::flush;
            }
            mine->at = at;
            if (!alive) beaten(std::size_t(mine - run.spots.begin()), at, true, io.now_ms);
        }
        for (const auto& row : ev.combat.hits) if (row.monster && row.hit.hp <= 0)
            for (std::size_t i = 0; i < run.spots.size(); ++i) if (run.spots[i].actor == row.hit.target) beaten(i, run.spots[i].at, true, io.now_ms);
    }
    TickResult play(GameIo& io) {
        auto& run = *run_;
        if (role(io, 16) <= 0) return fallen(io);
        if (run.loot_since) {
            const auto waited = io.now_ms - *run.loot_since;
            if (waited < kFamilyFubenLootMs || (waited < kLootMaxMs && ports_.looter.has_pending_drop())) {
                if (const auto r = rest(io); r != TickResult::idle) return r;
                reason_ = "nhặt đồ trùm rơi";
                return walk(io, run.loot_at, "family_fuben loot").value_or(TickResult::idle);
            }
            run.loot_since.reset();
        }
        const auto next = std::find_if(run.spots.begin(), run.spots.end(), [](const auto& s) { return !s.done; });
        if (next == run.spots.end()) return out(io);
        const auto index = std::size_t(next - run.spots.begin());
        const auto& boss = def_->bosses[index];
        each_kin(io, [n = 1, &run](const auto&) mutable { run.people = std::max(run.people, ++n); });
        reason_ = "đánh trùm " + std::to_string(index + 1) + "/" + std::to_string(run.spots.size());
        // Chỗ này không còn con nào sống dù đã tới giờ ra: người khác đã hạ, hoặc bật bot lên giữa lượt.
        const auto near = ServerTrip::apart(ServerTrip::position(io), boss.at) <= kSpotNear;
        const auto& monsters = io.view.server_state->population.monsters;
        const auto in_sight = next->actor && monsters.contains(next->actor);
        if (in_sight || !near || io.now_ms < run.at + def_->prepare_ms + kGoneMs) run.alone_since.reset();
        else if (!run.alone_since) run.alone_since = io.now_ms;
        else if (io.now_ms >= *run.alone_since + kGoneMs) { beaten(index, boss.at, false, io.now_ms); return TickResult::working; }
        if (in_sight && near && !run.fight_since) run.fight_since = io.now_ms;
        if (run.fight_since && io.now_ms >= *run.fight_since + 2 * ms("family_fuben_kill_ms")) lose("slow");
        HuntGoal goal{def_->map, boss.monster, 0, 0, 0, id_};
        goal.special = true;
        goal.party = run.people;
        goal.areas = {{boss.at, 0, 1}};
        if (!ports_.hunter.hunt(goal) && !ports_.hunter.status().busy) {
            const auto why = "trong Vượt ải: " + ports_.hunter.status().reason;
            ports_.hunter.stop();   // Hunter bỏ cuộc giữa đường (bị cổng đẩy lại nhiều lần) thì chỉ nhận lại sau stop: ở đây không còn việc khác để làm
            hunting_ = false;
            if (auto r = walk(io, boss.at, "family_fuben boss")) return *r;
            return stuck(why);
        }
        if (moving_) { ports_.mover.cancel(); moving_ = false; }
        hunting_ = true;
        return drive_hunter(io);
    }
    TickResult out(GameIo& io) {
        if (const auto r = rest(io); r != TickResult::idle) return r;
        if (!def_->exit) return stuck("xong mọi trùm, không có cổng ra, chờ server đưa ra");
        reason_ = "xong mọi trùm, đang ra";
        if (auto r = walk(io, *def_->exit, "family_fuben exit")) return *r;
        return stuck("xong mọi trùm, đứng ở cổng ra chờ server đưa ra");
    }
    TickResult fallen(GameIo& io) {
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }   // lệnh đi đóng xong mới bấm hồi sinh
        if (const auto r = rest(io); r != TickResult::idle) return r;
        while (!downs_.empty() && io.now_ms - downs_.front() >= kHourMs) downs_.pop_front();
        if (!config_->flag("revive") || std::int64_t(downs_.size()) > config_->integer("revive_per_hour")) {
            lose("dead");
            return stuck("ngã quá nhiều trong Vượt ải, nằm chờ");
        }
        reason_ = "đã ngã, hồi sinh trong Vượt ải";
        return trip_.revive(io) ? TickResult::working : TickResult::idle;
    }
    // Đi tới at trong phó bản. nullopt: đang đứng đó, hoặc không đi được (reason_ của Mover đã ghi vào log).
    std::optional<TickResult> walk(GameIo& io, contracts::Point at, const char* why) {
        if (ServerTrip::apart(ServerTrip::position(io), at) <= tolerance()) {
            if (!moving_) return {};
            // Đi nốt tới đúng đích, không dừng ngang: dừng giữa chặng thì server giữ bot lại phía sau chừng 90, ngoài vùng cổng ra (KiemTheMobile#395).
            // Mover còn bận thì vẫn phải tick: bỏ mặc thì bộ não không cho Looter lượt nào (KiemTheMobile#483).
            const auto r = drive_mover(io);
            return moving_ || failed_ ? std::optional(r) : std::nullopt;
        }
        if (!ports_.mover.go({def_->map, at, 0, why})) { moving_ = false; (void)stuck("không đi được: " + ports_.mover.status().reason); return {}; }
        moving_ = true;
        return drive_mover(io);
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) return broken("movement: " + ports_.mover.status().reason);
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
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

    // ----- Hẹn nhau ở Mã Xuyên Sơn -----
    void drop(std::uint64_t now) {
        ports_.squad.leave();
        trip_.reset_talk();
        outing_ = {};
        if (const auto until = meeting_now(now)) skip_until_ = until;
    }
    TickResult disband(const GameIo& io, const std::string& why, bool miss = true) {
        if (miss) ++misses_;
        std::cout << "family_fuben=DISBAND reason=" << why << " near=" << near(io).first << " misses=" << misses_ << "\n" << std::flush;
        drop(io.now_ms);
        reason_ = "thôi chuyến này: " + why;
        return TickResult::idle;
    }
    // Số người server sẽ đếm được (kể cả mình), và trong đó có tộc trưởng không.
    [[nodiscard]] std::pair<int, bool> near(const GameIo& io) const {
        std::pair<int, bool> out{1, role(io, 39) == kMaster};
        each_kin(io, [&](const auto& p) {
            if (p.number(5) < def_->min_level || ServerTrip::apart(ServerTrip::position(io), {int(p.number(13)), int(p.number(14))}) > float(kFamilyFubenRadius)) return;
            ++out.first;
            out.second = out.second || p.number(39) == kMaster;
        });
        return out;
    }
    TickResult meet(GameIo& io, std::uint64_t until) {
        const auto now = io.now_ms;
        if (!outing_.on) {
            outing_ = {};
            outing_.on = true;
            outing_.until = until;
            std::cout << "family_fuben=SEEK until=" << until << "\n" << std::flush;
        }
        const bool late = now >= outing_.until;
        const bool there = ServerTrip::here(io) == def_->gate_map && ServerTrip::apart(ServerTrip::position(io), def_->gate) <= tolerance();
        if (!there) {
            if (now >= outing_.until + ms("family_fuben_party_wait_ms")) return disband(io, "too-far");
            reason_ = "đang tới chỗ hẹn Vượt ải";
            if (!ports_.mover.go({def_->gate_map, def_->gate, 0, "family_fuben meet"})) return disband(io, "không tới được chỗ hẹn: " + ports_.mover.status().reason);
            moving_ = true;
            return drive_mover(io);
        }
        if (!late) {
            // Tổ đội chỉ để chia kinh nghiệm: không gom được thì vẫn đợi giờ mở.
            reason_ = "đợi người cùng gia tộc ở Mã Xuyên Sơn";
            SquadGoal goal{def_->gate_map, def_->gate, def_->min_level, INT_MAX, 2, outing_.until, id_};
            goal.family = role(io, 8);
            goal.title = "Vượt ải gia tộc";
            goal.any_size = true;   // vào phó bản không cần chung tổ đội
            goal.leave_server_ms = trip_.server_at(now, outing_.until);
            if (!ports_.squad.gather(goal)) { reason_ += "; không gom được đội: " + ports_.squad.status().reason; return TickResult::idle; }
            (void)ports_.squad.tick(io);
            reason_ = ServerTrip::with_squad(std::move(reason_), ports_.squad);
            return TickResult::working;
        }
        const auto [people, master] = near(io);
        if (!outing_.counted) {
            outing_.counted = true;
            std::cout << "family_fuben=SQUAD size=" << ports_.squad.view(io).members.size() << " near=" << people << "\n" << std::flush;
        }
        // Người khác được đưa đi trước mình một nhịp thì cũng thành thiếu người: đợi cho chắc.
        if (people < kFamilyFubenPeople || !master) {
            if (!outing_.short_since) outing_.short_since = now;
            reason_ = people < kFamilyFubenPeople ? "chưa đủ " + std::to_string(kFamilyFubenPeople) + " người" : "không thấy tộc trưởng";
            if (now < *outing_.short_since + ms("reply_ms")) return TickResult::idle;
            return disband(io, people < kFamilyFubenPeople ? "not-enough-people" : "no-master");
        }
        outing_.short_since.reset();
        if (role(io, 39) == kMaster) return ask(io);
        if (now >= outing_.until + ms("family_fuben_party_wait_ms")) return disband(io, "nobody-starts");
        reason_ = "chờ tộc trưởng mở Vượt ải";
        return TickResult::idle;
    }
    TickResult ask(GameIo& io) {
        reason_ = "đang xin mở Vượt ải";
        switch (trip_.converse(io, def_->gate_npc, def_->gate, def_->selections, tolerance())) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::unseen:
                reason_ = "chờ thấy Mã Xuyên Sơn";
                return io.now_ms >= outing_.until + ms("family_fuben_party_wait_ms") ? disband(io, "npc-unseen") : TickResult::idle;
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::refused: std::cout << "family_fuben=REFUSED text=" << trip_.text() << "\n" << std::flush; return disband(io, "refused");
            case ServerTrip::Talk::silent: break;
        }
        return disband(io, "npc-silent");
    }

public:
    FamilyFuben(std::shared_ptr<const contracts::GameData> data, FamilyFubenPorts ports) : ports_(ports), data_(std::move(data)) {
        if (data_) def_ = data_->family_fuben();
        if (!def_) bad_data_ = "config server không có Vượt ải gia tộc";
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
        return blocked(io).empty() && (outing_.on || meeting_until(io.now_ms));
    }
    [[nodiscard]] int bag_slots() const override { return room_; }
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io) && (run_ || trip_.moving() || config_->flag("activity_family_fuben")); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (run_ || trip_.moving() || trip_.pending() || moving_ || (hunting_ && ports_.hunter.status().busy) || ports_.squad.status().busy ||
                             (!active_ && outing_.on)), reason_};
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) return broken("chưa nhận config hành vi (set_behavior_config)");
        if (!def_ || !io.view.server_state) return TickResult::idle;
        if (trip_.failed()) return broken(trip_.broken());
        if (trip_.moving()) {
            if (hunting_) ports_.hunter.stop();
            if (moving_) { ports_.mover.cancel(); moving_ = false; }
        }
        if (auto r = trip_.answer(io)) return *r;
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (run_) return play(io);
        if (hunting_) return rest(io);
        if (moving_) {
            if (!active_) ports_.mover.cancel();
            return drive_mover(io);
        }
        if (!trip_.pending() && ports_.squad.status().busy) { (void)ports_.squad.tick(io); return TickResult::working; }
        if (trip_.pending()) return active_ && outing_.on ? ask(io) : trip_.expire(io) ? TickResult::working : broken(trip_.broken());   // chờ NPC: không đợi decision_ms
        if (io.now_ms < next_) return TickResult::idle;
        next_ = io.now_ms + ms("decision_ms");
        if (!active_) {
            if (outing_.on) return disband(io, "switched-off", false);
            return TickResult::idle;
        }
        if (role(io, 16) <= 0) { reason_ = "đang ngã"; return TickResult::idle; }
        if (auto why = blocked(io); !why.empty()) {
            if (outing_.on) (void)disband(io, why);
            reason_ = std::move(why);
            return TickResult::idle;
        }
        if (outing_.on) return meet(io, outing_.until);
        if (ports_.squad.view(io).in_team) { reason_ = "chờ rời đội cũ"; (void)ports_.squad.tick(io); return TickResult::idle; }
        const auto until = meeting_until(io.now_ms);
        if (!until) { reason_ = "chờ giờ hẹn"; tidy_.reset(); return TickResult::idle; }
        if (tidy_.wait(io.now_ms, room(io) >= kFamilyFubenBagRoom)) { reason_ = BagTidy::kWhy; return TickResult::idle; }
        return meet(io, *until);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        // Ngoài lượt chỉ nhận lần đưa vào phó bản: đi NPC, qua cổng, hồi sinh về thành có Mover và Sống sót trả lời.
        const auto seen = trip_.observe(frame, ev, io, [&](int map) { return run_ || map == def_->map; });
        if (const auto at = trip_.server_ms(now)) {
            const auto week = family_fuben_week(at), day = at / ServerTrip::kDayMs;
            if (week_no_ >= 0 && week != week_no_) week_ = {};
            if (day_ >= 0 && day != day_) misses_ = 0;
            week_no_ = week;
            day_ = day;
        }
        const bool inside = ServerTrip::here(io) == def_->map;
        if (seen == ServerTrip::Seen::arrived) {
            if (inside && !run_) begin(io, true);
            else if (!inside && run_) finish(io);
        } else if (!trip_.moving() && io.view.fresh_for(io.view.session)) {
            if (inside && !run_) begin(io, false);   // bật bot lên thấy mình ở trong: chơi tiếp, không đếm lượt
            else if (!inside && run_) finish(io);
        }
        if (run_) {
            room_ = 0;
            for (const auto& [gain, value] : ev.changes.gains) if (gain == ktmcore::state::Gain::experience && value > 0) run_->exp += value;
            if (inside) watch(ev, io);
            const bool down = role(io, 16) <= 0;
            if (down && !run_->down) {
                ++run_->downs;
                downs_.push_back(now);
                std::cout << "family_fuben=DOWN count=" << run_->downs << "\n" << std::flush;
            }
            run_->down = down;
            return;
        }
        // Lý do chưa đi hiện trên dashboard cả khi hoạt động không được chọn.
        if (now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        room_ = 0;
        if (!config_->flag("activity_family_fuben")) return;
        const auto why = blocked(io);
        if ((why.empty() || why == BagTidy::lacking(kFamilyFubenBagFloor)) && (outing_.on || meeting_until(now)) && room(io) < kFamilyFubenBagRoom) room_ = kFamilyFubenBagRoom;
        if (why != skipped_) {
            skipped_ = why;
            std::cout << "family_fuben=SKIP reason=" << (why.empty() ? "chờ giờ hẹn" : why) << "\n" << std::flush;   // hết bị chặn cũng ghi, để dashboard không giữ lý do cũ
        }
        if (!why.empty()) reason_ = why;
        else if (!outing_.on && !meeting_until(now)) reason_ = "chờ giờ hẹn";
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        trip_.interrupted(finish);
        run_.reset();
        outing_ = {};
        moving_ = hunting_ = false;
    }

    [[nodiscard]] std::string memory() const override {
        if (day_ < 0) return {};
        std::ostringstream out;
        out << "2 " << week_no_ << " " << week_.rounds << " " << day_ << " " << misses_ << " " << (lost_ ? lost_->day : -1) << " " << (lost_ ? std::int64_t(lost_->rate) : 0);
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0, rounds = 0, lost = 0, misses = 0;
        std::int64_t week = -1, day = -1, lost_day = -1, lost_rate = 0;
        std::string more;
        if (!(in >> version >> week >> rounds)) return false;
        if (version == 1) {   // bản 1 chỉ ghi tuần này đã thua hay chưa: coi như thua ở ngày đã lưu, không biết sức
            if (!(in >> lost >> day >> misses) || lost < 0 || lost > 1) return false;
            if (lost) lost_day = day;
        } else if (version != 2 || !(in >> day >> misses >> lost_day >> lost_rate)) return false;
        if (in >> more || week < 0 || day < 0 || rounds < 0 || misses < 0 || lost_day < -1 || lost_day > day || lost_rate < 0) return false;
        if (day_ < 0) { week_no_ = week; day_ = day; }   // gói nhịp tim tới sau sẽ tự sang tuần, sang ngày
        if (week_no_ == week) week_.rounds += rounds;
        if (lost_day >= 0 && !lost_) lost_ = FamilyFubenLoss{lost_day, double(lost_rate)};
        if (day_ == day) misses_ += misses;
        std::cout << "family_fuben=RECALL rounds=" << week_.rounds << " lost_day=" << (lost_ ? lost_->day : -1) << " misses=" << misses_ << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_family_fuben(std::shared_ptr<const ktmbot::contracts::GameData> data, FamilyFubenPorts ports) {
    return std::make_unique<FamilyFuben>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
