// make_emperor_tomb: hoạt động Tần Lăng (KiemTheMobile#397, AGENTS.md mục cùng tên). Ngoài: approach() tới NPC gần nhất, ask() xin vào. Trong: play()
// chọn một trong các việc hồi sinh, đi ra (go_out), tránh trùm (flee), xuống tầng (descend), lên tầng (review, climb), đánh (farm). Mọi lần đổi map đều do
// server đưa, ServerTrip trả lời; observe() thấy tầng đổi thì gọi new_floor().
#include "contract/emperor_tomb.hpp"
#include "bag_tidy.hpp"
#include "map_order.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <numeric>
#include <optional>
#include <set>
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
constexpr std::uint64_t kReviewMs = 5000;       // xét lên tầng, tính lại đường vừa bị chặn
constexpr std::uint64_t kGateMs = 10000;        // cổng xét người đứng trong đó 2 giây một lần
constexpr std::uint64_t kLostSightMs = 600000;  // không thấy lại trùm suốt chừng này thì coi như nó đã chết
constexpr std::int64_t kDayMs = ServerTrip::kDayMs;
constexpr int kMonsterNearSpot = 700;           // quái đuổi người rồi về chỗ (SeekRange 600): xa hơn thì không phải của chỗ này

std::string minutes_text(std::uint64_t ms) { return std::to_string((ms + kMinuteMs - 1) / kMinuteMs); }

std::int64_t cell(const ktmcore::serialization::Object& row, int tag, std::int64_t missing) {
    for (const auto& [key, value] : row) if (key == tag) { const auto* n = std::get_if<std::int64_t>(&value.data); return n ? *n : missing; }
    return missing;
}

class EmperorTomb final : public Activity {
    using Areas = std::map<int, std::vector<contracts::SpawnArea>>;   // mã quái -> chỗ đánh
    // Đường đang đi trong tầng. to: tầng đích của cổng, -1 là tránh trùm. seen: bosses_seen_ lúc tính.
    struct Path { int to = 0; std::vector<contracts::Point> points; std::size_t next = 0; unsigned seen = 0; };
    // Chỉ đúng trong một tầng, đổi tầng là bỏ hết.
    struct Floor {
        int index = 0;
        std::optional<std::uint64_t> since;     // bắt đầu đánh ở tầng này
        std::vector<std::uint64_t> kills;       // lúc hạ từng con
        bool fast = false, climbing = false, down = false;
        std::string stayed;                     // vì sao chưa lên, đã ghi log
        std::uint64_t review_at = 0, plan_at = 0, flee_at = 0, road_ms = 0, climb_until = 0;
        std::optional<Path> path;
        std::optional<std::uint64_t> gate_at;   // đứng trong cổng từ lúc này
        std::optional<contracts::Point> aside;  // cổng không đưa đi: bước ra đây rồi vào lại
        std::optional<Areas> field;
        unsigned field_seen = 0;
    };
    struct Boss { contracts::Point at; std::uint64_t seen = 0; };
    struct Run {
        std::uint64_t at = 0;
        std::int64_t exp = 0;
        int kills = 0, tally = 0;
        int monster = 0;                        // mã đang đánh; 0: chưa chọn, hoặc vừa hạ xong một con
        bool lost = false, ended = false;       // ended: thôi tới chu kỳ sau
        std::string out;                        // khác rỗng: đang ra, vì sao
        std::optional<std::uint64_t> threat_at, lack_since, stuck_since, slow_since;   // slow_since: số đo quá chậm từ lúc nào mà chưa hạ thêm con nào
        std::uint64_t ask_at = 0;
        Floor floor;
        std::vector<std::uint64_t> climbs;      // đi lên mỗi tầng đã mất bao lâu, để dành đường về
        bool barred = false;                    // cổng không đưa lên: chuyến này thôi
    };

    const std::string id_ = "emperor_tomb";
    EmperorTombPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<contracts::EmperorTombDef> def_;
    std::map<int, int> seek_;                   // mã trùm -> tầm đuổi
    std::vector<std::vector<contracts::SpawnArea>> lairs_;   // theo tầng: chỗ trùm có thể ra, bán kính là tầm đuổi của nó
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
    std::map<int, Boss> bosses_;                // trùm đang thấy, chỗ thấy; chỉ ghi lại khi nó đã đi xa, để bãi đánh không đổi mỗi nhịp
    unsigned bosses_seen_ = 0;                  // tăng mỗi lần bosses_ đổi: đường và bãi phải tính lại
    std::optional<Run> run_;
    BagTidy tidy_;
    int room_ = 0;                              // bag_slots()
    // ----- Trí nhớ -----
    std::int64_t cycle_ = 0;                    // TombCycle::from của các số dưới; 0: chưa biết
    std::uint64_t used_ = 0;
    bool refused_ = false;
    double told_ = 0;
    std::optional<std::uint64_t> told_at_;
    std::optional<PowerMark> lost_;
    std::int64_t paid_day_ = 0;                 // ngày theo giờ máy chủ của paid_
    std::set<int> paid_;                        // map các tầng đã trả châu trong ngày đó

    // ----- Đọc trạng thái -----
    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    static std::int64_t role(const GameIo& io, int tag) { return ServerTrip::role(io, tag); }
    static int here(const GameIo& io) { return ServerTrip::here(io); }
    static contracts::Point position(const GameIo& io) { return ServerTrip::position(io); }
    static std::int64_t room(const GameIo& io) { return free_slots(*io.view.server_state); }
    [[nodiscard]] double rate() const { const auto fresh = ports_.hunter.boss_rate(); return fresh > 0 ? fresh : told_; }
    [[nodiscard]] std::uint64_t left() const { return emperor_tomb_left(*def_, config_->integer("emperor_tomb_minutes"), used_); }
    [[nodiscard]] int floor_of(int map) const {     // -1: không phải Tần Lăng
        for (std::size_t i = 0; def_ && i < def_->stages.size(); ++i) if (def_->stages[i].map == map) return int(i);
        return -1;
    }
    [[nodiscard]] const contracts::EmperorTombStage& stage(int floor) const { return def_->stages[std::size_t(floor)]; }
    [[nodiscard]] const contracts::EmperorTombStage& stage() const { return stage(run_ ? run_->floor.index : 0); }
    [[nodiscard]] int pearls(const GameIo& io) const {
        std::int64_t n = 0;
        for (const auto& row : io.view.server_state->goods.storage.rows(0))
            if (cell(row, 2, 0) == def_->pearl && cell(row, 7, 0) == 0 && cell(row, 3, -1) < 0) n += cell(row, 9, 0);
        return int(n);
    }
    // Số châu cổng sang tầng floor đòi lúc này; đã trả trong ngày thì 0.
    [[nodiscard]] int fee(const GameIo& io, int floor) const {
        if (paid_day_ == trip_.server_ms(io.now_ms) / kDayMs && paid_.contains(stage(floor).map)) return 0;
        return emperor_tomb_pearls(stage(floor), role(io, 60));
    }
    [[nodiscard]] std::uint64_t day_left(const GameIo& io) const { return std::uint64_t(kDayMs - trip_.server_ms(io.now_ms) % kDayMs); }
    [[nodiscard]] std::int64_t most_hp() const {
        std::int64_t most = 0;
        for (const auto& f : stage().foes) if (!f.boss) most = std::max(most, f.hp + f.hp_per_level * def_->monster_level);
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
        if (!emperor_tomb_fit(*def_, stage(0), rate(), ms("hunt_max_kill_ms")))
            return "không đủ sức: quái " + std::to_string(most_hp()) + " máu, đo được " + std::to_string(std::llround(rate())) + " máu mỗi giây, cần " +
                   std::to_string(std::llround(std::ceil(double(most_hp()) * 1000 / double(ms("hunt_max_kill_ms")))));
        if (lost_ && *lost_ == ports_.hunter.power_mark(io)) return "đã thua, chờ mạnh lên hoặc lần mở sau";
        if (power_.lacking) return "thiếu bình hoặc thức ăn, hoặc còn điểm chưa cộng";
        if (io.now_ms < retry_at_) return retry_why_;
        if (room(io) < kTombBagFloor) return BagTidy::lacking(kTombBagFloor);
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
        if (!ports_.mover.go({stage().map, to, 0, "emperor_tomb walk"})) return stuck("không đi được: " + ports_.mover.status().reason);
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
        ++bosses_seen_;
        run_->floor.index = std::max(0, floor_of(here(io)));
        std::cout << "emperor_tomb=ENTER left=" << minutes_text(left()) << " rate=" << std::llround(rate()) << " hp=" << most_hp() << "\n" << std::flush;
    }
    // Đã sang tầng khác: qua cổng, hoặc hồi sinh ở tầng một. Server trừ châu lúc đưa vào, nên vào được là đã trả.
    void new_floor(const GameIo& io, int index) {
        const auto before = run_->floor;
        if (index > before.index) run_->climbs.push_back(before.road_ms);
        else run_->climbs.resize(std::min(run_->climbs.size(), std::size_t(index)));
        if (stage(index).pearls > 0) {
            const auto day = trip_.server_ms(io.now_ms) / kDayMs;
            if (day != paid_day_) { paid_day_ = day; paid_.clear(); }
            paid_.insert(stage(index).map);
        }
        run_->floor = {};
        run_->floor.index = index;
        run_->monster = 0;
        run_->threat_at.reset();
        run_->stuck_since.reset();
        run_->slow_since.reset();
        stuck_.clear();
        walking_to_.reset();
        bosses_.clear();
        ++bosses_seen_;
        std::cout << "emperor_tomb=FLOOR floor=" << index + 1 << " left=" << minutes_text(left()) << "\n" << std::flush;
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
        // Ở tầng trên mà hết giờ của server hay tới giờ đóng thì đánh tiếp tới khi server đưa ra (AGENTS.md, "Ra từ tầng trên").
        const bool upstairs = run_->floor.index > 0;
        const auto home = std::accumulate(run_->climbs.begin(), run_->climbs.end(), std::uint64_t{0});
        if (left() <= kTombOutMs + home && (!upstairs || left() < emperor_tomb_left(*def_, 0, used_))) return "hết giờ";
        if (const auto now = trip_.server_ms(io.now_ms)) {
            const auto cycle = emperor_tomb_cycle(*def_, now);
            if (!upstairs && (!cycle || cycle->left_ms <= kTombOutMs)) return "sắp đóng cửa";
        }
        if (const auto fresh = ports_.hunter.boss_rate(); fresh > 0) {
            const auto limit = ms("hunt_max_kill_ms");
            const auto most = limit + limit * ms("hunt_kill_slack_percent") / 100;
            // Số đo tụt khi bot đang thử chiêu yếu hay quái thưa. Chỉ là quá sức khi hết cả thời gian cho một con mà vẫn không hạ được con nào.
            if (emperor_tomb_fit(*def_, stage(), fresh, most)) run_->slow_since.reset();
            else if (!run_->slow_since) run_->slow_since = io.now_ms;
            else if (io.now_ms >= *run_->slow_since + most) {
                told_ = std::round(fresh);
                lose(io, "slow");
                return "quái quá sức, đo được " + std::to_string(std::llround(fresh)) + " máu mỗi giây";
            }
        }
        if (!power_.lacking) run_->lack_since.reset();
        else if (!run_->lack_since) run_->lack_since = io.now_ms;
        else if (io.now_ms >= *run_->lack_since + kLackMs) return "thiếu bình hoặc thức ăn, hoặc còn điểm chưa cộng";
        if (!upstairs && room(io) < 1) return "túi đầy";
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
        if (run_->threat_at && run_->floor.index > 0) { if (const auto r = flee(io)) return *r; }
        else if (run_->threat_at) {
            if (io.now_ms < *run_->threat_at + kCalmMs) {
                reason_ = "tránh trùm, về khu an toàn";
                if (const auto r = walk(io, def_->enter)) return *r;
                return TickResult::idle;
            }
            run_->threat_at.reset();
        }
        if (const auto r = change_floor(io)) return *r;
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
        if (run_->floor.index > 0) return descend(io);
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

    // ----- Giữa các tầng -----
    // Vòng quanh trùm đang thấy, rộng thêm gap ngoài tầm đuổi.
    [[nodiscard]] std::vector<contracts::SpawnArea> boss_rings(int gap) const {
        std::vector<contracts::SpawnArea> out;
        for (const auto& [code, boss] : bosses_) out.push_back({boss.at, seek_.at(code) + gap, 0});
        return out;
    }
    [[nodiscard]] const std::vector<contracts::SpawnArea>& lairs() const { return lairs_[std::size_t(run_->floor.index)]; }
    [[nodiscard]] std::optional<std::uint64_t> walk_ms(const GameIo& io, double length) const {
        const auto speed = role(io, 50) * 15;       // như Mover: tốc chạy x 15 mỗi giây
        if (speed <= 0) return {};
        return std::uint64_t(std::ceil(length * 1000 / double(speed)));
    }
    // Đường ngắn nhất tới một cổng sang tầng to; không có thì nullopt.
    [[nodiscard]] std::optional<TombRoad> road_to(const GameIo& io, int to) const {
        const auto* map = data_->map(stage().map);
        std::optional<TombRoad> best;
        if (map) for (const auto& g : stage().gates) if (g.to_map == stage(to).map)
            if (auto road = emperor_tomb_road(*map, position(io), g.at, boss_rings(0), lairs()); road && (!best || road->length < best->length)) best = std::move(road);
        return best;
    }
    // Đi hết floor.path. nullopt: đã tới.
    std::optional<TickResult> follow(GameIo& io) {
        auto& path = *run_->floor.path;
        for (; path.next < path.points.size(); ++path.next) if (const auto r = walk(io, path.points[path.next])) return r;
        return {};
    }
    enum class Pass { going, blocked, silent };
    // Tới cổng sang tầng to, đứng trong đó chờ server đưa đi. Trùm dời chỗ thì tính lại đường.
    Pass pass(GameIo& io, int to, TickResult& result) {
        auto& f = run_->floor;
        result = TickResult::working;
        if (f.gate_at) {
            if (io.now_ms < *f.gate_at + kGateMs) return Pass::going;
            f.gate_at.reset();
            f.path.reset();
            return Pass::silent;
        }
        if (!f.path || f.path->to != to || f.path->seen != bosses_seen_) {
            if (f.path && f.path->to == to) f.plan_at = 0;
            f.path.reset();
            if (io.now_ms < f.plan_at) return Pass::blocked;
            f.plan_at = io.now_ms + kReviewMs;
            auto road = road_to(io, to);
            if (!road) return Pass::blocked;
            f.path = Path{to, std::move(road->points), 0, bosses_seen_};
        }
        if (const auto r = follow(io)) { result = *r; return Pass::going; }
        f.gate_at = io.now_ms;
        return Pass::going;
    }
    // Lên, hoặc xuống trước nửa đêm. nullopt: ở lại đánh.
    std::optional<TickResult> change_floor(GameIo& io) {
        auto& f = run_->floor;
        if (!f.down && f.index > 0 && stage(f.index - 1).pearls > 0 && !fee(io, f.index - 1) && day_left(io) <= kTombDownMs) {
            f.down = true;
            f.climbing = false;
            std::cout << "emperor_tomb=DOWN-FLOOR floor=" << f.index + 1 << " reason=qua nửa đêm cổng xuống sẽ đòi Dạ Minh Châu\n" << std::flush;
        }
        if (f.down && fee(io, f.index - 1)) { f.down = false; f.path.reset(); f.gate_at.reset(); }   // không kịp: ở lại, hết giờ server đưa ra
        if (f.down) { reason_ = "xuống tầng " + std::to_string(f.index) + " trước nửa đêm"; return descend(io); }
        if (!f.climbing) review(io);
        return f.climbing ? climb(io) : std::nullopt;
    }
    void stay(const GameIo& io, const std::string& why) {
        auto& f = run_->floor;
        if (std::exchange(f.climbing, false)) f.field.reset();   // đã đi khỏi bãi cũ
        f.path.reset();
        f.gate_at.reset();
        f.review_at = io.now_ms + kReviewMs;
        if (why == f.stayed) return;
        f.stayed = why;
        const auto window = stage().respawn_ms * kTombRounds;
        std::cout << "emperor_tomb=STAY floor=" << f.index + 1 << " reason=" << why << " kills="
                  << std::count_if(f.kills.begin(), f.kills.end(), [&](auto at) { return at + window > io.now_ms; }) << " need=" << pack() * kTombRounds << "\n" << std::flush;
    }
    [[nodiscard]] int pack() const {
        int reach = 0;
        for (const auto& foe : stage().foes) if (!foe.boss) reach = std::max(reach, data_->seek_range(foe.monster).value_or(0));
        return emperor_tomb_pack(stage(), reach);
    }
    void review(const GameIo& io) {
        auto& f = run_->floor;
        const int next = f.index + 1;
        if (next >= int(def_->stages.size()) || run_->barred || !f.since || io.now_ms < f.review_at) return;
        f.review_at = io.now_ms + kReviewMs;
        const auto window = stage().respawn_ms * kTombRounds;
        if (io.now_ms < *f.since + window) return;             // chưa đánh đủ lâu để biết
        std::erase_if(f.kills, [&](auto at) { return at + window <= io.now_ms; });
        f.fast = f.fast || emperor_tomb_fast(pack(), stage().respawn_ms, *f.since, io.now_ms, f.kills);
        TombClimb c{f.fast, emperor_tomb_fit(*def_, stage(next), rate(), ms("hunt_max_kill_ms")), fee(io, next), pearls(io), left(), 0};
        const auto cycle = emperor_tomb_cycle(*def_, trip_.server_ms(io.now_ms));
        c.left_ms = std::min(c.left_ms, cycle ? cycle->left_ms : 0);
        if (stage().pearls > 0) c.left_ms = std::min(c.left_ms, day_left(io) - std::min(day_left(io), kTombDownMs));   // trước nửa đêm phải xuống lại đây
        if (const auto why = emperor_tomb_stay(c); !why.empty()) return stay(io, why);
        auto road = road_to(io, next);                         // tính đường tốn nhất nên để sau cùng
        c.road_ms = road ? walk_ms(io, road->length) : std::nullopt;
        if (const auto why = emperor_tomb_stay(c); !why.empty()) return stay(io, why);
        f.climbing = true;
        f.road_ms = *c.road_ms;
        f.climb_until = io.now_ms + 3 * f.road_ms + kMinuteMs;
        f.path = Path{next, std::move(road->points), 0, bosses_seen_};
        std::cout << "emperor_tomb=CLIMB floor=" << next + 1 << " pearls=" << c.pearls_need << " have=" << c.pearls_have << " road=" << (f.road_ms + 999) / 1000 << "\n" << std::flush;
    }
    std::optional<TickResult> climb(GameIo& io) {
        auto& f = run_->floor;
        reason_ = "đang lên tầng " + std::to_string(f.index + 2) + " Tần Lăng";
        TickResult result{};
        const auto passed = io.now_ms < f.climb_until ? pass(io, f.index + 1, result) : Pass::silent;
        if (passed == Pass::going) return result;
        if (passed == Pass::blocked) { stay(io, "trùm chặn đường tới cổng"); return {}; }
        run_->barred = true;
        stay(io, "cổng không đưa lên tầng trên");
        return {};
    }
    TickResult descend(GameIo& io) {
        auto& f = run_->floor;
        f.climbing = false;
        const int to = f.index - 1;
        if (f.aside) {
            if (const auto r = walk(io, *f.aside)) return *r;
            f.aside.reset();
        }
        if (const int need = fee(io, to); need > pearls(io))
            return wait_here(io, "cổng xuống tầng " + std::to_string(to + 1) + " đòi " + std::to_string(need) + " Dạ Minh Châu, không đủ; chờ server đưa ra");
        TickResult result{};
        switch (pass(io, to, result)) {
            case Pass::going: return result;
            case Pass::blocked: return wait_here(io, "không có đường xuống tầng " + std::to_string(to + 1) + " mà tránh được trùm");
            case Pass::silent: break;
        }
        // Server chỉ xét lúc bước vào cổng. Chỗ người từ tầng dưới lên đứng luôn ở ngay ngoài cổng.
        for (const auto& g : stage(to).gates)
            if (g.to_map == stage().map && (!f.aside || ServerTrip::apart(position(io), g.arrive) < ServerTrip::apart(position(io), *f.aside))) f.aside = g.arrive;
        return stuck("cổng chưa đưa xuống, bước ra rồi vào lại");
    }
    TickResult wait_here(GameIo& io, const std::string& why) {
        if (const auto r = rest(io); r != TickResult::idle) return r;
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }
        return stuck(why);
    }
    // Tầng trên không có khu an toàn: chạy ra khỏi tầm trùm. nullopt: đã ở ngoài tầm.
    std::optional<TickResult> flee(GameIo& io) {
        auto& f = run_->floor;
        reason_ = "tránh trùm";
        f.gate_at.reset();
        if (!f.path || f.path->to != -1 || f.path->seen != bosses_seen_) {
            f.path.reset();
            if (io.now_ms < f.flee_at) return {};
            const auto* map = data_->map(stage().map);
            auto road = map ? emperor_tomb_refuge(*map, position(io), boss_rings(kTombBossGap)) : std::nullopt;
            if (!road) { f.flee_at = io.now_ms + kReviewMs; return {}; }   // không có chỗ nào: đánh tiếp, ngã thì theo luật thua
            f.path = Path{-1, std::move(road->points), 0, bosses_seen_};
        }
        if (const auto r = follow(io)) return r;
        run_->threat_at.reset();
        f.path.reset();
        f.plan_at = 0;
        f.field.reset();                        // có thể đã sang phía bên kia của trùm
        return {};
    }
    // Chỗ đánh theo mã quái: ngoài vòng của mọi trùm, và trong bãi của mình nếu bãi đó còn quái.
    const Areas& field(const GameIo& io) {
        auto& f = run_->floor;
        if (f.field && f.field_seen == bosses_seen_) return *f.field;
        auto out = boss_rings(kTombBossGap);
        for (auto lair : lairs()) { lair.radius += kTombBossGap; out.push_back(lair); }
        Areas all;
        for (const auto& foe : stage().foes)
            if (!foe.boss && !all.contains(foe.monster)) if (auto areas = emperor_tomb_spots(stage(), foe.monster, out); !areas.empty()) all.emplace(foe.monster, std::move(areas));
        f.field.emplace();
        f.field_seen = bosses_seen_;
        const auto* map = data_->map(stage().map);
        auto walls = boss_rings(0);
        const auto seen = walls.size();
        walls.insert(walls.end(), lairs().begin(), lairs().end());
        for (; map && !all.empty(); walls.resize(seen)) {
            for (const auto& [code, areas] : all) if (auto mine = emperor_tomb_field(*map, position(io), areas, walls); !mine.empty()) f.field->emplace(code, std::move(mine));
            if (!f.field->empty() || walls.size() == seen) break;
        }
        return *f.field;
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
        if (!run_->floor.since) run_->floor.since = io.now_ms;
        const auto& spots = field(io);
        if (spots.empty()) return wait_field(io, "mọi chỗ quái đều gần trùm");
        run_->monster = nearest(io, spots);
        HuntGoal goal{stage().map, run_->monster, 0, 0, 0, "emperor_tomb", true};
        goal.areas = spots.at(run_->monster);
        if (!ports_.hunter.hunt(goal) && !ports_.hunter.status().busy) {
            const auto why = "không đánh được trong Tần Lăng: " + ports_.hunter.status().reason;
            ports_.hunter.stop();
            return wait_field(io, why);
        }
        run_->stuck_since.reset();
        hunting_ = true;
        reason_ = "đánh quái " + (run_->floor.index ? "ở tầng " + std::to_string(run_->floor.index + 1) : std::string("trong")) + " Tần Lăng, còn " + minutes_text(left()) + " phút";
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
            if (mob->number(9) <= 0) { bosses_seen_ += unsigned(bosses_.erase(code)); continue; }
            const contracts::Point at{int(mob->number(6)), int(mob->number(7))};
            const auto far = ServerTrip::apart(me, at);
            const auto known = bosses_.find(code);
            if (known == bosses_.end()) std::cout << "emperor_tomb=BOSS monster=" << code << " distance=" << std::llround(far) << "\n" << std::flush;
            if (known == bosses_.end() || ServerTrip::apart(known->second.at, at) > float(kTombBossGap) / 2) { bosses_[code] = {at, io.now_ms}; ++bosses_seen_; }
            else known->second.seen = io.now_ms;
            if (alive && far <= float(seek->second)) run_->threat_at = io.now_ms;
        }
        bosses_seen_ += unsigned(std::erase_if(bosses_, [&](const auto& b) { return io.now_ms >= b.second.seen + kLostSightMs; }));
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
        for (const auto& floor : def_->stages) {
            auto& lairs = lairs_.emplace_back();
            // Trùm không có trong danh mục quái thì server không tạo được (MonsterZoneManager.GetDynamicMonsterSeed).
            for (const auto& f : floor.foes) if (f.boss) if (const auto seek = data_->seek_range(f.monster)) {
                seek_[f.monster] = *seek;
                lairs.push_back({f.at, *seek, 0});
            }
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
    [[nodiscard]] int bag_slots() const override { return room_; }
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
            tidy_.reset();
            return TickResult::idle;
        }
        if (auto why = blocked(io); !why.empty()) { reason_ = std::move(why); trip_.reset_talk(); door_.reset(); return TickResult::idle; }
        if (!door_ && tidy_.wait(io.now_ms, room(io) >= kTombBagRoom)) { reason_ = BagTidy::kWhy; return TickResult::idle; }
        return approach(io);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        if (run_) { used_ += now - counted_at_; counted_at_ = now; }
        // Ngoài lăng chỉ nhận lần đưa vào lăng: đi NPC, qua cổng, hồi sinh về thành có Mover và Sống sót trả lời.
        const auto seen = trip_.observe(frame, ev, io, [&](int map) { return run_ || map == def_->map; });
        renew(now);
        const int floor = floor_of(here(io));
        const bool inside = floor >= 0;
        if (seen == ServerTrip::Seen::arrived) {
            if (inside && !run_) begin(io);
            else if (!inside && run_) finish(io);
        } else if (!trip_.moving() && io.view.fresh_for(io.view.session)) {
            if (inside && !run_) begin(io);     // bộ não dựng lại, người trả quyền giữa chừng
            else if (!inside && run_) finish(io);
        }
        if (run_ && inside && floor != run_->floor.index) new_floor(io, floor);
        // Server mở bảng cho riêng mình bằng 50063 rồi mới gửi 50061; bảng khác là của người vào sau (AGENTS.md, "Thời gian còn lại").
        if (run_ || trip_.moving()) {
            if (frame.command == 50063) board_next_ = now;
            if (frame.command == 50061 && ev.activity.board && board_next_ && now <= *board_next_ + kBoardMs) see_board(*ev.activity.board, now);
        }
        if (const auto fresh = ports_.hunter.boss_rate(); fresh > 0 && !(run_ && run_->slow_since) && (!told_at_ || now - *told_at_ >= kTellMs)) { told_ = std::round(fresh); told_at_ = now; }
        if (run_) {
            room_ = 0;
            tidy_.reset();
            for (const auto& [gain, value] : ev.changes.gains) if (gain == ktmcore::state::Gain::experience && value > 0) run_->exp += value;
            const int normal = ports_.hunter.tally().normal;
            if (normal != run_->tally) {        // hạ xong một con: xét lại mã; tally đếm lại từ đầu khi đổi mục tiêu
                const int more = normal > run_->tally ? normal - run_->tally : normal;
                if (more > 0) { run_->kills += more; run_->monster = 0; run_->slow_since.reset(); run_->floor.kills.insert(run_->floor.kills.end(), std::size_t(more), now); }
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
        room_ = 0;
        if (!config_->flag("activity_emperor_tomb")) { skipped_.clear(); return; }
        const auto why = blocked(io);
        // Đủ mọi điều mà chưa tới lượt thì chưa đòi: việc khác đang chạy không phải bỏ dở để dọn túi.
        if (why == BagTidy::lacking(kTombBagFloor) || (why.empty() && active_ && room(io) < kTombBagRoom)) room_ = kTombBagRoom;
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
        if (!cycle_ || (!used_ && !refused_ && told_ <= 0 && !lost_ && paid_.empty())) return {};
        std::ostringstream out;
        out.precision(17);
        out << 2 << ' ' << cycle_ << ' ' << minutes_text(used_) << ' ' << refused_ << ' ' << told_ << ' ' << (lost_ ? 1 : 0);
        if (lost_) {
            out << ' ' << lost_->level << ' ' << lost_->gear.size();
            for (const auto& [slot, piece] : lost_->gear) out << ' ' << slot << ' ' << piece.first << ' ' << piece.second;
            out << ' ' << lost_->skills.size();
            for (const auto& [skill, level] : lost_->skills) out << ' ' << skill << ' ' << level;
        }
        out << ' ' << paid_day_ << ' ' << paid_.size();
        for (const int map : paid_) out << ' ' << map;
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
        if (!(in >> version) || version < 1 || version > 2 || !(in >> cycle >> used >> refused >> told >> has) || cycle <= 0 || used < 0 || used > 24 * 60) return false;
        if (has) {
            std::size_t n = 0;
            lost.emplace();
            if (!(in >> lost->level >> n)) return false;
            for (; n; --n) { int slot = 0; std::pair<int, int> piece; if (!(in >> slot >> piece.first >> piece.second)) return false; lost->gear[slot] = piece; }
            if (!(in >> n)) return false;
            for (; n; --n) { int skill = 0, level = 0; if (!(in >> skill >> level)) return false; lost->skills[skill] = level; }
        }
        std::int64_t paid_day = 0;
        std::set<int> paid;
        if (version > 1) {                      // 1: trước khi biết lên tầng
            std::size_t n = 0;
            if (!(in >> paid_day >> n)) return false;
            for (; n; --n) { int map = 0; if (!(in >> map)) return false; paid.insert(map); }
        }
        if (!(in >> end) || end != "." || in >> more) return false;
        told_ = told;
        paid_day_ = paid_day;
        paid_ = std::move(paid);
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
