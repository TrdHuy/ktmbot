// make_faction_battle: hoạt động Thi đấu môn phái (KiemTheMobile#391, AGENTS.md mục cùng tên). Ngoài trận: chờ đủ điều kiện (blocked), tới Chưởng môn
// (register_now). Trong trận: battle(), theo bảng 50061 mà chờ, đánh, hay nhận thưởng. Việc đánh giao hết cho Duelist bằng phép ngắn hạn giao lại mỗi
// nhịp; ở đây không gửi chiêu nào. Luật server viết tắt: F = FactionBattle.cs.
#include "contract/faction_battle.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <set>
#include <sstream>
#include <utility>

namespace ktmbot::gameplay::activities {
std::optional<std::int64_t> faction_battle_slot(const contracts::FactionBattleDef& def, int weekday, std::int64_t day_ms) {
    if (def.open.first < 0 || std::find(def.days.begin(), def.days.end(), weekday) == def.days.end()) return {};
    const auto open = (std::int64_t(def.open.first) * 60 + def.open.second) * 60000;
    return day_ms >= open - kFactionBattleLeadMs && day_ms < open + std::int64_t(def.register_ms) ? std::optional(open) : std::nullopt;
}
FactionBattleBoard faction_battle_board(const std::string& name, const std::string& detail) {
    const auto from = name.find_first_not_of(" :\t\r\n");
    const auto title = from == std::string::npos ? std::string{} : name.substr(from, name.find_last_not_of(" :\t\r\n") - from + 1);
    FactionBattleBoard out;
    if (detail.starts_with("TIME|")) {
        int n = 0;
        const auto* end = detail.data() + detail.size();
        if (const auto [to, error] = std::from_chars(detail.data() + 5, end, n); error == std::errc{} && to == end) out.seconds = n;
    }
    static const std::set<std::string> waits{"Pk tự do bắt đầu sau", "Thời gian tìm cờ", "Thời gian tìm cờ đã hết", "Tỉ thí sẽ bắt đầu sau", "Thời gian chuẩn bị thi đấu",
                                             "Thời gian đấu loại trực tiếp", "Thời gian tỉ thí đã kết thúc", "Thời gian thi đấu đã kết thúc"};
    if (title == "Vòng PK Hỗn Chiến" || title == "Thời gian tỉ thí còn") out.phase = out.seconds > 0 ? FactionBattlePhase::fighting : FactionBattlePhase::waiting;
    else if (title == "Thời gian nhận thưởng") out.phase = FactionBattlePhase::award;
    else if (waits.contains(title)) out.phase = FactionBattlePhase::waiting;
    return out;
}

namespace {
using ktmcore::serialization::Object;
constexpr std::int64_t kDayMs = 86400000;
constexpr int kChest = 335;                       // rương thưởng của trận: server viết cứng mã (FactionBattle.cs:727, :1691), config không có
constexpr std::uint64_t kDialogGapMs = 600;      // KTGlobal.DialogClickDelay 500 ms, chừa 100 ms
constexpr std::uint64_t kBoardMs = 20000;        // bảng tới mỗi 5 giây; im quá chừng này thì coi như không biết đang ở giai đoạn nào
constexpr std::uint64_t kRetryMs = 10000;        // chưa được nhận, hoặc chưa tới giờ nhận thưởng: chừng này mới hỏi lại
constexpr float kTalkRange = 100;                // KTLuaLib_Player.cs:1000
constexpr std::uint64_t kMeetMs = 15000;         // tới nơi mà vắng bấy lâu thì sang chỗ kế
constexpr float kStandRange = 50;                // đứng hẳn bên trong tầm trên

template<class T> const T* get(const Object& row, int key) {
    for (const auto& [tag, value] : row) if (tag == key) return std::get_if<T>(&value.data);
    return nullptr;
}
std::int64_t number(const Object& row, int key, std::int64_t fallback = 0) {
    const auto* n = get<std::int64_t>(row, key);
    return n ? *n : fallback;
}
float apart(contracts::Point a, contracts::Point b) { return std::hypot(float(a.x - b.x), float(a.y - b.y)); }
class FactionBattle final : public Activity {
    enum class Step { talk, page, enter, award, map, revive };
    struct Pending { contracts::ProtocolRequest request; Step step = Step::talk; std::int64_t actor = -1; std::uint64_t serial = 0; };
    struct Menu { std::int64_t id = 0, actor = -1; std::string text; std::set<std::int64_t> choices; std::uint64_t serial = 0; };
    struct Transfer { Object fields; int map = 0; bool sent = false; std::uint64_t at = 0; };
    struct Run {
        int map = 0;
        FactionBattleBoard board;
        std::uint64_t board_at = 0, wait_until = 0;
        std::set<std::int64_t> asked;               // lựa chọn nhận thưởng đã bấm
        bool down = false;
        std::vector<contracts::Point> meets;        // vòng hỗn chiến: chỗ đi tìm người, gần giữa khu trước; rỗng là đấu tay đôi
        std::size_t meet = 0;
        std::uint64_t meet_at = 0;                  // lúc tới chỗ đang tìm; 0 là chưa tới
        bool round = false;                         // đang trong một vòng đánh
    };

    const std::string id_ = "faction_battle";
    FactionBattlePorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<contracts::FactionBattleDef> def_;
    bool active_ = false, failed_ = false, moving_ = false;
    std::string reason_ = "chờ giờ máy chủ", skipped_;
    std::uint64_t next_ = 0, reviewed_at_ = 0, sequence_ = 0, clicked_at_ = 0, serial_ = 0, answered_ = 0;
    std::optional<Pending> pending_;
    std::optional<Menu> menu_;
    std::optional<Transfer> transfer_;
    std::optional<Run> run_;
    std::size_t page_ = 0;                          // đã bấm tới lựa chọn thứ mấy của chuỗi báo danh
    std::uint64_t retry_at_ = 0;
    std::int64_t server_ms_ = 0;
    std::uint64_t server_at_ = 0;
    // ----- Trí nhớ -----
    std::int64_t day_ = -1, done_ = -1;             // done_: ngày của kỳ đã vào

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    static std::int64_t role(const GameIo& io, int tag) { return io.view.server_state->character.role.number(tag); }
    static int here(const GameIo& io) { return int(role(io, 12)); }
    static contracts::Point position(const GameIo& io) { return {int(role(io, 13)), int(role(io, 14))}; }
    [[nodiscard]] bool enabled() const { return config_ && config_->flag("activity_faction_battle"); }
    // Đấu trường nào cũng tính: người lái có thể đã đổi phái.
    [[nodiscard]] bool arena(int map) const { return def_ && std::any_of(def_->maps.begin(), def_->maps.end(), [&](const auto& m) { return m.second == map; }); }
    [[nodiscard]] std::int64_t clock(std::uint64_t now) const { return server_ms_ + std::int64_t(now - server_at_); }
    // Kỳ đang nhận người hoặc sắp mở: giờ mở, cùng mốc với giờ máy chủ (ms từ 1/1/0001); -1 là không có.
    [[nodiscard]] std::int64_t slot(std::uint64_t now) const {
        const auto at = clock(now), day = at / kDayMs;
        const auto open = faction_battle_slot(*def_, int(day % 7) + 1, at % kDayMs);   // SCClientHeart.Ticks tính từ 1/1/0001, là thứ Hai
        return open ? day * kDayMs + *open : -1;
    }
    [[nodiscard]] std::vector<const contracts::FactionBattleDoor*> doors(int faction) const {
        std::vector<const contracts::FactionBattleDoor*> out;
        for (const auto& d : def_->doors) if (d.faction == faction && !d.selections.empty()) out.push_back(&d);
        return out;
    }
    // Vì sao chưa đi được; rỗng là đi được. Gồm cả giờ.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!enabled()) return "đang tắt";
        if (!def_) return "config server không có thi đấu môn phái";
        if (day_ < 0) return "chờ giờ máy chủ";
        const int faction = int(role(io, 4));
        if (faction <= 0) return "chưa vào môn phái";
        if (role(io, 5) < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        if (!def_->maps.contains(faction) || doors(faction).empty()) return "server không có chỗ báo danh cho phái này";
        if (day_ == done_) return "đã xong kỳ hôm nay";
        if (slot(io.now_ms) < 0) return "chờ giờ báo danh";
        return {};
    }

    // ----- Ghi ý định -----
    void fail(const std::string& why) { failed_ = true; reason_ = why; ports_.duelist.stop(); std::cout << "faction-battle=FAIL reason=" << why << "\n" << std::flush; }
    bool open(GameIo& io, Step step, std::int64_t actor, const std::string& before) {
        static constexpr const char* names[] = {"talk", "talk", "enter", "talk", "map", "revive"};
        const std::string name = names[int(step)];
        const auto& s = io.view.session;
        Pending p{{s, "faction_battle." + name, "faction-battle-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" +
                       std::to_string(++sequence_) + "-" + name, io.now_ms + ms("reply_ms"), true}, step, actor, serial_};
        if (!io.start || !io.start(p.request, before)) return false;
        pending_ = std::move(p);
        return true;
    }
    bool close(const contracts::FinishIntent& finish, contracts::RequestPhase phase, const std::string& receipt) {
        const auto p = *std::exchange(pending_, std::nullopt);
        const bool known = phase != contracts::RequestPhase::indeterminate;
        if (finish && finish({p.request, phase, known, known}, p.request.session, receipt, false)) return true;
        fail("nhật ký không nhận kết quả");
        return false;
    }
    TickResult unsent(GameIo& io) {
        return close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay") ? TickResult::idle : TickResult::failed;
    }

    // ----- Đổi map do server (162 → 123), như Tiêu Dao Cốc -----
    std::optional<TickResult> answer(GameIo& io) {
        if (!transfer_) return {};
        if (transfer_->sent) {
            if (pending_ && pending_->step == Step::map && io.now_ms >= pending_->request.deadline_monotonic_ms &&
                !close(io.finish, contracts::RequestPhase::rejected, "server state after reply_ms: map=" + std::to_string(here(io)))) return TickResult::failed;
            if (io.now_ms >= transfer_->at + ms("reply_ms")) { transfer_.reset(); return {}; }
            return TickResult::working;
        }
        if (!io.view.server_state->transition.waiting()) { transfer_.reset(); return {}; }
        if (!io.budget.can_dispatch(io.view)) return TickResult::working;
        if (pending_) {
            const bool wanted = pending_->step == Step::enter;
            if (!close(io.finish, wanted ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected,
                       "server moves role to map=" + std::to_string(transfer_->map))) return TickResult::failed;
        }
        auto body = ktmcore::serialization::encode_message(io.schema, "scmap_change", transfer_->fields);
        if (!body) { fail("thiếu layout scmap_change"); return TickResult::failed; }
        const bool noted = open(io, Step::map, -1, "from=" + std::to_string(here(io)) + ";to=" + std::to_string(transfer_->map));
        if (!io.send(123, *body)) return noted ? unsent(io) : TickResult::working;
        transfer_->sent = true;
        transfer_->at = io.now_ms;
        return TickResult::working;
    }
    void see_reply(const ktmcore::session::MapReply& reply, const GameIo& io) {
        if (pending_ && pending_->step == Step::map)
            (void)close(io.finish, reply.transfer ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected, "server map=" + std::to_string(here(io)));
        if (reply.transfer) { transfer_.reset(); arrived(io); }
        else if (transfer_ && transfer_->sent) transfer_.reset();
    }
    void arrived(const GameIo& io) {
        menu_.reset(); page_ = 0;
        const int map = here(io);
        if (arena(map) && !run_) {
            begin(map, io.now_ms);
            done_ = day_;
            std::cout << "faction-battle=ENTER map=" << map << "\n" << std::flush;
        } else if (!arena(map) && run_) {
            std::cout << "faction-battle=LEAVE reason=server awards=" << run_->asked.size() << "\n" << std::flush;
            ports_.duelist.stop();
            run_.reset();
        }
    }
    void begin(int map, std::uint64_t now) { run_.emplace(); run_->map = map; run_->board_at = now; next_ = 0; }

    // ----- Đi lại -----
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) { fail("movement: " + ports_.mover.status().reason); return TickResult::failed; }
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    // Tới trong tầm near của at. nullopt: đã tới. idle: không có đường.
    std::optional<TickResult> reach(GameIo& io, int map, contracts::Point at, float near, const char* why) {
        // Đi cho hết đường: lệnh dừng thì server bỏ qua tọa độ client, giữ nhân vật ở chỗ server đang tính, chậm hơn bot
        // (KT_TCPHandler_Moving.cs:204), nên NPC báo "Khoảng cách quá xa".
        if (moving_) return drive_mover(io);
        if (here(io) == map && apart(position(io), at) < near) return {};
        if (!ports_.mover.go({map, at, 0, why})) return TickResult::idle;
        moving_ = true;
        return drive_mover(io);
    }

    // ----- Hội thoại -----
    [[nodiscard]] static std::int64_t resident(const GameIo& io, int npc, contracts::Point at) {
        std::int64_t best = -1;
        float least = kTalkRange * 2;
        for (const auto& [id, who] : io.view.server_state->population.residents) {
            if (!who || who->number(2) != npc) continue;
            const float away = apart({int(who->number(5)), int(who->number(6))}, at);
            if (away < least) { least = away; best = id; }
        }
        return best;
    }
    [[nodiscard]] bool menu_of(std::int64_t actor) const { return menu_ && menu_->actor == actor && menu_->serial > answered_; }
    TickResult talk(GameIo& io, std::int64_t actor) {
        if (!open(io, Step::talk, actor, "actor=" + std::to_string(actor) + ";map=" + std::to_string(here(io)))) return TickResult::idle;
        clicked_at_ = io.now_ms;
        if (ktmcore::session::perform(io.receiver, io.schema, {ktmcore::session::PlayAction::Kind::talk, actor}, io.send) != ktmcore::session::ActionResult::sent)
            return unsent(io);
        return TickResult::working;
    }
    // Chỉ bấm lựa chọn hội thoại đang mở có đưa ra. nullopt: không có lựa chọn đó.
    std::optional<TickResult> choose(GameIo& io, Step step, std::int64_t choice) {
        if (!menu_->choices.contains(choice)) return {};
        auto packet = io.view.server_state->dialog_reply(io.schema, {menu_->id, menu_->actor, {}}, choice, -1);
        if (!packet) return {};
        if (!open(io, step, menu_->actor, "actor=" + std::to_string(menu_->actor) + ";map=" + std::to_string(here(io)) + ";choice=" + std::to_string(choice)))
            return TickResult::idle;
        answered_ = menu_->serial;
        clicked_at_ = io.now_ms;
        return io.send(packet->command, packet->body) ? TickResult::working : unsent(io);
    }

    // ----- Báo danh -----
    TickResult again(GameIo& io, const std::string& text) {
        std::cout << "faction-battle=REFUSED text=" << text << "\n" << std::flush;
        page_ = 0;
        answered_ = serial_;
        retry_at_ = io.now_ms + kRetryMs;
        reason_ = "chưa được nhận: " + text;
        return TickResult::working;
    }
    TickResult register_now(GameIo& io) {
        reason_ = "tới Chưởng môn để báo danh";
        struct Spot { const contracts::FactionBattleDoor* door; contracts::Point at; };
        std::vector<Spot> spots;
        for (const auto* d : doors(int(role(io, 4))))
            for (const auto& s : data_->npcs(d->npc)) if (s.map == d->map) { spots.push_back({d, s.at}); break; }
        std::stable_sort(spots.begin(), spots.end(), [&](const Spot& a, const Spot& b) { return (a.door->map == here(io)) > (b.door->map == here(io)); });
        for (const auto& s : spots) {
            const auto r = reach(io, s.door->map, s.at, kStandRange, "faction_battle register");
            if (!r) return at_door(io, *s.door, s.at);
            if (*r != TickResult::idle) return *r;
        }
        reason_ = "không có đường tới Chưởng môn";
        return TickResult::idle;
    }
    TickResult at_door(GameIo& io, const contracts::FactionBattleDoor& door, contracts::Point at) {
        if (clock(io.now_ms) < slot(io.now_ms)) { reason_ = "đứng cạnh Chưởng môn chờ mở báo danh"; return TickResult::working; }
        if (io.view.server_state->team.id() > 0) { reason_ = "đang có đội, server không nhận"; return TickResult::idle; }   // F:301
        if (io.now_ms < retry_at_) return TickResult::working;
        const auto actor = resident(io, door.npc, at);
        if (actor < 0) { reason_ = "chờ thấy Chưởng môn"; return TickResult::working; }
        if (clicked_at_ && io.now_ms < clicked_at_ + kDialogGapMs) return TickResult::working;
        if (!menu_of(actor)) { page_ = 0; return talk(io, actor); }
        const auto text = menu_->text;
        const bool last = page_ + 1 == door.selections.size();
        // Script Lua: lựa chọn n đi trên dây là -n (Lua_NPCDialog.cs:59).
        const auto r = choose(io, last ? Step::enter : Step::page, -std::int64_t(door.selections[page_]));
        if (!r) return again(io, "hội thoại không có lựa chọn báo danh: " + text);
        if (*r == TickResult::working) {
            if (last) std::cout << "faction-battle=REGISTER npc=" << door.npc << "\n" << std::flush;
            else ++page_;
        }
        return *r;
    }

    // ----- Trong trận -----
    [[nodiscard]] FactionBattlePhase phase(std::uint64_t now) const { return now > run_->board_at + kBoardMs ? FactionBattlePhase::unknown : run_->board.phase; }
    // Để Duelist đóng đòn, dừng chân trước khi mình dùng Mover. true: còn phải chờ.
    bool duelist_busy(GameIo& io) {
        if (!ports_.duelist.status().busy) return false;
        if (ports_.duelist.tick(io) == TickResult::failed) fail("duel: " + ports_.duelist.status().reason);
        return true;
    }
    TickResult halt(GameIo& io) {
        ports_.duelist.stop();
        if (duelist_busy(io)) return failed_ ? TickResult::failed : TickResult::working;
        if (!moving_) return TickResult::idle;
        ports_.mover.cancel();
        return drive_mover(io);
    }
    TickResult revive(GameIo& io) {
        ports_.duelist.stop();
        reason_ = "ngã, chờ sống lại";
        if (!run_->down) { run_->down = true; std::cout << "faction-battle=DOWN\n" << std::flush; }
        // Chiêu hoặc lệnh đi gửi ngay trước lúc ngã phải đóng xong: nhật ký chỉ nhận một ý định dở, bỏ mặc thì không bấm hồi sinh được.
        if (duelist_busy(io)) return failed_ ? TickResult::failed : TickResult::working;
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }
        if (io.now_ms < next_) return TickResult::working;
        next_ = io.now_ms + ms("decision_ms");
        const auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.revive(1);
        if (!packet || !open(io, Step::revive, -1, "map=" + std::to_string(here(io)) + ";hp=0")) return TickResult::working;
        return io.send(packet->command, packet->body) ? TickResult::working : unsent(io);
    }
    // Hỗn chiến: server thả mỗi người một chỗ (FactionBattle.cs:2302), thường không thấy nhau. Ai cũng về giữa khu thì gặp;
    // vắng thì lần lượt tới các chỗ thả khác. Vòng đấu tay đôi không thả ở các chỗ này nên không đi tìm.
    contracts::Point meeting_point(const GameIo& io) {
        auto& run = *run_;
        const auto me = position(io);
        if (!run.round) {
            run.round = true; run.meet = 0; run.meet_at = 0;
            run.meets = def_->spawns;
            if (std::none_of(run.meets.begin(), run.meets.end(), [&](const auto& p) { return apart(p, me) <= kTalkRange; })) run.meets.clear();
            if (!run.meets.empty()) {
                std::int64_t x = 0, y = 0;
                for (const auto& p : run.meets) { x += p.x; y += p.y; }
                const contracts::Point middle{int(x / std::int64_t(run.meets.size())), int(y / std::int64_t(run.meets.size()))};
                std::stable_sort(run.meets.begin(), run.meets.end(), [&](const auto& a, const auto& b) { return apart(a, middle) < apart(b, middle); });
            }
        }
        if (run.meets.empty()) return {};
        if (!run.meet_at && apart(run.meets[run.meet], me) <= kStandRange) run.meet_at = io.now_ms;
        if (run.meet_at && io.now_ms >= run.meet_at + kMeetMs) { run.meet = (run.meet + 1) % run.meets.size(); run.meet_at = 0; }
        return run.meets[run.meet];
    }
    TickResult fight(GameIo& io) {
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || r == TickResult::failed) return r; }
        reason_ = "đang đánh";
        if (!ports_.duelist.fight({kFactionBattleEvent, run_->map, io.now_ms + kDuelLeaseMs, meeting_point(io), 0, id_})) { reason_ = ports_.duelist.status().reason; return TickResult::idle; }
        if (ports_.duelist.tick(io) == TickResult::failed) { fail("duel: " + ports_.duelist.status().reason); return TickResult::failed; }
        return TickResult::working;
    }
    TickResult award(GameIo& io) {
        auto& run = *run_;
        if (duelist_busy(io)) return failed_ ? TickResult::failed : TickResult::working;
        if (run.asked.contains(kAwardChoice)) { reason_ = "đã nhận thưởng, chờ server đưa ra"; return halt(io); }
        reason_ = "đi nhận thưởng";
        // Cờ Quán Quân: chỗ đứng theo config, không có thì theo NPC đang thấy.
        std::optional<contracts::Point> at;
        for (const auto& s : data_->npcs(kChampionFlagNpc)) if (s.map == run.map) { at = s.at; break; }
        if (!at)
            for (const auto& [actor, who] : io.view.server_state->population.residents)
                if (who && who->number(2) == kChampionFlagNpc) { at = contracts::Point{int(who->number(5)), int(who->number(6))}; break; }
        if (!at) { reason_ = "không thấy Cờ Quán Quân"; return halt(io); }
        if (const auto r = reach(io, run.map, *at, kStandRange, "faction_battle award")) return *r;
        if (io.now_ms < run.wait_until || (clicked_at_ && io.now_ms < clicked_at_ + kDialogGapMs)) return TickResult::working;
        const auto actor = resident(io, kChampionFlagNpc, *at);
        if (actor < 0) return TickResult::idle;
        if (!menu_of(actor)) return talk(io, actor);
        for (const int choice : {kChampionChoice, kAwardChoice}) {
            if (run.asked.contains(choice) || !menu_->choices.contains(choice)) continue;
            const auto r = choose(io, Step::award, choice);
            if (r && *r == TickResult::working) { run.asked.insert(choice); std::cout << "faction-battle=AWARD choice=" << choice << "\n" << std::flush; }
            return r.value_or(TickResult::idle);
        }
        answered_ = menu_->serial;
        run.wait_until = io.now_ms + kRetryMs;
        return TickResult::working;
    }
    TickResult battle(GameIo& io) {
        if (role(io, 16) <= 0) return revive(io);
        run_->down = false;
        // Tắt giữa trận: chỉ thôi đánh. Ra ngoài thì server vẫn đặt lại chế độ đánh nhau và cấm chiêu (F:877-912).
        if (!enabled()) { reason_ = "đã tắt, chờ server đưa ra"; return halt(io); }
        const auto now = phase(io.now_ms);
        if (now == FactionBattlePhase::fighting) return fight(io);
        run_->round = false;
        ports_.duelist.stop();
        if (now == FactionBattlePhase::award) return award(io);
        reason_ = now == FactionBattlePhase::waiting ? "chờ vòng đánh" : "chưa rõ trận đang ở giai đoạn nào, không đánh";
        return halt(io);
    }

    // ----- Gói đang chờ trả lời -----
    std::optional<TickResult> tick_pending(GameIo& io) {
        auto& p = *pending_;
        const bool late = io.now_ms >= p.request.deadline_monotonic_ms;
        const bool answered = menu_ && menu_->serial > p.serial && menu_->actor == p.actor;
        const auto state = "server state after reply_ms: map=" + std::to_string(here(io));
        using P = contracts::RequestPhase;
        const auto end = [&](P phase, const std::string& receipt) -> TickResult { return close(io.finish, phase, receipt) ? TickResult::working : TickResult::failed; };
        switch (p.step) {
        case Step::talk:
            if (answered) return end(P::confirmed, "server dialog=" + std::to_string(menu_->id));
            if (!late) return TickResult::working;
            if (end(P::rejected, state) == TickResult::failed) return TickResult::failed;
            return run_ ? TickResult::working : again(io, "Chưởng môn không mở hội thoại");
        case Step::page:
            if (answered) return end(P::confirmed, "server dialog=" + std::to_string(menu_->id));
            if (!late) return TickResult::working;
            if (end(P::rejected, state) == TickResult::failed) return TickResult::failed;
            return again(io, "Chưởng môn không trả lời");
        case Step::enter: {
            if (!answered && !late) return TickResult::working;
            const auto text = answered ? menu_->text : std::string("server không đưa vào");
            if (end(P::rejected, answered ? "server dialog=" + std::to_string(menu_->id) : state) == TickResult::failed) return TickResult::failed;
            return again(io, text);
        }
        case Step::award:                          // server đóng hội thoại; mở lại sẽ thấy còn nhận được không
            if (io.now_ms < clicked_at_ + 2 * kDialogGapMs) return TickResult::working;
            return end(P::confirmed, "server dialog closed; reopen shows whether it was given");
        case Step::revive:
            if (role(io, 16) > 0) return end(P::confirmed, "server hp=" + std::to_string(role(io, 16)));
            return late ? end(P::rejected, "server hp=0") : TickResult::working;
        case Step::map: return late ? end(P::rejected, state) : TickResult::working;
        }
        return {};
    }

    // ----- Gói server -----
    void heart(const ktmcore::serialization::Frame& frame, std::uint64_t now) {
        const auto fields = ktmcore::serialization::decode_fields(frame.body);
        const auto at = fields ? ktmcore::state::Entity(*fields).number(3) : 0;
        if (at <= 0) return;
        server_ms_ = at; server_at_ = now;
        day_ = at / kDayMs;
    }
    void see_menu(const Object& row) {
        Menu m;
        m.id = number(row, 1); m.actor = number(row, 2);
        if (const auto* text = get<std::string>(row, 3)) m.text = *text;
        if (const auto* options = get<Object>(row, 4)) for (const auto& [key, label] : *options) m.choices.insert(key);
        m.serial = ++serial_;
        menu_ = std::move(m);
    }
    void see_board(const Object& row, std::uint64_t now) {
        const auto* name = get<std::string>(row, 1);
        const auto* detail = get<std::string>(row, 2);
        const auto board = faction_battle_board(name ? *name : "", detail ? *detail : "");
        static constexpr const char* names[] = {"unknown", "waiting", "fighting", "award"};
        if (board.phase != run_->board.phase) std::cout << "faction-battle=PHASE " << names[int(board.phase)] << " seconds=" << board.seconds << "\n" << std::flush;
        run_->board = board; run_->board_at = now;
        if (board.phase != FactionBattlePhase::fighting) ports_.duelist.stop();   // thôi đánh ngay, không chờ nhịp sau
    }
public:
    FactionBattle(std::shared_ptr<const contracts::GameData> data, FactionBattlePorts ports) : ports_(ports), data_(std::move(data)) { if (data_) def_ = data_->faction_battle(); }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    void set_active(bool active) override { active_ = active; }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};   // như Tiêu Dao Cốc: ăn, uống như lúc đánh
    }
    // KiemTheMobile#388: món mở được từ rương của trận, khi hôm nay hoặc ngày mai còn kỳ chưa đi. Crafter mở rương nên cần use_rewards.
    [[nodiscard]] std::string gives(int item, const GameIo& io) const override {
        if (failed_ || !config_ || !def_ || !io.view.server_state || day_ < 0 || !config_->flag("use_rewards")) return {};
        const auto boxes = data_->boxes_with(item);
        const int faction = int(role(io, 4));
        if (std::find(boxes.begin(), boxes.end(), kChest) == boxes.end() || role(io, 5) < def_->min_level || !def_->maps.contains(faction) || doors(faction).empty()) return {};
        const auto open = [&](std::int64_t day) { return std::find(def_->days.begin(), def_->days.end(), int(day % 7) + 1) != def_->days.end(); };
        const auto closes = (def_->open.first * 60 + def_->open.second) * 60000LL + std::int64_t(def_->register_ms);
        const bool today = run_ || (open(day_) && day_ != done_ && clock(io.now_ms) % kDayMs < closes);
        return today || open(day_ + 1) ? "Thi đấu môn phái" : "";
    }
    [[nodiscard]] bool ready(const GameIo& io) const override { return !failed_ && config_ && (run_ || (enabled() && (transfer_ || blocked(io).empty()))); }
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io); }
    [[nodiscard]] bool unfinished(const GameIo&) const override { return !failed_ && run_.has_value(); }
    [[nodiscard]] CapabilityStatus status() const override { return {!failed_ && (run_ || transfer_ || pending_ || moving_), reason_}; }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) { fail("chưa nhận config hành vi (set_behavior_config)"); return TickResult::failed; }
        if (!io.view.server_state) return TickResult::idle;
        if (auto r = answer(io)) return *r;
        if (pending_) if (const auto r = tick_pending(io)) return *r;
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (run_) return battle(io);
        if (!active_ || role(io, 16) <= 0 || !blocked(io).empty()) {
            if (moving_) { ports_.mover.cancel(); return drive_mover(io); }
            if (active_) reason_ = role(io, 16) <= 0 ? "đang ngã" : blocked(io);
            return TickResult::idle;
        }
        return register_now(io);
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        if (frame.command == 23) heart(frame, now);
        if (frame.command == 50005 && ev.dialog_row) see_menu(*ev.dialog_row);
        if (frame.command == 162 && ev.forced) {
            const auto map = int(number(*ev.forced, 3));
            if (run_ || arena(map)) { ports_.duelist.stop(); transfer_ = Transfer{*ev.forced, map, false, now}; }
        }
        if (frame.command == 123 && ev.map_reply) see_reply(*ev.map_reply, io);
        else if (!run_ && !transfer_ && io.view.fresh_for(io.view.session)) {
            // Đang ở trong trận mà chưa biết: bộ não dựng lại sau khi người trả nhân vật.
            if (arena(here(io))) { begin(here(io), now); done_ = day_; }
        }
        if (frame.command == 50061 && ev.activity.board && run_) see_board(*ev.activity.board, now);
        if (run_ || now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!enabled()) return;
        const auto why = blocked(io);
        if (why != skipped_) { skipped_ = why; if (!why.empty()) std::cout << "faction-battle=SKIP reason=" << why << "\n" << std::flush; }
        if (!why.empty()) reason_ = why;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        ports_.duelist.stop();
        if (pending_) (void)close(finish, contracts::RequestPhase::indeterminate, "faction battle lost receipt; no replay");
        run_.reset(); transfer_.reset(); menu_.reset();
        moving_ = false; page_ = 0;
    }
    [[nodiscard]] std::string memory() const override {
        if (day_ < 0) return {};
        return "1 " + std::to_string(done_) + " .";
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0;
        std::int64_t done = -1;
        std::string end;
        if (!(in >> version >> done >> end) || version != 1 || end != "." || done < -1) return false;
        done_ = done;
        return true;
    }
};
} // namespace
std::unique_ptr<Activity> make_faction_battle(std::shared_ptr<const contracts::GameData> data, FactionBattlePorts ports) {
    return std::make_unique<FactionBattle>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
