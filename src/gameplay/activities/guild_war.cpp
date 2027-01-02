// make_guild_war: hoạt động Tranh đoạt lãnh thổ (KiemTheMobile#398, AGENTS.md mục cùng tên). Ngoài trận: tuyên chiến (declare), đi tới đất của bang (travel),
// nhận thưởng (collect). Trong trận: war(), việc đánh giao hết cho Duelist bằng phép ngắn hạn giao lại mỗi nhịp; ở đây không gửi chiêu nào.
#include "contract/guild_war.hpp"
#include "mail_box.hpp"
#include "map_order.hpp"
#include "server_trip.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
#include <sstream>

namespace ktmbot::gameplay::activities {
namespace {
using ktmcore::serialization::List;
using ktmcore::serialization::Object;
using P = GuildWarPhase;
constexpr std::uint64_t kPillarsMs = 5500;       // server trả lời 50150 cách nhau ít nhất 5 giây
constexpr std::uint64_t kOwnersMs = 60000;       // chưa biết đất của bang: hỏi lại 50123 cách nhau chừng này
constexpr std::uint64_t kOutsiderMs = 35000;     // server nhắc lại chế độ chiến trường mỗi 30 giây
constexpr std::uint64_t kRetryMs = 10000;
constexpr int kTries = 3;
constexpr float kStandRange = 50;                // NPC chỉ nghe trong tầm 100
constexpr float kPillarFoot = 200;               // đứng trong tầm này của trụ mình thì được điểm
constexpr int kLeash = 600;
constexpr int kSystemChannel = 1, kGuildChannel = 2;

template<class T> const T* get(const Object& row, int key) {
    for (const auto& [tag, value] : row) if (tag == key) return std::get_if<T>(&value.data);
    return nullptr;
}
std::int64_t number(const Object& row, int key) { const auto* n = get<std::int64_t>(row, key); return n ? *n : 0; }
std::string words(const Object& row, int key) { const auto* s = get<std::string>(row, key); return s ? *s : std::string{}; }
bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

class GuildWar final : public Activity {
    // Một trận: những gì cần nhớ qua lần khởi động lại.
    struct Session {
        std::int64_t opened = 0;                 // lúc mở tuyên chiến; 0 là chưa gặp trận nào
        int land = 0;
        bool near = false, entered = false, awarded = false, won = false, closed = false;   // near: đất liền kề, không phải tuyên chiến
        int downs = 0;
    };
    const std::string id_ = "guild_war";
    GuildWarPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<contracts::GuildWarDef> def_;
    ServerTrip trip_{"guild_war"};
    bool active_ = false, failed_ = false, moving_ = false, dueling_ = false, down_ = false;
    std::string reason_ = "chờ giờ máy chủ", skipped_;
    std::string quit_, refusal_;                 // thôi trận này; bang chủ thôi tuyên chiến
    std::uint64_t next_ = 0, reviewed_at_ = 0;
    // ----- Trận này -----
    Session now_;
    std::set<int> lost_;                         // đất đã tuyên chiến mà không chiếm được
    std::set<int> owned_, held_;                 // đất của bang mình; đất bang khác đang giữ
    std::string own_name_;
    std::uint64_t asked_at_ = 0, ask_at_ = 0, pillars_at_ = 0, outside_since_ = 0;
    bool owners_known_ = false;
    std::vector<GuildWarPillar> pillars_;
    std::optional<GuildWarTarget> target_;
    int tries_ = 0, award_tries_ = 0, lost_ways_ = 0, pick_ = 0, rivals_ = 0;
    std::vector<int> order_;                     // đất bot này tới được, theo thứ tự trong file

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    static std::int64_t role(const GameIo& io, int tag) { return ServerTrip::role(io, tag); }
    [[nodiscard]] bool enabled() const { return config_ && config_->flag("activity_guild_war"); }
    [[nodiscard]] P phase(std::uint64_t now) const {
        const auto server = trip_.server_ms(now);
        return def_ && server && now_.opened ? guild_war_phase(*def_, now_.opened, server) : P::none;
    }
    static bool fights(P p) { return p == P::fight || p == P::last; }
    [[nodiscard]] const contracts::GuildWarLand* find(int map) const {
        for (const auto& land : def_->lands) if (land.map == map) return &land;
        return nullptr;
    }
    static bool master(const GameIo& io) { return role(io, 38) == kGuildMaster; }
    // Ngã thêm một lần nữa là Sống sót bắt nghỉ (revive_per_hour): thôi đánh để còn đi nhận thưởng.
    [[nodiscard]] bool worn() const { return now_.downs >= std::max<std::int64_t>(config_->integer("revive_per_hour") - 1, 1); }
    [[nodiscard]] bool fighting(const GameIo& io) const {
        if (failed_ || !enabled() || !io.view.server_state || !quit_.empty() || !fights(phase(io.now_ms)) || worn()) return false;
        const auto* land = def_ ? find(now_.land) : nullptr;
        return land && ServerTrip::here(io) == land->fight_map && role(io, 6) > 0;
    }
    [[nodiscard]] bool owners_ready(std::uint64_t now) const { return owners_known_ || (asked_at_ && now >= asked_at_ + ms("reply_ms")); }
    [[nodiscard]] bool declares(const GameIo& io, P p) const { return master(io) && (p == P::soon || p == P::declare) && !now_.land && refusal_.empty(); }
    [[nodiscard]] bool ask_due(const GameIo& io, P p) const {
        if (now_.land || io.now_ms < ask_at_) return false;
        return declares(io, p) ? !owners_ready(io.now_ms) : p == P::declare || fights(p);
    }
    // Vì sao chưa có việc; rỗng là có việc ở pha này.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!enabled()) return "đang tắt";
        if (!def_) return "config server không có Tranh đoạt lãnh thổ";
        if (role(io, 6) <= 0) return "chưa có bang hội";
        if (!trip_.server_ms(io.now_ms)) return "chờ giờ máy chủ";
        const auto p = phase(io.now_ms);
        if (p == P::none) return "chờ tới giờ tranh đoạt";
        if (p == P::award) {
            if (!now_.entered) return "trận này không tham chiến";
            if (now_.awarded) return "đã xong phần thưởng trận này";
            if (role(io, 5) < kGuildWarAwardLevel) return "chưa đủ cấp " + std::to_string(kGuildWarAwardLevel) + " để nhận thưởng";
            if (free_slots(io.receiver.world) < 1) return "túi cần trống 1 ô để nhận thưởng";
            return {};
        }
        if (!quit_.empty()) return quit_;
        if (worn()) return "ngã " + std::to_string(now_.downs) + " lần, chờ nhận thưởng";
        if (ask_due(io, p) || declares(io, p)) return {};
        if (p == P::soon) return "chờ giờ tuyên chiến";
        if (!now_.land && !refusal_.empty()) return refusal_;
        if (!now_.land) return p == P::declare ? "chờ bang chủ tuyên chiến" : "không biết bang tuyên chiến ở đâu";
        return {};
    }

    // ----- Trận -----
    void conclude() {
        if (now_.closed || !now_.land) return;
        now_.closed = true;
        // Không chiếm được, hoặc đã tuyên chiến mà không tới được: lần sau chọn chỗ khác.
        if (!now_.near && !now_.won && (now_.entered || !quit_.empty())) lost_.insert(now_.land);
        std::cout << "guild_war=END map=" << now_.land << " won=" << now_.won << " entered=" << now_.entered << " downs=" << now_.downs << "\n" << std::flush;
    }
    void roll(std::int64_t at, const char* by) {
        conclude();
        now_ = {};
        now_.opened = at;
        quit_.clear(); refusal_.clear(); owned_.clear(); held_.clear(); own_name_.clear(); pillars_.clear(); target_.reset(); order_.clear();
        asked_at_ = ask_at_ = pillars_at_ = outside_since_ = next_ = 0;
        owners_known_ = false;
        tries_ = award_tries_ = lost_ways_ = pick_ = 0;
        std::cout << "guild_war=OPEN at=" << at << " by=" << by << "\n" << std::flush;
    }
    [[nodiscard]] std::int64_t total() const { return std::int64_t(def_->register_ms + def_->war_ms + def_->award_ms); }
    void refresh(std::uint64_t now) {
        const auto server = trip_.server_ms(now);
        if (!server || (now_.opened && server < now_.opened + total() && server >= now_.opened - kGuildWarEarlyMs)) return;
        conclude();
        // Trận kết thúc sớm (GM) thì lịch vẫn còn chỉ vào chính trận đó.
        if (const auto open = guild_war_open(*def_, server); open && (!now_.opened || std::abs(*open - now_.opened) >= total())) roll(*open, "schedule");
    }
    // Server báo pha p vừa bắt đầu.
    void heard(P p, std::uint64_t now) {
        const auto server = trip_.server_ms(now);
        if (!server) return;
        const auto at = server - (p == P::declare ? 0 : std::int64_t(def_->register_ms) + (p == P::award ? std::int64_t(def_->war_ms) : 0));
        const bool same = p == P::declare ? std::abs(at - now_.opened) < 60000 : now_.opened && server < now_.opened + total();
        if (!same) roll(at, "server");
        now_.opened = at;
        if (p == P::fight && !now_.land) ask_at_ = 0;   // tới lúc này 50123 mới có dòng "Tuyên Chiến"
    }
    void set_land(int map, const char* by) {
        if (!map || now_.land == map) return;
        now_.land = map;
        now_.near = std::string_view(by) == "near";
        quit_.clear(); pillars_.clear(); target_.reset(); outside_since_ = 0; lost_ways_ = 0;
        std::cout << "guild_war=LAND map=" << map << " by=" << by << "\n" << std::flush;
    }
    std::vector<int> reachable(const GameIo& io, const std::vector<int>& maps) const {
        const auto near = maps_by_distance(*data_, *config_, ServerTrip::here(io), int(role(io, 5)));
        std::vector<int> out;
        for (const int map : maps) if (const auto* land = find(map); land && std::find(near.begin(), near.end(), land->fight_map) != near.end()) out.push_back(map);
        return out;
    }

    // ----- Gói server -----
    void see_owners(const List& rows, const GameIo& io) {
        const auto guild = role(io, 6);
        owners_known_ = true;
        if (guild <= 0) return;
        owned_.clear();
        held_.clear();
        int declared = 0;
        for (const auto& v : rows) {
            const auto* row = std::get_if<Object>(&v.data);
            if (!row) continue;
            if (number(*row, 1) != guild) { if (number(*row, 1) > 0 && number(*row, 5) != 3) held_.insert(int(number(*row, 3))); continue; }
            const std::string mark = "Tuyên Chiến :";
            const auto name = words(*row, 2);
            if (number(*row, 5) != 3) { owned_.insert(int(number(*row, 3))); own_name_ = guild_war_plain(name); }   // 3: liền kề hoặc đang tuyên chiến
            else if (name.starts_with(mark)) { declared = int(number(*row, 3)); own_name_ = guild_war_plain(name.substr(mark.size())); }
        }
        if (now_.land || phase(io.now_ms) == P::none) return;
        if (declared && find(declared)) return set_land(declared, "board");
        const auto open = reachable(io, guild_war_neighbours(*def_, owned_, held_, now_.opened / ServerTrip::kDayMs + guild));
        if (!open.empty()) set_land(open.front(), "near");
    }
    void see_pillars(const List& rows, const GameIo& io) {
        const auto* land = find(now_.land);
        if (!land || ServerTrip::here(io) != land->fight_map) return;
        fill(*land);
        for (const auto& v : rows) {
            const auto* row = std::get_if<Object>(&v.data);
            const auto* pillar = row ? get<bool>(*row, 5) : nullptr;
            if (!pillar || !*pillar) continue;
            const contracts::Point at{int(number(*row, 2)), int(number(*row, 3))};
            const auto owner = guild_war_plain(words(*row, 1));
            for (auto& p : pillars_) {
                if (ServerTrip::apart(p.at, at) > float(kPillarFoot)) continue;
                const auto camp = seen_camp(io, *land, p.at);
                if (own_name_.empty() && camp == role(io, 6) && !owner.empty()) own_name_ = owner;   // chưa hỏi được tên bang: thấy tận mắt trụ của mình
                p.mine = camp ? *camp == role(io, 6) : !own_name_.empty() && owner == own_name_;
                break;
            }
        }
    }
    void fill(const contracts::GuildWarLand& land) {
        if (!pillars_.empty()) return;
        for (const auto& p : land.pillars) pillars_.push_back({p, false});
    }
    // Phe của trụ đang thấy ở at; nullopt: không thấy.
    static std::optional<std::int64_t> seen_camp(const GameIo& io, const contracts::GuildWarLand& land, contracts::Point at) {
        for (const auto& [id, m] : io.view.server_state->population.monsters)
            if (m && m->number(11) == land.pillar && m->number(9) > 0 && ServerTrip::apart({int(m->number(6)), int(m->number(7))}, at) <= float(kPillarFoot)) return m->number(12);
        return {};
    }

    // ----- Đi lại -----
    void fail(const std::string& why) { failed_ = true; reason_ = why; ports_.duelist.stop(); std::cout << "guild_war=FAIL reason=" << why << "\n" << std::flush; }
    TickResult drive(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) { fail("movement: " + ports_.mover.status().reason); return TickResult::failed; }
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    TickResult halt(GameIo& io) {
        if (!moving_) return TickResult::idle;
        ports_.mover.cancel();
        return drive(io);
    }
    // Ô đi được gần at nhất trong tầm near; không có thì chính at.
    [[nodiscard]] contracts::Point foot(int map, contracts::Point at, float near) const {
        const auto* m = data_->map(map);
        if (!m || m->cell <= 0 || m->walkable.size() != std::size_t(m->cols) * std::size_t(m->rows)) return at;
        const int cell = m->cell, col = at.x / cell, row = at.y / cell, span = int(near) / cell + 1;
        const auto open = [&](int x, int y) { return x >= 0 && y >= 0 && x < m->cols && y < m->rows && m->walkable[std::size_t(x) * std::size_t(m->rows) + std::size_t(y)] == 1; };
        if (open(col, row)) return at;
        auto best = at;
        float least = near;
        for (int x = col - span; x <= col + span; ++x)
            for (int y = row - span; y <= row + span; ++y) {
                const contracts::Point p{x * cell + cell / 2, y * cell + cell / 2};
                if (const auto away = ServerTrip::apart(p, at); open(x, y) && away < least) { best = p; least = away; }
            }
        return best;
    }
    // Tới trong tầm near của at. nullopt: đã tới.
    std::optional<TickResult> reach(GameIo& io, int map, contracts::Point at, float near, const char* why) {
        if (moving_) return drive(io);
        if (ServerTrip::here(io) == map && ServerTrip::apart(ServerTrip::position(io), at) < near) return {};
        if (io.now_ms < next_) return TickResult::idle;
        if (!ports_.mover.go({map, foot(map, at, near), 0, why})) {
            next_ = io.now_ms + ms("decision_ms");
            ++lost_ways_;
            return TickResult::idle;
        }
        lost_ways_ = 0;
        moving_ = true;
        return drive(io);
    }

    // ----- Quan Lãnh Thổ -----
    [[nodiscard]] const contracts::GuildWarClerk* clerk(const GameIo& io) const {
        for (const int map : maps_by_distance(*data_, *config_, ServerTrip::here(io), int(role(io, 5))))
            for (const auto& c : def_->clerks) if (c.map == map) return &c;
        return nullptr;
    }
    ServerTrip::Talk talk(GameIo& io, const contracts::GuildWarClerk& c, int then) {
        int first = def_->selections.front();
        for (const int s : def_->selections) if (trip_.offers(-s)) first = s;   // server chỉ hiện lựa chọn của pha đang mở
        // Lựa chọn n của hội thoại do C# dựng là n trên dây, không đổi dấu như script Lua.
        const auto path = then ? std::vector<int>{first, -then, -then} : std::vector<int>{first, -1};
        return trip_.converse(io, c.npc, c.at, path, 2 * kStandRange);
    }
    TickResult declare(GameIo& io, P p) {
        if (!trip_.pending() && !owners_ready(io.now_ms)) { reason_ = "hỏi đất của bang"; return TickResult::idle; }
        const auto* c = clerk(io);
        if (!c || lost_ways_ >= kTries) { refusal_ = "không có đường tới Quan Lãnh Thổ"; lost_ways_ = 0; return TickResult::idle; }
        reason_ = "tới Quan Lãnh Thổ tuyên chiến";
        if (order_.empty()) {
            for (const auto& land : def_->lands) order_.push_back(land.map);
            order_ = reachable(io, order_);
        }
        if (!trip_.pending()) if (const auto r = reach(io, c->map, c->at, kStandRange, "guild_war declare")) return *r;
        if (p != P::declare) { reason_ = "đứng chờ giờ tuyên chiến"; return TickResult::idle; }
        if (io.now_ms < next_) return TickResult::working;
        if (!trip_.pending() && trip_.server_ms(io.now_ms) < now_.opened + guild_war_turn(role(io, 6))) { reason_ = "chờ tới lượt bang mình tuyên chiến"; return TickResult::idle; }
        std::map<int, int> offered;
        for (const int map : order_) if (trip_.offers(map)) offered[map] = guild_war_rivals(trip_.label(map)) + int(held_.contains(map));
        if (!offered.empty() && !trip_.offers(kLater)) {   // hộp xác nhận cũng có đất đó, kèm "quay lại sau"
            pick_ = guild_war_choice(order_, offered, lost_, role(io, 6));
            rivals_ = pick_ ? offered.at(pick_) : 0;
        }
        const auto got = talk(io, *c, pick_ ? pick_ : -1);
        if (got == ServerTrip::Talk::working || got == ServerTrip::Talk::unseen) return got == ServerTrip::Talk::working ? TickResult::working : TickResult::idle;
        if (got == ServerTrip::Talk::failed) { fail(trip_.broken()); return TickResult::failed; }
        const auto text = got == ServerTrip::Talk::silent ? std::string("NPC không trả lời") : guild_war_plain(trip_.text());
        if (pick_ && (has(text, "Tuyên chiến thành công") || has(text, "đã tuyên chiến với lãnh thổ này"))) {
            std::cout << "guild_war=DECLARE map=" << pick_ << " rivals=" << rivals_ << "\n" << std::flush;
            set_land(pick_, "npc");
            return TickResult::working;
        }
        std::cout << "guild_war=REFUSED text=" << text << "\n" << std::flush;
        pick_ = 0;
        next_ = io.now_ms + kRetryMs;
        if (++tries_ >= kTries) refusal_ = "không tuyên chiến được: " + text;
        return TickResult::idle;
    }
    // Bảng kết quả có đất đã tuyên chiến ở mục "đánh chiếm được" không. Mục "bảo vệ thành công" là đất có từ trước, không tính.
    [[nodiscard]] bool taken(const std::string& text) const {
        const auto from = text.find("đánh chiếm được :"), kept = text.find("bảo vệ thành công :", from), gone = text.find("bị đánh chiếm :", from);
        const auto* land = find(now_.land);
        return land && from != std::string::npos && has(text.substr(from, std::min(kept, gone) - from), land->name.c_str());
    }
    TickResult collect(GameIo& io) {
        const auto* c = clerk(io);
        if (!c || lost_ways_ >= kTries) { now_.awarded = true; conclude(); reason_ = "không có đường tới Quan Lãnh Thổ"; return TickResult::idle; }
        reason_ = "tới Quan Lãnh Thổ nhận thưởng";
        if (!trip_.pending()) if (const auto r = reach(io, c->map, c->at, kStandRange, "guild_war award")) return *r;
        if (io.now_ms < next_) return TickResult::working;
        now_.won = now_.won || taken(trip_.text());
        const auto got = talk(io, *c, 0);
        if (got == ServerTrip::Talk::working || got == ServerTrip::Talk::unseen) return got == ServerTrip::Talk::working ? TickResult::working : TickResult::idle;
        if (got == ServerTrip::Talk::failed) { fail(trip_.broken()); return TickResult::failed; }
        const auto text = got == ServerTrip::Talk::silent ? std::string("NPC không trả lời") : guild_war_plain(trip_.text());
        std::cout << "guild_war=AWARD text=" << text << "\n" << std::flush;
        next_ = io.now_ms + kRetryMs;
        const bool given = has(text, "Nhận thưởng thành công") || has(text, "đã nhận thưởng");
        if (given || ++award_tries_ >= kTries) { now_.awarded = true; conclude(); }
        reason_ = given ? "đã nhận thưởng" : "chưa nhận được thưởng: " + text;
        return TickResult::working;
    }
    static constexpr int kLater = 1000;              // "Ta sẽ quay lại sau!"

    // ----- Trong trận -----
    bool ask(GameIo& io, ktmcore::session::PlayAction::Kind what) {
        return io.budget.can_dispatch(io.view) && ktmcore::session::perform(io.receiver, io.schema, {what}, io.send) == ktmcore::session::ActionResult::sent;
    }
    bool ask_owners(GameIo& io) {
        if (!ask(io, ktmcore::session::PlayAction::Kind::territories)) return false;
        asked_at_ = io.now_ms;
        ask_at_ = io.now_ms + kOwnersMs;
        return true;
    }
    TickResult war(GameIo& io) {
        const auto& land = *find(now_.land);
        if (role(io, 16) <= 0) {
            reason_ = "ngã, chờ sống lại";
            ports_.duelist.stop();
            if (ports_.duelist.status().busy) {      // chiêu gửi ngay trước lúc ngã chưa đóng thì Sống sót không bấm hồi sinh được
                if (ports_.duelist.tick(io) != TickResult::failed) return TickResult::working;
                fail("duel: " + ports_.duelist.status().reason);
                return TickResult::failed;
            }
            return halt(io);
        }
        if (moving_) { const auto r = halt(io); if (moving_ || r == TickResult::failed) return r; }
        if (role(io, 10) != kBattlePk) {
            ports_.duelist.stop();
            if (!outside_since_) outside_since_ = io.now_ms;
            if (io.now_ms >= outside_since_ + kOutsiderMs) quit_ = "bang không tham chiến ở " + land.name;
            reason_ = "chờ server xếp phe";
            return TickResult::idle;
        }
        outside_since_ = 0;
        if (!now_.entered) { now_.entered = true; std::cout << "guild_war=ENTER map=" << land.fight_map << "\n" << std::flush; }
        fill(land);
        if (io.now_ms >= pillars_at_ + kPillarsMs || !pillars_at_) { if (ask(io, ktmcore::session::PlayAction::Kind::specials)) pillars_at_ = io.now_ms; }
        else if (own_name_.empty() && io.now_ms >= ask_at_) (void)ask_owners(io);
        const auto to = guild_war_target(pillars_, ServerTrip::position(io), phase(io.now_ms) == P::last);
        if (!to) return TickResult::idle;
        const auto mine = std::count_if(pillars_.begin(), pillars_.end(), [](const auto& p) { return p.mine; });
        const auto at = pillars_[to->index].at;
        if (!target_ || target_->index != to->index || target_->hold != to->hold)
            std::cout << "guild_war=TARGET x=" << at.x << " y=" << at.y << " hold=" << to->hold << " mine=" << mine << " of=" << pillars_.size() << "\n" << std::flush;
        target_ = to;
        reason_ = (to->hold ? "đang giữ trụ, có " : "đang chiếm trụ, có ") + std::to_string(mine) + "/" + std::to_string(pillars_.size());
        dueling_ = true;
        if (!ports_.duelist.fight({kGuildWarEvent, land.fight_map, io.now_ms + kDuelLeaseMs, foot(land.fight_map, at, kPillarFoot), kLeash, id_, land.pillar})) {
            reason_ = ports_.duelist.status().reason;
            return TickResult::idle;
        }
        if (ports_.duelist.tick(io) == TickResult::failed) { fail("duel: " + ports_.duelist.status().reason); return TickResult::failed; }
        return TickResult::working;
    }
    static constexpr int kBattlePk = 5;

public:
    GuildWar(std::shared_ptr<const contracts::GameData> data, GuildWarPorts ports) : ports_(ports), data_(std::move(data)) { if (data_) def_ = data_->guild_war(); }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); if (config_) trip_.configure(ms("reply_ms")); }
    void set_active(bool active) override { active_ = active; }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!target_ || now_.closed || !active_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};   // như Tống Kim: ăn, uống, mua thuốc như lúc đánh, kể cả lúc về thành sau khi ngã
    }
    [[nodiscard]] bool ready(const GameIo& io) const override { return blocked(io).empty(); }
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io); }
    [[nodiscard]] bool unfinished(const GameIo& io) const override { return fighting(io); }
    [[nodiscard]] int bag_slots() const override { return now_.land && !now_.awarded && !now_.closed ? 1 : 0; }
    [[nodiscard]] CapabilityStatus status() const override { return {!failed_ && (trip_.pending() || moving_ || dueling_), reason_}; }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) { fail("chưa nhận config hành vi (set_behavior_config)"); return TickResult::failed; }
        if (!io.view.server_state) return TickResult::idle;
        if (def_) refresh(io.now_ms);
        const bool battle = fighting(io);
        if (dueling_ && !battle) {
            ports_.duelist.stop();
            if (ports_.duelist.status().busy) {
                if (ports_.duelist.tick(io) != TickResult::failed) return TickResult::working;
                fail("duel: " + ports_.duelist.status().reason);
                return TickResult::failed;
            }
            dueling_ = false;
        }
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (battle) return trip_.pending() && !trip_.expire(io) ? TickResult::failed : war(io);
        outside_since_ = 0;
        const auto why = !active_ ? std::string("việc khác đang chạy") : role(io, 16) <= 0 ? std::string("đang ngã") : blocked(io);
        if (!why.empty()) {
            reason_ = why;
            if (trip_.pending()) {
                if (trip_.expire(io)) return TickResult::working;
                fail(trip_.broken());
                return TickResult::failed;
            }
            trip_.reset_talk();
            return halt(io);
        }
        const auto p = phase(io.now_ms);
        if (p == P::award) return collect(io);
        if (ask_due(io, p)) { reason_ = "hỏi đất của bang"; return ask_owners(io) ? TickResult::working : TickResult::idle; }
        if (declares(io, p)) return declare(io, p);
        // Thông báo ở kênh bang tới trước câu trả lời của NPC: đóng nốt hội thoại rồi mới đi.
        if (trip_.pending()) return trip_.expire(io) ? TickResult::working : TickResult::failed;
        trip_.reset_talk();
        const auto& land = *find(now_.land);
        if (ServerTrip::here(io) == land.fight_map) { reason_ = "đã tới " + land.name + ", chờ trận mở"; return halt(io); }
        reason_ = "đi tới " + land.name;
        const auto r = reach(io, land.fight_map, land.pillars.front(), kPillarFoot, "guild_war land");
        if (lost_ways_ >= kTries) { quit_ = "không có đường tới " + land.name; lost_ways_ = 0; }
        return r ? *r : TickResult::idle;
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        (void)trip_.observe(frame, ev, io, [](int) { return false; });   // hoạt động này không được server đưa đi đâu
        refresh(io.now_ms);
        if (frame.command == 159 && ev.profile.row && words(*ev.profile.row, 1).empty()) {   // người gửi rỗng: của server, không phải người chơi gõ
            const auto text = words(*ev.profile.row, 3);
            const auto channel = number(*ev.profile.row, 4);
            if (const auto p = guild_war_notice(text); channel == kSystemChannel && p != P::none) heard(p, io.now_ms);
            if (channel == kGuildChannel && phase(io.now_ms) != P::none) set_land(guild_war_declared(*def_, text), "chat");
        }
        if (frame.command == 50123 || frame.command == 50150) {   // danh sách rỗng thì gói không có thẻ 1
            const auto* got = ev.scene.data ? get<List>(*ev.scene.data, 1) : nullptr;
            const auto rows = got ? *got : List{};
            if (frame.command == 50123) see_owners(rows, io); else see_pillars(rows, io);
        }
        const bool dead = role(io, 16) <= 0;
        if (dead && !down_ && fighting(io)) { ++now_.downs; std::cout << "guild_war=DOWN count=" << now_.downs << "\n" << std::flush; }
        down_ = dead;
        if (dueling_ && !fighting(io)) ports_.duelist.stop();   // hết trận: thôi đánh ngay, không chờ nhịp sau
        if (io.now_ms < reviewed_at_) return;
        reviewed_at_ = io.now_ms + ms("decision_ms");
        if (!enabled()) return;
        const auto why = blocked(io);
        if (why != skipped_) { skipped_ = why; if (!why.empty()) std::cout << "guild_war=SKIP reason=" << why << "\n" << std::flush; }
        if (!why.empty()) reason_ = why;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        ports_.duelist.stop();
        trip_.interrupted(finish);
        moving_ = dueling_ = false;
    }
    [[nodiscard]] std::string memory() const override {
        if (!now_.opened && lost_.empty()) return {};
        std::ostringstream out;
        out << "1 " << now_.opened << ' ' << now_.land << ' ' << now_.near << ' ' << now_.entered << ' ' << now_.awarded << ' ' << now_.won << ' ' << now_.closed << ' ' << now_.downs << ' ' << lost_.size();
        for (const int map : lost_) out << ' ' << map;
        out << " .";
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        Session s;
        int version = 0;
        std::size_t count = 0;
        if (!def_ || !(in >> version >> s.opened >> s.land >> s.near >> s.entered >> s.awarded >> s.won >> s.closed >> s.downs >> count) || version != 1 || s.opened < 0 || s.downs < 0 || count > 1000) return false;
        std::set<int> lost;
        for (int map = 0; count > 0; --count) { if (!(in >> map)) return false; lost.insert(map); }
        if (std::string end; !(in >> end) || end != ".") return false;
        if (s.land && !find(s.land)) s.land = 0;   // server đổi dữ liệu
        now_ = s;
        lost_ = std::move(lost);
        return true;
    }
};
} // namespace
std::unique_ptr<Activity> make_guild_war(std::shared_ptr<const contracts::GameData> data, GuildWarPorts ports) {
    return std::make_unique<GuildWar>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
