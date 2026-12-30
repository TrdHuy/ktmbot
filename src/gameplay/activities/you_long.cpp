// make_you_long: hoạt động Du Long Các (KiemTheMobile#389, AGENTS.md mục cùng tên). Tới NPC vào, rồi trong phụ bản: nói chuyện (host), đánh (fight),
// nhận thưởng (box). Đổi map vào và ra đều do server đưa, trả lời 162 như xoyo.cpp. Luật server viết tắt: S = YouLong_Script_Main.cs.
#include "contract/you_long.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace ktmbot::gameplay::activities {
namespace {
using ktmcore::serialization::Object;

constexpr int kAwardCommand = 50095;            // CMD_KT_YOULONG
constexpr int kQuit = -4, kQuitSure = -1;       // "Ta muốn rời khỏi đây..." rồi "Xác nhận" (S:453-491). Hội thoại dựng trong C#: gửi đúng khóa, không đảo dấu
constexpr std::int64_t kDayMs = 86400000;
constexpr std::uint64_t kDialogGapMs = 600;     // như xoyo.cpp
constexpr std::uint64_t kTellMs = 300000;       // chừng này mới chép số đo sức vào trí nhớ
constexpr std::uint64_t kRetryMs = 300000;      // không tới được NPC, NPC không mở hội thoại: việc khác làm trước
constexpr int kSilent = 2;                      // server im lặng chừng này lần thì coi như từ chối

template<class T> const T* get(const Object& row, int key) {
    for (const auto& [tag, value] : row) if (tag == key) return std::get_if<T>(&value.data);
    return nullptr;
}
std::int64_t number(const Object& row, int key, std::int64_t fallback = 0) {
    const auto* n = get<std::int64_t>(row, key);
    return n ? *n : fallback;
}
float apart(contracts::Point a, contracts::Point b) { return std::hypot(float(a.x - b.x), float(a.y - b.y)); }

class YouLong final : public Activity {
    enum class Step { talk, enter, fight, quit, award, map };
    struct Pending { contracts::ProtocolRequest request; Step step = Step::talk; std::int64_t actor = -1; std::uint64_t serial = 0; YouLongAsk ask = YouLongAsk::draw; };
    struct Menu { std::int64_t id = 0, actor = -1; std::string text; std::set<std::int64_t> choices; std::uint64_t serial = 0; };
    struct Transfer { Object fields; int map = 0; bool sent = false; std::uint64_t at = 0; };
    // box: bước server báo gần nhất ở 50095 (0 có thưởng, 1 đã quay ra món, 2 đã nhận). Rỗng: chưa thắng trận này.
    struct Run {
        bool fighting = false, won = false, lost = false;
        std::optional<int> box;
        int again = 0, silent = 0;
        std::uint64_t began = 0, won_ms = 0;
        std::string quit;                       // khác rỗng: phải ra, vì sao
    };

    const std::string id_ = "you_long";
    YouLongPorts ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<contracts::YouLongDef> def_;
    std::string bad_data_;
    PowerState power_;
    bool active_ = false, failed_ = false, moving_ = false, hunting_ = false;
    std::string reason_, skipped_;
    std::uint64_t next_ = 0, reviewed_at_ = 0, sequence_ = 0, clicked_at_ = 0, retry_at_ = 0;
    std::string retry_why_;
    std::optional<Pending> pending_;
    std::optional<Menu> menu_;
    std::uint64_t serial_ = 0, answered_ = 0;
    std::optional<Transfer> transfer_;
    std::optional<Run> run_;
    // ----- Trí nhớ -----
    std::int64_t day_ = -1;                     // ngày máy chủ của fights_; -1: chưa có gói nhịp tim nào
    int fights_ = 0;
    bool refused_ = false;                      // server từ chối hôm nay
    double told_ = 0;
    std::optional<std::uint64_t> told_at_;
    std::optional<PowerMark> lost_;             // tình trạng sức mạnh lúc thua

    // ----- Đọc trạng thái -----
    [[nodiscard]] std::uint64_t ms(const char* key) const { return std::uint64_t(config_->integer(key)); }
    [[nodiscard]] float tolerance() const { return float(config_->integer("arrival_tolerance")); }
    static std::int64_t role(const GameIo& io, int tag) { return io.view.server_state->character.role.number(tag); }
    static int here(const GameIo& io) { return int(role(io, 12)); }
    static contracts::Point position(const GameIo& io) { return {int(role(io, 13)), int(role(io, 14))}; }
    [[nodiscard]] double rate() const { const auto fresh = ports_.hunter.boss_rate(); return fresh > 0 ? fresh : told_; }
    [[nodiscard]] bool can_win(const GameIo& io) const { return you_long_can_win(*def_, int(role(io, 5)), rate(), ms("hunt_max_kill_ms")); }
    // Túi: Site 0, không đang mặc.
    [[nodiscard]] int tickets(const GameIo& io) const {
        std::int64_t n = 0;
        for (const auto& row : io.view.server_state->goods.storage.rows(0))
            if (number(row, 7) == 0 && number(row, 3, -1) < 0 && number(row, 2) == def_->ticket_item) n += number(row, 9);
        return int(n);
    }
    [[nodiscard]] static std::int64_t free_slots(const GameIo& io) {
        std::int64_t used = 0;
        for (const auto& row : io.view.server_state->goods.storage.rows(0)) if (number(row, 7) == 0 && number(row, 3, -1) < 0) ++used;
        return role(io, 25) - used;
    }
    // Vì sao chưa đi được; rỗng là đi được (AGENTS.md, "Khi nào đi").
    [[nodiscard]] std::string blocked(const GameIo& io) const {
        if (failed_) return reason_;
        if (!config_ || !io.view.server_state) return "chưa nhận config hành vi hoặc trạng thái server";
        if (!config_->flag("activity_you_long")) return "activity_you_long đang tắt";
        if (!bad_data_.empty()) return bad_data_;
        const int level = int(role(io, 5));
        if (level < def_->min_level) return "cần cấp " + std::to_string(def_->min_level);
        if (tickets(io) <= 0) return "không có Chiến Thư";
        if (day_ < 0) return "chờ giờ máy chủ";
        if (refused_) return "server đã từ chối hôm nay";
        if (fights_ >= def_->fights_per_day) return "hết lượt hôm nay";
        if (free_slots(io) < 1) return "túi không còn ô trống";
        if (io.view.server_state->team.id() >= 0) return "đang ở trong đội";
        if (rate() <= 0) return "chưa đo được sức đánh trùm";
        if (!can_win(io)) {
            const auto hp = you_long_boss_hp(*def_, level);
            const auto limit = std::min(ms("hunt_max_kill_ms"), def_->idle_kick_ms);
            return "không đủ sức: đối thủ " + std::to_string(hp) + " máu, đo được " + std::to_string(std::llround(rate())) + " máu mỗi giây, cần " +
                   std::to_string(std::llround(std::ceil(double(hp) * 1000 / double(limit))));
        }
        if (lost_ && *lost_ == ports_.hunter.power_mark(io)) return "đã thua, chờ mạnh lên mới đi lại";
        if (io.now_ms < retry_at_) return retry_why_;
        return {};
    }

    // ----- Ghi ý định -----
    // Đứng yên trong map server đưa vào vì không đi hay không đánh được: một dòng log khi lý do đổi.
    TickResult stuck(std::string why) {
        reason_ = std::move(why);
        if (reason_ != stuck_) { stuck_ = reason_; std::cout << "you-long=WAIT reason=" << stuck_ << "\n" << std::flush; }
        return TickResult::idle;
    }
    std::string stuck_;
    void fail(const std::string& why) { failed_ = true; reason_ = why; std::cout << "you-long=FAIL reason=" << why << "\n" << std::flush; }
    bool open(GameIo& io, Step step, std::int64_t actor, const std::string& before, YouLongAsk ask = YouLongAsk::draw) {
        static constexpr const char* names[] = {"talk", "enter", "fight", "quit", "award", "map"};
        const std::string name = names[int(step)];
        const auto& s = io.view.session;
        // Tên trong nhật ký chỉ có bốn loại của contract: vào phụ bản và xin ra cũng là nói chuyện với NPC.
        const std::string kind = step == Step::enter || step == Step::quit ? "talk" : name;
        Pending p{{s, "you_long." + kind, "you-long-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" +
                       std::to_string(++sequence_) + "-" + name, io.now_ms + ms("reply_ms"), true}, step, actor, serial_, ask};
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

    // ----- Đổi map do server (162 → 123), như xoyo.cpp -----
    std::optional<TickResult> answer(GameIo& io) {
        if (!transfer_) return {};
        if (transfer_->sent) {
            if (pending_ && pending_->step == Step::map && io.now_ms >= pending_->request.deadline_monotonic_ms) {
                std::cout << "you-long=MAP-SILENT to=" << transfer_->map << "\n" << std::flush;
                if (!close(io.finish, contracts::RequestPhase::rejected, "server state after reply_ms: map=" + std::to_string(here(io)))) return TickResult::failed;
                transfer_.reset();
                return {};
            }
            if (!pending_ && io.now_ms >= transfer_->at + ms("reply_ms")) { transfer_.reset(); return {}; }
            return TickResult::working;
        }
        if (!io.view.server_state->transition.waiting()) { transfer_.reset(); return {}; }   // đã có người trả lời
        if (!io.budget.can_dispatch(io.view)) return TickResult::working;
        if (pending_) {
            const bool asked = pending_->step == Step::enter || pending_->step == Step::quit || pending_->step == Step::award;
            if (!close(io.finish, asked ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected,
                       "server moves role to map=" + std::to_string(transfer_->map))) return TickResult::failed;
        }
        auto body = ktmcore::serialization::encode_message(io.schema, "scmap_change", transfer_->fields);
        if (!body) { fail("thiếu layout scmap_change"); return TickResult::failed; }
        if (hunting_) ports_.hunter.stop();
        const bool noted = open(io, Step::map, -1, "from=" + std::to_string(here(io)) + ";to=" + std::to_string(transfer_->map));
        if (!io.send(123, *body)) return noted && !close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay") ? TickResult::failed : TickResult::working;
        transfer_->sent = true;
        transfer_->at = io.now_ms;
        return TickResult::working;
    }
    void see_reply(const ktmcore::session::MapReply& reply, const GameIo& io) {
        const bool mine = pending_ && pending_->step == Step::map;
        if (reply.transfer) {
            if (mine) (void)close(io.finish, contracts::RequestPhase::confirmed, "server map=" + std::to_string(here(io)));
            transfer_.reset();
            menu_.reset();
            if (here(io) == def_->map) enter_room(io);
            else if (run_) finish_run(io.now_ms);
        } else if (transfer_ && transfer_->sent) {
            std::cout << "you-long=MAP-REFUSED to=" << transfer_->map << "\n" << std::flush;
            if (mine) (void)close(io.finish, contracts::RequestPhase::rejected, "server refused map change");
            transfer_.reset();
        }
    }

    // ----- Trong phụ bản -----
    void enter_room(const GameIo& io) {
        if (run_) return;
        run_.emplace();
        stuck_.clear();
        std::cout << "you-long=ENTER tickets=" << tickets(io) << " today=" << fights_ << " rate=" << std::llround(rate())
                  << " hp=" << you_long_boss_hp(*def_, int(role(io, 5))) << "\n" << std::flush;
    }
    void lose(const char* why, const GameIo* io) {
        run_->lost = true;
        if (io) lost_ = ports_.hunter.power_mark(*io);
        std::cout << "you-long=LOSE why=" << why << " rate=" << std::llround(rate()) << "\n" << std::flush;
    }
    void finish_run(std::uint64_t now) {
        std::cout << "you-long=LEAVE reason=" << (run_->lost ? "thua" : run_->quit.empty() ? "server đưa ra" : run_->quit) << "\n" << std::flush;
        if (!run_->quit.empty()) later(now, "vừa ra: " + run_->quit);   // không vào lại ngay với cùng lý do
        run_.reset();
    }
    void start_fight(std::uint64_t now) {
        run_->fighting = true;
        run_->won = false;
        run_->box.reset();
        run_->silent = 0;
        run_->began = now;
        std::cout << "you-long=FIGHT n=" << fights_ << " again=" << run_->again << "\n" << std::flush;
    }
    void see_award(const ktmcore::protocol::Event& event, const GameIo& io) {
        const auto it = event.find("step");
        const auto* step = it == event.end() ? nullptr : std::get_if<std::int64_t>(&it->second.data);
        if (!step || !run_) return;
        if (*step == -1) {                      // khung thưởng đóng: trận mới bắt đầu (S:356, 748, 827)
            if (!pending_) return;
            const auto ask = pending_->ask;
            const bool next = pending_->step == Step::award && (ask == YouLongAsk::again || ask == YouLongAsk::fresh);
            if (pending_->step != Step::fight && !next) return;
            if (next) run_->again = ask == YouLongAsk::again ? run_->again + 1 : 0;
            if (close(io.finish, contracts::RequestPhase::confirmed, "server starts fight")) start_fight(io.now_ms);
            return;
        }
        if (*step < 0 || *step > 2) return;
        if (!run_->won) {
            run_->won = true;
            run_->won_ms = run_->fighting ? io.now_ms - run_->began : 0;
            run_->fighting = false;
            lost_.reset();
        }
        run_->box = int(*step);
        run_->silent = 0;
        if (*step == 1) {
            std::int64_t item = 0, count = 0;
            if (const auto row = event.find("row"); row != event.end())
                if (const auto* pair = std::get_if<ktmcore::serialization::List>(&row->second.data); pair && pair->size() == 2) {
                    if (const auto* n = std::get_if<std::int64_t>(&(*pair)[0].data)) item = *n;
                    if (const auto* n = std::get_if<std::int64_t>(&(*pair)[1].data)) count = *n;
                }
            std::cout << "you-long=WIN ms=" << run_->won_ms << " item=" << item << " count=" << count << "\n" << std::flush;
        }
        if (pending_ && pending_->step == Step::award && int(pending_->ask) == *step - 1)
            (void)close(io.finish, contracts::RequestPhase::confirmed, "server award step=" + std::to_string(*step));
    }
    [[nodiscard]] bool boss_here(const GameIo& io) const {
        for (const auto& [actor, mob] : io.view.server_state->population.monsters)
            if (mob && mob->number(11) == def_->boss && mob->number(9) > 0) return true;
        return false;
    }
    // Vì sao không đánh trận nữa; rỗng là đánh tiếp nếu còn Chiến Thư và lượt.
    [[nodiscard]] std::string stop_why(const GameIo& io) const {
        if (!config_->flag("activity_you_long")) return "activity_you_long đang tắt";
        if (!active_) return "nhường việc khác";
        if (refused_) return "server từ chối";
        if (free_slots(io) < 1) return "túi không còn ô trống";
        if (run_->box && power_.lacking) return "thiếu bình hoặc thức ăn, hoặc còn điểm chưa cộng";
        if (!can_win(io)) return "không đủ sức, đo được " + std::to_string(std::llround(rate())) + " máu mỗi giây";
        return {};
    }
    TickResult play(GameIo& io) {
        if (role(io, 16) <= 0) { reason_ = "đã ngã, chờ hồi sinh"; return rest(io); }
        if (run_->box) {
            if (const auto r = rest(io); r != TickResult::idle) return r;
            return award(io);
        }
        if (!run_->fighting && boss_here(io)) run_->fighting = true;   // bộ não dựng lại giữa trận
        if (run_->fighting) return fight(io);
        return host(io);
    }
    TickResult fight(GameIo& io) {
        reason_ = "đang tỷ võ, trận " + std::to_string(fights_) + " hôm nay";
        if (hunting_ && ports_.hunter.status().busy) return drive_hunter(io);
        HuntGoal goal{def_->map, def_->boss, 0, 0, 0, "you_long", true};
        goal.areas = {{def_->boss_at, 0, 1}};
        if (!ports_.hunter.hunt(goal) && !ports_.hunter.status().busy) { const auto why = reason_ + ": " + ports_.hunter.status().reason; ports_.hunter.stop(); return stuck(why); }
        hunting_ = true;
        return drive_hunter(io);
    }
    TickResult award(GameIo& io) {
        if (*run_->box == 0) { reason_ = "đang quay thưởng"; return ask(io, YouLongAsk::draw); }
        if (*run_->box == 1) {
            reason_ = "đang nhận thưởng";
            if (free_slots(io) < 1) { reason_ = "túi đầy, chưa nhận được thưởng"; return TickResult::idle; }
            return ask(io, YouLongAsk::take);
        }
        const auto why = run_->quit.empty() ? stop_why(io) : run_->quit;
        const auto next = you_long_next(*def_, {fights_, tickets(io), run_->again, why.empty()});
        if (next == YouLongAsk::leave) run_->quit = !why.empty() ? why : tickets(io) <= 0 ? "hết Chiến Thư" : "hết lượt hôm nay";
        reason_ = next == YouLongAsk::leave ? "đang ra: " + run_->quit : "đánh tiếp";
        return ask(io, next);
    }
    TickResult ask(GameIo& io, YouLongAsk what) {
        const bool fight = what == YouLongAsk::again || what == YouLongAsk::fresh;
        const auto text = std::to_string(int(what));
        if (!open(io, Step::award, -1, "ask=" + text + ";fights=" + std::to_string(fights_) + ";tickets=" + std::to_string(tickets(io)), what)) return TickResult::idle;
        if (fight) ++fights_;                   // ghi trước khi gửi: tắt bot giữa chừng không quên trận này
        const ktmcore::serialization::Bytes body(text.begin(), text.end());
        if (io.send(kAwardCommand, body)) return TickResult::working;
        if (fight) --fights_;
        return unsent(io);
    }
    // Đứng cạnh NPC của phụ bản: xin đánh, hoặc xin ra khi thôi không đánh nữa.
    TickResult host(GameIo& io) {
        if (run_->quit.empty()) {
            run_->quit = stop_why(io);
            if (run_->quit.empty() && tickets(io) <= 0) run_->quit = "hết Chiến Thư";
            if (run_->quit.empty() && fights_ >= def_->fights_per_day) run_->quit = "hết lượt hôm nay";
        }
        reason_ = run_->quit.empty() ? "đang xin tỷ võ" : "đang ra: " + run_->quit;
        if (auto r = go(io, {def_->map, def_->host_at, 0, "you_long host"})) return *r;
        const auto actor = resident(io, def_->host_npc, def_->host_at);
        if (actor < 0) { reason_ = "chờ thấy NPC tỷ võ"; return TickResult::idle; }
        const bool leaving = !run_->quit.empty();
        const auto choice = !leaving ? kYouLongFight : menu_ && menu_->choices.contains(kQuit) ? kQuit : kQuitSure;
        return converse(io, actor, choice, leaving ? Step::quit : Step::fight);
    }

    // ----- Đi và nói chuyện -----
    TickResult drive_hunter(GameIo& io) {
        if (ports_.hunter.tick(io) == TickResult::failed) { fail("hunt: " + ports_.hunter.status().reason); return TickResult::failed; }
        return TickResult::working;
    }
    TickResult rest(GameIo& io) {
        if (!hunting_) return TickResult::idle;
        ports_.hunter.stop();
        hunting_ = ports_.hunter.status().busy;
        return hunting_ ? drive_hunter(io) : TickResult::idle;
    }
    TickResult drive_mover(GameIo& io) {
        if (ports_.mover.tick(io) == TickResult::failed) { fail("movement: " + ports_.mover.status().reason); return TickResult::failed; }
        moving_ = ports_.mover.status().busy;
        return TickResult::working;
    }
    // nullopt: đang đứng đó, hoặc không đi được (reason_ của Mover, người gọi xét ở nhịp sau).
    std::optional<TickResult> go(GameIo& io, const MoveGoal& to) {
        if (here(io) == to.map && apart(position(io), to.at) <= tolerance()) return {};
        if (!ports_.mover.go(to)) return stuck("không đi được: " + ports_.mover.status().reason);
        moving_ = true;
        return drive_mover(io);
    }
    // NPC đang thấy ở đúng chỗ của nó; -1 là chưa thấy.
    [[nodiscard]] std::int64_t resident(const GameIo& io, int npc, contracts::Point at) const {
        for (const auto& [id, who] : io.view.server_state->population.residents)
            if (who && who->number(2) == npc && apart({int(who->number(5)), int(who->number(6))}, at) <= tolerance()) return id;
        return -1;
    }
    // Bấm NPC rồi chọn choice. Menu không có choice là server từ chối.
    TickResult converse(GameIo& io, std::int64_t actor, int choice, Step step) {
        const auto now = io.now_ms;
        if (clicked_at_ && now < clicked_at_ + kDialogGapMs) return TickResult::working;
        const auto before = "actor=" + std::to_string(actor) + ";map=" + std::to_string(here(io));
        if (!menu_ || menu_->actor != actor || menu_->serial <= answered_) {
            if (!open(io, Step::talk, actor, before)) return TickResult::idle;
            clicked_at_ = now;
            if (ktmcore::session::perform(io.receiver, io.schema, {ktmcore::session::PlayAction::Kind::talk, actor}, io.send) != ktmcore::session::ActionResult::sent)
                return unsent(io);
            return TickResult::working;
        }
        answered_ = menu_->serial;
        if (!menu_->choices.contains(choice)) return step == Step::quit ? TickResult::idle : refused(menu_->text);
        auto packet = io.view.server_state->dialog_reply(io.schema, {menu_->id, actor, {}}, choice, -1);
        if (!packet) return refused("không dựng được gói trả lời hội thoại");
        if (!open(io, step, actor, before + ";choice=" + std::to_string(choice) + ";fights=" + std::to_string(fights_) + ";tickets=" + std::to_string(tickets(io)))) {
            answered_ = 0;                      // nhật ký còn việc khác: nhịp sau thử lại với menu này
            return TickResult::idle;
        }
        clicked_at_ = now;
        if (step == Step::fight) ++fights_;
        if (io.send(packet->command, packet->body)) return TickResult::working;
        if (step == Step::fight) --fights_;
        return unsent(io);
    }
    TickResult refused(const std::string& text) {
        refused_ = true;
        std::cout << "you-long=REFUSED text=" << text << "\n" << std::flush;
        reason_ = "server từ chối: " + text;
        return TickResult::idle;
    }
    void later(std::uint64_t now, const std::string& why) {
        retry_at_ = now + kRetryMs;
        retry_why_ = reason_ = why;
    }
    TickResult tick_pending(GameIo& io) {
        const auto p = *pending_;
        const bool answered = menu_ && menu_->serial > p.serial && menu_->actor == p.actor, late = io.now_ms >= p.request.deadline_monotonic_ms;
        // Đang quay thưởng, nhận thưởng: chỉ 50095 mới là câu trả lời, see_award đóng ý định.
        if (!late && (!answered || p.step == Step::award || p.step == Step::map)) return TickResult::working;
        const bool expected = answered && (p.step == Step::talk || p.step == Step::quit);
        const auto receipt = answered ? "server dialog=" + std::to_string(menu_->id) : "server state after reply_ms: map=" + std::to_string(here(io));
        if (!close(io.finish, expected ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected, receipt)) return TickResult::failed;
        if (expected) return TickResult::working;
        if (p.step == Step::enter || p.step == Step::fight) {
            if (p.step == Step::fight) --fights_;
            if (answered) { answered_ = menu_->serial; return refused(menu_->text); }
            if (p.step == Step::enter) return refused("NPC không trả lời");
            if (run_ && ++run_->silent >= kSilent) return refused("NPC tỷ võ không trả lời");
            return TickResult::idle;
        }
        if (p.step == Step::talk && !run_) { later(io.now_ms, "NPC không mở hội thoại"); return TickResult::idle; }
        if (p.step != Step::award || !run_) return TickResult::idle;
        if (p.ask != YouLongAsk::again && p.ask != YouLongAsk::fresh) return TickResult::idle;   // hỏi lại
        // Server báo lỗi bằng thông báo chữ. Quá số lần đánh lại (bộ não dựng lại nên đếm thiếu): xin danh sách mới.
        --fights_;
        if (p.ask == YouLongAsk::again) { run_->again = def_->again_max; return TickResult::idle; }
        return refused("không mở được trận mới");
    }

    // Chỗ đứng của NPC vào, gần trước, theo số lần đổi map (cổng và NPC dịch chuyển, cùng luật với train.cpp).
    [[nodiscard]] std::vector<contracts::NpcSpot> entries(int from, int level) const {
        std::multimap<int, int> edges;
        for (const auto& g : data_->gates()) edges.emplace(g.from_map, g.to_map);
        if (config_->flag("route_travel")) for (const auto& s : data_->services(contracts::NpcServiceKind::travel))
            if (s.item == 0 && s.npc > 0 && s.price <= config_->integer("route_travel_max_price")) edges.emplace(s.map, s.to_map);
        std::vector<int> order{from};
        std::set<int> seen{from};
        for (std::size_t i = 0; i < order.size(); ++i)
            for (auto [it, end] = edges.equal_range(order[i]); it != end; ++it) {
                const auto* m = data_->map(it->second);
                if (m && !m->copy_scene && m->level <= level && seen.insert(it->second).second) order.push_back(it->second);
            }
        std::vector<contracts::NpcSpot> out;
        const auto all = data_->npcs(def_->entry_npc);
        for (const int map : order) for (const auto& s : all) if (s.map == map) out.push_back(s);
        return out;
    }
    TickResult approach(GameIo& io) {
        const auto spots = entries(here(io), int(role(io, 5)));
        for (const auto& s : spots) {
            if (here(io) == s.map && apart(position(io), s.at) <= tolerance()) {
                reason_ = "đang xin vào Du Long Các";
                const auto actor = resident(io, def_->entry_npc, s.at);
                if (actor < 0) { reason_ = "chờ thấy NPC vào Du Long Các"; return TickResult::idle; }
                return converse(io, actor, -def_->entry_selection, Step::enter);   // NPC viết bằng Lua: server đảo dấu (Lua_NPCDialog.cs:59)
            }
            if (!ports_.mover.go({s.map, s.at, 0, "you_long entry"})) continue;
            reason_ = "đang tới NPC vào Du Long Các ở map " + std::to_string(s.map);
            moving_ = true;
            return drive_mover(io);
        }
        later(io.now_ms, "không tới được NPC vào Du Long Các: " + ports_.mover.status().reason);
        return TickResult::idle;
    }

    // ----- Gói server -----
    void new_day(std::int64_t day) {
        if (day_ >= 0 && day != day_) { fights_ = 0; refused_ = false; }
        day_ = day;
    }
    void heart(const ktmcore::serialization::Frame& frame) {
        const auto fields = ktmcore::serialization::decode_fields(frame.body);
        const auto at = fields ? ktmcore::state::Entity(*fields).number(3) : 0;
        if (at > 0) new_day(at / kDayMs);
    }
    void read_menu(const Object& row) {
        Menu m;
        m.id = number(row, 1);
        m.actor = number(row, 2);
        if (const auto* text = get<std::string>(row, 3)) m.text = *text;
        if (const auto* options = get<Object>(row, 4)) for (const auto& [key, label] : *options) m.choices.insert(key);
        m.serial = ++serial_;
        menu_ = std::move(m);
    }

public:
    YouLong(std::shared_ptr<const contracts::GameData> data, YouLongPorts ports) : ports_(ports), data_(std::move(data)) {
        if (data_) def_ = data_->you_long();
        if (!def_) bad_data_ = "config server không có Du Long Các";
    }
    [[nodiscard]] const std::string& id() const override { return id_; }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    void set_power(const PowerState& power) override { power_ = power; }
    void set_active(bool active) override { active_ = active; }
    // Trong phụ bản là đang săn, để Sống sót ăn và uống như lúc làm nhiệm vụ.
    [[nodiscard]] std::optional<ActivityFocus> focus() const override {
        if (!run_) return {};
        return ActivityFocus{0, contracts::QuestTarget::kill_monster, 0, false, 0};
    }
    [[nodiscard]] bool ready(const GameIo& io) const override { return !failed_ && config_ && (run_ || transfer_ || blocked(io).empty()); }
    [[nodiscard]] CapabilityStatus status() const override {
        return {!failed_ && (run_ || transfer_ || pending_ || moving_ || (hunting_ && ports_.hunter.status().busy)), reason_};
    }

    TickResult tick(GameIo& io) override {
        if (failed_) return TickResult::failed;
        if (!config_) { fail("chưa nhận config hành vi (set_behavior_config)"); return TickResult::failed; }
        if (!def_ || !io.view.server_state) return TickResult::idle;
        if (auto r = answer(io)) return *r;
        if (pending_) return tick_pending(io);
        if (!io.budget.can_dispatch(io.view) || !io.start || !io.finish) return TickResult::idle;
        if (moving_) {
            if (!run_ && !active_) ports_.mover.cancel();
            return drive_mover(io);
        }
        if (run_) return play(io);
        if (hunting_) return rest(io);
        if (io.now_ms < next_) return TickResult::idle;
        next_ = io.now_ms + ms("decision_ms");
        if (!active_ || role(io, 16) <= 0) return TickResult::idle;
        if (auto why = blocked(io); !why.empty()) { reason_ = std::move(why); return TickResult::idle; }
        return approach(io);
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!def_ || !config_ || !io.view.server_state) return;
        const auto now = io.now_ms;
        if (frame.command == 23) heart(frame);
        if (frame.command == 50005 && ev.dialog_row) read_menu(*ev.dialog_row);
        // Ngoài phụ bản chỉ nhận lần đưa vào đó. Sống sót hồi sinh thì tự trả lời 162 của nó, bộ não không giao nhịp cho hoạt động này.
        if (frame.command == 162 && ev.forced)
            if (const int map = int(number(*ev.forced, 3)); run_ || map == def_->map) transfer_ = Transfer{*ev.forced, map, false, now};
        if (frame.command == 123 && ev.map_reply) {
            if (run_ && run_->fighting && !run_->lost && ev.map_reply->transfer && here(io) != def_->map) lose("time", &io);
            see_reply(*ev.map_reply, io);
        } else if (!run_ && !transfer_ && io.view.fresh_for(io.view.session) && here(io) == def_->map) enter_room(io);   // bộ não dựng lại
        if (frame.command == kAwardCommand) see_award(ev.activity.event, io);
        if (run_ && run_->fighting && !run_->lost && here(io) == def_->map && role(io, 16) <= 0) lose("dead", &io);
        if (const auto fresh = ports_.hunter.boss_rate(); fresh > 0 && (!told_at_ || now - *told_at_ >= kTellMs)) { told_ = std::round(fresh); told_at_ = now; }
        // Lý do chưa đi hiện trên log cả khi hoạt động không được chọn. Tắt thì im lặng.
        if (run_ || now < reviewed_at_) return;
        reviewed_at_ = now + ms("decision_ms");
        if (!config_->flag("activity_you_long")) { skipped_.clear(); return; }
        const auto why = blocked(io);
        if (why != skipped_) {
            skipped_ = why;
            if (!why.empty()) std::cout << "you-long=SKIP reason=" << why << "\n" << std::flush;
        }
        if (!why.empty()) reason_ = why;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (pending_) (void)close(finish, contracts::RequestPhase::indeterminate, "you_long lost receipt; no replay");
        // Rớt mạng giữa trận: vào lại là ở ngoài, Chiến Thư đã mất (AllowReconnect = false).
        run_.reset(); transfer_.reset(); menu_.reset();
        moving_ = hunting_ = false;
    }

    [[nodiscard]] std::string memory() const override {
        if (fights_ <= 0 && !refused_ && told_ <= 0 && !lost_) return {};
        std::ostringstream out;
        out.precision(17);
        out << 1 << ' ' << day_ << ' ' << fights_ << ' ' << refused_ << ' ' << told_ << ' ' << (lost_ ? 1 : 0);
        if (lost_) {
            out << ' ' << lost_->level << ' ' << lost_->gear.size();
            for (const auto& [slot, piece] : lost_->gear) out << ' ' << slot << ' ' << piece.first << ' ' << piece.second;
            out << ' ' << lost_->skills.size();
            for (const auto& [skill, level] : lost_->skills) out << ' ' << skill << ' ' << level;
        }
        out << " .";
        return out.str();
    }
    [[nodiscard]] bool recall(const std::string& saved, const GameIo&) override {
        std::istringstream in(saved);
        int version = 0, fights = 0, has = 0;
        bool refused = false;
        std::int64_t day = -1;
        double told = 0;
        std::optional<PowerMark> lost;
        std::string end, more;
        if (!(in >> version) || version != 1 || !(in >> day >> fights >> refused >> told >> has) || fights < 0) return false;
        if (has) {
            std::size_t n = 0;
            lost.emplace();
            if (!(in >> lost->level >> n)) return false;
            for (; n; --n) { int slot = 0; std::pair<int, int> piece; if (!(in >> slot >> piece.first >> piece.second)) return false; lost->gear[slot] = piece; }
            if (!(in >> n)) return false;
            for (; n; --n) { int skill = 0, level = 0; if (!(in >> skill >> level)) return false; lost->skills[skill] = level; }
        }
        if (!(in >> end) || end != "." || in >> more) return false;
        const auto now = day_;
        day_ = day; fights_ = fights; refused_ = refused; told_ = told; lost_ = std::move(lost);
        if (now >= 0) new_day(now);             // gói nhịp tim đã tới trước lúc đọc được
        std::cout << "you-long=RECALL today=" << fights_ << " rate=" << std::llround(told_) << " lost=" << int(lost_.has_value()) << "\n" << std::flush;
        return true;
    }
};
} // namespace

std::unique_ptr<Activity> make_you_long(std::shared_ptr<const ktmbot::contracts::GameData> data, YouLongPorts ports) {
    return std::make_unique<YouLong>(std::move(data), ports);
}
} // namespace ktmbot::gameplay::activities
