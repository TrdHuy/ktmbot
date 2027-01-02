// make_song_jin: hoạt động Tống Kim (KiemTheMobile#390, AGENTS.md mục "Tống Kim"). Ngoài trận: chờ đủ điều kiện (blocked), tới NPC báo danh
// (register_now). Trong trận: battle(), theo bảng 50061 mà chờ, đánh, hay ra về. Việc đánh giao hết cho Duelist bằng phép ngắn hạn giao lại mỗi nhịp;
// ở đây không gửi chiêu nào. Luật server viết tắt: B = Battle_SongJin.cs.
#include "contract/song_jin.hpp"
#include "bag_tidy.hpp"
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
std::optional<std::int64_t> song_jin_chance(const contracts::SongJinDef& def, std::int64_t server_ms, int today, int per_day, std::int64_t done) {
    constexpr std::int64_t kDay = 86400000;
    if (per_day <= 0) return {};
    const auto first = server_ms / kDay;
    for (auto day = first; day <= first + 1; ++day) {
        const int weekday = int(day % 7) + 1;
        if (day != first && weekday == 1) break;                 // tuần Thương Hội mới
        if (day == first && today >= per_day) continue;
        if (std::find(def.days.begin(), def.days.end(), weekday) == def.days.end()) continue;
        for (const auto& [hour, minute] : def.opens) {
            const auto at = day * kDay + (std::int64_t(hour) * 60 + minute) * 60000;
            if (at != done && server_ms < at + std::int64_t(def.register_ms)) return at;
        }
    }
    return {};
}
namespace {
bool among(const std::vector<int>& all, int code) { return std::find(all.begin(), all.end(), code) != all.end(); }
}
bool song_jin_drops(const contracts::SongJinDef& def, const std::vector<int>& droppers) {
    return !def.doors.empty() && std::all_of(def.doors.begin(), def.doors.end(), [&](const auto& door) {
        return std::any_of(def.foes.begin(), def.foes.end(), [&](const auto& f) { return !f.general && f.camp != door.camp && among(droppers, f.monster); });
    });
}
std::optional<std::size_t> song_jin_post(const contracts::SongJinDef& def, int camp, contracts::Point me, const std::set<std::size_t>& skip, const std::vector<int>& wanted) {
    std::optional<std::size_t> best, chosen;
    const auto away = [&](std::size_t i) { return std::hypot(double(def.foes[i].at.x) - me.x, double(def.foes[i].at.y) - me.y); };
    for (std::size_t i = 0; i < def.foes.size(); ++i) {
        const auto& f = def.foes[i];
        if (f.general || f.camp == camp || skip.contains(i)) continue;
        if (!best || away(i) < away(*best)) best = i;
        if (among(wanted, f.monster) && (!chosen || away(i) < away(*chosen))) chosen = i;
    }
    return chosen ? chosen : best;
}
SongJinMove song_jin_move(const SongJinScene& s) {
    if (s.talking || (s.must && s.left_ms <= kSongJinLastMs)) return SongJinMove::errand;
    if (s.close) return SongJinMove::fight;
    if (s.foes > s.friends + 1 && !(s.must && s.waited_ms >= kSongJinWaitMs)) return SongJinMove::fight;
    return SongJinMove::errand;
}
bool song_jin_take(const SongJinDrop& drop, int free, const std::map<int, int>& missing) {
    if (drop.danger || drop.away > kSongJinLootReach) return false;
    int wait = 0;
    for (const auto& [item, n] : missing) wait += std::max(n, 0);
    const auto it = missing.find(drop.item);
    if (it != missing.end() && it->second > 0) return free >= 1;
    return free - 1 >= kSongJinBagSlots + wait;
}
bool song_jin_beyond(int dropped, int killed) { return killed == 0 && dropped >= kSongJinTries; }

namespace {
using ktmcore::serialization::List;
using ktmcore::serialization::Object;
constexpr std::int64_t kDayMs = 86400000;
constexpr std::uint64_t kDialogGapMs = 600;      // KTGlobal.DialogClickDelay 500 ms, chừa 100 ms
constexpr std::uint64_t kBoardMs = 20000;        // bảng tới mỗi 5 giây; im quá chừng này thì coi như không biết đang ở giai đoạn nào
constexpr int kGateRefusals = 2;                 // bấy nhiêu lần liền không qua được cổng thì đi lại từ NPC của phe
constexpr std::uint64_t kSettledMs = 10000;      // người vào map nhận bảng của cả ba trận (B:2189): hết trận phải đúng qua hai lần gửi mới ra về
constexpr std::uint64_t kAwayMs = 60000;         // tới nơi không thấy ai: chừng này mới xét lại chỗ đó
constexpr float kTalkRange = 100;                // KTLuaLib_Player.cs:1000
constexpr float kStandRange = 50;                // đứng hẳn bên trong tầm trên
constexpr float kArrived = 200;
constexpr std::uint64_t kBeatMs = 5000;          // hai nhịp cách nhau hơn chừng này thì phần dư không tính vào thời gian hoãn
constexpr float kGainPx = 200;                   // một chuyến đi tới gần NPC thêm chừng này mới là có tiến triển
constexpr int kStalls = 3, kIdleVisits = 5;      // đi chừng này lần không tiến triển; tới NPC chừng này lần mà việc không xong: thôi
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
        // ----- Việc Thương Hội, nhặt đồ (KiemTheMobile#466) -----
        bool going = false, talking = false, no_errand = false, no_loot = false;
        int refusals = 0;                           // số lần liền server không cho qua cổng
        int falls = 0, stalls = 0, idle_visits = 0;
        float nearest = 0;                          // gần NPC nhất từng tới trong chuyến này
        std::uint64_t waited = 0, beat = 0;
        std::int64_t taking = 0;                    // món đang nhặt
        int taking_item = 0, had = 0;
        std::set<std::pair<std::int64_t, std::string>> left;   // món bỏ và vì sao, mỗi cặp ghi log một lần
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
    int room_ = 0;                                  // bag_slots()
    // ----- Trí nhớ -----
    std::int64_t day_ = -1, done_ = -1;             // done_: trận đã vào hoặc đã thôi
    int today_ = 0;
    struct Beyond { int level = 0; std::int64_t week = 0; };
    std::map<int, Beyond> beyond_;                  // món mà quái rơi nó quá sức, ở cấp và tuần nào
    mutable std::map<int, std::string> told_;       // vì sao không còn trận cho nhiệm vụ này, đã ghi log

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
    // Vì sao hôm nay không đi trận nữa, chưa xét giờ và túi; rỗng là đi được.
    [[nodiscard]] std::string unfit(const GameIo& io) const {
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
        return {};
    }
    // Vì sao chưa đi được; rỗng là đi được. Gồm cả giờ.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (auto why = unfit(io); !why.empty()) return why;
        const auto* def = song_jin_tier(defs_, int(role(io, 5)));
        const auto now = slot(*def, io.now_ms);
        if (now < 0) return "chờ giờ báo danh";
        if (now == done_) return "đã xong trận giờ này";
        if (const int need = room_needed(io, *def); free_slots(io) < need) return BagTidy::lacking(need);
        return {};
    }
    [[nodiscard]] int room_needed(const GameIo& io, const contracts::SongJinDef& def) const { return kSongJinBagSlots + lacking(io, def).missing; }
    // Số ô đòi Outfitter dọn. Đòi trước giờ báo danh một khoảng dài bằng chính giờ báo danh: báo danh chỉ mở một lúc, tới giờ mới đi bán, đi ghép
    // thì có thể lỡ trận (KiemTheMobile#520). Còn thiếu thì đòi tiếp tới hết giờ vào trận.
    [[nodiscard]] int room_wanted(const GameIo& io) const {
        if (!unfit(io).empty()) return 0;
        const auto* def = song_jin_tier(defs_, int(role(io, 5)));
        const auto coming = [&](std::uint64_t at) { const auto open = slot(*def, at); return open >= 0 && open != done_; };
        if (!coming(io.now_ms) && !coming(io.now_ms + def->register_ms)) return 0;
        const int need = room_needed(io, *def);
        return free_slots(io) < need ? need : 0;
    }

    // ----- Việc Thương Hội (KiemTheMobile#466) -----
    [[nodiscard]] bool loot_on() const { return ports_.looter && config_->flag("song_jin_loot") && config_->flag("loot"); }
    [[nodiscard]] std::int64_t clock(std::uint64_t now) const { return server_ms_ + std::int64_t(now - std::min(now, server_at_)); }
    [[nodiscard]] bool beyond(int item, const GameIo& io) const {
        const auto it = beyond_.find(item);
        return it != beyond_.end() && role(io, 5) <= it->second.level && clock(io.now_ms) / kDayMs / 7 == it->second.week;
    }
    struct Lacking { int item = 0, missing = 0; std::vector<int> droppers; };
    // Món Thương Hội còn thiếu mà trận này kiếm được.
    [[nodiscard]] Lacking lacking(const GameIo& io, const contracts::SongJinDef& def) const {
        if (!ports_.errand || !loot_on()) return {};
        const auto want = ports_.errand->want(io);
        if (want.item <= 0 || want.missing <= 0 || beyond(want.item, io)) return {};
        auto from = data_->droppers(want.item);
        if (!song_jin_drops(def, from)) return {};
        return {want.item, want.missing, std::move(from)};
    }
    // Chỗ đứng nói chuyện với NPC này ở map trận; gần me nhất.
    [[nodiscard]] std::optional<contracts::Point> counter(int map, int npc, contracts::Point me) const {
        std::optional<contracts::Point> best;
        for (const auto& s : data_->npcs(npc))
            if (s.map == map && standable(map, foot(map, s.at, kStandRange)) && (!best || apart(me, s.at) < apart(me, *best))) best = s.at;
        return best;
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
            if (ports_.looter) ports_.looter->stop_take();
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
    [[nodiscard]] bool standable(int map, contracts::Point p) const {
        const auto* info = data_->map(map);
        if (!info || info->cell <= 0 || info->walkable.size() != std::size_t(info->cols) * std::size_t(info->rows)) return false;
        const int x = p.x / info->cell, y = p.y / info->cell;
        return p.x >= 0 && p.y >= 0 && x < info->cols && y < info->rows && info->walkable[std::size_t(x) * std::size_t(info->rows) + std::size_t(y)] == 1;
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
    // Hết trận thì server thôi gửi bảng, nên "hết trận" còn đúng tới khi có bảng khác.
    [[nodiscard]] SongJinPhase phase(std::uint64_t now) const {
        return run_->board.phase != SongJinPhase::over && now > run_->board_at + kBoardMs ? SongJinPhase::unknown : run_->board.phase;
    }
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
        reason_ = "ngã, chờ sống lại";
        if (side_work(io)) return failed_ ? TickResult::failed : TickResult::working;
        if (!run_->down) { run_->down = true; ++run_->falls; std::cout << "song-jin=DOWN score=" << run_->score << "\n" << std::flush; }
        // Chiêu hoặc lệnh đi gửi ngay trước lúc ngã phải đóng xong: nhật ký chỉ nhận một ý định dở, bỏ mặc thì không bấm hồi sinh được.
        if (duelist_busy(io)) return failed_ ? TickResult::failed : TickResult::working;
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || failed_) return r; }
        if (io.now_ms < next_) return TickResult::working;
        next_ = io.now_ms + ms("decision_ms");
        const auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.revive(1);
        if (!packet || !open(io, Step::revive, -1, "map=" + std::to_string(here(io)) + ";hp=0")) return TickResult::working;
        return io.send(packet->command, packet->body) ? TickResult::working : unsent(io);
    }
    TickResult through_gate(GameIo& io, const contracts::SongJinGate& gate) {
        reason_ = "ra cổng chiến trường";
        // Đứng đúng cổng mà server không cho qua: chỗ bot tin khác chỗ server giữ. Về NPC của phe rồi đi lại từ đầu cho khớp.
        if (run_->refusals >= kGateRefusals) {
            const auto clerks = run_->def->clerks.find(int(role(io, 51)));
            if (clerks != run_->def->clerks.end() && !clerks->second.empty())
                if (const auto r = reach(io, run_->def->map, clerks->second.front(), kStandRange, "song_jin regroup"); r && *r != TickResult::idle) return *r;
            run_->refusals = 0;
        }
        if (const auto r = reach(io, run_->def->map, gate.at, float(gate.radius) * 0.6f, "song_jin gate")) return *r;
        if (io.now_ms < next_) return TickResult::working;
        next_ = io.now_ms + ms("decision_ms");
        auto fields = io.view.server_state->transition.portal(io.view.session.role_id, gate.id, run_->def->map, gate.at.x, gate.at.y, ++attempts_, true);
        auto body = fields ? ktmcore::serialization::encode_message(io.schema, "scmap_change", *fields) : std::nullopt;
        if (!body || !open(io, Step::gate, -1, "gate=" + std::to_string(gate.id) + ";map=" + std::to_string(run_->def->map))) return TickResult::working;
        return io.send(123, *body) ? TickResult::working : unsent(io);
    }
    // ----- Việc Thương Hội và nhặt đồ trong trận (AGENTS.md mục cùng tên) -----
    // Người phe kia và phe mình còn sống đang thấy.
    [[nodiscard]] SongJinScene scene(const GameIo& io, int camp) const {
        SongJinScene out;
        const auto me = position(io);
        for (const auto& [id, who] : io.view.server_state->character.peers) {
            if (!who || id == io.view.session.role_id || who->number(16) <= 0) continue;
            const auto side = who->number(51);
            if (side == camp) ++out.friends;
            else if (side == kSongCamp + kJinCamp - camp) {
                ++out.foes;
                out.close = out.close || apart(me, {int(who->number(13)), int(who->number(14))}) <= float(kSongJinClose);
            }
        }
        return out;
    }
    void errand_log(const char* step, const std::string& why = {}) const {
        std::cout << "song-jin=ERRAND step=" << step << " waited=" << run_->waited / 1000 << " falls=" << run_->falls;
        if (!why.empty()) std::cout << " reason=" << why;
        std::cout << "\n" << std::flush;
    }
    void end_errand(const char* step, const std::string& why = {}) {
        errand_log(step, why);
        run_->going = run_->talking = false;
        if (std::string_view(step) == "stop") run_->no_errand = true;
    }
    // Ngã, hết trận, tắt khóa: thôi cả hai việc. true: lần nhặt đã gửi còn chờ server.
    bool side_work(GameIo& io) {
        auto& run = *run_;
        if (ports_.errand && (run.going || run.talking)) {
            ports_.errand->leave(io);
            run.going = run.talking = false;
            errand_log("cut", role(io, 16) <= 0 ? "down" : "not-fighting");
        }
        if (!run.taking) return false;
        ports_.looter->stop_take();
        return loot_on_going(io);
    }
    // Nuôi lần nhặt đang dở. true: chưa xong.
    bool loot_on_going(GameIo& io) {
        auto& run = *run_;
        auto& looter = *ports_.looter;
        if (looter.status().busy || looter.has_pending_drop()) {
            if (looter.tick(io) == TickResult::failed) run.no_loot = true;
            else if (looter.status().busy || looter.has_pending_drop()) return true;
        }
        const int got = held(io, run.taking_item) - run.had;
        std::cout << "song-jin=LOOT-END item=" << run.taking_item << " auto=" << run.taking << " got=" << std::max(got, 0);
        if (got <= 0) std::cout << " reason=" << looter.status().reason;
        std::cout << "\n" << std::flush;
        run.taking = 0;
        return false;
    }
    [[nodiscard]] static int held(const GameIo& io, int item) {
        std::int64_t n = 0;
        for (const auto& row : io.view.server_state->goods.storage.rows(0)) if (number(row, 2) == item) n += std::max<std::int64_t>(number(row, 9), 0);
        return int(std::min<std::int64_t>(n, std::numeric_limits<int>::max()));
    }
    // Món đang nhặt dở: nhặt tiếp, trừ khi có người phe kia tới gần. nullopt: không nhặt gì.
    std::optional<TickResult> loot_first(GameIo& io, const SongJinScene& now) {
        auto& run = *run_;
        if (!run.taking) return {};
        if (now.close || !loot_on()) {
            skip_drop(run.taking, run.taking_item, now.close ? "enemy" : "off");
            ports_.looter->stop_take();
        }
        reason_ = "nhặt đồ rơi trong trận";
        if (loot_on_going(io)) return TickResult::working;
        return {};
    }
    void skip_drop(std::int64_t id, int item, const std::string& why) {
        if (run_->left.insert({id, why}).second) std::cout << "song-jin=LOOT-SKIP item=" << item << " auto=" << id << " reason=" << why << "\n" << std::flush;
    }
    // Chọn một món để nhặt: món còn thiếu trước, rồi món gần. nullopt: không có món nào đáng nhặt.
    std::optional<TickResult> loot_next(GameIo& io, const SongJinScene& now, const Lacking& need) {
        auto& run = *run_;
        if (run.no_loot || !loot_on()) return {};
        auto drops = ports_.looter->ours(io);
        std::map<int, int> missing;
        if (need.missing > 0) missing[need.item] = need.missing;
        std::stable_partition(drops.begin(), drops.end(), [&](const auto& d) { return missing.contains(d.item); });
        const int free = free_slots(io);
        for (const auto& d : drops) {
            const SongJinDrop drop{d.item, int(apart(position(io), d.at)), now.close};
            if (!song_jin_take(drop, free, missing)) { skip_drop(d.id, d.item, now.close ? "enemy" : drop.away > kSongJinLootReach ? "far" : "bag"); continue; }
            if (const auto r = halt(io); r != TickResult::idle) return r;
            if (!ports_.looter->take(d.id)) { skip_drop(d.id, d.item, "looter-refused"); continue; }
            run.taking = d.id; run.taking_item = d.item; run.had = held(io, d.item);
            std::cout << "song-jin=LOOT item=" << d.item << " auto=" << d.id << " away=" << drop.away << " need=" << (missing.contains(d.item) ? 1 : 0) << " free=" << free << "\n" << std::flush;
            reason_ = "nhặt đồ rơi trong trận";
            return TickResult::working;
        }
        return {};
    }
    // Đi tới NPC Thương Hội ở giữa bản đồ rồi nói chuyện. nullopt: lúc này đánh.
    std::optional<TickResult> errand(GameIo& io, SongJinScene now) {
        auto& run = *run_;
        const auto beat = std::min(io.now_ms - std::min(run.beat, io.now_ms), kBeatMs);
        run.beat = io.now_ms;
        if (!ports_.errand || run.no_errand) return {};
        const auto want = ports_.errand->want(io);
        if (!run.talking && want.npc <= 0) { if (run.going) end_errand("cut", "nothing-to-deliver"); return {}; }
        now.talking = run.talking;
        now.must = want.must;
        now.waited_ms = run.waited;
        now.left_ms = std::max<std::int64_t>(0, std::int64_t(run.board.seconds) * 1000 - std::int64_t(io.now_ms - run.board_at));
        if (song_jin_move(now) == SongJinMove::fight) {
            run.waited += beat;
            if (run.going) end_errand("cut", now.close ? "enemy-close" : "outnumbered");
            return {};
        }
        ports_.duelist.stop();
        if (duelist_busy(io)) return failed_ ? TickResult::failed : TickResult::working;
        if (!run.talking) {
            const auto me = position(io);
            const auto at = counter(run.def->map, want.npc, me);
            if (!at) { end_errand("stop", "no-npc"); return {}; }
            reason_ = "tới Chủ Thương Hội ở giữa bản đồ";
            const float away = apart(me, *at);
            if (!run.going) {
                // Đang đi dở việc khác thì dừng hẳn đã.
                if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || r == TickResult::failed) return r; }
                errand_log("go", "npc=" + std::to_string(want.npc) + " away=" + std::to_string(int(away)) + " foes=" + std::to_string(now.foes) + " friends=" + std::to_string(now.friends));
                run.going = true; run.stalls = 0; run.nearest = away;
            } else if (!moving_ && away >= kStandRange) {   // đi hết đường mà chưa tới
                if (away < run.nearest - kGainPx) { run.nearest = away; run.stalls = 0; }
                else if (++run.stalls >= kStalls) { end_errand("stop", "no-progress away=" + std::to_string(int(away))); return {}; }
            }
            if (const auto r = reach(io, run.def->map, *at, kStandRange, "song_jin errand")) {
                if (*r != TickResult::idle) return *r;
                end_errand("stop", "no-route");
                return {};
            }
            run.talking = true;
            errand_log("talk");
        }
        reason_ = "nói chuyện với Chủ Thương Hội";
        const auto r = ports_.errand->visit(io);
        if (r == TickResult::working) return r;
        if (r == TickResult::done) {
            end_errand("done");
            if (ports_.errand->want(io).npc > 0 && ++run.idle_visits >= kIdleVisits) end_errand("stop", "not-finished");
        } else end_errand("stop", r == TickResult::idle ? "npc-refused" : "firm-failed");
        return TickResult::working;
    }
    // Quái rơi món cần mà bỏ mãi không hạ được: thôi món đó tới khi lên cấp hoặc sang tuần.
    void judge_droppers(const GameIo& io, int camp, const Lacking& need) {
        int dropped = 0, killed = 0;
        std::set<int> codes;
        for (const auto& f : run_->def->foes) if (!f.general && f.camp != camp && among(need.droppers, f.monster)) codes.insert(f.monster);
        for (const int code : codes) { const auto t = ports_.duelist.tally(code); dropped += t.dropped; killed += t.killed; }
        if (!song_jin_beyond(dropped, killed)) return;
        beyond_[need.item] = {int(role(io, 5)), clock(io.now_ms) / kDayMs / 7};
        std::cout << "song-jin=BEYOND monsters=";
        for (auto it = codes.begin(); it != codes.end(); ++it) std::cout << (it == codes.begin() ? "" : ",") << *it;
        std::cout << " dropped=" << dropped << " item=" << need.item << "\n" << std::flush;
    }
    // Chỗ sẽ đứng đánh: gần tướng phe mình khi còn thiếu điểm, không thì chỗ quái phe kia gần nhất, ưu tiên chỗ có quái trong wanted.
    [[nodiscard]] std::optional<std::pair<std::size_t, bool>> post(const GameIo& io, int camp, bool guard, const std::vector<int>& wanted) {
        const auto& foes = run_->def->foes;
        const auto me = position(io);
        const auto elapsed = run_->def->fight_ms - std::min<std::uint64_t>(run_->def->fight_ms, std::uint64_t(std::max(run_->board.seconds, 0)) * 1000);
        const auto& seen = io.view.server_state->population.monsters;
        const auto someone = [&](const contracts::SongJinFoe& f) {
            return std::any_of(seen.begin(), seen.end(), [&](const auto& m) {
                return m.second && m.second->number(9) > 0 && m.second->number(12) == f.camp && ((!f.general && !among(wanted, f.monster)) || m.second->number(11) == f.monster) &&
                       apart({int(m.second->number(6)), int(m.second->number(7))}, f.at) <= float(kSongJinGuardRange);
            });
        };
        if (!guard) {
            std::set<std::size_t> skip;
            for (const auto& [i, until] : run_->empty) if (io.now_ms < until) skip.insert(i);
            while (const auto at = song_jin_post(*run_->def, camp, me, skip, wanted)) {
                if (apart(me, foes[*at].at) >= kArrived || someone(foes[*at])) return std::pair{*at, false};
                run_->empty[*at] = io.now_ms + kAwayMs;
                skip.insert(*at);
            }
            return {};
        }
        std::optional<std::size_t> best;
        for (std::size_t i = 0; i < foes.size(); ++i) {
            const auto& f = foes[i];
            if (!(f.general && f.camp == camp && f.after_ms <= elapsed)) continue;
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
            if (side_work(io)) return failed_ ? TickResult::failed : TickResult::working;
            run_->waited = 0;
            return through_gate(io, def.gates.at(camp));
        }
        const auto seen = scene(io, camp);
        if (const auto r = loot_first(io, seen)) return *r;
        if (const auto r = errand(io, seen)) return *r;
        auto need = lacking(io, def);
        if (need.missing > 0) { judge_droppers(io, camp, need); need = lacking(io, def); }
        if (const auto r = loot_next(io, seen, need)) return *r;
        if (moving_) { ports_.mover.cancel(); if (const auto r = drive_mover(io); moving_ || r == TickResult::failed) return r; }
        auto spot = run_->score < def.award_points ? post(io, camp, true, {}) : std::nullopt;
        if (!spot) spot = post(io, camp, false, need.droppers);
        const bool guard = spot && spot->second;
        const int monster = guard ? def.foes[spot->first].monster : 0;
        if (monster != run_->guarding) { run_->guarding = monster; if (monster) std::cout << "song-jin=GUARD monster=" << monster << "\n" << std::flush; }
        reason_ = guard ? "đang giữ tướng phe mình" : "đang đánh";
        reason_ += ", " + std::to_string(run_->score) + " điểm";
        DuelGoal goal{kSongJinEvent, def.map, io.now_ms + kDuelLeaseMs, spot ? foot(def.map, def.foes[spot->first].at, kArrived) : contracts::Point{}, guard ? kSongJinGuardRange : 0, id_};
        goal.prefer = std::move(need.droppers);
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
        const auto now_phase = phase(io.now_ms);
        if ((!enabled() || now_phase != SongJinPhase::fighting) && side_work(io)) return failed_ ? TickResult::failed : TickResult::working;
        if (!enabled()) return go_home(io, camp, "switched-off", false);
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
        case Step::gate:
            if (!late) return TickResult::working;
            if (run_ && ++run_->refusals == kGateRefusals) std::cout << "song-jin=GATE-REFUSED times=" << run_->refusals << "\n" << std::flush;
            return end(P::rejected, "server did not move role");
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
    [[nodiscard]] int bag_slots() const override { return room_; }
    // Còn trận nào làm được nhiệm vụ này hôm nay hoặc ngày mai (KiemTheMobile#466).
    [[nodiscard]] std::string battles(const contracts::QuestDef& quest, const GameIo& io) const override {
        const auto no = [&](const std::string& why) -> std::string {
            if (std::exchange(told_[quest.id], why) != why) std::cout << "song-jin=NO-BATTLE quest=" << quest.id << " reason=" << why << "\n" << std::flush;
            return {};
        };
        if (!config_ || !io.view.server_state || day_ < 0 || server_ms_ <= 0) return {};
        if (failed_) return no(reason_);
        if (!enabled()) return no("đang tắt");
        if (!ports_.errand) return no("không có cổng Thương Hội");
        const auto* def = song_jin_tier(defs_, int(role(io, 5)));
        if (!def) return no("không có chiến trường tính điểm cho cấp này");
        if (def->doors.empty()) return no("server không có chỗ báo danh cho cấp này");
        if (role(io, 4) <= 0) return no("chưa vào môn phái");
        const auto now = clock(io.now_ms);
        const auto at = song_jin_chance(*def, now, today_, int(config_->integer("song_jin_per_day")), done_);
        if (!at) return no("không còn trận nào hôm nay và ngày mai");
        if (quest.finish_map > 0) {
            if (!counter(def->map, quest.finish_npc, {})) return no("NPC không có chỗ đứng ở map " + std::to_string(def->map));
        } else {
            const int item = quest.target_items.size() == 1 ? quest.target_items[0].item : 0;
            if (item <= 0 || !song_jin_drops(*def, data_->droppers(item))) return no("trận này không rơi món cần");
            if (!loot_on()) return no("không nhặt đồ trong trận (song_jin_loot, loot)");
            if (beyond(item, io)) return no("too-strong: quái rơi món " + std::to_string(item) + " quá sức");
        }
        told_.erase(quest.id);
        const auto minutes = *at % kDayMs / 60000;
        auto out = "trận Tống Kim " + std::to_string(minutes / 60) + " giờ";
        if (minutes % 60) out += " " + std::to_string(minutes % 60);
        return *at / kDayMs > now / kDayMs ? out + " ngày mai" : out;
    }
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
        if (frame.command == 161 && ev.relocation && ev.relocation->id == io.view.session.role_id && pending_ && pending_->step == Step::gate) {
            if (run_) run_->refusals = 0;
            (void)close(io.finish, contracts::RequestPhase::confirmed, "server moved role to x=" + std::to_string(ev.relocation->x) + ";y=" + std::to_string(ev.relocation->y));
        }
        if (frame.command == 50061 && ev.activity.board && run_) see_board(*ev.activity.board, now);
        if (run_) room_ = 0;
        if (run_ || now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        room_ = room_wanted(io);
        if (!enabled()) return;
        const auto why = blocked(io);
        if (why != skipped_) { skipped_ = why; if (!why.empty()) std::cout << "song-jin=SKIP reason=" << why << "\n" << std::flush; }
        if (!why.empty()) reason_ = why;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        ports_.duelist.stop();
        if (pending_) (void)close(finish, contracts::RequestPhase::indeterminate, "song jin lost receipt; no replay");
        if (ports_.looter) ports_.looter->stop_take();
        run_.reset(); transfer_.reset(); menu_.reset(); box_.reset();
        moving_ = false; trying_ = -1; side_ = 0; refused_.clear(); room_ = 0;
    }
    [[nodiscard]] std::string memory() const override {
        if (day_ < 0) return {};
        auto out = std::string(beyond_.empty() ? "1 " : "2 ") + std::to_string(day_) + " " + std::to_string(today_) + " " + std::to_string(done_);
        if (!beyond_.empty()) out += " " + std::to_string(beyond_.size());
        for (const auto& [item, b] : beyond_) out += " " + std::to_string(item) + " " + std::to_string(b.level) + " " + std::to_string(b.week);
        return out + " .";
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0, today = 0;
        std::int64_t day = -1, done = -1;
        std::string end;
        if (!(in >> version >> day >> today >> done) || version < 1 || version > 2 || day < 0 || today < 0) return false;
        std::map<int, Beyond> hard;
        if (version == 2) {
            int count = 0;
            if (!(in >> count) || count < 1 || count > 64) return false;
            for (int i = 0; i < count; ++i) {
                int item = 0; Beyond b;
                if (!(in >> item >> b.level >> b.week) || item <= 0) return false;
                hard[item] = b;
            }
        }
        if (!(in >> end) || end != ".") return false;
        beyond_ = std::move(hard);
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
