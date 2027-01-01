// make_help: hoạt động đi giúp người nhờ qua chat (KiemTheMobile#468, AGENTS.md mục "Đi giúp người khác"). Hai đoạn: nghe (listen), lúc đó bot vẫn farm vì bộ
// não cho lượt xen giữa; rồi một chuyến (Trip): đi tới, vào đội, đánh quái quanh người nhờ, rời đội. Chat ở HelpDesk, gói đội ở Squad, đánh ở Hunter.
#include "contract/help.hpp"
#include "../../../libs/gametypes/src/contract/activity.hpp"
#include "server_trip.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <iostream>
#include <map>
#include <sstream>
#include <tuple>
#include <utility>

namespace ktmbot::gameplay::activities {
HelpVerdict help_verdict(const HelpSelf& self, const HelpCall& call, const HelpGround& ground, const std::vector<HelpPast>& past) {
    if (!self.rested) return HelpVerdict::busy;
    const auto within = [&](const HelpPast& p, std::uint64_t ms) { return self.now < p.at + ms; };
    int his = 0, all = 0;
    for (const auto& p : past) {
        if (p.who == call.who && p.hurt && within(p, kHelpGrudgeMs)) return HelpVerdict::grudge;
        if (!within(p, kHelpHourMs)) continue;
        ++all;
        his += p.who == call.who;
    }
    if (his >= self.per_person || all >= kHelpPerHour) return HelpVerdict::often;
    if (!call.at) return HelpVerdict::ask_place;
    if (!ground.known || ground.copy_scene || !ground.team || !ground.hops || ground.map_level > self.level) return HelpVerdict::bad_map;
    if (*ground.hops > self.max_hops) return HelpVerdict::far;
    if (std::max(ground.strongest, call.level) > self.level + self.margin) return HelpVerdict::too_strong;
    return HelpVerdict::go;
}

std::optional<std::int64_t> help_target(const std::vector<HelpSight>& seen, contracts::Point asker, int max_level, std::uint64_t idle_ms) {
    const auto far = [&](const HelpSight& s) { return std::hypot(double(s.at.x) - asker.x, double(s.at.y) - asker.y); };
    const HelpSight *hurt = nullptr, *any = nullptr;
    const auto keep = [&](const HelpSight*& best, const HelpSight& s) {
        if (!best || s.hp_max > best->hp_max || (s.hp_max == best->hp_max && far(s) < far(*best))) best = &s;
    };
    for (const auto& s : seen) {
        if (s.hp <= 0 || s.level > max_level || far(s) > kHelpReach) continue;
        keep(any, s);
        if (s.hp < s.hp_max) keep(hurt, s);
    }
    const auto* pick = hurt ? hurt : idle_ms >= kHelpFirstMs ? any : nullptr;
    return pick ? std::optional(pick->actor) : std::nullopt;
}

HelpEnd help_end(const HelpTrip& t, std::uint64_t max_ms) {
    const auto passed = [&](std::uint64_t since, std::uint64_t ms) { return t.now > since + ms; };
    if (t.down) return HelpEnd::down;
    if (t.gone) return HelpEnd::gone;
    if (!t.arrived && passed(t.left, kHelpTravelMs)) return HelpEnd::slow;
    if (t.arrived && !t.joined && passed(t.arrived, kHelpJoinMs)) return HelpEnd::not_joined;
    if (t.arrived && passed(t.arrived, max_ms)) return HelpEnd::over;
    if (t.fighting) return HelpEnd::stay;
    if (t.called) return HelpEnd::called;
    if (t.off) return HelpEnd::off;
    if (t.joined && passed(t.fought, kHelpQuietMs)) return HelpEnd::done;
    return HelpEnd::stay;
}

namespace {
constexpr int kTeamChannel = 4;                 // ChatChannel.Team
constexpr std::uint64_t kStuckMs = 30000;       // một con không mất máu suốt chừng này thì bỏ qua
constexpr std::uint64_t kSkipMs = 60000;
constexpr std::uint64_t kGoneMs = 6000;         // vị trí đồng đội server gửi 5 giây một lần
constexpr std::uint64_t kRouteMs = 10000;       // giữ kết quả tìm đường
constexpr int kNoWay = 3;                       // Mover từ chối chừng này lần liền thì thôi
constexpr const char* kFarewell = "Mình đi nhé, cần thì gọi lại.";

const char* name_of(HelpVerdict v) {
    static constexpr const char* names[] = {"go", "ask-place", "busy", "often", "grudge", "bad-map", "far", "too-strong"};
    return names[int(v)];
}
const char* name_of(HelpEnd e) {
    static constexpr const char* names[] = {"stay", "down", "gone", "slow", "not-joined", "done", "over", "called", "off"};
    return names[int(e)];
}

class Help final : public Activity {
    struct Target { std::int64_t actor = 0; int code = 0; std::int64_t low = 0, hp_max = 0; std::uint64_t low_at = 0; };
    struct Trip {
        HelpCall call;
        HelpTrip t;
        std::int64_t asker = 0;                       // mã nhân vật, biết từ lúc thấy họ
        std::uint64_t idle_since = 0, away_since = 0; // lần cuối thấy có con bị đánh; từ lúc nào họ ở map khác
        std::optional<Target> target;
        std::map<std::int64_t, std::uint64_t> skip;   // con không đánh được -> tới lúc nào
        std::map<int, std::uint64_t> skip_code;
        int kills = 0, refused = 0;
        bool promoted = false;
    };
    struct Route { std::optional<int> hops; std::uint64_t until = 0; };

    const std::string id_{contracts::help_activity.id};
    std::shared_ptr<const contracts::GameData> data_;
    HelpPorts ports_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    ServerTrip clock_{"help"};                        // chỉ dùng giờ máy chủ
    PowerState power_;
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false;
    std::string reason_, note_;
    std::optional<Trip> trip_;
    std::string promised_;                            // đã nhận lời mà chưa biết chỗ
    std::uint64_t promised_until_ = 0;
    std::map<std::string, std::uint64_t> closed_;     // lời không trả lời được -> heard_ms của nó
    std::vector<HelpPast> past_;                      // at theo giờ máy chủ
    mutable std::map<std::string, std::pair<std::uint64_t, HelpVerdict>> told_;   // dòng CALL gần nhất của từng người
    mutable std::map<std::tuple<int, int, int>, Route> routes_;
    mutable std::map<int, int> strongest_;

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    static std::int64_t role(const GameIo& io, int tag) { return ServerTrip::role(io, tag); }
    static int here(const GameIo& io) { return ServerTrip::here(io); }
    static contracts::Point position(const GameIo& io) { return ServerTrip::position(io); }
    static float apart(contracts::Point a, contracts::Point b) { return ServerTrip::apart(a, b); }

    // ----- Có đi không -----
    [[nodiscard]] HelpSelf self(const GameIo& io) const {
        HelpSelf out;
        const auto server = clock_.server_ms(io.now_ms);
        // active_: bộ não nói bot chỉ đang farm hoặc đứng không, không hẹn ai.
        out.rested = active_ && role(io, 16) > 0 && io.view.server_state->team.id() < 0 && !power_.lacking && server > 0 && config_->choice("party_mode") == "off";
        out.level = int(role(io, 5));
        out.margin = int(config_->integer("route_danger_margin"));
        out.max_hops = int(config_->integer("help_max_hops"));
        out.per_person = int(config_->integer("help_per_person_hour"));
        out.now = std::uint64_t(server);
        return out;
    }
    [[nodiscard]] HelpGround ground(const GameIo& io, const HelpCall& call) const {
        HelpGround out;
        const auto* map = call.at && data_ ? data_->map(call.at->map) : nullptr;
        if (!map) return out;
        out.known = true;
        out.copy_scene = map->copy_scene;
        out.team = map->team.join && map->team.create && map->team.invite;
        out.map_level = map->level;
        if (const auto it = strongest_.find(map->id); it != strongest_.end()) out.strongest = it->second;
        else {
            for (const auto& s : data_->map_spawns(map->id)) if (s.ordinary) out.strongest = std::max(out.strongest, s.level);
            strongest_[map->id] = out.strongest;
        }
        auto& route = routes_[{here(io), map->id, int(role(io, 5))}];
        if (io.now_ms >= route.until) route = {ports_.route ? ports_.route(io, map->id) : std::nullopt, io.now_ms + kRouteMs};
        out.hops = route.hops;
        return out;
    }
    struct Option { HelpCall call; HelpVerdict verdict = HelpVerdict::busy; int hops = -1; };
    // Lời nhờ nên trả lời bây giờ: ở gần trước, rồi lời cũ trước; chưa biết chỗ thì sau cùng. Ghi CALL mỗi khi kết luận về một người đổi.
    [[nodiscard]] std::optional<Option> best(const GameIo& io) const {
        std::optional<Option> out;
        const auto me = self(io);
        for (const auto& call : ports_.desk.calls(io)) {
            const auto land = ground(io, call);
            const auto verdict = help_verdict(me, call, land, past_);
            if (const std::pair now{call.at ? call.heard_ms : 0, verdict}; !told_.contains(call.who) || told_.at(call.who) != now) {
                if (told_.size() > 64) told_.clear();
                told_[call.who] = now;
                std::cout << "help=CALL who=" << call.who << " channel=" << call.channel << " map=" << (call.at ? call.at->map : 0) << " verdict=" << name_of(verdict) << "\n" << std::flush;
            }
            if (verdict != HelpVerdict::go && verdict != HelpVerdict::ask_place) continue;
            if (const auto it = closed_.find(call.who); it != closed_.end() && it->second == call.heard_ms) continue;
            if (!promised_.empty() && call.who != promised_) continue;
            Option x{call, verdict, verdict == HelpVerdict::go ? *land.hops : -1};
            const auto key = [](const Option& o) { return std::tuple{o.hops < 0, o.hops, o.call.heard_ms}; };
            if (!out || key(x) < key(*out)) out = std::move(x);
        }
        return out;
    }
    TickResult listen(GameIo& io) {
        if (!promised_.empty() && io.now_ms >= promised_until_) promised_.clear();
        const auto pick = best(io);
        if (!pick) { note_ = promised_.empty() ? "" : "chờ " + promised_ + " gửi vị trí"; return TickResult::idle; }
        const auto& who = pick->call.who;
        switch (ports_.desk.answer(who, pick->hops, io)) {
        case HelpDesk::Answer::waiting: note_ = "chờ tới lượt trả lời " + who; break;
        case HelpDesk::Answer::said:
            if (pick->hops < 0) { promised_ = who; promised_until_ = io.now_ms + kOpenMs; break; }
            leave_for(io, *pick);
            return TickResult::working;
        case HelpDesk::Answer::taken:
        case HelpDesk::Answer::closed: closed_[who] = pick->call.heard_ms; break;
        }
        return TickResult::idle;
    }
    static constexpr std::uint64_t kOpenMs = 90000;   // kHelpOpenMs của social/contract/help_chat.hpp (module này không include được)

    void leave_for(const GameIo& io, const Option& pick) {
        promised_.clear();
        closed_.clear();
        const auto now = clock_.server_ms(io.now_ms);
        std::erase_if(past_, [&](const HelpPast& p) { return std::uint64_t(now) >= p.at + kHelpGrudgeMs; });
        past_.push_back({pick.call.who, std::uint64_t(now), false});
        trip_.emplace();
        trip_->call = pick.call;
        trip_->t.left = trip_->t.now = io.now_ms;
        std::cout << "help=GO who=" << pick.call.who << " map=" << pick.call.at->map << " hops=" << pick.hops << "\n" << std::flush;
        reason_ = "sắp đi giúp " + pick.call.who;
    }

    // ----- Một chuyến -----
    [[nodiscard]] const ktmcore::state::Entity* asker(const GameIo& io) const {
        const auto& peers = io.view.server_state->character.peers;
        if (trip_->asker) {
            const auto it = peers.find(trip_->asker);
            return it != peers.end() ? it->second.get() : nullptr;
        }
        for (const auto& [id, p] : peers) if (p && p->text(2) == trip_->call.who) return p.get();
        return nullptr;
    }
    // Người nhờ đang đứng đâu trong map này.
    [[nodiscard]] std::optional<contracts::Point> asker_at(const GameIo& io, const SquadView& team) const {
        if (const auto* p = asker(io); p && p->number(12) == here(io)) return contracts::Point{int(p->number(13)), int(p->number(14))};
        for (const auto& m : team.members) if (trip_->asker && m.role == trip_->asker && m.map == here(io) && m.at.x >= 0) return m.at;
        return {};
    }
    TickResult travel(GameIo& io) {
        auto& trip = *trip_;
        auto& t = trip.t;
        const auto now = io.now_ms;
        t.now = now;
        t.called = !active_;
        t.off = !config_->flag("help_go");
        if (role(io, 16) <= 0) t.down = true;
        if (!trip.asker) if (const auto* p = asker(io)) for (const auto& [id, peer] : io.view.server_state->character.peers) if (peer.get() == p) trip.asker = id;
        const auto team = ports_.squad.view(io);
        const auto mate = std::find_if(team.members.begin(), team.members.end(), [&](const auto& m) { return trip.asker && m.role == trip.asker; });
        const bool together = team.in_team && mate != team.members.end();
        if (t.joined) {
            if (!together) t.gone = true;
            else if (mate->map > 0 && mate->map != here(io) && !asker(io)) { if (!trip.away_since) trip.away_since = now; if (now >= trip.away_since + kGoneMs) t.gone = true; }
            else trip.away_since = 0;
        }
        t.fighting = hunting_ && sighted(io);
        if (t.fighting) t.fought = now;
        if (const auto end = help_end(t, ms("help_max_ms")); end != HelpEnd::stay) return finish(io, name_of(end));
        if (!t.arrived) return approach(io);
        if (!t.joined && together) {
            t.joined = t.fought = trip.idle_since = now;
            std::cout << "help=JOIN who=" << trip.call.who << " team=" << io.view.server_state->team.id() << "\n" << std::flush;
        }
        if (!t.joined) return join(io, team);
        // Mình phải lập đội giúp họ thì trả quyền đội trưởng, để họ tự nhận thêm người.
        if (team.leader && !trip.promoted) trip.promoted = ports_.squad.promote(trip.asker);
        if (!ports_.hunter.status().busy && !moving_ && ports_.squad.tick(io) == TickResult::working) return TickResult::working;
        return fight(io, team);
    }
    TickResult approach(GameIo& io) {
        auto& trip = *trip_;
        const auto& to = *trip.call.at;
        reason_ = "đang tới giúp " + trip.call.who + " ở map " + std::to_string(to.map);
        const auto seen = asker_at(io, {});
        const bool near = here(io) == to.map && (apart(position(io), to.at) <= tolerance() || (seen && apart(position(io), *seen) <= float(config_->integer("follow_distance"))));
        if (near) {
            if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || r == TickResult::failed) return r; }
            trip.t.arrived = io.now_ms;
            std::cout << "help=ARRIVE who=" << trip.call.who << " seen=" << int(seen.has_value()) << "\n" << std::flush;
            return TickResult::working;
        }
        return go(io, {to.map, to.at, 0, "help " + trip.call.who});
    }
    TickResult join(GameIo& io, const SquadView& team) {
        auto& trip = *trip_;
        reason_ = "đã tới, chờ vào đội của " + trip.call.who;
        if (const auto at = asker_at(io, team); at && apart(position(io), *at) > float(config_->integer("follow_distance"))) return follow(io, *at);
        if (moving_) { ports_.mover.cancel(); return drive_mover(io); }
        if (!trip.asker) { reason_ = "đã tới, chưa thấy " + trip.call.who; return TickResult::idle; }
        SquadGoal goal;
        goal.map = here(io);
        goal.at = position(io);
        goal.min_level = 1;
        goal.max_level = 1000;
        goal.until_ms = trip.t.arrived + kHelpJoinMs;
        goal.why = "help " + trip.call.who;
        goal.only = trip.asker;
        if (!ports_.squad.gather(goal)) return finish(io, "no-squad");
        return ports_.squad.tick(io);
    }
    [[nodiscard]] bool sighted(const GameIo& io) const {
        if (!trip_->target) return false;
        const auto& mobs = io.view.server_state->population.monsters;
        const auto it = mobs.find(trip_->target->actor);
        return it != mobs.end() && it->second && it->second->number(9) > 0;
    }
    TickResult fight(GameIo& io, const SquadView& team) {
        auto& trip = *trip_;
        const auto now = io.now_ms;
        if (trip.target && !sighted(io)) {   // con đang đánh biến mất là đã chết: mình luôn đứng trong tầm nhìn của nó
            if (trip.target->low < trip.target->hp_max) ++trip.kills;
            trip.target.reset();
            trip.idle_since = now;
        }
        const auto at = asker_at(io, team);
        if (!at) { reason_ = "chờ thấy lại " + trip.call.who; return stand(io); }
        const int top = int(role(io, 5) + config_->integer("route_danger_margin"));
        std::vector<HelpSight> seen;
        std::map<std::int64_t, int> codes;
        for (const auto& [id, mob] : io.view.server_state->population.monsters) {
            if (!mob || mob->number(9) <= 0 || mob->number(12) == -1 || mob->number(12) == role(io, 51)) continue;   // thẻ 12: phe, -1 không đánh được
            const int code = int(mob->number(11));
            if (const auto it = trip.skip.find(id); it != trip.skip.end() && now < it->second) continue;
            if (const auto it = trip.skip_code.find(code); it != trip.skip_code.end() && now < it->second) continue;
            seen.push_back({id, int(mob->number(5)), {int(mob->number(6)), int(mob->number(7))}, mob->number(9), std::max(mob->number(10), mob->number(9))});
            codes[id] = code;
        }
        const auto reachable = [&](const HelpSight& s) { return s.level <= top && apart(s.at, *at) <= float(kHelpReach); };
        if (std::any_of(seen.begin(), seen.end(), [&](const HelpSight& s) { return s.hp < s.hp_max && reachable(s); })) trip.idle_since = now;
        const auto find = [&](std::int64_t id) { return std::find_if(seen.begin(), seen.end(), [&](const HelpSight& s) { return s.actor == id; }); };
        auto pick = help_target(seen, *at, top, now - trip.idle_since);
        // Đang đánh dở thì giữ, trừ khi người nhờ đánh một con to hơn.
        if (trip.target)
            if (const auto mine = find(trip.target->actor); mine != seen.end() && reachable(*mine))
                if (!pick || find(*pick)->hp_max <= mine->hp_max) pick = mine->actor;
        if (!pick) {
            trip.target.reset();
            if (apart(position(io), *at) > float(config_->integer("follow_distance"))) { reason_ = "đi theo " + trip.call.who; if (hunting_) return stand(io); return follow(io, *at); }
            reason_ = "đang ở cạnh " + trip.call.who + ", chờ quái";
            return stand(io);
        }
        const auto& foe = *find(*pick);
        if (!trip.target || trip.target->actor != foe.actor) {
            trip.target = Target{foe.actor, codes.at(foe.actor), foe.hp, foe.hp_max, now};
            std::cout << "help=FIGHT monster=" << trip.target->code << " actor=" << foe.actor << " hp=" << foe.hp << "\n" << std::flush;
        }
        auto& target = *trip.target;
        if (foe.hp < target.low) { target.low = foe.hp; target.low_at = now; }
        if (now >= target.low_at + kStuckMs) { trip.skip[foe.actor] = now + kSkipMs; trip.target.reset(); return stand(io); }
        reason_ = "đang giúp " + trip.call.who + " đánh quái " + std::to_string(target.code);
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || r == TickResult::failed) return r; }
        HuntGoal goal{here(io), target.code, 0, 0, 0, "help", true};
        goal.actor = target.actor;
        goal.party = int(std::max<std::size_t>(team.members.size(), 1));
        if (!ports_.hunter.hunt(goal)) {
            if (ports_.hunter.status().busy) return hunting_ ? drive_hunter(io) : TickResult::idle;
            std::cout << "help=SKIP monster=" << target.code << " reason=" << ports_.hunter.status().reason << "\n" << std::flush;
            trip.skip_code[target.code] = now + kSkipMs;
            trip.target.reset();
            return stand(io);
        }
        hunting_ = true;
        return drive_hunter(io);
    }
    TickResult finish(GameIo& io, const std::string& why) {
        auto& trip = *trip_;
        if (trip.t.down) past_.back().hurt = true;
        if (trip.t.joined && ports_.squad.view(io).in_team && io.send && io.budget.can_dispatch(io.view))
            if (const auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.chat(io.view.server_state->character.role.text(2), "", kFarewell, kTeamChannel))
                (void)io.send(packet->command, packet->body);
        ports_.squad.leave();
        end(why, io.now_ms);
        return stand(io) == TickResult::failed ? TickResult::failed : TickResult::working;
    }
    void end(const std::string& why, std::uint64_t now) {
        const auto& t = trip_->t;
        std::cout << "help=END who=" << trip_->call.who << " reason=" << why << " minutes=" << (now - t.left) / 60000 << " kills=" << trip_->kills << "\n" << std::flush;
        reason_ = "vừa giúp " + trip_->call.who + " xong";
        trip_.reset();
    }

    // ----- Mover, Hunter -----
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "help=FAIL reason=" << why << "\n" << std::flush; }
    TickResult drive_hunter(GameIo& io) {
        if (ports_.hunter.tick(io) == TickResult::failed) { fail("hunt: " + ports_.hunter.status().reason); return TickResult::failed; }
        return TickResult::working;
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) { fail("movement: " + ports_.mover.status().reason); return TickResult::failed; }
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    TickResult go(GameIo& io, const MoveGoal& to) {
        if (!ports_.mover.go(to)) {
            if (moving_) return drive_mover(io);      // đang qua cổng: đợi
            if (ports_.mover.status().busy) return TickResult::idle;
            if (++trip_->refused >= kNoWay) return finish(io, "no-way");
            return TickResult::idle;
        }
        trip_->refused = 0;
        moving_ = true;
        return drive_mover(io);
    }
    TickResult follow(GameIo& io, contracts::Point at) {
        const int near = int(config_->integer("follow_distance")) / 2;
        return go(io, {here(io), at, near, "help follow"});
    }
    // Thôi đánh, thôi đi. Đòn, chặng còn chờ server thì nuôi tiếp tới khi đóng xong.
    TickResult stand(GameIo& io) {
        if (hunting_) {
            ports_.hunter.stop();
            hunting_ = ports_.hunter.status().busy;
            if (hunting_) return drive_hunter(io);
        }
        if (moving_) { ports_.mover.cancel(); return drive_mover(io); }
        return TickResult::idle;
    }

public:
    Help(std::shared_ptr<const contracts::GameData> data, HelpPorts ports) : data_(std::move(data)), ports_(std::move(ports)) {}
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); routes_.clear(); }
    void set_power(const PowerState& power) override { power_ = power; }
    void set_active(bool active) override { active_ = active; }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!trip_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};   // để Sống sót ăn và uống như lúc làm nhiệm vụ
    }
    [[nodiscard]] bool ready(const GameIo& io) const override {
        if (failed_ || !config_ || !io.view.server_state) return false;
        return trip_ || (config_->flag("help_go") && best(io));
    }
    [[nodiscard]] bool unfinished(const GameIo&) const override { return !failed_ && trip_.has_value(); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (trip_ || moving_ || hunting_ || ports_.squad.status().busy), trip_ || note_.empty() ? reason_ : note_};
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) { fail("chưa nhận config hành vi (set_behavior_config)"); return TickResult::failed; }
        if (!io.view.server_state) return TickResult::idle;
        if (trip_) return travel(io);
        if (const auto r = stand(io); r != TickResult::idle) return r;
        if (ports_.squad.status().busy) { (void)ports_.squad.tick(io); return TickResult::working; }
        if (!active_ || !config_->flag("help_go")) { promised_.clear(); note_.clear(); return TickResult::idle; }
        return listen(io);
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!io.view.server_state) return;
        if (frame.command == 23) (void)clock_.observe(frame, ev, io, [](int) { return false; });
        // Lúc ngã hoạt động không được tick, về thành rồi thì máu đã đầy lại.
        if (trip_ && role(io, 16) <= 0) trip_->t.down = true;
    }
    void interrupted(const contracts::FinishIntent&) override {
        if (trip_) end("disconnected", trip_->t.now);
        promised_.clear();
        moving_ = hunting_ = false;
    }

    // Những lần đã giúp: số phiên bản, số lần, rồi từng lần "giờ ngã độ-dài:tên".
    [[nodiscard]] std::string memory() const override {
        if (past_.empty()) return {};
        std::ostringstream out;
        out << 1 << ' ' << past_.size();
        for (const auto& p : past_) out << ' ' << p.at << ' ' << p.hurt << ' ' << p.who.size() << ':' << p.who;
        out << " .";
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0;
        std::size_t n = 0;
        if (!(in >> version >> n) || version != 1 || n > 4096) return false;
        std::vector<HelpPast> past(n);
        for (auto& p : past) {
            std::size_t size = 0;
            char colon = 0;
            if (!(in >> p.at >> p.hurt >> size) || !in.get(colon) || colon != ':' || size > 256) return false;
            p.who.assign(size, '\0');
            if (!in.read(p.who.data(), std::streamsize(size))) return false;
        }
        std::string dot, more;
        if (!(in >> dot) || dot != "." || in >> more) return false;
        past_ = std::move(past);
        std::cout << "help=RECALL trips=" << past_.size() << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_help(std::shared_ptr<const ktmbot::contracts::GameData> data, HelpPorts ports) {
    return std::make_unique<Help>(std::move(data), std::move(ports));
}
} // namespace ktmbot::gameplay::activities
