#pragma once
// Phần chung của các hoạt động có NPC đưa vào map riêng (KiemTheMobile#392): bấm NPC theo một chuỗi lựa chọn, trả lời 162 của server, tự hồi sinh,
// giờ máy chủ. Mỗi hoạt động một ServerTrip; mọi ý định của nó tên là "<tag>.talk|choose|map|revive",
// và "<tag>.<tên>" với yêu cầu gửi thẳng bằng ask().
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/state/population.hpp>
#include <cmath>
#include <iostream>
#include <map>
#include <string>
#include <utility>

namespace ktmbot::gameplay::activities {
class ServerTrip {
public:
    using Object = ktmcore::serialization::Object;
    // refused: NPC trả lời câu khác (text()), hoặc không có lựa chọn cần tìm. silent: NPC không trả lời. unseen: chưa thấy NPC.
    enum class Talk { working, unseen, refused, silent, failed };
    static constexpr std::int64_t kDayMs = 24 * 3600000LL;

    explicit ServerTrip(std::string tag) : tag_(std::move(tag)) {}
    void configure(std::uint64_t reply_ms) { reply_ms_ = reply_ms; }
    [[nodiscard]] bool failed() const { return !broken_.empty(); }
    [[nodiscard]] const std::string& broken() const { return broken_; }
    [[nodiscard]] bool pending() const { return pending_.has_value(); }
    [[nodiscard]] bool moving() const { return transfer_.has_value(); }
    [[nodiscard]] int destination() const { return transfer_ ? transfer_->map : 0; }
    [[nodiscard]] const std::string& text() const { return text_; }
    // Giờ máy chủ lúc này; 0 khi chưa có gói nhịp tim nào.
    [[nodiscard]] std::int64_t server_ms(std::uint64_t now) const { return server_ms_ ? server_ms_ + std::int64_t(now - server_at_) : 0; }

    // Một mốc theo đồng hồ now_ms, đổi sang giờ máy chủ; 0 khi chưa biết.
    [[nodiscard]] std::int64_t server_at(std::uint64_t now, std::uint64_t at) const {
        const auto server = server_ms(now);
        return server ? server + std::int64_t(at - now) : 0;
    }
    // Lý do của hoạt động kèm lời của Squad: đã rao lúc nào, còn mấy chỗ, đang chờ gì.
    [[nodiscard]] static std::string with_squad(std::string reason, const Squad& squad) {
        const auto note = squad.status().reason;
        return note.empty() ? reason : reason + "; " + note;
    }

    static std::int64_t role(const GameIo& io, int tag) { return io.view.server_state->character.role.number(tag); }
    static int here(const GameIo& io) { return int(role(io, 12)); }
    static contracts::Point position(const GameIo& io) { return {int(role(io, 13)), int(role(io, 14))}; }
    static float apart(contracts::Point a, contracts::Point b) { return std::hypot(float(a.x - b.x), float(a.y - b.y)); }

    // Trả lời 162 ngay trong nhịp này. nullopt: không có gì phải trả lời.
    std::optional<TickResult> answer(GameIo& io) {
        if (!transfer_) return {};
        if (transfer_->sent) {
            const bool late = io.now_ms >= transfer_->at + reply_ms_;
            if (!late) return TickResult::working;
            std::cout << tag_ << "=MAP-SILENT to=" << transfer_->map << "\n" << std::flush;
            transfer_.reset();
            if (pending_ && pending_->step == Step::map && !close(io.finish, contracts::RequestPhase::rejected, "server state after reply_ms: map=" + std::to_string(here(io))))
                return TickResult::failed;
            return {};
        }
        if (!io.view.server_state->transition.waiting()) { transfer_.reset(); return {}; }   // đã có người trả lời
        if (!io.budget.can_dispatch(io.view)) return TickResult::working;
        // Được đưa đi chính là câu trả lời của lần bấm; hội thoại, hồi sinh đang chờ thì không còn nghĩa.
        if (pending_ && !close(io.finish, pending_->step == Step::choose || asking() ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected,
                               "server moves role to map=" + std::to_string(transfer_->map))) return TickResult::failed;
        auto body = ktmcore::serialization::encode_message(io.schema, "scmap_change", transfer_->fields);
        if (!body) { broken_ = "thiếu layout scmap_change"; return TickResult::failed; }
        // Nhật ký còn ý định của việc khác thì vẫn trả lời: vắng quá lâu là mất phụ bản.
        const bool noted = open(io, Step::map, "from=" + std::to_string(here(io)) + ";to=" + std::to_string(transfer_->map));
        if (!io.send(123, *body)) {
            if (noted && !close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay")) return TickResult::failed;
            return TickResult::working;
        }
        transfer_->sent = true;
        transfer_->at = io.now_ms;
        return TickResult::working;
    }

    // Bấm NPC npc đứng ở at rồi chọn lần lượt path (số trong script Lua của NPC, dương; hội thoại do C# dựng: xem settle). Gọi lại mỗi nhịp tới khi khác working; được đưa đi thì answer() lo tiếp.
    Talk converse(GameIo& io, int npc, contracts::Point at, const std::vector<int>& path, float tolerance) {
        if (pending_) {
            const bool answered = menu_.has_value(), late = io.now_ms >= pending_->request.deadline_monotonic_ms;
            if (!answered && !late) return Talk::working;
            const bool last = pending_->step == Step::choose && step_ == path.size();
            // Lựa chọn cuối được làm thì server đưa đi, không mở hội thoại.
            if (!close(io.finish, answered && !last ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected,
                       answered ? "server dialog" : "server state after reply_ms: map=" + std::to_string(here(io)))) return Talk::failed;
            if (!answered) { reset_talk(); return Talk::silent; }
            if (last) { reset_talk(); return Talk::refused; }
            return Talk::working;
        }
        std::int64_t actor = -1;
        for (const auto& [id, who] : io.view.server_state->population.residents)
            if (who && who->number(2) == npc && apart({int(who->number(5)), int(who->number(6))}, at) <= tolerance) actor = id;
        if (actor < 0) return Talk::unseen;
        if (clicked_at_ && io.now_ms < clicked_at_ + kGapMs) return Talk::working;
        const auto before = "npc=" + std::to_string(npc) + ";map=" + std::to_string(here(io));
        if (!talking_ || !menu_ || menu_->actor != actor) {
            if (!open(io, Step::talk, before)) return Talk::working;   // nhật ký còn việc khác: nhịp sau thử lại
            reset_talk();
            talking_ = true;
            clicked_at_ = io.now_ms;
            if (ktmcore::session::perform(io.receiver, io.schema, {ktmcore::session::PlayAction::Kind::talk, actor}, io.send) != ktmcore::session::ActionResult::sent)
                return unsent(io);
            return Talk::working;
        }
        const auto choice = -std::int64_t(path.at(step_));   // Lua_NPCDialog.AddSelection đặt Selections[-id]: trên dây là số âm, cả hai chiều
        auto packet = menu_->choices.contains(choice) ? io.view.server_state->dialog_reply(io.schema, {menu_->id, actor, {}}, choice, -1) : std::nullopt;
        if (!packet) { reset_talk(); return Talk::refused; }
        if (!open(io, Step::choose, before + ";choice=" + std::to_string(choice))) return Talk::working;
        menu_.reset();
        ++step_;
        clicked_at_ = io.now_ms;
        return io.send(packet->command, packet->body) ? Talk::working : unsent(io);
    }
    // Thôi chuyến mà còn ý định chờ: đóng khi có trả lời hoặc hết hạn. false: nhật ký hỏng.
    bool expire(GameIo& io) {
        if (!pending_ || (!menu_ && io.now_ms < pending_->request.deadline_monotonic_ms)) return true;
        return close(io.finish, contracts::RequestPhase::rejected, "trip dropped; server map=" + std::to_string(here(io)));
    }
    // Hội thoại do C# dựng trong phó bản (KiemTheMobile#396) không trả lời lựa chọn cuối: người gọi thấy server đổi theo thì gọi hàm này. Lựa chọn thứ n của nó
    // là -n trên dây, nên path dùng số dương như thường. false: nhật ký hỏng.
    bool settle(const contracts::FinishIntent& finish, const std::string& receipt) {
        const bool talking = pending_ && (pending_->step == Step::talk || pending_->step == Step::choose);
        reset_talk();
        return !talking || close(finish, contracts::RequestPhase::confirmed, receipt);
    }
    // Hội thoại converse đang mở có lựa chọn này không (số đúng như trên dây).
    [[nodiscard]] bool offers(std::int64_t choice) const { return talking_ && menu_ && menu_->choices.contains(choice); }
    // Chữ của lựa chọn đó; không có thì rỗng.
    [[nodiscard]] std::string label(std::int64_t choice) const { return offers(choice) ? menu_->choices.at(choice) : std::string{}; }
    // Đã gửi lựa chọn, đang chờ server.
    [[nodiscard]] bool chosen() const { return pending_ && pending_->step == Step::choose; }
    void reset_talk() { menu_.reset(); step_ = 0; talking_ = false; }

    // Yêu cầu không qua NPC (KiemTheMobile#517): gửi body, rồi người gọi tự nhận ra câu trả lời và gọi replied(). false: chưa gửi được, nhịp sau thử lại.
    bool ask(GameIo& io, const std::string& name, int command, const std::string& body, const std::string& before) {
        if (pending_ || !open(io, Step::ask, before, name)) return false;
        if (io.send(command, {reinterpret_cast<const std::uint8_t*>(body.data()), body.size()})) return true;
        (void)close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay");
        return false;
    }
    [[nodiscard]] bool asking() const { return pending_ && pending_->step == Step::ask; }
    [[nodiscard]] bool late(std::uint64_t now) const { return pending_ && now >= pending_->request.deadline_monotonic_ms; }
    bool replied(const contracts::FinishIntent& finish, contracts::RequestPhase phase, const std::string& receipt) { return !asking() || close(finish, phase, receipt); }

    // Đang ngã trong map mà server chờ người chơi bấm "Về thành". true: đã gửi hoặc đang chờ.
    bool revive(GameIo& io) {
        if (pending_) {
            if (pending_->step == Step::revive && io.now_ms >= pending_->request.deadline_monotonic_ms)
                (void)close(io.finish, contracts::RequestPhase::rejected, "server hp=" + std::to_string(role(io, 16)));
            return true;
        }
        if (!offered_) return false;
        auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.revive(1);
        if (!packet || !open(io, Step::revive, "map=" + std::to_string(here(io)))) return false;
        // Hết hạn mà vẫn ngã thì bấm lại: offered_ chỉ tắt khi server báo máu dương.
        if (!io.send(packet->command, packet->body)) (void)close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay");
        return true;
    }

    enum class Seen { nothing, forced, arrived, refused };
    // wants(map): 162 tới map này có phải việc của hoạt động không.
    template<class Wants> Seen observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io, Wants&& wants) {
        if (role(io, 16) > 0) {
            offered_ = false;
            if (pending_ && pending_->step == Step::revive) (void)close(io.finish, contracts::RequestPhase::confirmed, "server hp=" + std::to_string(role(io, 16)));
        }
        if (frame.command == 23) {
            const auto fields = ktmcore::serialization::decode_fields(frame.body);
            if (const auto at = fields ? ktmcore::state::Entity(*fields).number(3) : 0; at > 0) { server_ms_ = at; server_at_ = io.now_ms; }
        }
        if (frame.command == 50010) offered_ = true;
        if (frame.command == 50005 && ev.dialog_row) read_menu(*ev.dialog_row);
        if (frame.command == 162 && ev.forced) {
            const auto map = int(ktmcore::state::Entity(*ev.forced).number(3));
            if (!wants(map)) return Seen::nothing;
            transfer_ = Transfer{*ev.forced, map, false, io.now_ms};
            return Seen::forced;
        }
        if (frame.command != 123 || !ev.map_reply) return Seen::nothing;
        const bool mine = std::exchange(transfer_, std::nullopt).has_value();
        if (pending_ && pending_->step == Step::map)
            (void)close(io.finish, ev.map_reply->transfer ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected, "server map=" + std::to_string(here(io)));
        if (ev.map_reply->transfer) { menu_.reset(); return Seen::arrived; }
        if (mine) std::cout << tag_ << "=MAP-REFUSED\n" << std::flush;
        return Seen::refused;
    }
    void interrupted(const contracts::FinishIntent& finish) {
        if (pending_) (void)close(finish, contracts::RequestPhase::indeterminate, tag_ + " lost receipt; no replay");
        transfer_.reset();
        reset_talk();
        offered_ = false;
    }

private:
    static constexpr std::uint64_t kGapMs = 600;    // KTGlobal.DialogClickDelay 500 ms, chừa 100 ms cho mạng
    enum class Step { talk, choose, map, revive, ask };
    struct Pending { contracts::ProtocolRequest request; Step step = Step::talk; };
    struct Menu { std::int64_t id = 0, actor = -1; std::map<std::int64_t, std::string> choices; };
    struct Transfer { Object fields; int map = 0; bool sent = false; std::uint64_t at = 0; };

    std::string tag_, broken_, text_;
    std::uint64_t reply_ms_ = 0, sequence_ = 0, clicked_at_ = 0, server_at_ = 0;
    std::int64_t server_ms_ = 0;
    std::size_t step_ = 0;
    bool offered_ = false;                          // server đang mở bảng hồi sinh (50010)
    bool talking_ = false;                          // hội thoại đang mở là do converse bấm, không phải của việc khác
    std::optional<Pending> pending_;
    std::optional<Menu> menu_;                      // hội thoại mới nhất chưa trả lời
    std::optional<Transfer> transfer_;

    Talk unsent(GameIo& io) {
        reset_talk();
        return close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay") ? Talk::working : Talk::failed;
    }
    bool open(GameIo& io, Step step, const std::string& before, const std::string& asked = {}) {
        static constexpr const char* names[] = {"talk", "choose", "map", "revive"};
        const std::string name = step == Step::ask ? asked : names[int(step)];
        const auto& s = io.view.session;
        Pending p{{s, tag_ + "." + name, tag_ + "-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" +
                       std::to_string(++sequence_) + "-" + name, io.now_ms + reply_ms_, true}, step};
        if (!io.start || !io.start(p.request, before)) return false;
        pending_ = std::move(p);
        return true;
    }
    bool close(const contracts::FinishIntent& finish, contracts::RequestPhase phase, const std::string& receipt) {
        const auto p = *std::exchange(pending_, std::nullopt);
        const bool known = phase != contracts::RequestPhase::indeterminate;
        if (finish && finish({p.request, phase, known, known}, p.request.session, receipt, false)) return true;
        broken_ = "nhật ký không nhận kết quả";
        return false;
    }
    void read_menu(const Object& row) {
        Menu m;
        text_.clear();
        for (const auto& [key, value] : row) {
            if (const auto* n = std::get_if<std::int64_t>(&value.data)) { if (key == 1) m.id = *n; if (key == 2) m.actor = *n; }
            if (const auto* s = std::get_if<std::string>(&value.data); s && key == 3) text_ = *s;
            if (const auto* o = std::get_if<Object>(&value.data); o && key == 4) for (const auto& [id, words] : *o) { const auto* said = std::get_if<std::string>(&words.data); m.choices[id] = said ? *said : std::string{}; }
        }
        menu_ = std::move(m);
    }
};
} // namespace ktmbot::gameplay::activities
