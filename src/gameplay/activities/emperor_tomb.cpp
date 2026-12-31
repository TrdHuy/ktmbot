// make_emperor_tomb: hoạt động Tần Lăng (KiemTheMobile#397, AGENTS.md mục cùng tên). Ngoài: approach() tới NPC gần nhất, ask() xin vào. Trong: play()
// chọn một trong các việc hồi sinh, đi ra (go_out), tránh trùm (flee), đánh (farm). Đổi map vào và ra đều do server đưa, ServerTrip trả lời.
#include "contract/emperor_tomb.hpp"
#include "map_order.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace ktmbot::gameplay::activities {
namespace {
constexpr std::uint64_t kMinuteMs = 60000;
constexpr std::uint64_t kCalmMs = 10000;        // không còn trùm nào với tới chừng này thì đánh tiếp
constexpr std::uint64_t kRetryMs = 300000;      // không tới được NPC, NPC im lặng: việc khác làm trước
constexpr std::uint64_t kAskAgainMs = 10000;    // NPC trong lăng không đưa ra: hỏi lại
constexpr std::uint64_t kLackMs = 30000;        // vừa lên cấp là còn điểm chưa cộng vài giây: chừng này mới coi là thiếu thật
constexpr std::uint64_t kStuckMs = 120000;      // Hunter không nhận chỗ nào suốt chừng này thì ra
constexpr std::uint64_t kTellMs = 300000;       // chừng này mới chép số đo sức vào trí nhớ
constexpr std::uint64_t kBoardMs = 3000;        // 50061 của mình tới liền sau 50063
constexpr int kMonsterNearSpot = 700;           // quái đuổi người rồi về chỗ (SeekRange 600): xa hơn thì không phải của chỗ này

std::string minutes_text(std::uint64_t ms) { return std::to_string((ms + kMinuteMs - 1) / kMinuteMs); }

class EmperorTomb final : public Activity {
    struct Run {
        std::uint64_t at = 0;
        std::int64_t exp = 0;
        int kills = 0, tally = 0;
        int monster = 0;                        // mã đang đánh; 0: chưa chọn, hoặc vừa hạ xong một con
        bool lost = false, ended = false;       // ended: thôi tới chu kỳ sau
        std::string out;                        // khác rỗng: đang ra, vì sao
        std::optional<std::uint64_t> threat_at, lack_since, stuck_since;
        std::uint64_t ask_at = 0;
    };

    const std::string id_ = "emperor_tomb";
    EmperorTombPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<contracts::EmperorTombDef> def_;
    std::map<int, int> seek_;                   // mã trùm -> tầm đuổi
    std::vector<contracts::SpawnArea> lairs_;   // chỗ trùm ra, bán kính là chỗ không được đánh
    std::string bad_data_;
    PowerState power_;
    ServerTrip trip_{"emperor_tomb"};
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false, reviving_ = false;
    std::string reason_, skipped_, stuck_;
    std::uint64_t next_ = 0, reviewed_at_ = 0, retry_at_ = 0, counted_at_ = 0;
    std::string retry_why_;
    std::optional<contracts::Point> walking_to_;
    std::optional<contracts::EmperorTombDoor> door_;      // đang nói chuyện với NPC này
    std::optional<std::uint64_t> unseen_since_;
    std::optional<std::uint64_t> board_next_;   // server vừa gửi riêng cho mình 50063: bảng 50061 kế tiếp là giờ của mình
    std::map<int, contracts::Point> bosses_;    // trùm đang thấy, chỗ thấy; chỉ ghi lại khi nó đã đi xa, để bãi đánh không đổi mỗi nhịp
    std::optional<Run> run_;
    // ----- Trí nhớ -----
    std::int64_t cycle_ = 0;                    // TombCycle::from của các số dưới; 0: chưa biết
    std::uint64_t used_ = 0;
    bool refused_ = false;
    double told_ = 0;
    std::optional<std::uint64_t> told_at_;
    std::optional<PowerMark> lost_;

    // ----- Đọc trạng thái -----
    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    static std::int64_t role(const GameIo& io, int tag) { return ServerTrip::role(io, tag); }
    static int here(const GameIo& io) { return ServerTrip::here(io); }
    static contracts::Point position(const GameIo& io) { return ServerTrip::position(io); }
    [[nodiscard]] double rate() const { const auto fresh = ports_.hunter.boss_rate(); return fresh > 0 ? fresh : told_; }
    [[nodiscard]] std::uint64_t left() const { return emperor_tomb_left(*def_, config_->integer("emperor_tomb_minutes"), used_); }
    [[nodiscard]] std::int64_t most_hp() const {
        std::int64_t most = 0;
        for (const auto& f : def_->foes) if (!f.boss) most = std::max(most, f.hp + f.hp_per_level * def_->monster_level);
        return most;
    }
    // Vì sao chưa đi được; rỗng là đi được (AGENTS.md, "Khi nào đi").
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!config_->flag("activity_emperor_tomb")) return "activity_emperor_tomb đang tắt";
        if (!bad_data_.empty()) return bad_data_;
        if (role(io, 5) < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        const auto now = trip_.server_ms(io.now_ms);
        if (!now) return "chờ giờ máy chủ";
        const auto cycle = emperor_tomb_cycle(*def_, now);
        if (!cycle) return "chưa tới giờ mở";
        if (cycle->left_ms < kTombMinStayMs) return "sắp đóng cửa";
        if (left() < kTombMinStayMs) return "đã dùng gần hết thời gian của lần mở này";
        if (refused_) return "server không cho ở lại, chờ lần mở sau";
        if (io.view.server_state->team.id() >= 0) return "đang ở trong đội";
        if (rate() <= 0) return "chưa đo được sức đánh trùm";
        if (!emperor_tomb_fit(*def_, rate(), ms("hunt_max_kill_ms")))
            return "không đủ sức: quái " + std::to_string(most_hp()) + " máu, đo được " + std::to_string(std::llround(rate())) + " máu mỗi giây, cần " +
                   std::to_string(std::llround(std::ceil(double(most_hp()) * 1000 / double(ms("hunt_max_kill_ms")))));
        if (lost_ && *lost_ == ports_.hunter.power_mark(io)) return "đã thua, chờ mạnh lên hoặc lần mở sau";
        if (power_.lacking) return "thiếu bình hoặc thức ăn, hoặc còn điểm chưa cộng";
        if (io.now_ms < retry_at_) return retry_why_;
        return {};
    }

    // ----- Việc chung -----
    // Đứng yên trong lăng: một dòng log khi lý do đổi.
    TickResult stuck(std::string why) {
        reason_ = std::move(why);
        if (reason_ != stuck_) { stuck_ = reason_; std::cout << "emperor_tomb=WAIT reason=" << stuck_ << "\n" << std::flush; }
        return TickResult::idle;
    }
    TickResult broken(const std::string& why) {
        failed_ = true;
        reason_ = why;
        std::cout << "emperor_tomb=FAIL reason=" << why << "\n" << std::flush;
        return TickResult::failed;
    }
    void later(std::uint64_t now, const std::string& why) {
        retry_at_ = now + kRetryMs;
        retry_why_ = reason_ = why;
        door_.reset();
        unseen_since_.reset();
    }
    TickResult drive_hunter(GameIo& io) {
        return ports_.hunter.tick(io) == TickResult::failed ? broken("hunt: " + ports_.hunter.status().reason) : TickResult::working;
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) return broken("movement: " + ports_.mover.status().reason);
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    // Thôi đánh; đòn đang chờ server thì làm nốt.
    TickResult rest(GameIo& io) {
        if (!hunting_) return TickResult::idle;
        ports_.hunter.stop();
        hunting_ = ports_.hunter.status().busy;
        return hunting_ ? drive_hunter(io) : TickResult::idle;
    }
    // Đi bộ trong lăng. nullopt: đang đứng đó.
    std::optional<TickResult> walk(GameIo& io, contracts::Point to) {
        if (const auto r = rest(io); r != TickResult::idle) return r;
        if (moving_ && walking_to_ && walking_to_->x == to.x && walking_to_->y == to.y) return drive_mover(io);
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }
        if (ServerTrip::apart(position(io), to) <= tolerance()) return {};
        if (!ports_.mover.go({def_->map, to, 0, "emperor_tomb walk"})) return stuck("không đi được: " + ports_.mover.status().reason);
        moving_ = true;
        walking_to_ = to;
        return drive_mover(io);
    }

    // ----- Trong lăng -----
    void begin(const GameIo& io) {
        run_.emplace();
        run_->at = counted_at_ = io.now_ms;
        run_->tally = ports_.hunter.tally().normal;
        stuck_.clear();
        door_.reset();
        unseen_since_.reset();
        bosses_.clear();
        std::cout << "emperor_tomb=ENTER left=" << minutes_text(left()) << " rate=" << std::llround(rate()) << " hp=" << most_hp() << "\n" << std::flush;
    }
    void finish(const GameIo& io) {
        // Chưa định ra mà bị đưa ra, giờ server cho vẫn còn, cửa chưa đóng: server đuổi (đổi bậc tài phú, luật khác). Vào lại cũng bị đuổi tiếp.
        const auto rest_ms = emperor_tomb_left(*def_, 0, used_);
        const auto cycle = emperor_tomb_cycle(*def_, trip_.server_ms(io.now_ms));
        if (run_->out.empty() && rest_ms > kTombOutMs && cycle && cycle->from == cycle_ && cycle->left_ms > kTombOutMs) {
            run_->out = "server đưa ra sớm";
            refused_ = true;
        }
        std::cout << "emperor_tomb=END minutes=" << (io.now_ms - run_->at) / kMinuteMs << " exp=" << run_->exp << " kills=" << run_->kills
                  << " left=" << minutes_text(rest_ms) << " reason=" << (run_->out.empty() ? "hết giờ" : run_->out) << "\n" << std::flush;
        run_.reset();
        stuck_.clear();
        bosses_.clear();
        board_next_.reset();
        trip_.reset_talk();
    }
    void lose(const GameIo& io, const char* why) {
        run_->lost = true;
        lost_ = ports_.hunter.power_mark(io);
        std::cout << "emperor_tomb=LOSE why=" << why << " rate=" << std::llround(rate()) << "\n" << std::flush;
    }
    void leave(std::string why) {
        run_->out = std::move(why);
        std::cout << "emperor_tomb=OUT reason=" << run_->out << "\n" << std::flush;
    }
    // Vì sao phải ra; rỗng là ở tiếp.
    [[nodiscard]] std::string why_out(const GameIo& io) {
        if (!config_->flag("activity_emperor_tomb")) return "activity_emperor_tomb đang tắt";
        if (!active_) return "nhường việc khác";
        if (left() <= kTombOutMs) return "hết giờ";
        if (const auto now = trip_.server_ms(io.now_ms)) {
            const auto cycle = emperor_tomb_cycle(*def_, now);
            if (!cycle || cycle->left_ms <= kTombOutMs) return "sắp đóng cửa";
        }
        if (const auto fresh = ports_.hunter.boss_rate(); fresh > 0) {
            const auto limit = ms("hunt_max_kill_ms");
            if (!emperor_tomb_fit(*def_, fresh, limit + limit * ms("hunt_kill_slack_percent") / 100)) {
                lose(io, "slow");
                return "quái quá sức, đo được " + std::to_string(std::llround(fresh)) + " máu mỗi giây";
            }
        }
        if (!power_.lacking) run_->lack_since.reset();
        else if (!run_->lack_since) run_->lack_since = io.now_ms;
        else if (io.now_ms >= *run_->lack_since + kLackMs) return "thiếu bình hoặc thức ăn, hoặc còn điểm chưa cộng";
        if (run_->stuck_since && io.now_ms >= *run_->stuck_since + kStuckMs) {
            refused_ = true;                    // vào lại cũng đứng yên
            return stuck_.empty() ? "không đánh được" : stuck_;
        }
        return {};
    }
    TickResult play(GameIo& io) {
        if (role(io, 16) <= 0) return fallen(io);
        reviving_ = false;
        if (run_->out.empty()) if (auto why = why_out(io); !why.empty()) leave(std::move(why));
        if (!run_->out.empty()) return go_out(io);
        if (run_->threat_at) {
            if (io.now_ms < *run_->threat_at + kCalmMs) {
                reason_ = "tránh trùm, về khu an toàn";
                if (const auto r = walk(io, def_->enter)) return *r;
                return TickResult::idle;
            }
            run_->threat_at.reset();
        }
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }
        return farm(io);
    }
    TickResult fallen(GameIo& io) {
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }
        if (const auto r = rest(io); r != TickResult::idle) return r;
        if (trip_.pending() && !reviving_) return trip_.expire(io) ? TickResult::working : broken(trip_.broken());   // đang hỏi NPC đường ra thì ngã
        if (!config_->flag("revive")) return stuck("đã ngã trong Tần Lăng, khóa revive đang tắt");
        reason_ = "đã ngã, hồi sinh trong Tần Lăng";
        reviving_ = trip_.revive(io);
        return reviving_ ? TickResult::working : TickResult::idle;
    }
    TickResult go_out(GameIo& io) {
        const auto& exit = def_->exit;
        reason_ = "đang ra khỏi Tần Lăng: " + run_->out;
        if (const auto r = walk(io, exit.at)) return *r;
        if (!trip_.pending() && io.now_ms < run_->ask_at) return TickResult::idle;
        switch (trip_.converse(io, exit.npc, exit.at, exit.selections, tolerance())) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::unseen: return stuck("chờ thấy NPC đưa ra khỏi Tần Lăng");
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::refused:
            case ServerTrip::Talk::silent: break;
        }
        run_->ask_at = io.now_ms + kAskAgainMs;
        return stuck("NPC chưa đưa ra khỏi Tần Lăng, hỏi lại");
    }
    [[nodiscard]] std::vector<contracts::SpawnArea> keep_out() const {
        auto out = lairs_;
        for (const auto& [code, at] : bosses_) out.push_back({at, seek_.at(code) + kTombBossGap, 0});
        return out;
    }
    // Mã quái của con gần nhất: con đang thấy ở một chỗ được đánh, không có thì chỗ được đánh gần nhất. 0: không còn chỗ nào.
    [[nodiscard]] int nearest(const GameIo& io, const std::map<int, std::vector<contracts::SpawnArea>>& spots) const {
        const auto me = position(io);
        int seen = 0, place = 0;
        float seen_far = 0, place_far = 0;
        for (const auto& [code, areas] : spots) for (const auto& a : areas)
            if (const auto far = ServerTrip::apart(me, a.at); !place || far < place_far) { place = code; place_far = far; }
        for (const auto& [actor, mob] : io.view.server_state->population.monsters) {
            if (!mob || mob->number(9) <= 0) continue;
            const auto it = spots.find(int(mob->number(11)));
            if (it == spots.end()) continue;
            const contracts::Point at{int(mob->number(6)), int(mob->number(7))};
            if (std::none_of(it->second.begin(), it->second.end(), [&](const auto& a) { return ServerTrip::apart(a.at, at) <= kMonsterNearSpot; })) continue;
            if (const auto far = ServerTrip::apart(me, at); !seen || far < seen_far) { seen = it->first; seen_far = far; }
        }
        // Đang đánh dở mã này mà vẫn còn thấy nó thì giữ.
        if (run_->monster && spots.contains(run_->monster) && (!seen || sees(io, run_->monster))) return run_->monster;
        return seen ? seen : place;
    }
    static bool sees(const GameIo& io, int code) {
        const auto& all = io.view.server_state->population.monsters;
        return std::any_of(all.begin(), all.end(), [&](const auto& m) { return m.second && m.second->number(11) == code && m.second->number(9) > 0; });
    }
    TickResult farm(GameIo& io) {
        const auto out = keep_out();
        std::map<int, std::vector<contracts::SpawnArea>> spots;
        for (const auto& f : def_->foes)
            if (!f.boss && !spots.contains(f.monster)) if (auto areas = emperor_tomb_spots(*def_, f.monster, out); !areas.empty()) spots.emplace(f.monster, std::move(areas));
        if (spots.empty()) return wait_field(io, "mọi chỗ quái đều gần trùm");
        run_->monster = nearest(io, spots);
        HuntGoal goal{def_->map, run_->monster, 0, 0, 0, "emperor_tomb", true};
        goal.areas = spots.at(run_->monster);
        if (!ports_.hunter.hunt(goal) && !ports_.hunter.status().busy) {
            const auto why = "không đánh được trong Tần Lăng: " + ports_.hunter.status().reason;
            ports_.hunter.stop();
            return wait_field(io, why);
        }
        run_->stuck_since.reset();
        hunting_ = true;
        reason_ = "đánh quái trong Tần Lăng, còn " + minutes_text(left()) + " phút";
        return drive_hunter(io);
    }
    TickResult wait_field(const GameIo& io, const std::string& why) {
        if (!run_->stuck_since) run_->stuck_since = io.now_ms;
        return stuck(why);
    }
    void watch_bosses(const GameIo& io) {
        const auto me = position(io);
        const bool alive = role(io, 16) > 0;
        for (const auto& [actor, mob] : io.view.server_state->population.monsters) {
            if (!mob) continue;
            const int code = int(mob->number(11));
            const auto seek = seek_.find(code);
            if (seek == seek_.end()) continue;
            if (mob->number(9) <= 0) { bosses_.erase(code); continue; }
            const contracts::Point at{int(mob->number(6)), int(mob->number(7))};
            const auto far = ServerTrip::apart(me, at);
            const auto known = bosses_.find(code);
            if (known == bosses_.end()) std::cout << "emperor_tomb=BOSS monster=" << code << " distance=" << std::llround(far) << "\n" << std::flush;
            if (known == bosses_.end() || ServerTrip::apart(known->second, at) > float(kTombBossGap) / 2) bosses_[code] = at;
            if (alive && far <= float(seek->second)) run_->threat_at = io.now_ms;
        }
    }

    // ----- Ngoài lăng -----
    TickResult approach(GameIo& io) {
        std::string why = "không thấy NPC nào";
        for (const int map : maps_by_distance(*data_, *config_, here(io), int(role(io, 5)))) for (const auto& d : def_->doors) {
            if (d.map != map) continue;
            if (here(io) == d.map && ServerTrip::apart(position(io), d.at) <= tolerance()) {
                door_ = d;
                return ask(io);
            }
            if (!ports_.mover.go({d.map, d.at, 0, "emperor_tomb entry"})) { why = ports_.mover.status().reason; continue; }
            if (!door_ || door_->map != d.map || door_->npc != d.npc)
                std::cout << "emperor_tomb=SEEK map=" << d.map << " left=" << minutes_text(left()) << "\n" << std::flush;
            door_ = d;
            reason_ = "đang tới NPC Tần Lăng ở map " + std::to_string(d.map);
            moving_ = true;
            walking_to_.reset();
            return drive_mover(io);
        }
        later(io.now_ms, "không tới được NPC Tần Lăng: " + why);
        return TickResult::idle;
    }
    TickResult ask(GameIo& io) {
        reason_ = "đang xin vào Tần Lăng";
        const auto talk = trip_.converse(io, door_->npc, door_->at, door_->selections, tolerance());
        if (talk != ServerTrip::Talk::unseen) unseen_since_.reset();
        switch (talk) {
            case ServerTrip::Talk::working: return TickResult::working;
            case ServerTrip::Talk::unseen:
                if (!unseen_since_) unseen_since_ = io.now_ms;
                reason_ = "chờ thấy NPC Tần Lăng";
                if (io.now_ms >= *unseen_since_ + 2 * ms("reply_ms")) later(io.now_ms, "không thấy NPC Tần Lăng ở map " + std::to_string(here(io)));
                return TickResult::idle;
            case ServerTrip::Talk::failed: return broken(trip_.broken());
            case ServerTrip::Talk::refused:
                refused_ = true;
                door_.reset();
                reason_ = "server từ chối: " + trip_.text();
                std::cout << "emperor_tomb=REFUSED text=" << trip_.text() << "\n" << std::flush;
                return TickResult::idle;
            case ServerTrip::Talk::silent: break;
        }
        later(io.now_ms, "NPC Tần Lăng không trả lời");
        return TickResult::idle;
    }

    // ----- Gói server -----
    void renew(std::uint64_t now) {
        const auto cycle = emperor_tomb_cycle(*def_, trip_.server_ms(now));
        if (!cycle || cycle->from == cycle_) return;
        cycle_ = cycle->from;
        used_ = 0;
        refused_ = false;
        lost_.reset();
    }
    void see_board(const ktmcore::serialization::Object& board, std::uint64_t now) {
        for (const auto& [key, value] : board) {
            const auto* text = std::get_if<std::string>(&value.data);
            if (key != 2 || !text) continue;
            const auto seconds = emperor_tomb_seconds(*text);
            if (!seconds) return;
            board_next_.reset();
            used_ = emperor_tomb_left(*def_, 0, *seconds * 1000);   // đã dùng = cho phép - còn lại
            counted_at_ = now;
            std::cout << "emperor_tomb=TIME left=" << minutes_text(left()) << " from=board\n" << std::flush;
        }
    }

public:
    EmperorTomb(std::shared_ptr<const contracts::GameData> data, EmperorTombPorts ports) : ports_(ports), data_(std::move(data)) {
        if (data_) def_ = data_->emperor_tomb();
        if (!def_) { bad_data_ = "config server không có Tần Lăng"; return; }
        for (const auto& f : def_->foes) if (f.boss) {
            const int seek = data_->seek_range(f.monster).value_or(0);
            seek_[f.monster] = seek;
            lairs_.push_back({f.at, seek + kTombBossGap, 0});
        }
    }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        config_ = std::move(config);
        if (config_) trip_.configure(ms("reply_ms"));
    }
    void set_power(const PowerState& power) override { power_ = power; }
    void set_active(bool active) override { active_ = active; }
    // Trong lăng là đang săn, để Sống sót ăn và uống như lúc train.
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    [[nodiscard]] bool ready(const GameIo& io) const override { return !failed_ && config_ && (run_ || trip_.moving() || blocked(io).empty()); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (run_ || trip_.moving() || trip_.pending() || moving_ || (hunting_ && ports_.hunter.status().busy)), reason_};
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) return broken("chưa nhận config hành vi (set_behavior_config)");
        if (!def_ || !io.view.server_state) return TickResult::idle;
        if (trip_.failed()) return broken(trip_.broken());
        if (trip_.moving() && hunting_) ports_.hunter.stop();
        if (auto r = trip_.answer(io)) return *r;
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (run_) return play(io);
        if (hunting_) return rest(io);
        if (moving_) {
            if (!active_) ports_.mover.cancel();
            return drive_mover(io);
        }
        if (trip_.pending()) return active_ && door_ ? ask(io) : trip_.expire(io) ? TickResult::working : broken(trip_.broken());   // chờ NPC: không đợi decision_ms
        if (io.now_ms < next_) return TickResult::idle;
        next_ = io.now_ms + ms("decision_ms");
        if (!active_ || role(io, 16) <= 0) {
            trip_.reset_talk();
            door_.reset();
            unseen_since_.reset();
            return TickResult::idle;
        }
        if (auto why = blocked(io); !why.empty()) { reason_ = std::move(why); trip_.reset_talk(); door_.reset(); return TickResult::idle; }
        return approach(io);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        if (run_) { used_ += now - counted_at_; counted_at_ = now; }
        // Ngoài lăng chỉ nhận lần đưa vào lăng: đi NPC, qua cổng, hồi sinh về thành có Mover và Sống sót trả lời.
        const auto seen = trip_.observe(frame, ev, io, [&](int map) { return run_ || map == def_->map; });
        renew(now);
        const bool inside = here(io) == def_->map;
        if (seen == ServerTrip::Seen::arrived) {
            if (inside && !run_) begin(io);
            else if (!inside && run_) finish(io);
        } else if (!trip_.moving() && io.view.fresh_for(io.view.session)) {
            if (inside && !run_) begin(io);     // bộ não dựng lại, người trả quyền giữa chừng
            else if (!inside && run_) finish(io);
        }
        // Server mở bảng cho riêng mình bằng 50063 rồi mới gửi 50061; bảng khác là của người vào sau (AGENTS.md, "Thời gian còn lại").
        if (run_ || trip_.moving()) {
            if (frame.command == 50063) board_next_ = now;
            if (frame.command == 50061 && ev.activity.board && board_next_ && now <= *board_next_ + kBoardMs) see_board(*ev.activity.board, now);
        }
        if (const auto fresh = ports_.hunter.boss_rate(); fresh > 0 && (!told_at_ || now - *told_at_ >= kTellMs)) { told_ = std::round(fresh); told_at_ = now; }
        if (run_) {
            for (const auto& [gain, value] : ev.changes.gains) if (gain == ktmcore::state::Gain::experience && value > 0) run_->exp += value;
            const int normal = ports_.hunter.tally().normal;
            if (normal != run_->tally) {        // hạ xong một con: xét lại mã; tally đếm lại từ đầu khi đổi mục tiêu
                if (normal > run_->tally) { run_->kills += normal - run_->tally; run_->monster = 0; }
                else { run_->kills += normal; if (normal > 0) run_->monster = 0; }
                run_->tally = normal;
            }
            if (inside) watch_bosses(io);
            if (role(io, 16) <= 0 && !run_->lost) {
                std::cout << "emperor_tomb=DOWN\n" << std::flush;
                lose(io, "dead");
                if (run_->out.empty()) leave("đã ngã");
            }
            return;
        }
        // Lý do chưa đi hiện trên dashboard cả khi hoạt động không được chọn. Tắt thì im lặng.
        if (now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!config_->flag("activity_emperor_tomb")) { skipped_.clear(); return; }
        const auto why = blocked(io);
        if (why != skipped_) {
            skipped_ = why;
            if (!why.empty()) std::cout << "emperor_tomb=SKIP reason=" << why << "\n" << std::flush;
        }
        if (!why.empty()) reason_ = why;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        trip_.interrupted(finish);
        // Rớt mạng trong lăng: vào lại là ở ngoài (EmperorTomb_ActivityScript, lúc đăng nhập).
        run_.reset();
        door_.reset();
        walking_to_.reset();
        unseen_since_.reset();
        bosses_.clear();
        moving_ = hunting_ = reviving_ = false;
        board_next_.reset();
    }

    [[nodiscard]] std::string memory() const override {
        if (!cycle_ || (!used_ && !refused_ && told_ <= 0 && !lost_)) return {};
        std::ostringstream out;
        out.precision(17);
        out << 1 << ' ' << cycle_ << ' ' << minutes_text(used_) << ' ' << refused_ << ' ' << told_ << ' ' << (lost_ ? 1 : 0);
        if (lost_) {
            out << ' ' << lost_->level << ' ' << lost_->gear.size();
            for (const auto& [slot, piece] : lost_->gear) out << ' ' << slot << ' ' << piece.first << ' ' << piece.second;
            out << ' ' << lost_->skills.size();
            for (const auto& [skill, level] : lost_->skills) out << ' ' << skill << ' ' << level;
        }
        out << " .";
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0, has = 0;
        std::int64_t cycle = 0, used = 0;
        bool refused = false;
        double told = 0;
        std::optional<PowerMark> lost;
        std::string end, more;
        if (!(in >> version) || version != 1 || !(in >> cycle >> used >> refused >> told >> has) || cycle <= 0 || used < 0 || used > 24 * 60) return false;
        if (has) {
            std::size_t n = 0;
            lost.emplace();
            if (!(in >> lost->level >> n)) return false;
            for (; n; --n) { int slot = 0; std::pair<int, int> piece; if (!(in >> slot >> piece.first >> piece.second)) return false; lost->gear[slot] = piece; }
            if (!(in >> n)) return false;
            for (; n; --n) { int skill = 0, level = 0; if (!(in >> skill >> level)) return false; lost->skills[skill] = level; }
        }
        if (!(in >> end) || end != "." || in >> more) return false;
        told_ = told;
        // Gói nhịp tim có thể đã tới trước: chu kỳ cũ thì chỉ giữ số đo sức.
        if (cycle >= cycle_) { cycle_ = cycle; used_ = std::uint64_t(used) * kMinuteMs; refused_ = refused; lost_ = std::move(lost); }
        std::cout << "emperor_tomb=RECALL used=" << used << " rate=" << std::llround(told_) << " lost=" << int(lost_.has_value()) << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_emperor_tomb(std::shared_ptr<const ktmbot::contracts::GameData> data, EmperorTombPorts ports) {
    return std::make_unique<EmperorTomb>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
