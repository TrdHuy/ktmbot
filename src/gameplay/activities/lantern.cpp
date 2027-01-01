// make_lantern: hoạt động Đoán hoa đăng (KiemTheMobile#393, AGENTS.md mục cùng tên). Tới làng, tìm Nhan Như Ngọc, mở câu hỏi rồi trả
// lời, tới hết lượt trong ngày. Luật server: KnowledgeChallenge_Script_Main.cs.
#include "contract/lantern.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>

namespace ktmbot::gameplay::activities {
namespace {
constexpr std::int64_t kDayMs = 86400000;
float apart(contracts::Point a, contracts::Point b) { return std::hypot(float(a.x - b.x), float(a.y - b.y)); }
} // namespace

std::optional<std::int64_t> lantern_closes(const contracts::LanternDef& def, int weekday, std::int64_t day_ms) {
    for (const auto& [day, minute] : def.opens) {
        const auto open = std::int64_t(minute) * 60000, close = open + std::int64_t(def.open_ms);
        if (day == weekday && day_ms >= open && day_ms < close) return close;
    }
    return {};
}
std::optional<std::pair<int, int>> lantern_count(const std::string& text) {
    static const std::string label = "Tổng số câu hỏi đã tham gia:";
    const auto at = text.find(label);
    if (at == std::string::npos) return {};
    auto part = text.substr(at + label.size());
    part.resize(std::min(part.find("<br>"), part.size()));   // số trong lời câu hỏi không tính
    const auto slash = part.find('/');
    if (slash == std::string::npos) return {};
    auto from = slash;
    while (from > 0 && part[from - 1] >= '0' && part[from - 1] <= '9') --from;
    int asked = 0, most = 0;
    const auto* end = part.data() + part.size();
    if (from == slash || std::from_chars(part.data() + from, part.data() + slash, asked).ec != std::errc{} ||
        std::from_chars(part.data() + slash + 1, end, most).ec != std::errc{} || most <= 0) return {};
    return std::pair(asked, most);
}
std::optional<std::int64_t> lantern_answer(const std::vector<contracts::LanternQuestion>& questions, const std::string& text, const std::map<std::int64_t, std::string>& options) {
    const auto of = [&](const std::string& words) -> std::optional<std::int64_t> {
        for (const auto& [code, label] : options) if (label == words) return code;
        return {};
    };
    for (const auto& q : questions) {
        if (q.content.empty() || text.find(q.content) == std::string::npos || options.size() != q.wrong.size() + 1) continue;
        if (const auto right = of(q.right); right && std::all_of(q.wrong.begin(), q.wrong.end(), [&](const auto& w) { return of(w).has_value(); })) return right;
    }
    return {};
}
std::optional<std::int64_t> lantern_pick(const std::set<std::int64_t>& choices, std::uint64_t roll) {
    if (choices.empty()) return {};
    return *std::next(choices.begin(), std::ptrdiff_t(roll % choices.size()));
}
std::optional<std::size_t> lantern_next(const std::vector<contracts::Point>& spots, contracts::Point me, const std::set<std::size_t>& seen) {
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < spots.size(); ++i)
        if (!seen.contains(i) && (!best || apart(spots[i], me) < apart(spots[*best], me))) best = i;
    return best;
}

namespace {
using ktmcore::serialization::Object;
constexpr int kBoundSilver = 41;                 // RoleData: bạc khóa
constexpr std::uint64_t kArriveMs = 180000;            // đợi ở chỗ Nhan Như Ngọc sắp đứng tối đa chừng này
constexpr std::uint64_t kGapSlackMs = 500;       // server đếm từ lúc nó nhận gói, chừa cho mạng
constexpr std::uint64_t kDialogGapMs = 600;      // KTGlobal.DialogClickDelay 500 ms, chừa 100 ms
constexpr std::uint64_t kAnswerMs = 2000;        // chờ bạc khóa tăng; hết hạn là trả lời sai
constexpr std::uint64_t kNoRoadMs = 300000;      // không có đường tới làng nào: chừng này mới hỏi lại
constexpr float kStandRange = 50;                // server nhận nói chuyện trong 100
constexpr int kSilentLimit = 3;

template<class T> const T* get(const Object& row, int key) {
    for (const auto& [tag, value] : row) if (tag == key) return std::get_if<T>(&value.data);
    return nullptr;
}
std::int64_t number(const Object& row, int key) { const auto* n = get<std::int64_t>(row, key); return n ? *n : 0; }

class Lantern final : public Activity {
    struct Pending { contracts::ProtocolRequest request; bool answer = false; std::int64_t actor = -1, silver = 0; std::uint64_t serial = 0, at = 0; };
    struct Menu { std::int64_t id = 0, actor = -1; std::string text; std::map<std::int64_t, std::string> choices; std::uint64_t serial = 0; };
    struct Seen { bool standing = false; std::int64_t actor = -1; contracts::Point at; };

    const std::string id_ = "lantern";
    LanternPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<contracts::LanternDef> def_;
    bool active_ = false, failed_ = false, moving_ = false, searching_ = false;   // searching_: chuyến đang đi là để tìm, thấy NPC thì bỏ
    std::string reason_ = "chờ giờ máy chủ", skipped_;
    std::uint64_t reviewed_at_ = 0, sequence_ = 0, serial_ = 0, clicked_at_ = 0, answered_ = 0, no_road_until_ = 0;
    std::optional<Pending> pending_;
    std::optional<Menu> menu_;
    int village_ = 0, silent_ = 0, asked_ = 0, right_ = 0;
    std::set<std::size_t> seen_;                    // chỗ đã ghé trong vòng tìm này
    std::optional<contracts::Point> bound_;          // chỗ Nhan Như Ngọc đang đi tới
    std::uint64_t bound_until_ = 0;
    std::mt19937_64 dice_{std::random_device{}()};
    std::int64_t server_ms_ = 0;
    std::uint64_t server_at_ = 0;
    // ----- Trí nhớ -----
    std::int64_t day_ = -1, done_ = -1;             // done_: ngày của kỳ đã xong

    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    static std::int64_t role(const GameIo& io, int tag) { return io.view.server_state->character.role.number(tag); }
    static int here(const GameIo& io) { return int(role(io, 12)); }
    static contracts::Point position(const GameIo& io) { return {int(role(io, 13)), int(role(io, 14))}; }
    [[nodiscard]] bool enabled() const { return config_ && config_->flag("activity_lantern"); }
    // Vì sao chưa đi được; rỗng là đi được. Gồm cả giờ.
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!enabled()) return "đang tắt";
        if (!def_) return "config server không có đoán hoa đăng";
        if (role(io, 5) < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        if (day_ < 0) return "chờ giờ máy chủ";
        const auto at = server_ms_ + std::int64_t(io.now_ms - server_at_);
        if (at / kDayMs == done_) return "đã xong kỳ hôm nay";
        if (!lantern_closes(*def_, int(at / kDayMs % 7) + 1, at % kDayMs)) return "chờ giờ mở";   // giờ máy chủ tính từ 1/1/0001, là thứ Hai
        if (io.now_ms < no_road_until_) return "không có đường tới làng nào có sự kiện";
        return {};
    }

    // ----- Ghi ý định -----
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "lantern=FAIL reason=" << why << "\n" << std::flush; }
    bool open(GameIo& io, bool answer, std::int64_t actor, const std::string& before, std::uint64_t wait) {
        const std::string name = answer ? "answer" : "talk";
        const auto& s = io.view.session;
        Pending p{{s, "lantern." + name, "lantern-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" +
                       std::to_string(++sequence_) + "-" + name, io.now_ms + wait, true}, answer, actor, role(io, kBoundSilver), serial_, io.now_ms};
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

    // ----- Đi lại -----
    TickResult drive(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) { fail("movement: " + ports_.mover.status().reason); return TickResult::failed; }
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    bool head(int map, contracts::Point at, bool searching) {
        if (!ports_.mover.go({map, at, 0, "lantern"})) return false;
        moving_ = true;
        searching_ = searching;
        return true;
    }
    // Nhan Như Ngọc đang thấy: NPC lúc đứng, quái lúc đi.
    [[nodiscard]] std::optional<Seen> spot(const GameIo& io) const {
        const auto& around = io.view.server_state->population;
        for (const auto& [actor, who] : around.residents)
            if (who && who->number(2) == def_->npc) return Seen{true, actor, {int(who->number(5)), int(who->number(6))}};
        for (const auto& [actor, who] : around.monsters)
            if (who && who->number(11) == def_->walker) return Seen{false, actor, {int(who->number(6)), int(who->number(7))}};
        return {};
    }
    TickResult to_village(GameIo& io) {
        if (moving_) return drive(io);
        reason_ = "tới làng có sự kiện";
        std::vector<int> order;
        if (village_) order.push_back(village_);
        for (const auto& [map, spots] : def_->spots) if (map != village_ && !spots.empty()) order.push_back(map);
        for (const int map : order) {
            if (!head(map, def_->spots.at(map).front(), true)) continue;
            if (map != village_) std::cout << "lantern=GO map=" << map << "\n" << std::flush;
            village_ = map;
            return drive(io);
        }
        no_road_until_ = io.now_ms + kNoRoadMs;
        return TickResult::idle;
    }
    TickResult search(GameIo& io) {
        if (moving_) return drive(io);
        reason_ = "tìm Nhan Như Ngọc";
        const auto& spots = def_->spots.at(village_);
        for (std::size_t tries = 0; tries <= spots.size(); ++tries) {
            const auto next = lantern_next(spots, position(io), seen_);
            if (!next) { seen_.clear(); return TickResult::working; }
            seen_.insert(*next);
            if (apart(spots[*next], position(io)) > kStandRange && head(village_, spots[*next], true)) return drive(io);
        }
        return TickResult::working;
    }

    // ----- Hỏi đáp -----
    void done(const std::string& why) {
        done_ = day_;
        reason_ = why;
        std::cout << "lantern=DONE right=" << right_ << " asked=" << asked_ << " reason=" << why << "\n" << std::flush;
        village_ = silent_ = asked_ = right_ = 0;
        seen_.clear();
        bound_.reset();
        menu_.reset();
    }
    TickResult ask(GameIo& io, const Seen& who) {
        reason_ = "chờ tới lượt câu hỏi kế tiếp";
        if (clicked_at_ && io.now_ms < clicked_at_ + def_->gap_ms + kGapSlackMs) return TickResult::working;
        reason_ = "đang trả lời câu hỏi";
        if (!open(io, false, who.actor, "actor=" + std::to_string(who.actor) + ";map=" + std::to_string(here(io)), ms("reply_ms"))) return TickResult::idle;
        clicked_at_ = io.now_ms;
        if (ktmcore::session::perform(io.receiver, io.schema, {ktmcore::session::PlayAction::Kind::talk, who.actor}, io.send) != ktmcore::session::ActionResult::sent)
            return unsent(io);
        return TickResult::working;
    }
    // Câu hỏi đang mở và chưa trả lời.
    [[nodiscard]] bool question() const { return menu_ && menu_->serial > answered_; }
    TickResult answer(GameIo& io) {
        if (io.now_ms < clicked_at_ + kDialogGapMs) return TickResult::working;
        const auto menu = *menu_;
        answered_ = menu.serial;
        std::optional<std::int64_t> choice;
        if (!config_->flag("lantern_random_answer")) {
            choice = lantern_answer(def_->questions, menu.text, menu.choices);
            if (!choice) std::cout << "lantern=UNKNOWN choices=" << menu.choices.size() << "\n" << std::flush;
        }
        if (!choice) {
            std::set<std::int64_t> codes;
            for (const auto& [code, label] : menu.choices) codes.insert(code);
            choice = lantern_pick(codes, dice_());
        }
        auto packet = choice ? io.view.server_state->dialog_reply(io.schema, {menu.id, menu.actor, {}}, *choice, -1) : std::nullopt;
        if (!packet) return TickResult::working;    // không có gì để chọn: câu này coi như bỏ
        if (!open(io, true, menu.actor, "actor=" + std::to_string(menu.actor) + ";map=" + std::to_string(here(io)), kAnswerMs)) { answered_ = 0; return TickResult::idle; }
        return io.send(packet->command, packet->body) ? TickResult::working : unsent(io);
    }
    TickResult tick_pending(GameIo& io) {
        using P = contracts::RequestPhase;
        const auto& p = *pending_;
        const bool late = io.now_ms >= p.request.deadline_monotonic_ms;
        const auto end = [&](P phase, const std::string& receipt) { return close(io.finish, phase, receipt) ? TickResult::working : TickResult::failed; };
        if (p.answer) {
            const bool right = role(io, kBoundSilver) > p.silver;
            if (!right && !late) return TickResult::working;
            right_ += right;
            std::cout << "lantern=" << (right ? "RIGHT" : "WRONG") << "\n" << std::flush;
            return end(P::confirmed, right ? "server bound silver up" : "no reward");
        }
        if (menu_ && menu_->serial > p.serial) {
            const auto count = lantern_count(menu_->text);
            if (count) {
                asked_ = count->first;
                silent_ = 0;
                std::cout << "lantern=ASK count=" << count->first << "/" << count->second << "\n" << std::flush;
            } else { answered_ = menu_->serial; ++silent_; }
            return end(P::confirmed, "server dialog=" + std::to_string(menu_->id));
        }
        if (!late) return TickResult::working;
        ++silent_;
        return end(P::rejected, "server silent; map=" + std::to_string(here(io)));
    }
    TickResult halt(GameIo& io) {
        if (!moving_) return TickResult::idle;
        ports_.mover.cancel();
        return drive(io);
    }
public:
    Lantern(std::shared_ptr<const contracts::GameData> data, LanternPorts ports) : ports_(ports), data_(std::move(data)) { if (data_) def_ = data_->lantern(); }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    void set_active(bool active) override { active_ = active; }
    [[nodiscard]] std::optional<ActivityFocus> focus() const override { return {}; }
    [[nodiscard]] bool ready(const GameIo& io) const override { return blocked(io).empty(); }
    [[nodiscard]] bool meeting(const GameIo& io) const override { return ready(io); }
    [[nodiscard]] CapabilityStatus status() const override { return {!failed_ && (pending_ || moving_), reason_}; }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) { fail("chưa nhận config hành vi (set_behavior_config)"); return TickResult::failed; }
        if (!io.view.server_state) return TickResult::idle;
        if (pending_) return tick_pending(io);
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        const auto why = blocked(io);
        if (!active_ || role(io, 16) <= 0 || !why.empty()) {
            if (active_) reason_ = role(io, 16) <= 0 ? "đang ngã" : why;
            return halt(io);
        }
        if (!def_->spots.contains(here(io))) return to_village(io);
        if (village_ != here(io)) { village_ = here(io); seen_.clear(); bound_.reset(); }
        if (question()) return answer(io);
        if (asked_ >= def_->questions_per_day) { done("hết lượt hôm nay"); return halt(io); }
        if (silent_ >= kSilentLimit) { done("NPC không mở câu hỏi"); return halt(io); }
        const auto who = spot(io);
        if (bound_ && ((who && who->standing) || io.now_ms >= bound_until_)) bound_.reset();
        if (!who && !bound_) return search(io);
        seen_.clear();
        if (moving_ && searching_) { ports_.mover.cancel(); searching_ = false; return drive(io); }
        if (moving_) return drive(io);
        const auto at = bound_ ? *bound_ : who->at;
        if (apart(at, position(io)) > kStandRange) {
            reason_ = bound_ ? "tới chỗ Nhan Như Ngọc sắp đứng" : who->standing ? "tới chỗ Nhan Như Ngọc" : "đi theo Nhan Như Ngọc";
            if (head(village_, at, false)) return drive(io);
            bound_.reset();
            return search(io);
        }
        if (bound_) reason_ = "đợi Nhan Như Ngọc đi tới";
        return who && who->standing ? ask(io, *who) : TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        if (frame.command == 23) {
            const auto fields = ktmcore::serialization::decode_fields(frame.body);
            if (const auto at = fields ? ktmcore::state::Entity(*fields).number(3) : 0; at > 0) { server_ms_ = at; server_at_ = io.now_ms; day_ = at / kDayMs; }
        }
        // Lúc rời chỗ cũ, server báo cả chỗ sắp đứng (gói 107: 4,5 là điểm đến).
        if (ev.motion && ev.motion->monster && ev.motion->path) {
            const auto& row = ev.motion->data;
            const auto& around = io.view.server_state->population.monsters;
            const auto it = around.find(row.number(1));
            if (it != around.end() && it->second && it->second->number(11) == def_->walker && row.number(4) > 0 && row.number(5) > 0) {
                bound_ = contracts::Point{int(row.number(4)), int(row.number(5))};
                bound_until_ = io.now_ms + kArriveMs;
            }
        }
        if (frame.command == 50005 && ev.dialog_row && pending_ && !pending_->answer) {   // chỉ hội thoại do mình mở
            Menu m;
            m.id = number(*ev.dialog_row, 1); m.actor = number(*ev.dialog_row, 2);
            if (const auto* text = get<std::string>(*ev.dialog_row, 3)) m.text = *text;
            if (const auto* options = get<Object>(*ev.dialog_row, 4)) for (const auto& [key, label] : *options) { const auto* words = std::get_if<std::string>(&label.data); m.choices[key] = words ? *words : std::string{}; }
            m.serial = ++serial_;
            // Câu hỏi tới với mã NPC -1 (KNPCDialog.ShowDialog(player)); hội thoại -1 khác không có số câu thì không phải của mình.
            if (m.actor == pending_->actor || (m.actor == -1 && lantern_count(m.text))) menu_ = std::move(m);
        }
        if (io.now_ms < reviewed_at_ || pending_) return;
        reviewed_at_ = io.now_ms + ms("decision_ms");
        const auto why = blocked(io);
        if (asked_ && why == "chờ giờ mở") done("hết giờ");
        if (!enabled()) return;
        if (why != skipped_) { skipped_ = why; if (!why.empty()) std::cout << "lantern=SKIP reason=" << why << "\n" << std::flush; }
        if (!why.empty()) reason_ = why;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (pending_) (void)close(finish, contracts::RequestPhase::indeterminate, "lantern lost receipt; no replay");
        menu_.reset();
        bound_.reset();
        moving_ = false;
        silent_ = 0;
        clicked_at_ = 0;
    }
    [[nodiscard]] std::string memory() const override { return day_ < 0 ? std::string{} : "1 " + std::to_string(done_) + " ."; }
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
std::unique_ptr<Activity> make_lantern(std::shared_ptr<const contracts::GameData> data, LanternPorts ports) { return std::make_unique<Lantern>(std::move(data), ports); }
} // namespace ktmbot::gameplay::activities
