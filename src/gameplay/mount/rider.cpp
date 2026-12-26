// make_rider: lên, xuống ngựa bằng 50046, một ý định mount.toggle mỗi lần (AGENTS.md của module).
#include "contract/mount.hpp"
#include "../../../libs/gametypes/src/contract/behavior_config.hpp"
#include <ktmcore/gameplay/motion.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <algorithm>
#include <iostream>
#include <string>

namespace ktmbot::gameplay::mount {
namespace {
constexpr int horse_slot = 10;   // KE_EQUIP_POSITION.emEQUIPPOS_HORSE

std::int64_t tag(const ktmcore::serialization::Object& row, int key, std::int64_t fallback = 0) {
    for (const auto& [k, value] : row)
        if (k == key)
            if (const auto* n = std::get_if<std::int64_t>(&value.data)) return *n;
    return fallback;
}

class HorseRider final : public Rider {
    struct Pending { contracts::ProtocolRequest request; bool want = false; std::int64_t speed = 0; int item = 0; };
    std::shared_ptr<const contracts::GameData> data_;
    Ports ports_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<Pending> pending_;
    bool seen_ = false, riding_ = false;
    std::uint64_t locked_until_ = 0, hurt_until_ = 0;
    unsigned refusals_ = 0;
    std::int64_t hp_ = -1;
    // Tỉ lệ tốc cưỡi / tốc đi bộ đo được với Mã bài ratio_item_.
    int ratio_item_ = 0;
    double ratio_ = 0;
    std::uint64_t sequence_ = 0;

    static bool loaded(const GameIo& io) { return io.view.server_state && io.view.server_state->character.role.number(12) > 0; }
    static const ktmcore::state::Entity& role(const GameIo& io) { return io.view.server_state->character.role; }
    // Trạng thái server đang báo; đổi thì bắt đầu khóa 15 giây. Lần đầu phiên thì chỉ ghi nhận.
    void look(const GameIo& io) {
        if (!loaded(io)) return;
        const bool now_riding = mount::riding(*io.view.server_state);
        if (seen_ && now_riding != riding_) {
            locked_until_ = std::max(locked_until_, io.now_ms + toggle_gap_ms + slack_ms);
            refusals_ = 0;
        }
        seen_ = true;
        riding_ = now_riding;
    }
    [[nodiscard]] bool can_act() const { return !ports_.can_act || ports_.can_act(); }
    void refuse(std::uint64_t from) {
        locked_until_ = std::max(locked_until_, from + ((toggle_gap_ms + slack_ms) << std::min(refusals_, 4u)));
        ++refusals_;
    }
    bool toggle(GameIo& io, bool want) {
        look(io);
        if (!config_ || pending_ || !loaded(io) || riding_ == want || io.now_ms < locked_until_ || role(io).number(16) <= 0 ||
            !can_act() || !io.receiver.context.active || !io.start || !io.finish || !io.send || !io.budget.can_dispatch(io.view)) return false;
        const auto horse = data_ ? worn_horse(*data_, *io.view.server_state) : std::nullopt;
        if (want && !horse) return false;
        Pending p;
        p.want = want;
        p.speed = role(io).number(50);
        p.item = horse ? horse->item : 0;
        p.request = {io.view.session, "mount.toggle",
                     "mount-" + std::to_string(io.view.session.lease_epoch) + "-" +
                         std::to_string(io.view.session.connection_generation) + "-" + std::to_string(++sequence_),
                     io.now_ms + std::uint64_t(config_->integer("mount_reply_ms")), true};
        const auto before = "want=" + std::to_string(want) + ";riding=" + std::to_string(riding_) + ";item=" + std::to_string(p.item) +
                            ";speed=" + std::to_string(p.speed);
        if (!io.start(p.request, before)) {
            refuse(io.now_ms);
            return false;
        }
        pending_ = p;
        using Action = ktmcore::session::PlayAction;
        if (ktmcore::session::perform(io.receiver, io.schema, {Action::Kind::mount}, io.send) != ktmcore::session::ActionResult::sent) {
            (void)io.finish({p.request, contracts::RequestPhase::indeterminate, false, false}, io.view.session, "mount send failed; no replay", false);
            pending_.reset();
            refuse(io.now_ms);
            return false;
        }
        std::cout << "main-mount=QUEUED want=" << (want ? "on" : "off") << " item=" << p.item << " speed=" << p.speed << "\n" << std::flush;
        return true;
    }

public:
    HorseRider(std::shared_ptr<const contracts::GameData> data, Ports ports) : data_(std::move(data)), ports_(std::move(ports)) {}
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    [[nodiscard]] Footing footing(const GameIo& io) const override {
        if (pending_) return Footing::changing;
        if (!loaded(io) || !mount::riding(*io.view.server_state)) return Footing::ground;
        // Vừa thấy đổi mà chưa qua observe/tick: coi như khóa.
        if (seen_ && !riding_) return Footing::locked;
        return io.now_ms < locked_until_ ? Footing::locked : Footing::mounted;
    }
    [[nodiscard]] bool worth_mounting(const GameIo& io, double distance) const override {
        if (!config_ || !config_->flag("mount_use") || !data_ || footing(io) != Footing::ground || !loaded(io) ||
            (seen_ && riding_) || io.now_ms < locked_until_ || role(io).number(16) <= 0) return false;
        const auto horse = worn_horse(*data_, *io.view.server_state);
        if (!horse) return false;
        ktmcore::gameplay::Motion motion;
        motion.walking = ktmcore::gameplay::Motion::should_walk(int(role(io).number(20)), int(role(io).number(21)));
        const double foot = motion.velocity(int(role(io).number(50)));
        const double ratio = ratio_item_ == horse->item && ratio_ > 1 ? ratio_ : 1 + horse->ride_speed / 100.0;
        const Trip trip{distance, foot, foot * ratio};
        const auto gain = std::uint64_t(config_->integer("mount_min_gain_ms"));
        if (!ride_pays(trip, {gain, false})) return false;
        // Chỉ hỏi Hunter khi câu trả lời đổi được quyết định.
        const bool hurt = io.now_ms < hurt_until_;
        if ((hurt || !ride_pays(trip, {gain, true})) && ports_.needs_foot && ports_.needs_foot(io)) return false;
        return can_act();
    }
    bool mount(GameIo& io) override { return config_ && config_->flag("mount_use") && toggle(io, true); }
    bool dismount(GameIo& io) override { return toggle(io, false); }

    TickResult tick(GameIo& io) override {
        look(io);
        if (!pending_) return TickResult::idle;
        const auto p = *pending_;
        if (loaded(io) && riding_ == p.want && io.view.fresh_for(io.view.session) &&
            contracts::same_authority(p.request.session, io.view.session)) {
            const auto speed = role(io).number(50);
            if (p.want && p.speed > 0 && speed > p.speed) {
                ratio_item_ = p.item;
                ratio_ = double(speed) / double(p.speed);
            }
            pending_.reset();
            (void)io.finish({p.request, contracts::RequestPhase::confirmed, true, true}, io.view.session,
                            "server mount riding=" + std::to_string(p.want) + ";speed=" + std::to_string(speed), false);
            std::cout << "main-mount=" << (p.want ? "ON" : "OFF") << " item=" << p.item << " speed=" << p.speed << ">" << speed << "\n"
                      << std::flush;
            return TickResult::done;
        }
        if (io.now_ms < p.request.deadline_monotonic_ms) return TickResult::working;
        // Server từ chối chỉ bằng dòng thông báo: im lặng tới hạn là từ chối. Bộ não đối chiếu bằng thẻ 54 rồi đóng hẳn.
        pending_.reset();
        refuse(p.request.deadline_monotonic_ms - std::uint64_t(config_->integer("mount_reply_ms")));
        (void)io.finish({p.request, contracts::RequestPhase::indeterminate, false, false}, io.view.session,
                        "no 50046 before deadline", false);
        std::cout << "main-mount=REFUSED want=" << (p.want ? "on" : "off") << " retry-ms="
                  << (locked_until_ > io.now_ms ? locked_until_ - io.now_ms : 0) << "\n" << std::flush;
        return TickResult::idle;
    }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const GameIo& io) override {
        look(io);
        if (!loaded(io)) return;
        const auto hp = role(io).number(16);
        if (hp_ > hp && config_) hurt_until_ = io.now_ms + std::uint64_t(config_->integer("mount_calm_ms"));
        hp_ = hp;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (pending_ && finish)
            (void)finish({pending_->request, contracts::RequestPhase::indeterminate, false, false}, pending_->request.session,
                         "mount interrupted: session ended; no replay", false);
        pending_.reset();
    }
    [[nodiscard]] CapabilityStatus status() const override { return {bool(pending_), pending_ ? "đang chờ server đổi trạng thái cưỡi" : ""}; }
};
} // namespace

bool riding(const ktmcore::session::World& world) {
    for (const auto& [key, value] : world.character.role.fields)
        if (key == 54)
            if (const auto* on = std::get_if<bool>(&value.data)) return *on;
    return false;
}

std::optional<Horse> worn_horse(const contracts::GameData& data, const ktmcore::session::World& world) {
    for (const auto& row : world.goods.storage.rows(0)) {
        if (tag(row, 3, -1) != horse_slot || tag(row, 9) <= 0) continue;
        const auto* item = data.item(int(tag(row, 2)));
        if (item && item->ride_speed > 0) return Horse{item->id, item->ride_speed};
    }
    return std::nullopt;
}

bool ride_pays(const Trip& trip, const RideRules& rules) {
    if (!(trip.distance > 0) || !(trip.foot > 0) || !(trip.ride > trip.foot)) return false;
    const double foot = trip.distance * 1000 / trip.foot, ride = trip.distance * 1000 / trip.ride;
    if (foot - ride < double(rules.min_gain_ms)) return false;
    return !rules.needs_foot || ride >= double(toggle_gap_ms + slack_ms);
}

std::unique_ptr<Rider> make_rider(std::shared_ptr<const contracts::GameData> data, Ports ports) {
    return std::make_unique<HorseRider>(std::move(data), std::move(ports));
}
} // namespace ktmbot::gameplay::mount
