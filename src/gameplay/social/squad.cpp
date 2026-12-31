// make_squad: đội tự lập (AGENTS.md mục "Đội tự lập"). Gom đội với người chơi đang đứng cùng chỗ hẹn, chỉ bằng gói đội của game:
// lập (50017), mời (50016), nhận lời (50018), nhường đội trưởng (50022), rời (50025). Không biết ai là bot. Chỉ rời đội do chính nó lập hoặc vào.
#include "contract/social.hpp"
#include "journal.hpp"
#include <ktmcore/protocol/social.hpp>
#include <algorithm>
#include <charconv>
#include <iostream>
#include <map>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::social {
namespace {
// KTTeamManager.MaxTeamSize (GameServer Logic/Manager/Player/Features/KTTeamManager.cs:17): luật server.
constexpr std::size_t kMaxSize = 6;

class LiveSquad final : public Squad {
public:
    explicit LiveSquad(std::shared_ptr<const contracts::GameData> data) : data_(std::move(data)) {}

    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }

    bool gather(const SquadGoal& goal) override {
        if (!config_) return refuse("chưa nhận config hành vi (set_behavior_config)");
        if (config_->choice("party_mode") != "off") return refuse("party_mode khác off: người vận hành đang tự quản đội");
        if (goal.map <= 0 || goal.min_level <= 0 || goal.max_level < goal.min_level)
            return refuse("việc gom đội thiếu map hoặc khoảng cấp");
        if (!goal_ || goal_->why != goal.why || goal_->map != goal.map) { waiting_since_ = open_team_since_ = 0; yielded_.clear(); }
        goal_ = goal;
        tag_ = goal.why;
        return true;
    }
    void leave() override { goal_.reset(); promote_ = 0; invites_.clear(); waiting_since_ = open_team_since_ = 0; yielded_.clear(); }

    // Không có GameIo ở đây: xét theo bảng đội của nhịp gần nhất, nhịp gửi xét lại.
    bool promote(std::int64_t role) override {
        if (!goal_ || pending_ || promote_ || !leading_ || !may_promote_ || role == me_ || !members_.contains(role)) return false;
        promote_ = role;
        return true;
    }

    [[nodiscard]] SquadView view(const GameIo& io) const override {
        SquadView out;
        if (!io.view.server_state) return out;
        const auto& world = *io.view.server_state;
        if (!owned(world.team)) return out;
        const auto me = io.view.session.role_id;
        const auto& role = world.character.role;
        out.in_team = true;
        out.leader = world.team.leader() == me;
        // Số của chính mình lấy từ role: 50023 chậm tới 5 giây.
        out.members.push_back({me, int(role.number(5)), int(role.number(12)), {int(role.number(13)), int(role.number(14))},
                               role.number(16), role.number(17)});
        for (const auto& p : world.team.members().rows)
            if (p.id != me) out.members.push_back({p.id, int(p.level), int(p.map), {int(p.x), int(p.y)}, p.hp, p.max_hp});
        out.complete = goal_ && int(out.members.size()) >= goal_->need &&
                       (out.members.size() >= kMaxSize || io.now_ms >= goal_->until_ms);
        return out;
    }

    TickResult tick(GameIo& io) override {
        if (!config_ || !io.view.server_state) return idle("");
        const auto& world = *io.view.server_state;
        const auto& team = world.team;
        const auto me = io.view.session.role_id;
        claim(team, me);
        remember(io);
        if (pending_) {
            if (settled(team, me)) {
                detail::close_intent(io.finish, *pending_, contracts::RequestPhase::confirmed,
                                     "team=" + std::to_string(team.id()) + ";leader=" + std::to_string(team.leader()) +
                                         ";members=" + std::to_string(team.members().size()));
                pending_.reset();
            } else if (io.now_ms >= pending_->request.deadline_monotonic_ms) {
                // Hết reply_ms mà bảng đội của server không đổi: đóng rejected (journal.hpp), làm tiếp.
                detail::close_intent(io.finish, *pending_, contracts::RequestPhase::rejected, "no team change after reply_ms");
                if (due(pending_->kind, pending_->target, io.now_ms)) hold(pending_->kind, pending_->target, io.now_ms);
                if (pending_->kind == "leave") leave_refused_ = true;
                pending_.reset();
            } else return TickResult::working;
        }
        const auto& role = world.character.role;
        const auto* map = data_ ? data_->map(int(role.number(12))) : nullptr;
        if (!map || !io.budget.can_dispatch(io.view)) return idle("");
        if (!goal_) {
            if (!owned(team)) return idle("");
            return quit(io, *map, "LEAVE");
        }
        if (const auto to = std::exchange(promote_, 0); to && leading_ && may_promote_ && members_.contains(to))
            return send(io, 50022, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::promote, to, team_), "promote", to, team_,
                        "PROMOTE");
        if (team.id() >= 0 && !owned(team)) return idle("đang ở đội khác");
        if (role.number(16) <= 0) return idle("");
        if (int(role.number(12)) != goal_->map) return idle("chưa tới chỗ hẹn");
        if (io.now_ms >= goal_->until_ms) return idle("");   // hết giờ gom: thôi mời, thôi nhận lời
        return team.id() < 0 ? join_or_create(io, world, *map, me) : lead(io, world, *map, me);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent&, const GameIo& io) override {
        if (!io.view.server_state) return;
        claim(io.view.server_state->team, io.view.session.role_id);
        remember(io);
        // Đọc thẳng gói "đội:người mời:tên": World::team.snapshot() chỉ trả thay đổi một lần, mà tổ đội (make_party) cũng đọc.
        if (frame.command != 50016 || !goal_) return;
        const std::string_view text(reinterpret_cast<const char*>(frame.body.data()), frame.body.size());
        std::int64_t id = -1, sender = 0;
        const auto first = std::from_chars(text.data(), text.data() + text.size(), id);
        if (first.ec != std::errc{} || first.ptr == text.data() + text.size() || *first.ptr != ':') return;
        const auto second = std::from_chars(first.ptr + 1, text.data() + text.size(), sender);
        if (second.ec != std::errc{} || id < 0 || sender <= 0) return;
        std::erase_if(invites_, [&](const Invite& i) { return i.sender == sender; });
        invites_.push_back({id, sender});
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (pending_)
            detail::close_intent(finish, *pending_, contracts::RequestPhase::indeterminate, "squad receipt lost; no replay");
        pending_.reset();
        leave();
        team_ = asked_team_ = -1;
        leading_ = false;
        members_.clear();
        asked_create_ = leave_refused_ = false;
        retry_.clear();
    }
    // Bận khi chờ server, hoặc còn phải rời đội. Server không cho rời ở map này thì không giữ nhịp của việc khác.
    [[nodiscard]] CapabilityStatus status() const override {
        return {pending_.has_value() || promote_ || (team_ >= 0 && !goal_ && !leave_refused_), reason_};
    }

private:
    struct Invite { std::int64_t team = -1, sender = 0; };
    using Team = ktmcore::protocol::Team;
    using Entity = ktmcore::state::Entity;

    bool refuse(std::string why) { reason_ = std::move(why); return false; }
    TickResult idle(std::string why) { reason_ = std::move(why); return TickResult::idle; }
    [[nodiscard]] std::uint64_t retry_ms() const { return std::uint64_t(config_->integer("social_retry_ms")); }
    [[nodiscard]] bool owned(const Team& team) const { return team_ >= 0 && team.id() == team_; }
    // Đội xuất hiện sau khi mình xin lập hoặc nhận lời đúng đội đó là đội của mình, kể cả khi server trả lời muộn hơn hạn chờ.
    void claim(const Team& team, std::int64_t me) {
        if (team.id() < 0) { team_ = -1; leave_refused_ = false; return; }
        if (team.id() == team_) return;
        const bool mine = (asked_create_ && team.leader() == me) || team.id() == asked_team_;
        team_ = mine ? team.id() : -1;
        if (mine) { asked_create_ = false; asked_team_ = -1; }
    }
    void remember(const GameIo& io) {
        const auto& world = *io.view.server_state;
        me_ = io.view.session.role_id;
        leading_ = owned(world.team) && world.team.leader() == me_;
        members_.clear();
        if (owned(world.team)) for (const auto& p : world.team.members().rows) members_.insert(p.id);
        const auto* map = data_ ? data_->map(int(world.character.role.number(12))) : nullptr;
        may_promote_ = map && map->team.change_leader;
    }
    [[nodiscard]] bool settled(const Team& team, std::int64_t me) const {
        if (pending_->kind == "create") return team.id() >= 0 && team.leader() == me;
        if (pending_->kind == "invite") return team.id() < 0 || team.members().contains(pending_->target);
        if (pending_->kind == "accept") return team.id() >= 0;
        if (pending_->kind == "promote") return team.id() < 0 || team.leader() == pending_->target;
        return team.id() < 0;
    }
    void hold(const std::string& kind, std::int64_t target, std::uint64_t now) {
        retry_[kind + ":" + std::to_string(target)] = now + retry_ms();
    }
    [[nodiscard]] bool due(const std::string& kind, std::int64_t target, std::uint64_t now) const {
        const auto it = retry_.find(kind + ":" + std::to_string(target));
        return it == retry_.end() || now >= it->second;
    }
    // Người đang thấy ở chỗ hẹn, cấp trong khoảng. Entity của ktmcore dùng thẻ RoleData (remote.cpp inflate): 5 cấp, 12 map,
    // 34 đội, 35 đội trưởng; 50026 cập nhật đúng hai thẻ sau.
    [[nodiscard]] bool fits(const Entity* p) const {
        return p && p->number(12) == goal_->map && p->number(5) >= goal_->min_level && p->number(5) <= goal_->max_level &&
               (!goal_->family || p->number(8) == goal_->family);
    }
    [[nodiscard]] static bool alone(const Entity& p) { return p.number(34) < 0; }
    [[nodiscard]] static bool leads(std::int64_t id, const Entity& p) { return p.number(34) >= 0 && p.number(35) == id; }

    TickResult join_or_create(GameIo& io, const ktmcore::session::World& world, const contracts::MapInfo& map, std::int64_t me) {
        const auto& peers = world.character.peers;
        while (map.team.join && !invites_.empty()) {
            const auto invite = invites_.back();
            invites_.pop_back();
            const auto it = peers.find(invite.sender);
            if (it == peers.end() || !fits(it->second.get())) continue;   // không thấy người mời, hoặc lệch cấp: bỏ
            asked_team_ = invite.team;
            return send(io, 50018, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::accept, invite.sender, invite.team),
                        "accept", invite.sender, invite.team, "ACCEPT");
        }
        // Đội còn chỗ đang thấy: chờ được mời trước, kể cả khi mình có ID nhỏ nhất (KiemTheMobile#318).
        std::map<std::int64_t, std::size_t> sizes;
        for (const auto& [id, p] : peers) if (p && !alone(*p)) ++sizes[p->number(34)];
        const bool room = std::any_of(peers.begin(), peers.end(), [&](const auto& x) {
            return fits(x.second.get()) && leads(x.first, *x.second) && sizes[x.second->number(34)] < kMaxSize;
        });
        if (room && !open_team_since_) open_team_since_ = std::max<std::uint64_t>(io.now_ms, 1);
        bool anyone = false, smaller = false;
        for (const auto& [id, p] : peers) {
            if (!fits(p.get())) continue;
            if (alone(*p)) { anyone = true; smaller = smaller || id < me; }
            else if (leads(id, *p)) smaller = smaller || id < me;   // vừa nhường người đó, hoặc sắp được mời
        }
        if (!anyone) return idle("chưa thấy ai hợp ở chỗ hẹn");
        if (!waiting_since_) waiting_since_ = io.now_ms;
        // Có người ID nhỏ hơn thì chờ họ mời; quá social_retry_ms thì tự lập, vì đó có thể chỉ là người qua đường.
        if (smaller && io.now_ms - waiting_since_ < retry_ms()) return idle("chờ người có ID nhỏ hơn mời");
        if (room && io.now_ms - open_team_since_ < retry_ms()) return idle("chờ đội còn chỗ mời");
        if (!map.team.create || !due("create", 0, io.now_ms)) return idle("");
        asked_create_ = true;
        return send(io, 50017, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::create, 0, -1), "create", 0, -1, "CREATE");
    }
    TickResult lead(GameIo& io, const ktmcore::session::World& world, const contracts::MapInfo& map, std::int64_t me) {
        const auto& team = world.team;
        if (team.leader() != me) return idle("");
        const auto& peers = world.character.peers;
        // Hai đội trưởng chờ nhau: người ID lớn nhường, mỗi người chỉ nhường một lần nên không nhường qua nhường lại.
        if (team.members().size() <= 1 && map.team.leave && due("leave", 0, io.now_ms))
            for (const auto& [id, p] : peers)
                if (id < me && fits(p.get()) && leads(id, *p) && yielded_.insert(id).second) {
                    waiting_since_ = io.now_ms;
                    return quit(io, map, "YIELD");
                }
        if (!map.team.invite || team.members().size() >= kMaxSize) return idle("");
        // Đội chỉ có 6 chỗ: cấp cao trước, cùng cấp thì ID nhỏ trước (peers xếp theo ID).
        std::int64_t best = 0, level = 0;
        for (const auto& [id, p] : peers) {
            if (!fits(p.get()) || !alone(*p) || team.members().contains(id) || !due("invite", id, io.now_ms)) continue;
            if (!best || p->number(5) > level || (p->number(5) == level && id < best)) { best = id; level = p->number(5); }
        }
        if (best) {
            hold("invite", best, io.now_ms);
            return send(io, 50016, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::invite, best, team.id()), "invite", best,
                        team.id(), "INVITE");
        }
        return idle("");
    }
    TickResult quit(GameIo& io, const contracts::MapInfo& map, const char* tag) {
        if (!map.team.leave) { leave_refused_ = true; return idle("map không cho rời đội"); }
        if (!due("leave", 0, io.now_ms)) return idle("");
        return send(io, 50025, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::leave, 0, team_), "leave", 0, team_, tag);
    }
    TickResult send(GameIo& io, int command, const std::string& body, const std::string& kind, std::int64_t target, std::int64_t team,
                    const char* tag) {
        auto intent = detail::send_intent(io, "b6.party", sequence_, std::uint64_t(config_->integer("reply_ms")), command, body, kind,
                                          target, "team=" + std::to_string(team) + ";target=" + std::to_string(target), tag_);
        if (!intent) { hold(kind, target, io.now_ms); return idle("không ghi được ý định tổ đội"); }
        std::cout << "squad=" << tag << " role=" << io.view.session.role_id << " target=" << target << " team=" << team << "\n"
                  << std::flush;
        pending_ = std::move(*intent);
        reason_.clear();
        return TickResult::working;
    }

    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<SquadGoal> goal_;
    std::string tag_;                              // SquadGoal::why gần nhất: giữ cả khi rời đội, để hai Squad không trùng mã ý định
    std::optional<detail::Intent> pending_;
    std::vector<Invite> invites_;
    std::set<std::int64_t> yielded_;               // đội trưởng đã nhường
    std::map<std::string, std::uint64_t> retry_;
    std::int64_t team_ = -1, asked_team_ = -1;     // đội do mình lập hoặc vào; đội vừa nhận lời
    bool asked_create_ = false, leave_refused_ = false;
    std::int64_t promote_ = 0, me_ = 0;            // người sắp được nhường đội trưởng; bảng đội của nhịp gần nhất cho promote()
    std::set<std::int64_t> members_;
    bool leading_ = false, may_promote_ = false;
    std::uint64_t waiting_since_ = 0, open_team_since_ = 0, sequence_ = 0;
    std::string reason_;
};
} // namespace

std::unique_ptr<Squad> make_squad(std::shared_ptr<const ktmbot::contracts::GameData> data) {
    return std::make_unique<LiveSquad>(std::move(data));
}
} // namespace ktmbot::gameplay::social
