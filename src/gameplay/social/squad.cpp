// make_squad: đội tự lập (AGENTS.md mục "Đội tự lập"). Gom đội với người chơi đang đứng cùng chỗ hẹn, chỉ bằng gói đội của game:
// lập (50017), mời (50016), nhận lời và duyệt đơn (50018), nhường đội trưởng (50022), xin vào đội của một người (50027, chỉ khi SquadGoal::only), rời (50025). Không biết ai là bot. Chỉ rời đội do chính nó lập hoặc vào.
// SquadGoal::title khác rỗng và party_shout bật (KiemTheMobile#467): đội trưởng rao (159), chừa chỗ cho người tới sau (mục "Rao tìm tổ đội"),
// và khi đội đầy mà có đơn xin vào thì một bot tự rời (mục "Đội đầy mà có người chơi xin vào").
#include "contract/shout.hpp"
#include "contract/social.hpp"
#include "journal.hpp"
#include <ktmcore/protocol/social.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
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
constexpr std::uint64_t kOnlyAloneMs = 20000;   // SquadGoal::only, người đó chưa có đội: chờ họ mời chừng này rồi mới tự lập đội mời họ
constexpr std::size_t kHeardMost = 64;   // số câu rao nhớ cùng lúc: kênh thế giới ai cũng gõ được

class LiveSquad final : public Squad {
public:
    explicit LiveSquad(std::shared_ptr<const contracts::GameData> data) : data_(std::move(data)) {}

    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }

    bool gather(const SquadGoal& goal) override {
        if (!config_) return refuse("chưa nhận config hành vi (set_behavior_config)");
        if (config_->choice("party_mode") != "off") return refuse("party_mode khác off: người vận hành đang tự quản đội");
        if (goal.map <= 0 || goal.min_level <= 0 || goal.max_level < goal.min_level)
            return refuse("việc gom đội thiếu map hoặc khoảng cấp");
        if (!goal_ || goal_->why != goal.why || goal_->map != goal.map) restart();
        // Cùng việc, cùng giờ đi là cùng một chuyến, kể cả khi vừa mất kết nối rồi vào gom lại: không quên đã rao mấy câu.
        if (const auto trip = std::pair{goal.title, goal.until_ms}; trip != said_for_) {
            said_for_ = trip;
            said_ = 0;
            last_shout_ = 0;
            gave_ = under_way_ = false;
            asked_for_.clear();
        }
        goal_ = goal;
        tag_ = goal.why;
        return true;
    }
    void leave() override { goal_.reset(); promote_ = 0; invites_.clear(); applicants_.clear(); note_.clear(); seating_ = false; restart(); }
    void under_way() override { under_way_ = true; seating_ = false; seat_for_ = 0; seat_heard_at_ = 0; }

    // Không có GameIo ở đây: xét theo bảng đội của nhịp gần nhất, nhịp gửi xét lại.
    bool promote(std::int64_t role) override {
        if (!goal_ || pending_ || promote_ || !leading_ || !may_promote_ || role == me_ || !members_.contains(role)) return false;
        promote_ = role;
        return true;
    }

    [[nodiscard]] SquadView view(const GameIo& io) const override {
        SquadView out;
        out.gave_seat = gave_;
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
        listen(io);
        if (pending_) {
            if (settled(team, me)) {
                detail::close_intent(io.finish, *pending_, contracts::RequestPhase::confirmed,
                                     "team=" + std::to_string(team.id()) + ";leader=" + std::to_string(team.leader()) +
                                         ";members=" + std::to_string(team.members().size()));
                if (pending_->kind == "leave" && std::exchange(giving_, false)) gave_ = true;
                pending_.reset();
            } else if (io.now_ms >= pending_->request.deadline_monotonic_ms) {
                // Hết reply_ms mà bảng đội của server không đổi: đóng rejected (journal.hpp), làm tiếp.
                detail::close_intent(io.finish, *pending_, contracts::RequestPhase::rejected, "no team change after reply_ms");
                if (due(pending_->kind, pending_->target, io.now_ms)) hold(pending_->kind, pending_->target, io.now_ms);
                if (pending_->kind == "leave") { leave_refused_ = true; giving_ = false; tell_.clear(); }
                if (shouting())   // mời không ai vào, xin vào không được
                    std::cout << "squad=TIMEOUT role=" << me << " kind=" << pending_->kind << " target=" << pending_->target << "\n" << std::flush;
                pending_.reset();
            } else return TickResult::working;
        }
        const auto& role = world.character.role;
        const auto* map = data_ ? data_->map(int(role.number(12))) : nullptr;
        if (!map || !io.budget.can_dispatch(io.view)) return idle("");
        if (!tell_.empty()) return tell(io, role);
        if (!goal_) {
            if (!owned(team)) return idle("");
            return quit(io, *map, "LEAVE");
        }
        if (const auto to = std::exchange(promote_, 0); to && leading_ && may_promote_ && members_.contains(to))
            return send(io, 50022, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::promote, to, team_), "promote", to, team_,
                        "PROMOTE");
        if (team.id() >= 0 && !owned(team)) return idle("đang ở đội khác");
        if (role.number(16) <= 0) return idle("");
        if (gave_) return idle("đã nhường chỗ cho người chơi xin vào");
        if (const auto r = leading_ ? seat(io, world, *map) : give(io, team, *map)) return *r;   // cả khi đã hết giờ gom mà chưa đi
        if (int(role.number(12)) != goal_->map) return idle("chưa tới chỗ hẹn");
        if (io.now_ms >= goal_->until_ms) return idle("");   // hết giờ gom: thôi mời, thôi nhận lời
        return team.id() < 0 ? join_or_create(io, world, *map, me) : lead(io, world, *map, me);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!io.view.server_state) return;
        claim(io.view.server_state->team, io.view.session.role_id);
        remember(io);
        if (frame.command == 159 && ev.profile.row) hear(ktmcore::state::Entity(*ev.profile.row), io);   // cả lúc chưa gom: có khi đang đi tới chỗ hẹn
        if (frame.command == 50027 && approves()) {
            const auto fields = ktmcore::serialization::decode_fields(frame.body);   // RoleDataMini: thẻ 2 là role ID
            if (const auto id = fields ? Entity(*fields).number(2) : 0; id > 0 && std::find(applicants_.begin(), applicants_.end(), id) == applicants_.end()) {
                applicants_.push_back(id);
                std::cout << "squad=APPLICANT role=" << me_ << " target=" << id << " team=" << team_ << "\n" << std::flush;
            }
            remember(io);
        }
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
        giving_ = false;
        tell_.clear();
        leave();
        team_ = asked_team_ = -1;
        leading_ = false;
        members_.clear();
        asked_create_ = leave_refused_ = false;
        retry_.clear();
        sent_at_ = 0;
    }
    // Bận khi chờ server, hoặc còn phải rời đội. Server không cho rời ở map này thì không giữ nhịp của việc khác.
    [[nodiscard]] CapabilityStatus status() const override {
        return {pending_.has_value() || promote_ || seating_ || seat_heard_at_ || !tell_.empty() || (team_ >= 0 && !goal_ && !leave_refused_), reason_.empty() ? note_ : reason_};
    }

private:
    struct Invite { std::int64_t team = -1, sender = 0; };
    struct Heard { HeardShout shout; std::string from; std::uint64_t at = 0; bool logged = false; };
    using Team = ktmcore::protocol::Team;
    using Entity = ktmcore::state::Entity;

    // Quên chuyến gom cũ. Câu rao đã nghe thì giữ: nghe lúc chưa gom vẫn tính.
    void restart() {
        waiting_since_ = open_team_since_ = arrived_at_ = led_since_ = 0;
        held_team_ = held_size_ = 0;
        seat_for_ = 0;
        seat_heard_at_ = 0;
        yielded_.clear();
        invited_.clear();
        waited_for_.clear();
    }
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
        seating_ = leading_ && map && shouting() && applicant(io, *map) != 0;
        if (!seat_heard_at_) return;
        // Câu nhờ nhường chỗ đã nghe: thôi xét khi chỗ trống đã có người, đổi đội trưởng, hoặc quá lâu.
        const bool full = members_.size() >= kMaxSize;
        seat_opened_ = seat_opened_ || !full;
        if (!goal_ || !owned(world.team) || world.team.leader() != seat_leader_ || (seat_opened_ && full) || io.now_ms >= seat_heard_at_ + kSeatAskMs)
            seat_heard_at_ = 0;
    }
    [[nodiscard]] bool settled(const Team& team, std::int64_t me) const {
        if (pending_->kind == "create") return team.id() >= 0 && team.leader() == me;
        if (pending_->kind == "invite") return team.id() < 0 || team.members().contains(pending_->target);
        if (pending_->kind == "approve") return team.id() < 0 || team.members().contains(pending_->target);
        if (pending_->kind == "accept" || pending_->kind == "ask") return team.id() >= 0;
        if (pending_->kind == "promote") return team.id() < 0 || team.leader() != me;   // người nhận có thể đã nhường tiếp ngay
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
               (!goal_->family || p->number(8) == goal_->family) && (!goal_->only || p->number(1) == goal_->only) &&
               (!goal_->radius || std::hypot(double(p->number(13) - goal_->at.x), double(p->number(14) - goal_->at.y)) <= double(goal_->radius));
    }
    // Người mình cần vào cùng đội (SquadGoal::only), khi đang thấy và hợp.
    template<class Peers> [[nodiscard]] const Entity* wanted(const Peers& peers) const {
        const auto it = goal_->only ? peers.find(goal_->only) : peers.end();
        return it != peers.end() && fits(it->second.get()) ? it->second.get() : nullptr;
    }
    // Có trả lời đơn xin vào đội không. radius khác 0 là mình đứng chờ người tới giúp.
    [[nodiscard]] bool approves() const { return shouting() || (goal_ && (goal_->radius || goal_->only)); }
    [[nodiscard]] static bool alone(const Entity& p) { return p.number(34) < 0; }
    [[nodiscard]] static bool leads(std::int64_t id, const Entity& p) { return p.number(34) >= 0 && p.number(35) == id; }

    // ----- Rao tìm tổ đội -----
    // Việc này có rao và chừa chỗ không. Không thì gom đúng như trước khi có KiemTheMobile#467.
    [[nodiscard]] bool shouting() const { return goal_ && config_ && !goal_->title.empty() && config_->flag("party_shout"); }
    [[nodiscard]] int kept() const { return int(config_->integer("party_seats_kept")); }
    // Còn nhận lời vào đội có size người không; không rao thì đội còn chỗ là nhận.
    [[nodiscard]] bool seat_for_me(std::size_t size, std::uint64_t now) const {
        return shouting() ? takes_seat(int(size), kept(), now, goal_->until_ms, std::uint64_t(config_->integer("party_hold_ms"))) : size < kMaxSize;
    }
    [[nodiscard]] bool matches(const Heard& h, std::uint64_t now) const {
        return h.shout.title == goal_->title && h.shout.map == goal_->map && now < h.at + kShoutHeardMs;
    }
    [[nodiscard]] bool heard(std::uint64_t now) const {
        return std::any_of(heard_.begin(), heard_.end(), [&](const Heard& h) { return matches(h, now); });
    }
    [[nodiscard]] bool at_meeting(const Entity& role) const {
        // Chỗ hẹn của vài hoạt động là chỗ đứng lúc bắt đầu gom, đã lệch tối đa một arrival_tolerance.
        return std::hypot(double(role.number(13) - goal_->at.x), double(role.number(14) - goal_->at.y)) <= 2 * double(config_->integer("arrival_tolerance"));
    }
    // ----- Đội đầy mà có người chơi xin vào -----
    // Đơn tới lượt trả lời: người đang thấy, hợp, chưa có đội. Đội đầy thì mỗi người chỉ được nhờ nhường chỗ một lần. 0: không có.
    [[nodiscard]] std::int64_t applicant(const GameIo& io, const contracts::MapInfo& map) const {
        if (!approves() || under_way_ || !map.team.join) return 0;
        const auto& world = *io.view.server_state;
        const auto& role = world.character.role;
        const bool full = members_.size() >= kMaxSize, here = role.number(12) == goal_->map && at_meeting(role);
        if (role.number(16) <= 0 || (full ? !shouting() || !here || !map.team.leave : !(here && shouting()) && io.now_ms >= goal_->until_ms)) return 0;
        const auto& peers = world.character.peers;
        for (const auto id : applicants_) {
            const auto p = peers.find(id);   // chưa thấy, không hợp: để nguyên đơn
            if (p == peers.end() || !fits(p->second.get()) || !alone(*p->second) || members_.contains(id)) continue;
            if (!full || id == seat_for_ || !asked_for_.contains(id)) return id;
        }
        return 0;
    }
    // Đội trưởng: có chỗ thì đồng ý đơn, đầy thì nhờ một người nhường, không ai nhường thì tự nhường.
    std::optional<TickResult> seat(GameIo& io, const ktmcore::session::World& world, const contracts::MapInfo& map) {
        std::erase_if(applicants_, [&](std::int64_t id) { return members_.contains(id); });
        const auto id = applicant(io, map);
        if (id != seat_for_) seat_for_ = 0;
        if (!id) return {};
        const auto now = io.now_ms;
        if (members_.size() < kMaxSize) {
            seat_for_ = 0;
            std::erase(applicants_, id);
            return send(io, 50018, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::approve, id, team_), "approve", id, team_, "APPROVE");
        }
        const auto name = world.character.peers.at(id)->text(2);
        if (!seat_for_) {
            asked_for_.insert(id);
            if (!say(io, world.character.role, "", seat_ask_text(name), ChatChannel::team)) return idle("không nói được ở kênh đội");
            seat_for_ = id;
            seat_asked_at_ = now;
            std::cout << "squad=SEAT-ASK role=" << me_ << " target=" << id << " team=" << team_ << "\n" << std::flush;
            return TickResult::working;
        }
        if (now < seat_asked_at_ + kSeatAskMs) return idle("có người chơi xin vào, chờ một người trong đội nhường chỗ");
        seat_for_ = 0;
        const auto r = quit(io, map, "SEAT-GIVE");
        if (r == TickResult::working) { giving_ = true; tell_ = name; }
        return r;
    }
    // Thành viên nghe đội trưởng nhờ: tới lượt thì rời. Có người rời rồi thì đứng chờ người xin vào.
    std::optional<TickResult> give(GameIo& io, const Team& team, const contracts::MapInfo& map) {
        if (!seat_heard_at_) return {};
        if (seat_opened_) return idle("chờ người xin vào đội");
        if (io.now_ms < seat_heard_at_ + seat_turn(me_, team.leader(), {members_.begin(), members_.end()})) return idle("đội trưởng nhờ nhường một chỗ");
        seat_heard_at_ = 0;
        const auto r = quit(io, map, "SEAT-GIVE");
        giving_ = r == TickResult::working;
        return r;
    }
    TickResult tell(GameIo& io, const Entity& role) {
        const auto name = std::exchange(tell_, {});
        if (say(io, role, name, seat_told_text(name), ChatChannel::whisper)) std::cout << "squad=SEAT-TOLD role=" << me_ << " target=" << name << "\n" << std::flush;
        return TickResult::working;
    }
    bool say(GameIo& io, const Entity& role, const std::string& to, const std::string& text, ChatChannel channel) {
        const auto packet = ktmcore::session::Outgoing{io.schema, me_, true}.chat(role.text(2), to, text, int(channel));
        return packet && io.send && io.send(packet->command, packet->body);
    }
    // Đội trưởng của mình nhờ nhường chỗ: nhớ lại, give() lo phần còn lại.
    void hear_seat(const std::string& from, const Entity& chat, const GameIo& io) {
        const auto& world = *io.view.server_state;
        if (!shouting() || under_way_ || leading_ || !owned(world.team) || world.character.role.number(12) != goal_->map || !seat_ask_read(chat.text(3))) return;
        const auto& rows = world.team.members().rows;
        const auto lead = std::find_if(rows.begin(), rows.end(), [&](const auto& p) { return p.id == world.team.leader(); });
        if (lead == rows.end() || lead->name != from) return;
        seat_leader_ = lead->id;
        seat_heard_at_ = std::max<std::uint64_t>(io.now_ms, 1);
        seat_opened_ = false;
    }
    // Như seat_for_me, và để chỗ vừa trống của đội từng đầy cho người xin vào.
    [[nodiscard]] bool seat_open(std::int64_t team, std::size_t size, std::uint64_t now) const {
        const auto it = full_seen_.find(team);
        return seat_for_me(size, now) && (!shouting() || it == full_seen_.end() || now >= it->second + kSeatFreedMs);
    }

    void hear(const Entity& chat, const GameIo& io) {
        auto from = chat.text(1);
        if (from.empty()) return;   // câu của server
        if (const auto bar = from.rfind('|'); bar != from.npos) from.erase(0, bar + 1);
        if (ChatChannel(chat.number(4)) == ChatChannel::team) return hear_seat(from, chat, io);
        const auto said = shout_read(chat.text(3));
        if (from == io.view.server_state->character.role.text(2)) {
            if (ChatChannel(chat.number(4)) == ChatChannel::world) own_world_at_ = io.now_ms;
            if (sent_at_ && said && said->title == sent_title_) {
                std::cout << "squad=SHOUT-ECHO title=" << sent_title_ << " ms=" << io.now_ms - sent_at_ << "\n" << std::flush;
                sent_at_ = 0;
            }
            return;
        }
        if (!said) return;
        std::erase_if(heard_, [&](const Heard& h) { return io.now_ms >= h.at + kShoutHeardMs || (h.from == from && h.shout.title == said->title); });
        if (heard_.size() >= kHeardMost) heard_.erase(heard_.begin());
        heard_.push_back({*said, std::move(from), io.now_ms});
        listen(io);
    }
    // Ghi log câu rao nghe được của đúng việc đang gom, và câu của mình mà server không gửi lại.
    void listen(const GameIo& io) {
        if (sent_at_ && config_ && io.now_ms >= sent_at_ + std::uint64_t(config_->integer("reply_ms"))) {
            std::cout << "squad=SHOUT-LOST title=" << sent_title_ << "\n" << std::flush;
            sent_at_ = 0;
        }
        if (!shouting()) return;
        for (auto& h : heard_) {
            if (h.logged || !matches(h, io.now_ms)) continue;
            h.logged = true;
            std::cout << "squad=HEARD role=" << me_ << " title=" << h.shout.title << " from=" << h.from << " seats=" << h.shout.seats << "\n" << std::flush;
        }
    }
    TickResult wait(std::string why) {
        if (shouting() && why != waited_for_) {
            waited_for_ = why;
            std::cout << "squad=WAIT role=" << me_ << " title=" << goal_->title << " reason=" << why << "\n" << std::flush;
        }
        return idle(std::move(why));
    }
    // Giờ máy chủ (phút trong ngày) của một mốc theo now_ms; -1 là chưa biết.
    [[nodiscard]] int server_minute(std::uint64_t at) const {
        if (goal_->leave_server_ms <= 0) return -1;
        const auto server = goal_->leave_server_ms - (std::int64_t(goal_->until_ms) - std::int64_t(at));
        return server > 0 ? int(server / 60000 % (24 * 60)) : -1;
    }
    [[nodiscard]] std::string shout_note(int seats, std::uint64_t now) const {
        const auto room = seats < 0 ? std::string{} : ", còn " + std::to_string(seats) + " chỗ";
        if (!said_) return (heard(now) ? "đội khác đã rao nên không rao" : "chưa rao") + room;
        const int at = server_minute(last_shout_);
        const auto two = [](int n) { return (n < 10 ? "0" : "") + std::to_string(n); };
        return "đã rao " + (at < 0 ? std::to_string((now - last_shout_) / 60000) + " phút trước" : "lúc " + two(at / 60) + ":" + two(at % 60)) + room;
    }
    // true: vừa gửi một câu ở nhịp này.
    bool shout(GameIo& io, const Entity& role, std::size_t size) {
        const auto now = io.now_ms;
        const auto channel = goal_->family ? ChatChannel::family : ChatChannel::world;
        const int seats = goal_->any_size ? -1 : kTeamSeats - int(size);
        note_ = shout_note(seats, now);
        if (!at_meeting(role) || (channel == ChatChannel::world && own_world_at_ && now < own_world_at_ + kWorldChatGapMs)) return false;
        const ShoutNow state{int(role.number(5)), channel, me_, seats, now, led_since_, goal_->until_ms, said_, last_shout_, heard(now)};
        if (!may_shout(state, std::uint64_t(config_->integer("party_shout_again_ms")))) return false;
        // Làm tròn tới phút gần nhất: giờ máy chủ trong gói nhịp tim lệch vài phần giây.
        const int leave = goal_->leave_server_ms > 0 ? int((goal_->leave_server_ms + 30000) / 60000 % (24 * 60)) : -1;
        const auto text = shout_text({goal_->title, goal_->min_level, goal_->max_level, seats, goal_->map, goal_->at, leave,
                                      int((goal_->until_ms - now + 30000) / 60000)});
        const auto packet = text.empty() ? std::nullopt
                                         : ktmcore::session::Outgoing{io.schema, me_, true}.chat(role.text(2), "", text, int(channel));
        if (!packet || !io.send) return false;
        ++said_;   // cả khi không gửi được: mỗi chuyến tối đa hai câu
        last_shout_ = now;
        if (!io.send(packet->command, packet->body)) return false;
        sent_at_ = now;
        sent_title_ = goal_->title;
        note_ = shout_note(seats, now);
        std::cout << "squad=SHOUT role=" << me_ << " title=" << goal_->title << " channel=" << int(channel) << " seats=" << seats << " count=" << said_
                  << " text=" << text << "\n" << std::flush;
        return true;
    }

    TickResult join_or_create(GameIo& io, const ktmcore::session::World& world, const contracts::MapInfo& map, std::int64_t me) {
        const auto& peers = world.character.peers;
        const auto now = io.now_ms;
        const bool rao = shouting();
        led_since_ = 0;
        note_.clear();
        if (!arrived_at_) arrived_at_ = std::max<std::uint64_t>(now, 1);
        const auto sizes = team_sizes(peers);
        for (const auto& [id, n] : sizes) if (n >= kMaxSize) full_seen_[id] = now;
        const auto size_of = [&](std::int64_t team) { const auto it = sizes.find(team); return it == sizes.end() ? std::size_t(1) : it->second; };
        // Lời mời mới nhất trước. Có rao thì lời mời vào đội chỉ còn chỗ chừa được giữ lại tới gần giờ đi: server không đặt hạn cho lời mời.
        for (auto i = invites_.size(); map.team.join && i-- > 0;) {
            const auto invite = invites_[i];
            const auto drop = [&] { invites_.erase(invites_.begin() + std::ptrdiff_t(i)); };
            const auto it = peers.find(invite.sender);
            if (it == peers.end() || !it->second) { if (!rao) drop(); continue; }   // có rao: có thể thấy lại
            const auto& p = *it->second;
            const auto* friend_ = wanted(peers);   // only: đội trưởng của đội người đó mời cũng được
            if ((!fits(&p) && !(friend_ && friend_->number(34) == invite.team)) || (rao && !alone(p) && p.number(34) != invite.team)) { drop(); continue; }   // lệch cấp, hoặc đã sang đội khác
            if (rao && !seat_open(invite.team, size_of(invite.team), now)) continue;
            drop();
            asked_team_ = invite.team;
            return send(io, 50018, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::accept, invite.sender, invite.team),
                        "accept", invite.sender, invite.team, "ACCEPT");
        }
        if (goal_->only) return beside(io, peers, map, sizes);
        // Đội còn chỗ đang thấy: chờ được mời trước, kể cả khi mình có ID nhỏ nhất (KiemTheMobile#318).
        bool room = false, leader_seen = false;
        std::int64_t held = 0;                 // đội chỉ còn chỗ chừa
        std::vector<std::int64_t> others;      // người hợp chưa có đội
        bool smaller = false;
        for (const auto& [id, p] : peers) {
            if (!fits(p.get())) continue;
            if (alone(*p)) { others.push_back(id); smaller = smaller || id < me; continue; }
            if (!leads(id, *p)) continue;
            leader_seen = true;
            const auto size = size_of(p->number(34));
            const bool takes = seat_open(p->number(34), size, now);
            room = room || takes;
            if (!takes && size < kMaxSize) held = p->number(34);
            if (takes || !rao) smaller = smaller || id < me;   // vừa nhường người đó, hoặc sắp được mời
        }
        // Kể cả khi có đội khác còn rộng: đội đó do người không tới lượt chờ lập, và sẽ không mời mình (lead).
        if (held && waits_for_seat(me, others, kept())) {
            waiting_since_ = open_team_since_ = 0;   // tới phần cuối giờ gom mới bắt đầu đếm
            const int size = int(size_of(held));
            if (held_team_ != held || held_size_ != size) {
                held_team_ = held;
                held_size_ = size;
                std::cout << "squad=HOLD role=" << me << " team=" << held << " size=" << size << "\n" << std::flush;
            }
            return wait("chừa chỗ cho người tới sau, gần giờ đi còn trống thì vào");
        }
        const bool called = rao && !leader_seen && heard(now);   // nghe rao mà chưa thấy đội đó
        const bool expects = room || held || called;
        if (expects && !open_team_since_) open_team_since_ = std::max<std::uint64_t>(now, 1);
        if (others.empty() && !(rao && at_meeting(world.character.role))) return wait("chưa thấy ai hợp ở chỗ hẹn");
        if (others.empty() && now - arrived_at_ < kShoutTurnMs) return wait("vừa tới chỗ hẹn, xem có ai không");
        if (!waiting_since_) waiting_since_ = now;
        // Có người ID nhỏ hơn thì chờ họ mời; quá social_retry_ms thì tự lập, vì đó có thể chỉ là người qua đường. Người nhờ giúp (radius) lập ngay:
        // người tới là tới với mình.
        if (!goal_->radius && smaller && now - waiting_since_ < retry_ms()) return wait("chờ người có ID nhỏ hơn mời");
        if (!goal_->radius && expects && now - open_team_since_ < retry_ms()) return wait(called ? "nghe đội khác rao ở đây, chờ họ mời" : "chờ đội còn chỗ mời");
        if (!map.team.create || !due("create", 0, now)) return idle("");
        asked_create_ = true;
        return send(io, 50017, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::create, 0, -1), "create", 0, -1, "CREATE");
    }
    // SquadGoal::only: họ ở đội khác thì xin vào đội đó, họ một mình thì chờ họ mời một lúc rồi tự lập đội mời họ.
    template<class Peers> TickResult beside(GameIo& io, const Peers& peers, const contracts::MapInfo& map, const std::map<std::int64_t, std::size_t>& sizes) {
        const auto now = io.now_ms;
        const auto* p = wanted(peers);
        if (!p) { waiting_since_ = 0; return idle("chưa thấy người cần vào đội cùng"); }
        if (!alone(*p)) {
            waiting_since_ = 0;
            if (sizes.at(p->number(34)) >= kMaxSize) return idle("đội của họ đã đủ người");
            if (!map.team.join || !due("ask", goal_->only, now)) return idle("chờ họ nhận vào đội");
            asked_team_ = p->number(34);
            return send(io, 50027, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::request, goal_->only, 0), "ask", goal_->only, asked_team_, "REQUEST");
        }
        if (!waiting_since_) waiting_since_ = std::max<std::uint64_t>(now, 1);
        if (now - waiting_since_ < kOnlyAloneMs) return idle("chờ họ mời vào đội");
        if (!map.team.create || !due("create", 0, now)) return idle("");
        asked_create_ = true;
        return send(io, 50017, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::create, 0, -1), "create", 0, -1, "CREATE");
    }
    TickResult lead(GameIo& io, const ktmcore::session::World& world, const contracts::MapInfo& map, std::int64_t me) {
        const auto& team = world.team;
        if (team.leader() != me) { led_since_ = 0; note_.clear(); return idle(""); }
        const auto& peers = world.character.peers;
        const auto now = io.now_ms;
        const bool rao = shouting();
        const auto sizes = team_sizes(peers);
        // Hai đội trưởng chờ nhau: người ID lớn nhường, mỗi người chỉ nhường một lần nên không nhường qua nhường lại.
        if (goal_->only) {   // mình lập đội xong thì họ lại vào đội khác: bỏ đội trống, sang đó
            const auto* p = wanted(peers);
            if (p && !alone(*p) && p->number(34) != team.id() && team.members().size() <= 1 && map.team.leave && due("leave", 0, now)) return quit(io, map, "YIELD");
        } else if (!goal_->radius && team.members().size() <= 1 && map.team.leave && due("leave", 0, now))
            for (const auto& [id, p] : peers)
                if (id < me && fits(p.get()) && leads(id, *p) && (!rao || seat_open(p->number(34), sizes.at(p->number(34)), now)) && yielded_.insert(id).second) {
                    waiting_since_ = now;
                    return quit(io, map, "YIELD");
                }
        const auto size = std::max<std::size_t>(team.members().size(), 1);
        if (approves()) {
            if (!led_since_) led_since_ = std::max<std::uint64_t>(now, 1);
            if (rao && shout(io, world.character.role, size)) return TickResult::working;
        }
        if (!map.team.invite || size >= kMaxSize) return idle("");
        std::vector<std::int64_t> others;
        for (const auto& [id, p] : peers) if (fits(p.get()) && alone(*p) && !team.members().contains(id)) others.push_back(id);
        // Người đang đứng chờ chỗ chừa của đội khác thì để họ chờ: kéo về đây là hai đội cùng thiếu người.
        const bool held = rao && std::any_of(peers.begin(), peers.end(), [&](const auto& x) {
            if (!fits(x.second.get()) || !leads(x.first, *x.second) || x.second->number(34) == team.id()) return false;
            const auto n = sizes.at(x.second->number(34));
            return n < kMaxSize && !seat_for_me(n, now);
        });
        // Đội chỉ có 6 chỗ: cấp cao trước, cùng cấp thì ID nhỏ trước (peers xếp theo ID). Có rao thì người chưa được mời lần nào trước hết.
        std::int64_t best = 0;
        const auto before = [&](std::int64_t a, std::int64_t b) {
            if (rao && invited_.contains(a) != invited_.contains(b)) return !invited_.contains(a);
            const auto x = peers.at(a)->number(5), y = peers.at(b)->number(5);
            return x != y ? x > y : a < b;
        };
        for (const auto id : others) {
            if (!due("invite", id, now)) continue;
            if (held && waits_for_seat(id, others, kept())) continue;   // others có cả id, nhưng hàm chỉ đếm người ID nhỏ hơn
            if (!best || before(id, best)) best = id;
        }
        if (best) {
            hold("invite", best, now);
            invited_.insert(best);
            return send(io, 50016, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::invite, best, team.id()), "invite", best,
                        team.id(), "INVITE");
        }
        return idle("");
    }
    // Số người đang thấy của từng đội.
    template<class Peers> [[nodiscard]] static std::map<std::int64_t, std::size_t> team_sizes(const Peers& peers) {
        std::map<std::int64_t, std::size_t> out;
        for (const auto& [id, p] : peers) if (p && !alone(*p)) ++out[p->number(34)];
        return out;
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
    // Rao tìm tổ đội, của chuyến đang gom (restart).
    std::uint64_t arrived_at_ = 0, led_since_ = 0;   // tới chỗ hẹn; thành đội trưởng
    std::int64_t held_team_ = 0, held_size_ = 0;   // dòng HOLD gần nhất
    std::set<std::int64_t> invited_;
    std::string waited_for_;                       // dòng WAIT gần nhất
    // Giữ qua các chuyến.
    std::pair<std::string, std::uint64_t> said_for_;   // said_, last_shout_ là của chuyến này
    int said_ = 0;
    std::uint64_t last_shout_ = 0;
    std::vector<Heard> heard_;
    std::vector<std::int64_t> applicants_;         // đơn xin vào đội chưa trả lời
    std::set<std::int64_t> asked_for_;             // người xin đã được nhờ nhường chỗ trong chuyến này
    std::map<std::int64_t, std::uint64_t> full_seen_;   // đội của người khác, lần cuối thấy đầy
    std::int64_t seat_for_ = 0, seat_leader_ = 0;  // đội trưởng: đang nhờ nhường cho ai; thành viên: ai nhờ
    std::uint64_t seat_asked_at_ = 0, seat_heard_at_ = 0;
    bool seating_ = false, seat_opened_ = false;   // còn đơn phải lo; đã có người rời từ lúc nghe
    bool giving_ = false, gave_ = false;           // đang rời để nhường; đã nhường trong chuyến này
    bool under_way_ = false;
    std::string tell_;                             // tên người xin cần nhắn sau khi đội trưởng tự nhường
    std::uint64_t own_world_at_ = 0, sent_at_ = 0; // nghe lại câu thế giới của mình; câu rao đang chờ nghe lại
    std::string sent_title_, note_;                // note_: đã rao lúc nào, còn mấy chỗ
    std::string reason_;
};
} // namespace

std::unique_ptr<Squad> make_squad(std::shared_ptr<const ktmbot::contracts::GameData> data) {
    return std::make_unique<LiveSquad>(std::move(data));
}
} // namespace ktmbot::gameplay::social
