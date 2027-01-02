// make_dojo: chuỗi người mới Thiên Võ Đường (KiemTheMobile#517, AGENTS.md mục cùng tên). Mỗi nhịp hỏi dojo_task việc phải làm theo gói 50155 gần nhất;
// không nhớ gì về chuỗi. Yêu cầu, trả lời 162, hồi sinh ở server_trip.hpp.
#include "contract/dojo.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <tuple>

namespace ktmbot::gameplay::activities {
using contracts::DojoDef;
using contracts::DojoState;
using contracts::RequestPhase;

namespace {
class Dojo final : public Activity {
    const std::string id_ = "dojo";
    DojoPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<DojoDef> def_;
    ServerTrip trip_{"dojo"};
    std::string reason_, skipped_, stuck_;      // stuck_: đang kẹt vì sao, rỗng là không kẹt
    bool inside_ = false, moving_ = false, hunting_ = false, down_ = false;
    int downs_ = 0;
    std::uint64_t leaving_until_ = 0;           // vừa bái sư: server còn đưa về chỗ cũ bằng 162, tới hết lúc này
    std::optional<std::pair<int, int>> looked_; // đã tới chỗ gói chỉ này mà chưa thấy quái
    std::uint64_t retry_at_ = 0;                // Hunter hoặc Mover không nhận việc
    std::tuple<int, int, int> shown_{-1, 0, 0}, mismatch_{-1, 0, 0};
    std::tuple<int, int, int> progress_{-1, 0, 0};
    std::uint64_t progress_at_ = 0;             // 0: chưa đo
    // Yêu cầu gần nhất. replied_: gói 50155 kế tiếp là câu trả lời của nó.
    DojoAction asked_ = DojoAction::refresh;
    std::uint64_t ask_at_ = 0;                  // xin lại đúng việc đó sớm nhất lúc này
    std::vector<FactionPick> kits_;             // theo thứ tự muốn vào
    std::size_t kit_ = 0;
    int refused_ = 0;                           // số lần kits_[kit_] bị từ chối

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    TickResult broken(const std::string& why) { reason_ = why; std::cout << "dojo=FAIL reason=" << why << "\n" << std::flush; return TickResult::failed; }

    // ----- Hunter, Mover -----
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) return broken("movement: " + ports_.mover.status().reason);
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    TickResult drive_hunter(GameIo& io) {
        return ports_.hunter.tick(io) == TickResult::failed ? broken("hunt: " + ports_.hunter.status().reason) : TickResult::working;
    }
    // Thôi đánh, thôi đi; việc đang chờ server thì làm nốt. nullopt: đã rảnh tay.
    std::optional<TickResult> rest(GameIo& io) {
        if (hunting_) {
            ports_.hunter.stop();
            hunting_ = ports_.hunter.status().busy;
            if (hunting_) return drive_hunter(io);
        }
        if (moving_) { ports_.mover.cancel(); return drive_mover(io); }
        return {};
    }
    TickResult blocked(const GameIo& io, const std::string& why) { reason_ = why; retry_at_ = io.now_ms + kDojoRetryMs; return TickResult::idle; }

    // ----- Yêu cầu -----
    TickResult ask(GameIo& io, DojoAction action, FactionPick kit = {}) {
        if (auto r = rest(io)) return *r;
        if (asked_ == action && io.now_ms < ask_at_) return TickResult::idle;
        const bool go = action == DojoAction::go, join = action == DojoAction::join;
        if (!trip_.ask(io, go ? "go" : join ? "join" : "choose", kDojoCommand, dojo_request(action, kit.faction, kit.route), "stage=" + std::to_string(io.view.dojo->stage)))
            return trip_.failed() ? broken(trip_.broken()) : TickResult::working;
        asked_ = action;
        if (go) std::cout << "dojo=GO map=" << ServerTrip::here(io) << "\n" << std::flush;
        else std::cout << "dojo=" << (join ? "JOIN" : "CHOOSE") << " faction=" << kit.faction << " route=" << kit.route
                       << (join ? "" : " wanted=" + std::to_string(config_->integer("build_faction"))) << "\n" << std::flush;
        return TickResult::working;
    }
    TickResult choose(GameIo& io) {
        const auto& s = *io.view.dojo;
        if (s.faction) return ask(io, DojoAction::choose, {s.faction, s.route});
        if (kits_.empty()) kits_ = ports_.builder.rank(dojo_kits(*def_, data_->factions(), int(ServerTrip::role(io, 3))), io);
        if (kits_.empty()) { reason_ = "Dojo.xml không có bộ phái nào hợp nhân vật này"; return TickResult::idle; }
        return ask(io, DojoAction::choose, kits_[kit_ % kits_.size()]);
    }
    void answered(const GameIo& io) {
        const auto& s = *io.view.dojo;
        const bool refused = !s.refusal.empty();
        if (!trip_.replied(io.finish, refused ? RequestPhase::rejected : RequestPhase::confirmed,
                           "stage=" + std::to_string(s.stage) + ";next=" + std::to_string(int(s.next)) + (refused ? ";refusal=" + s.refusal : ""))) return;
        ask_at_ = io.now_ms + kDojoRetryMs;
        if (!refused) { refused_ = 0; return; }
        std::cout << "dojo=REFUSED action=" << int(asked_) << " text=" << s.refusal << "\n" << std::flush;
        if (asked_ == DojoAction::choose && !s.faction && ++refused_ >= kDojoTries) { refused_ = 0; ++kit_; }
    }

    // ----- Từng bước -----
    TickResult kill(GameIo& io, const DojoTask& task) {
        if (ServerTrip::here(io) != task.step->map) {
            if (auto r = rest(io)) return *r;
            reason_ = "chờ server đưa tới map " + std::to_string(task.step->map);
            return TickResult::idle;
        }
        if (moving_) if (auto r = rest(io)) return *r;
        if (io.now_ms < retry_at_ && !ports_.hunter.status().busy) return TickResult::idle;
        std::set<int> seen;
        for (const auto& [id, mob] : io.view.server_state->population.monsters) if (mob && mob->number(9) > 0) seen.insert(int(mob->number(11)));
        const auto prey = dojo_prey(*def_, *task.step, task.done, seen);
        if (!prey) return TickResult::idle;
        // Không giao số con: số đã hạ lấy từ gói của server, gói mới tới thì tính lại.
        HuntGoal goal{task.step->map, prey->monster, 0, 0, 0, id_};
        goal.special = true;
        goal.areas = prey->areas;
        // Chưa thấy con nào: tới chỗ gói chỉ, cạnh con còn sống gần nhất. Tới rồi vẫn không thấy, hoặc đang kẹt, thì tìm khắp các chỗ đứng.
        const auto& s = *io.view.dojo;
        const std::pair hint{s.x, s.y};
        if (ServerTrip::apart(ServerTrip::position(io), {s.x, s.y}) <= tolerance()) looked_ = hint;
        if (!seen.contains(prey->monster) && s.map == task.step->map && looked_ != hint && stuck_.empty()) goal.areas = {{{s.x, s.y}, 0, 1}};
        if (!ports_.hunter.hunt(goal) && !ports_.hunter.status().busy) {
            const auto why = "chưa đánh được quái " + std::to_string(prey->monster) + ": " + ports_.hunter.status().reason;
            ports_.hunter.stop();
            return blocked(io, why);
        }
        hunting_ = true;
        reason_ = progress(s) + ", còn " + std::to_string(prey->kills) + " con quái " + std::to_string(prey->monster);
        return drive_hunter(io);
    }
    TickResult reach(GameIo& io, const contracts::DojoStep& step) {
        if (hunting_) if (auto r = rest(io)) return *r;
        if (moving_) return drive_mover(io);
        reason_ = progress(*io.view.dojo) + ", tới chỗ hẹn";
        const auto near = std::min(step.radius, int(tolerance()));
        if (ServerTrip::here(io) != step.map || ServerTrip::apart(ServerTrip::position(io), step.at) <= float(near) || io.now_ms < retry_at_) return TickResult::idle;
        if (!ports_.mover.go({step.map, step.at, near, "dojo reach"})) return blocked(io, "không tới được chỗ hẹn: " + ports_.mover.status().reason);
        moving_ = true;
        return drive_mover(io);
    }
    [[nodiscard]] static std::string progress(const DojoState& s) {
        return "Thiên Võ Đường chặng " + std::to_string(s.stage) + " (" + s.title + ") " + std::to_string(s.done) + "/" + std::to_string(s.total);
    }
    TickResult fallen(GameIo& io) {
        if (!std::exchange(down_, true)) std::cout << "dojo=DOWN stage=" << io.view.dojo->stage << " count=" << ++downs_ << "\n" << std::flush;
        if (!trip_.pending()) if (auto r = rest(io)) return *r;
        if (!config_->flag("revive")) { reason_ = "đã ngã ở Thiên Võ Đường, khóa revive đang tắt nên nằm chờ"; return TickResult::idle; }
        reason_ = "đã ngã, chờ đứng dậy ngay trong map";
        return trip_.revive(io) ? TickResult::working : TickResult::idle;
    }
    // Quá kDojoStuckMs không tiến triển: báo lý do, hỏi lại trạng thái, làm lại từ đầu bước.
    void watch(GameIo& io, DojoJob job) {
        const auto& s = *io.view.dojo;
        const std::tuple now{s.stage, s.done, ServerTrip::here(io)};
        if (!progress_at_ || now != progress_) { progress_ = now; progress_at_ = io.now_ms; stuck_.clear(); return; }
        if (io.now_ms - progress_at_ < kDojoStuckMs || trip_.pending()) return;
        static constexpr const char* names[] = {"wait", "unknown", "choose", "go", "join", "kill", "reach"};
        const auto& child = job == DojoJob::kill ? ports_.hunter.status().reason : job == DojoJob::reach ? ports_.mover.status().reason : std::string{};
        stuck_ = child.empty() ? reason_ : child;
        std::cout << "dojo=STUCK stage=" << s.stage << " done=" << s.done << " map=" << ServerTrip::here(io) << " job=" << names[int(job)] << " reason=" << stuck_
                  << "\n" << std::flush;
        progress_at_ = io.now_ms;
        retry_at_ = ask_at_ = 0;
        if (hunting_) ports_.hunter.stop();
        if (moving_) ports_.mover.cancel();
        send(io, dojo_request(DojoAction::refresh));
    }
    static void send(GameIo& io, const std::string& text) { (void)io.send(kDojoCommand, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}); }
    // Gói mới: các dòng log theo chặng.
    void note(const GameIo& io) {
        const auto& s = *io.view.dojo;
        if (!s.stage) {
            if (!std::exchange(inside_, false)) return;
            std::cout << "dojo=DONE fade=" << s.fade << "\n" << std::flush;
            leaving_until_ = io.now_ms + ms("reply_ms");
            reason_ = "đã bái sư, chờ server đưa về chỗ cũ";
            return;
        }
        if (!std::exchange(inside_, true)) std::cout << "dojo=ENTER stage=" << s.stage << " done=" << s.done << "\n" << std::flush;
        if (const std::tuple now{s.stage, s.done, s.total}; std::exchange(shown_, now) != now)
            std::cout << "dojo=STAGE stage=" << s.stage << " done=" << s.done << " total=" << s.total << " title=" << s.title << "\n" << std::flush;
    }
    [[nodiscard]] bool leaving(std::uint64_t now) const { return now < leaving_until_ || trip_.moving(); }

public:
    Dojo(std::shared_ptr<const contracts::GameData> data, DojoPorts ports) : ports_(ports), data_(std::move(data)) { if (data_) def_ = data_->dojo(); }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        config_ = std::move(config);
        if (config_) trip_.configure(ms("reply_ms"));
        kits_.clear();   // phái muốn vào có thể vừa đổi
        kit_ = 0; refused_ = 0;
    }
    void set_active(bool) override {}   // chuỗi đang dở thì không việc nào khác được chọn
    [[nodiscard]] bool unfinished(const GameIo& io) const override { return def_ && io.view.trying(); }
    [[nodiscard]] bool ready(const GameIo& io) const override { return unfinished(io) && config_ && config_->flag("activity_dojo"); }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!hunting_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    [[nodiscard]] CapabilityStatus status() const override {
        return {trip_.pending() || trip_.moving() || leaving_until_ || moving_ || (hunting_ && ports_.hunter.status().busy), stuck_.empty() ? reason_ : "kẹt: " + stuck_};
    }

    TickResult tick(GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return TickResult::idle;
        if (trip_.failed()) return broken(trip_.broken());
        if (auto r = trip_.answer(io)) return *r;
        if (!leaving(io.now_ms)) leaving_until_ = 0;
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (trip_.asking()) {
            // Server im lặng: coi như chưa nhận, lát nữa xin lại.
            if (!trip_.late(io.now_ms)) return TickResult::working;
            if (!trip_.replied(io.finish, RequestPhase::rejected, "no 50155 after reply_ms")) return broken(trip_.broken());
            ask_at_ = io.now_ms + kDojoRetryMs;
        }
        if (!io.view.trying()) {
            if (!trip_.expire(io)) return broken(trip_.broken());
            if (auto r = rest(io)) return *r;
            return leaving_until_ ? TickResult::working : TickResult::idle;
        }
        if (!config_->flag("activity_dojo")) {
            progress_at_ = 0;
            stuck_.clear();
            if (!trip_.expire(io)) return broken(trip_.broken());
            if (auto r = rest(io)) return *r;
            reason_ = "đang ở Thiên Võ Đường nhưng hoạt động này đang tắt";
            if (std::exchange(skipped_, reason_) != reason_) std::cout << "dojo=SKIP reason=" << reason_ << "\n" << std::flush;
            return TickResult::idle;
        }
        skipped_.clear();
        if (!inside_) note(io);   // bộ não dựng lại giữa chuỗi: gói đã tới từ trước
        const auto task = dojo_task(*def_, *io.view.dojo);
        watch(io, task.job);
        if (ServerTrip::role(io, 16) <= 0) return fallen(io);
        down_ = false;
        if (trip_.pending()) return trip_.expire(io) ? TickResult::working : broken(trip_.broken());
        switch (task.job) {
            case DojoJob::choose: reason_ = "đang chọn phái để thử"; return choose(io);
            case DojoJob::go: reason_ = progress(*io.view.dojo) + ", chờ server đưa đi"; return ask(io, DojoAction::go);
            case DojoJob::join: reason_ = "đang bái sư"; return ask(io, DojoAction::join, {io.view.dojo->faction, io.view.dojo->route});
            case DojoJob::kill: return kill(io, task);
            case DojoJob::reach: return reach(io, *task.step);
            case DojoJob::wait: case DojoJob::unknown: break;
        }
        if (auto r = rest(io)) return *r;
        reason_ = progress(*io.view.dojo) + ", chờ server";
        if (task.job == DojoJob::unknown) {
            const auto& s = *io.view.dojo;
            reason_ = "Dojo.xml của bot khác của server ở chặng " + std::to_string(s.stage);
            if (const std::tuple now{s.stage, s.total, 0}; std::exchange(mismatch_, now) != now)
                std::cout << "dojo=MISMATCH stage=" << s.stage << " total=" << s.total << "\n" << std::flush;
        }
        return TickResult::idle;
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        const auto seen = trip_.observe(frame, ev, io, [&](int) { return io.view.trying() || leaving(io.now_ms); });
        if (seen == ServerTrip::Seen::arrived) leaving_until_ = 0;
        if (frame.command != kDojoCommand || !io.view.dojo) return;
        note(io);
        if (trip_.asking()) answered(io);
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        trip_.interrupted(finish);
        leaving_until_ = 0;
        moving_ = hunting_ = false;
    }
};
}   // namespace

std::unique_ptr<Activity> make_dojo(std::shared_ptr<const contracts::GameData> data, DojoPorts ports) { return std::make_unique<Dojo>(std::move(data), ports); }
} // namespace ktmbot::gameplay::activities
