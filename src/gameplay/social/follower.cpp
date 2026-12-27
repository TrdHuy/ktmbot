// make_follower (contract B6, AGENTS.md mục "Đi theo đội trưởng"): đi tới gần đội trưởng qua Mover chung, như người
// chơi tự chạy theo. Client không có chế độ này; Mover đổi đích khi đang đi như client đuổi mục tiêu (#87/#88).
#include "contract/social.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>

namespace ktmbot::gameplay::social {
namespace {
struct Leader {
    std::int64_t id = 0;
    int map = 0;
    contracts::Point at{-1, -1};
    [[nodiscard]] bool located() const { return at.x >= 0 && at.y >= 0; }
};

double distance(contracts::Point a, contracts::Point b) {
    return std::hypot(double(a.x) - double(b.x), double(a.y) - double(b.y));
}

class FollowerImpl final : public Follower {
public:
    FollowerImpl(std::shared_ptr<const contracts::GameData> data, FollowPorts ports)
        : data_(std::move(data)), mover_(ports.mover), entry_(std::move(ports.entry)) {}

    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }

    [[nodiscard]] bool following(const GameIo& io) const override {
        const auto leader = find_leader(io);
        if (!leader || io.now_ms < wait_until_) return false;
        if (leader->map == my_map(io)) return leader->located();
        return target_entry(io, *leader).has_value();
    }

    TickResult tick(GameIo& io) override { return step(io, false); }
    TickResult escort(GameIo& io) override { return step(io, true); }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const GameIo&) override {}
    void interrupted(const contracts::FinishIntent&) override { owned_ = stopping_ = false; }
    [[nodiscard]] CapabilityStatus status() const override { return {owned_ || stopping_, reason_}; }

private:
    // escort (KiemTheMobile#318): đội tự lập nên theo đội trưởng dù follow_leader, follow_cross_map đang tắt.
    TickResult step(GameIo& io, bool escort) {
        if (!config_) { reason_ = "chưa nhận config hành vi (set_behavior_config)"; return TickResult::failed; }
        if (stopping_) return stop(io, {});   // bước đi cũ phải đóng xong rồi mới đi tiếp
        auto leader = find_leader(io, escort);
        if (io.now_ms < wait_until_) leader.reset();
        const bool same_map = leader && leader->map == my_map(io);
        std::optional<contracts::Point> entry;
        if (leader && !same_map) entry = target_entry(io, *leader, escort);
        if (!leader || (same_map && !leader->located()) || (!same_map && !entry)) return stop(io, why_stop(io, leader, escort));
        if (!started_ || started_leader_ != leader->id) {
            started_ = true;
            started_leader_ = leader->id;
            std::cout << "follow=START leader=" << leader->id << " map=" << leader->map << "\n" << std::flush;
        }
        const int tolerance = int(config_->integer("follow_distance"));
        if (same_map) {
            const auto here = my_position(io);
            const bool walking = owned_ && mover_.walking();
            if (walking) {
                // Đội trưởng đã lệch đích cũ quá follow_distance thì đổi đích; ít hơn thì để Mover đi tiếp.
                if (goal_.map != leader->map || distance(goal_.at, leader->at) > tolerance)
                    if (!go(io, {leader->map, leader->at, tolerance, why(*leader)}, *leader, here)) return refused();
                return drive(io);
            }
            if (owned_ && mover_.status().busy) return drive(io);
            if (distance(here, leader->at) <= tolerance) { owned_ = false; reason_.clear(); return TickResult::idle; }
            if (!go(io, {leader->map, leader->at, tolerance, why(*leader)}, *leader, here)) return refused();
            return drive(io);
        }
        if (owned_ && mover_.status().busy && goal_.map == leader->map) return drive(io);
        std::cout << "follow=MAP from=" << my_map(io) << " to=" << leader->map << " leader=" << leader->id << "\n" << std::flush;
        if (!go(io, {leader->map, *entry, tolerance, why(*leader)}, *leader, std::nullopt)) return refused();
        return drive(io);
    }
    [[nodiscard]] static int my_map(const GameIo& io) { return int(io.view.server_state->character.role.number(12)); }
    [[nodiscard]] static contracts::Point my_position(const GameIo& io) {
        const auto& role = io.view.server_state->character.role;
        return {int(role.number(13)), int(role.number(14))};
    }
    // Đội trưởng mà bot phải theo ở nhịp này (chưa xét đường đi): AGENTS.md, comment của Follower::following.
    [[nodiscard]] std::optional<Leader> find_leader(const GameIo& io, bool escort = false) const {
        if (!config_ || (!escort && !config_->flag("follow_leader")) || !io.view.server_state) return {};
        const auto& world = *io.view.server_state;
        const auto& role = world.character.role;
        const auto me = io.view.session.role_id;
        const auto& team = world.team;
        if (role.number(16) <= 0 || team.id() < 0 || team.leader() <= 0 || team.leader() == me) return {};
        const auto& rows = team.members().rows;
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& p) { return p.id == team.leader(); });
        if (row == rows.end()) return {};
        Leader leader{team.leader(), int(row->map), {int(row->x), int(row->y)}};
        // Đang thấy đội trưởng (cùng màn hình) thì vị trí thực thể mới hơn 50023 (mỗi 5 s).
        if (const auto it = world.character.peers.find(team.leader()); it != world.character.peers.end() && it->second) {
            const auto& peer = *it->second;
            leader.map = peer.number(12) > 0 ? int(peer.number(12)) : int(role.number(12));
            leader.at = {int(peer.number(13)), int(peer.number(14))};
        }
        if (leader.map <= 0) return {};
        return leader;
    }
    [[nodiscard]] std::optional<contracts::Point> target_entry(const GameIo& io, const Leader& leader, bool escort = false) const {
        if ((!escort && !config_->flag("follow_cross_map")) || !entry_ || io.now_ms < wait_until_) return {};
        const auto& role = io.view.server_state->character.role;
        return entry_(my_map(io), my_position(io), leader.map, int(role.number(5)));
    }
    [[nodiscard]] std::string why_stop(const GameIo& io, const std::optional<Leader>& leader, bool escort) const {
        if (!escort && !config_->flag("follow_leader")) return "off";
        if (io.now_ms < wait_until_) return "no-route";
        if (!leader) return "no-leader";
        return leader->map == my_map(io) ? "unknown-position" : "no-route";
    }
    [[nodiscard]] static std::string why(const Leader& leader) {
        return "task=0 purpose=follow leader=" + std::to_string(leader.id);
    }
    bool go(GameIo& io, const MoveGoal& goal, const Leader& leader, std::optional<contracts::Point> here) {
        if (!mover_.go(goal)) {
            // Mover đang dở bước đi của chính Follower nên chưa nhận đích mới (đội trưởng sang map khác): dừng bước đó, nhịp sau đi lại.
            // Bỏ mặc thì không ai tick Mover, ý định đi treo mãi và chặn mọi việc sau của bot.
            if (owned_ && mover_.status().busy) release("new-target");
            else wait(io, "no-route");
            return false;
        }
        goal_ = goal;
        owned_ = true;
        if (here)
            std::cout << "follow=MOVE leader=" << leader.id << " map=" << goal.map << " x=" << goal.at.x << " y=" << goal.at.y
                      << " dist=" << int(distance(*here, goal.at)) << "\n" << std::flush;
        return true;
    }
    [[nodiscard]] TickResult refused() const { return stopping_ ? TickResult::working : TickResult::idle; }
    // Bỏ bước đi đang dở: cancel một lần, các nhịp sau stop() tick Mover tới khi nó đóng xong ý định.
    void release(const std::string& why) {
        mover_.cancel();
        owned_ = false;
        stopping_ = true;
        std::cout << "follow=STOP reason=" << why << "\n" << std::flush;
    }
    // Không tới được: thôi theo tới khi qua social_retry_ms; bộ não chạy lại hoạt động của bot trong lúc đó.
    void wait(const GameIo& io, const std::string& why) {
        wait_until_ = io.now_ms + std::uint64_t(config_->integer("social_retry_ms"));
        owned_ = false;
        reason_ = "follow " + why;
        std::cout << "follow=WAIT reason=" << why << "\n" << std::flush;
    }
    TickResult drive(GameIo& io) {
        const auto r = mover_.tick(io);
        if (r == TickResult::failed) { reason_ = mover_.status().reason; owned_ = false; return TickResult::failed; }
        if (!mover_.status().busy) {
            owned_ = false;
            if (!mover_.status().reason.empty()) { wait(io, "no-route"); return TickResult::idle; }
        }
        reason_.clear();
        return TickResult::working;
    }
    // Thôi theo: Mover đang đi theo lệnh của Follower thì cancel một lần và tick tới khi Mover dừng hẳn.
    TickResult stop(GameIo& io, const std::string& why) {
        if (owned_) release(why);
        started_ = false;
        if (stopping_) {
            const auto r = mover_.tick(io);
            if (r == TickResult::failed) { stopping_ = false; reason_ = mover_.status().reason; return TickResult::failed; }
            if (!mover_.status().busy) stopping_ = false;
            if (stopping_) return TickResult::working;
        }
        return TickResult::idle;
    }
    std::shared_ptr<const contracts::GameData> data_;
    Mover& mover_;
    MapEntry entry_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    MoveGoal goal_;
    bool owned_ = false, stopping_ = false, started_ = false;
    std::int64_t started_leader_ = 0;
    std::uint64_t wait_until_ = 0;
    std::string reason_;
};
} // namespace

std::unique_ptr<Follower> make_follower(std::shared_ptr<const ktmbot::contracts::GameData> data, FollowPorts ports) {
    return std::make_unique<FollowerImpl>(std::move(data), std::move(ports));
}
} // namespace ktmbot::gameplay::social
