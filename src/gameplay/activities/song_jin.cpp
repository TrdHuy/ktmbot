// make_song_jin: hoạt động Tống Kim (KiemTheMobile#390, AGENTS.md mục "Tống Kim"). Ngoài trận: chờ đủ điều kiện (blocked), tới NPC báo danh
// (register_now). Trong trận: battle(), theo bảng 50061 mà chờ, đánh, hay ra về. Việc đánh giao hết cho Duelist bằng phép ngắn hạn giao lại mỗi nhịp;
// ở đây không gửi chiêu nào. Luật server viết tắt: B = Battle_SongJin.cs.
#include "contract/song_jin.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <utility>

namespace ktmbot::gameplay::activities {
const contracts::SongJinDef* song_jin_tier(const std::vector<contracts::SongJinDef>& defs, int level) {
    for (const auto& d : defs)
        if (level >= d.min_level && level <= d.max_level) return level == d.max_level ? nullptr : &d;
    return nullptr;
}
std::optional<std::int64_t> song_jin_slot(const contracts::SongJinDef& def, int weekday, std::int64_t day_ms) {
    if (std::find(def.days.begin(), def.days.end(), weekday) == def.days.end()) return {};
    const auto before = std::int64_t(def.register_ms);
    for (const auto& [hour, minute] : def.opens) {
        const auto open = (std::int64_t(hour) * 60 + minute) * 60000;
        if (day_ms >= open - before && day_ms < open + before) return open;
    }
    return {};
}
int song_jin_side(const contracts::SongJinDef& def, std::int64_t role, std::optional<std::pair<int, int>> counts) {
    const auto has = [&](int camp) { return std::any_of(def.doors.begin(), def.doors.end(), [&](const auto& d) { return d.camp == camp; }); };
    int side = role % 2 == 0 ? kSongCamp : kJinCamp;
    if (counts && counts->first != counts->second) side = counts->first < counts->second ? kSongCamp : kJinCamp;
    if (has(side)) return side;
    const int other = kSongCamp + kJinCamp - side;
    return has(other) ? other : 0;
}
namespace {
std::string trimmed(const std::string& s) {
    const char* edge = " \t\r\n:";
    const auto from = s.find_first_not_of(edge);
    return from == std::string::npos ? std::string{} : s.substr(from, s.find_last_not_of(edge) - from + 1);
}
std::optional<int> whole(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == ':')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.remove_suffix(1);
    int n = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
    return error == std::errc{} && end == s.data() + s.size() ? std::optional(n) : std::nullopt;
}
} // namespace
SongJinBoard song_jin_board(const std::string& name, const std::string& detail, const std::vector<std::string>& lines) {
    SongJinBoard out;
    const auto title = trimmed(name);
    const std::string_view clock = "TIME|", tally = "Tích Lũy";
    std::optional<int> left;
    if (detail.starts_with(clock)) left = whole(std::string_view(detail).substr(clock.size()));
    if (left) out.seconds = *left;
    if (title == "Chiến trường sẽ bắt đầu sau") out.phase = SongJinPhase::waiting;
    else if (title == "Tống Kim Công Báo") out.phase = left && *left > 0 ? SongJinPhase::fighting : SongJinPhase::over;
    else if (title == "Thời gian nhận thưởng còn") out.phase = SongJinPhase::over;
    for (const auto& line : lines) {
        if (!line.starts_with(tally)) continue;
        if (const auto n = whole(std::string_view(line).substr(tally.size()))) out.score = *n;
    }
    return out;
}

namespace {
using ktmcore::serialization::List;
using ktmcore::serialization::Object;
constexpr std::int64_t kDayMs = 86400000;
constexpr std::uint64_t kDialogGapMs = 600;      // KTGlobal.DialogClickDelay 500 ms, chừa 100 ms
constexpr std::uint64_t kBoardMs = 20000;        // bảng tới mỗi 5 giây; im quá chừng này thì coi như không biết đang ở giai đoạn nào
constexpr std::uint64_t kSettledMs = 10000;      // người vào map nhận bảng của cả ba trận (B:2189): hết trận phải đúng qua hai lần gửi mới ra về
constexpr std::uint64_t kAwayMs = 60000;         // tới nơi không thấy ai: chừng này mới xét lại chỗ đó
constexpr float kTalkRange = 100;                // KTLuaLib_Player.cs:1000
constexpr float kStandRange = 50;                // đứng hẳn bên trong tầm trên
constexpr float kArrived = 200;
constexpr int kAward = -1, kLeave = -2, kCrate = -3;   // lựa chọn của NPC nhận thưởng (B:1397-1415), viết cứng trong mã server

template<class T> const T* get(const Object& row, int key) {
    for (const auto& [tag, value] : row) if (tag == key) return std::get_if<T>(&value.data);
    return nullptr;
}
std::int64_t number(const Object& row, int key, std::int64_t fallback = 0) {
    const auto* n = get<std::int64_t>(row, key);
    return n ? *n : fallback;
}
float apart(contracts::Point a, contracts::Point b) { return std::hypot(float(a.x - b.x), float(a.y - b.y)); }
// "Tống [ <color=red>3 : 2</color> ] Kim". Có hai dòng như vậy (hai bậc) thì không biết dòng nào của mình: nullopt.
std::optional<std::pair<int, int>> people(const std::string& text) {
    const std::string mark = "Tống [";
    const auto at = text.find(mark);
    if (at == std::string::npos || text.find(mark, at + 1) != std::string::npos) return {};
    std::string plain;
    bool tag = false;
    for (std::size_t i = at + mark.size(); i < text.size() && (tag || text[i] != ']'); ++i) {
        if (text[i] == '<') tag = true;
        if (!tag) plain += text[i];
        if (text[i] == '>') tag = false;
    }
    const auto colon = plain.find(':');
    if (colon == std::string::npos) return {};
    const auto song = whole(std::string_view(plain).substr(0, colon)), jin = whole(std::string_view(plain).substr(colon + 1));
    return song && jin ? std::optional(std::pair{*song, *jin}) : std::nullopt;
}

class SongJin final : public Activity {
    enum class Step { talk, enter, award, leave, map, gate, revive };
    struct Pending { contracts::ProtocolRequest request; Step step = Step::talk; std::int64_t actor = -1; std::uint64_t serial = 0; };
    struct Menu { std::int64_t id = 0, actor = -1; std::string text; std::set<std::int64_t> choices; std::uint64_t serial = 0; };
    struct Transfer { Object fields; int map = 0; bool sent = false; std::uint64_t at = 0; };
    struct Run {
        const contracts::SongJinDef* def = nullptr;
        SongJinBoard board;
        std::uint64_t board_at = 0, over_since = 0, wait_until = 0;
        int score = 0, award_tries = 0;
        bool down = false;
        std::string leaving;                        // lý do đang ra về, để log một lần
        std::map<std::size_t, std::uint64_t> empty; // chỗ trong def->foes đã tới mà không thấy ai, tới lúc nào thì xét lại
        int guarding = 0;
    };

    const std::string id_ = "song_jin";
    SongJinPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::vector<contracts::SongJinDef> defs_;
    bool active_ = false, failed_ = false, moving_ = false;
    std::string reason_ = "chờ giờ máy chủ", skipped_;
    std::uint64_t next_ = 0, reviewed_at_ = 0, sequence_ = 0, clicked_at_ = 0, serial_ = 0, answered_ = 0;
    std::uint32_t attempts_ = 0;
    std::optional<Pending> pending_;
    std::optional<Menu> menu_;
    std::optional<std::int64_t> box_;               // hộp xác nhận server vừa mở lúc xin rời trận
    std::optional<Transfer> transfer_;
    std::optional<Run> run_;
    std::set<int> refused_;                         // phe đã bị từ chối ở trận này
    int side_ = 0;
    std::int64_t trying_ = -1;                      // trận đang báo danh (ngày * kDayMs + giờ mở)
    std::int64_t server_ms_ = 0;
    std::uint64_t server_at_ = 0;
    // ----- Trí nhớ -----
    std::int64_t day_ = -1, done_ = -1;             // done_: trận đã vào hoặc đã thôi
    int today_ = 0;

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    static std::int64_t role(const GameIo& io, int tag) { return io.view.server_state->character.role.number(tag); }
    static int here(const GameIo& io) { return int(role(io, 12)); }
    static contracts::Point position(const GameIo& io) { return {int(role(io, 13)), int(role(io, 14))}; }
    [[nodiscard]] bool enabled() const { return config_ && config_->flag("activity_song_jin"); }
    [[nodiscard]] const contracts::SongJinDef* battle_at(int map) const {
        for (const auto& d : defs_) if (d.map == map) return &d;
        return nullptr;
    }
    // Trận đang báo danh hoặc vừa mở, tính ra một số duy nhất; -1 là không có.
    [[nodiscard]] std::int64_t slot(const contracts::SongJinDef& def, std::uint64_t now) const {
        const auto at = server_ms_ + std::int64_t(now - server_at_), day = at / kDayMs;
        const auto open = song_jin_slot(def, int(day % 7) + 1, at % kDayMs);   // SCClientHeart.Ticks tính từ 1/1/0001, là thứ Hai
        return open ? day * kDayMs + *open : -1;
    }
    static int free_slots(const GameIo& io) {
        int used = 0;
        for (const auto& row : io.view.server_state->goods.storage.rows(0)) if (number(row, 3, -1) < 0) ++used;
        return int(role(io, 25)) - used;
    }
    // Vì sao chưa đi được; rỗng là đi được. Gồm cả giờ.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!enabled()) return "đang tắt";
        if (defs_.empty()) return "config server không có Tống Kim";
        if (day_ < 0) return "chờ giờ máy chủ";
        const auto* def = song_jin_tier(defs_, int(role(io, 5)));
        if (!def) return "không có chiến trường tính điểm cho cấp này";
        if (def->doors.empty()) return "server không có chỗ báo danh cho cấp này";
        if (role(io, 4) <= 0) return "chưa vào môn phái";
        if (today_ >= config_->integer("song_jin_per_day")) return "đủ số trận hôm nay";
        const auto now = slot(*def, io.now_ms);
        if (now < 0) return "chờ giờ báo danh";
        if (now == done_) return "đã xong trận giờ này";
        if (free_slots(io) < kSongJinBagSlots) return "túi cần trống " + std::to_string(kSongJinBagSlots) + " ô";
        return {};
    }

    // ----- Ghi ý định -----
    void fail(const std::string& why) { failed_ = true; reason_ = why; ports_.duelist.stop(); std::cout << "song-jin=FAIL reason=" << why << "\n" << std::flush; }
    bool open(GameIo& io, Step step, std::int64_t actor, const std::string& before) {
        static constexpr const char* names[] = {"talk", "enter", "talk", "leave", "map", "map", "revive"};
        const std::string name = names[int(step)];
        const auto& s = io.view.session;
        Pending p{{s, "song_jin." + name, "song-jin-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" +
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
            const bool wanted = pending_->step == Step::enter || pending_->step == Step::leave;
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
        menu_.reset(); box_.reset();
        const auto* def = battle_at(here(io));
        if (def && !run_) {
            begin(def, io.now_ms);
            ++today_;
            done_ = trying_ >= 0 ? trying_ : slot(*def, io.now_ms);
            trying_ = -1; refused_.clear(); side_ = 0;
            std::cout << "song-jin=ENTER camp=" << role(io, 51) << " round=" << today_ << " map=" << def->map << "\n" << std::flush;
        } else if (!def && run_) {
            std::cout << "song-jin=LEAVE reason=" << (run_->leaving.empty() ? "server" : run_->leaving) << " score=" << run_->score << "\n" << std::flush;
            ports_.duelist.stop();
            run_.reset();
        }
    }
    void begin(const contracts::SongJinDef* def, std::uint64_t now) { run_.emplace(); run_->def = def; run_->board_at = now; next_ = 0; }

    // ----- Đi lại -----
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) { fail("movement: " + ports_.mover.status().reason); return TickResult::failed; }
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    // Chỗ đặt chân gần at nhất trong tầm near. Dữ liệu server có chỗ nằm trên ô bị chặn (tâm cổng phe Kim ở 1641), đi thẳng
    // tới đó thì Mover không có đường. Không có ô nào thì trả lại at, để Mover báo không có đường.
    [[nodiscard]] contracts::Point foot(int map, contracts::Point at, float near) const {
        const auto* info = data_->map(map);
        if (!info || info->cell <= 0 || info->walkable.size() != std::size_t(info->cols) * std::size_t(info->rows)) return at;
        const int cell = info->cell, col = at.x / cell, row = at.y / cell, span = int(near) / cell + 1;
        const auto open = [&](int x, int y) { return x >= 0 && y >= 0 && x < info->cols && y < info->rows && info->walkable[std::size_t(x) * std::size_t(info->rows) + std::size_t(y)] == 1; };
        if (open(col, row)) return at;
        auto best = at;
        float least = near;
        for (int x = col - span; x <= col + span; ++x)
            for (int y = row - span; y <= row + span; ++y) {
                const contracts::Point p{x * cell + cell / 2, y * cell + cell / 2};
                if (open(x, y) && apart(p, at) < least) { best = p; least = apart(p, at); }
            }
        return best;
    }
    // Tới trong tầm near của at. nullopt: đã tới. idle: không có đường.
    std::optional<TickResult> reach(GameIo& io, int map, contracts::Point at, float near, const char* why) {
        // Đi cho hết đường: lệnh dừng thì server bỏ qua tọa độ client, giữ nhân vật ở chỗ server đang tính, chậm hơn bot
        // (KT_TCPHandler_Moving.cs:204), nên NPC báo "Khoảng cách quá xa".
        if (moving_) return drive_mover(io);
        if (here(io) == map && apart(position(io), at) < near) return {};
        if (!ports_.mover.go({map, foot(map, at, near), 0, why})) return TickResult::idle;
        moving_ = true;
        return drive_mover(io);
    }

    // ----- Hội thoại -----
    [[nodiscard]] static std::int64_t resident(const GameIo& io, int npc, contracts::Point at) {
        std::int64_t best = -1;
        float least = kTalkRange * 2;
        for (const auto& [id, who] : io.view.server_state->population.residents) {
            if (!who || (npc && who->number(2) != npc)) continue;
            const float away = apart({int(who->number(5)), int(who->number(6))}, at);
            if (away < least) { least = away; best = id; }
        }
        return best;
    }
    [[nodiscard]] bool menu_of(std::int64_t actor) const { return menu_ && menu_->actor == actor && menu_->serial > answered_; }
    TickResult talk(GameIo& io, std::int64_t actor) {
        if (!open(io, Step::talk, actor, "actor=" + std::to_string(actor) + ";map=" + std::to_string(here(io)))) return TickResult::idle;
        clicked_at_ = io.now_ms;
        box_.reset();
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
    TickResult give_up(const std::string& why) {
        std::cout << "song-jin=SKIP reason=" << why << "\n" << std::flush;
        if (trying_ >= 0) done_ = trying_;
        trying_ = -1; refused_.clear(); side_ = 0; reason_ = why;
        if (moving_) ports_.mover.cancel();
        return TickResult::idle;
    }
    TickResult refuse(const std::string& text) {
        std::cout << "song-jin=REFUSED camp=" << side_ << " text=" << text << "\n" << std::flush;
        refused_.insert(side_);
        side_ = 0;
        return TickResult::working;
    }
    TickResult register_now(GameIo& io) {
        const auto* def = song_jin_tier(defs_, int(role(io, 5)));
        const auto now = slot(*def, io.now_ms);
        if (trying_ != now) { trying_ = now; refused_.clear(); side_ = 0; }
        if (!side_) {
            contracts::SongJinDef left = *def;
            std::erase_if(left.doors, [&](const auto& d) { return refused_.contains(d.camp); });
            side_ = song_jin_side(left, io.view.session.role_id, {});
            if (!side_) return give_up("bị từ chối ở mọi phe");
        }
        reason_ = side_ == kSongCamp ? "tới báo danh phe Tống" : "tới báo danh phe Kim";
        // NPC của phe này: ở map đang đứng trước, rồi theo thứ tự trong config; lấy chỗ đầu tiên Mover đi được.
        struct Spot { const contracts::SongJinDoor* door; contracts::Point at; };
        std::vector<Spot> spots;
        for (const auto& d : def->doors) {
            if (d.camp != side_) continue;
            for (const auto& s : data_->npcs(d.npc)) if (s.map == d.map) { spots.push_back({&d, s.at}); break; }
        }
        std::stable_sort(spots.begin(), spots.end(), [&](const Spot& a, const Spot& b) { return (a.door->map == here(io)) > (b.door->map == here(io)); });
        for (const auto& s : spots) {
            if (here(io) == s.door->map && apart(position(io), s.at) < kStandRange && !moving_) return at_door(io, *def, *s.door, s.at);
            const auto r = reach(io, s.door->map, s.at, kStandRange, "song_jin register");
            if (!r) return TickResult::working;
            if (*r != TickResult::idle) return *r;
        }
        return refuse("không có đường tới NPC báo danh");
    }
    TickResult at_door(GameIo& io, const contracts::SongJinDef& def, const contracts::SongJinDoor& door, contracts::Point at) {
        const auto actor = resident(io, door.npc, at);
        if (actor < 0) { reason_ = "chờ thấy NPC báo danh"; return TickResult::idle; }
        if (clicked_at_ && io.now_ms < clicked_at_ + kDialogGapMs) return TickResult::working;
        if (!menu_of(actor)) return talk(io, actor);
        // Hội thoại nói số người hai phe: phe kia ít hơn và chưa từ chối thì sang đó, trước khi báo danh.
        if (refused_.empty())
            if (const int fewer = song_jin_side(def, io.view.session.role_id, people(menu_->text)); fewer && fewer != side_) {
                refused_.insert(side_);
                side_ = fewer;
                answered_ = menu_->serial;
                return TickResult::working;
            }
        const auto text = menu_->text;
        // Script Lua: lựa chọn n đi trên dây là -n (Lua_NPCDialog.cs:59).
        const auto r = choose(io, Step::enter, -std::int64_t(door.selection));
        if (!r) { answered_ = menu_->serial; return refuse("hội thoại không có lựa chọn báo danh: " + text); }
        if (*r == TickResult::working) std::cout << "song-jin=REGISTER camp=" << side_ << " tier=" << def.tier << "\n" << std::flush;
        return *r;
    }

    // ----- Trong trận -----
    [[nodiscard]] SongJinPhase phase(std::uint64_t now) const { return now > run_->board_at + kBoardMs ? SongJinPhase::unknown : run_->board.phase; }
    // Còn trong khu của phe: gần NPC của phe không quá quãng từ đó tới cổng.
    [[nodiscard]] bool in_camp(const GameIo& io, int camp) const {
        const auto gate = run_->def->gates.find(camp);
        const auto clerks = run_->def->clerks.find(camp);
        if (gate == run_->def->gates.end() || clerks == run_->def->clerks.end() || clerks->second.empty()) return false;
        contracts::Point centre{0, 0};
        for (const auto& p : clerks->second) { centre.x += p.x; centre.y += p.y; }
        centre.x /= int(clerks->second.size()); centre.y /= int(clerks->second.size());
        return apart(position(io), centre) <= apart(gate->second.at, centre) + 2 * float(gate->second.radius);
    }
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
        moving_ = false;
        reason_ = "ngã, chờ sống lại";
        if (!run_->down) { run_->down = true; std::cout << "song-jin=DOWN score=" << run_->score << "\n" << std::flush; }
        if (io.now_ms < next_) return TickResult::working;
        next_ = io.now_ms + ms("decision_ms");
        const auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.revive(1);
        if (!packet || !open(io, Step::revive, -1, "map=" + std::to_string(here(io)) + ";hp=0")) return TickResult::working;
        return io.send(packet->command, packet->body) ? TickResult::working : unsent(io);
    }
    TickResult through_gate(GameIo& io, const contracts::SongJinGate& gate) {
        reason_ = "ra cổng chiến trường";
        if (const auto r = reach(io, run_->def->map, gate.at, float(gate.radius) * 0.6f, "song_jin gate")) return *r;
        if (io.now_ms < next_) return TickResult::working;
        next_ = io.now_ms + ms("decision_ms");
        auto fields = io.view.server_state->transition.portal(io.view.session.role_id, gate.id, run_->def->map, gate.at.x, gate.at.y, ++attempts_, true);
        auto body = fields ? ktmcore::serialization::encode_message(io.schema, "scmap_change", *fields) : std::nullopt;
        if (!body || !open(io, Step::gate, -1, "gate=" + std::to_string(gate.id) + ";map=" + std::to_string(run_->def->map))) return TickResult::working;
        return io.send(123, *body) ? TickResult::working : unsent(io);
    }
    // Chỗ sẽ đứng đánh: gần tướng phe mình khi còn thiếu điểm, không thì chỗ quái phe kia gần nhất.
    [[nodiscard]] std::optional<std::pair<std::size_t, bool>> post(const GameIo& io, int camp, bool guard) {
        const auto& foes = run_->def->foes;
        const auto me = position(io);
        const auto elapsed = run_->def->fight_ms - std::min<std::uint64_t>(run_->def->fight_ms, std::uint64_t(std::max(run_->board.seconds, 0)) * 1000);
        const auto& seen = io.view.server_state->population.monsters;
        const auto someone = [&](const contracts::SongJinFoe& f) {
            return std::any_of(seen.begin(), seen.end(), [&](const auto& m) {
                return m.second && m.second->number(9) > 0 && m.second->number(12) == f.camp && (!f.general || m.second->number(11) == f.monster) &&
                       apart({int(m.second->number(6)), int(m.second->number(7))}, f.at) <= float(kSongJinGuardRange);
            });
        };
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < foes.size(); ++i) {
            const auto& f = foes[i];
            if (guard ? !(f.general && f.camp == camp && f.after_ms <= elapsed) : (f.camp == camp || f.general)) continue;
            if (const auto it = run_->empty.find(i); it != run_->empty.end() && io.now_ms < it->second) continue;
            if (apart(me, f.at) < kArrived && !someone(f)) { run_->empty[i] = io.now_ms + kAwayMs; continue; }
            if (!best || apart(me, f.at) < apart(me, foes[*best].at)) best = i;
        }
        return best ? std::optional(std::pair{*best, guard}) : std::nullopt;
    }
    TickResult fight(GameIo& io, int camp) {
        const auto& def = *run_->def;
        if (in_camp(io, camp)) {
            ports_.duelist.stop();
            if (duelist_busy(io)) return failed_ ? TickResult::failed : TickResult::working;
            return through_gate(io, def.gates.at(camp));
        }
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || r == TickResult::failed) return r; }
        auto spot = run_->score < def.award_points ? post(io, camp, true) : std::nullopt;
        if (!spot) spot = post(io, camp, false);
        const bool guard = spot && spot->second;
        const int monster = guard ? def.foes[spot->first].monster : 0;
        if (monster != run_->guarding) { run_->guarding = monster; if (monster) std::cout << "song-jin=GUARD monster=" << monster << "\n" << std::flush; }
        reason_ = guard ? "đang giữ tướng phe mình" : "đang đánh";
        reason_ += ", " + std::to_string(run_->score) + " điểm";
        const DuelGoal goal{kSongJinEvent, def.map, io.now_ms + kDuelLeaseMs, spot ? foot(def.map, def.foes[spot->first].at, kArrived) : contracts::Point{}, guard ? kSongJinGuardRange : 0, id_};
        if (!ports_.duelist.fight(goal)) { reason_ = ports_.duelist.status().reason; return TickResult::idle; }
        if (ports_.duelist.tick(io) == TickResult::failed) { fail("duel: " + ports_.duelist.status().reason); return TickResult::failed; }
        return TickResult::working;
    }
    // Tới NPC của phe: nhận thưởng khi đủ điểm, rồi rời trận.
    TickResult go_home(GameIo& io, int camp, const char* why, bool award) {
        auto& run = *run_;
        if (run.leaving != why) { run.leaving = why; std::cout << "song-jin=GO-HOME reason=" << why << " score=" << run.score << "\n" << std::flush; }
        ports_.duelist.stop();
        if (duelist_busy(io)) return failed_ ? TickResult::failed : TickResult::working;
        reason_ = award ? "hết trận, đi nhận thưởng" : "đang rời trận";
        const auto clerks = run.def->clerks.find(camp);
        if (clerks == run.def->clerks.end() || clerks->second.empty()) { reason_ = "không có NPC rời trận, chờ server đưa về"; return halt(io); }
        const auto at = *std::min_element(clerks->second.begin(), clerks->second.end(), [&](auto a, auto b) { return apart(position(io), a) < apart(position(io), b); });
        if (const auto r = reach(io, run.def->map, at, kStandRange, "song_jin clerk")) return *r;
        if (io.now_ms < run.wait_until || (clicked_at_ && io.now_ms < clicked_at_ + kDialogGapMs)) return TickResult::working;
        const auto actor = resident(io, 0, at);
        if (actor < 0) return TickResult::idle;
        if (!menu_of(actor)) return talk(io, actor);
        if (award && menu_->choices.contains(kCrate)) {   // B:1406-1411: server chưa cho nhận
            answered_ = menu_->serial;
            run.wait_until = io.now_ms + kSettledMs;
            return TickResult::working;
        }
        if (award && run.award_tries < 2 && menu_->choices.contains(kAward)) {
            ++run.award_tries;
            std::cout << "song-jin=AWARD score=" << run.score << " try=" << run.award_tries << "\n" << std::flush;
            if (const auto r = choose(io, Step::award, kAward)) return *r;
        }
        if (const auto r = choose(io, Step::leave, kLeave)) return *r;
        answered_ = menu_->serial;
        run.wait_until = io.now_ms + kSettledMs;
        return TickResult::working;
    }
    TickResult battle(GameIo& io) {
        auto& run = *run_;
        const int camp = int(role(io, 51));
        if (role(io, 16) <= 0) return revive(io);
        run.down = false;
        if (camp != kSongCamp && camp != kJinCamp) { reason_ = "server không xếp phe"; return halt(io); }
        if (!enabled()) return go_home(io, camp, "switched-off", false);
        const auto now_phase = phase(io.now_ms);
        if (now_phase != SongJinPhase::over) run.over_since = 0;
        if (now_phase == SongJinPhase::fighting) { run.leaving.clear(); return fight(io, camp); }
        ports_.duelist.stop();
        if (now_phase == SongJinPhase::over) {
            if (!run.over_since) run.over_since = io.now_ms;
            if (io.now_ms < run.over_since + kSettledMs) { reason_ = "hết giờ đánh"; return halt(io); }
            return go_home(io, camp, "over", run.score >= run.def->award_points);
        }
        reason_ = now_phase == SongJinPhase::waiting ? "chờ trận bắt đầu" : "chưa rõ trận đang ở giai đoạn nào, không đánh";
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
            return run_ ? TickResult::working : refuse("NPC báo danh không mở hội thoại");
        case Step::enter: {
            if (!answered && !late) return TickResult::working;
            const auto text = answered ? menu_->text : std::string("NPC không trả lời");
            if (answered) answered_ = menu_->serial;
            if (end(P::rejected, answered ? "server dialog=" + std::to_string(menu_->id) : state) == TickResult::failed) return TickResult::failed;
            return refuse(text);
        }
        case Step::award:                          // server đóng hội thoại; mở lại sẽ thấy còn nhận được không
            if (io.now_ms < clicked_at_ + 2 * kDialogGapMs) return TickResult::working;
            return end(P::confirmed, "server dialog closed; reopen shows whether it was given");
        case Step::leave:
            if (box_) {
                const auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.answer(*std::exchange(box_, std::nullopt), 0, true, U"");
                if (packet) (void)io.send(packet->command, packet->body);   // cùng ý định rời trận đang mở
                return TickResult::working;
            }
            return late ? end(P::rejected, state) : TickResult::working;
        case Step::gate: return late ? end(P::rejected, "server did not move role") : TickResult::working;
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
        const auto day = at / kDayMs;
        if (day_ >= 0 && day != day_) today_ = 0;
        day_ = day;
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
        std::vector<std::string> lines;
        if (const auto* list = get<List>(row, 3)) for (const auto& v : *list) if (const auto* s = std::get_if<std::string>(&v.data)) lines.push_back(*s);
        const auto board = song_jin_board(name ? *name : "", detail ? *detail : "", lines);
        static constexpr const char* names[] = {"unknown", "waiting", "fighting", "over"};
        if (board.phase != run_->board.phase) std::cout << "song-jin=PHASE " << names[int(board.phase)] << " seconds=" << board.seconds << "\n" << std::flush;
        if (board.score >= 0 && board.score != run_->score) {
            if (board.score / 100 != run_->score / 100) std::cout << "song-jin=SCORE " << board.score << "\n" << std::flush;
            run_->score = board.score;
        }
        run_->board = board; run_->board_at = now;
        if (board.phase != SongJinPhase::fighting) ports_.duelist.stop();   // thôi đánh ngay, không chờ nhịp sau
    }
public:
    SongJin(std::shared_ptr<const contracts::GameData> data, SongJinPorts ports) : ports_(ports), data_(std::move(data)) { if (data_) defs_ = data_->song_jin(); }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    void set_active(bool active) override { active_ = active; }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};   // như Tiêu Dao Cốc: ăn, uống như lúc đánh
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
        if (defs_.empty() || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        if (frame.command == 23) heart(frame, now);
        if (frame.command == 50005 && ev.dialog_row) see_menu(*ev.dialog_row);
        if (frame.command == 50060 && pending_ && pending_->step == Step::leave && ev.profile.row) box_ = number(*ev.profile.row, 1);
        if (frame.command == 162 && ev.forced) {
            const auto map = int(number(*ev.forced, 3));
            if (run_ || battle_at(map)) { ports_.duelist.stop(); transfer_ = Transfer{*ev.forced, map, false, now}; }
        }
        if (frame.command == 123 && ev.map_reply) see_reply(*ev.map_reply, io);
        else if (!run_ && !transfer_ && io.view.fresh_for(io.view.session)) {
            // Đang ở trong trận mà chưa biết: bộ não dựng lại sau khi người trả nhân vật. Trận này đã đếm lúc vào.
            if (const auto* def = battle_at(here(io))) begin(def, now);
        }
        if (frame.command == 161 && ev.relocation && ev.relocation->id == io.view.session.role_id && pending_ && pending_->step == Step::gate)
            (void)close(io.finish, contracts::RequestPhase::confirmed, "server moved role to x=" + std::to_string(ev.relocation->x) + ";y=" + std::to_string(ev.relocation->y));
        if (frame.command == 50061 && ev.activity.board && run_) see_board(*ev.activity.board, now);
        if (run_ || now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!enabled()) return;
        const auto why = blocked(io);
        if (why != skipped_) { skipped_ = why; if (!why.empty()) std::cout << "song-jin=SKIP reason=" << why << "\n" << std::flush; }
        if (!why.empty()) reason_ = why;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        ports_.duelist.stop();
        if (pending_) (void)close(finish, contracts::RequestPhase::indeterminate, "song jin lost receipt; no replay");
        run_.reset(); transfer_.reset(); menu_.reset(); box_.reset();
        moving_ = false; trying_ = -1; side_ = 0; refused_.clear();
    }
    [[nodiscard]] std::string memory() const override {
        if (day_ < 0) return {};
        return "1 " + std::to_string(day_) + " " + std::to_string(today_) + " " + std::to_string(done_) + " .";
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0, today = 0;
        std::int64_t day = -1, done = -1;
        std::string end;
        if (!(in >> version >> day >> today >> done >> end) || version != 1 || end != "." || day < 0 || today < 0) return false;
        if (day_ < 0) day_ = day;                    // nhịp tim kế tiếp thấy ngày khác thì về 0
        if (day == day_) today_ = today;
        done_ = done;
        return true;
    }
};
} // namespace
std::unique_ptr<Activity> make_song_jin(std::shared_ptr<const contracts::GameData> data, SongJinPorts ports) {
    return std::make_unique<SongJin>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
