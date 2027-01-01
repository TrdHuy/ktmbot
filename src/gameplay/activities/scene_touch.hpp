#pragma once
// Bấm một vật trong cảnh (gói 50041: cơ quan, điểm hái) rồi chờ thanh tiến trình (50042) chạy hết (KiemTheMobile#396). Khác Gatherer: người gọi tự biết vật nào,
// ở đâu, và không nhất thiết được món gì. Server hủy thanh khi bị đánh. Ý định tên là "<tag>.open".
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <iostream>
#include <string>
#include <utility>

namespace ktmbot::gameplay::activities {
class SceneTouch {
public:
    enum class Touched { working, opened, missed, failed };   // missed: bị hủy hoặc server không nhận, bấm lại được. failed: nhật ký hỏng
    explicit SceneTouch(std::string tag) : tag_(std::move(tag)) {}
    [[nodiscard]] bool pending() const { return click_.has_value(); }

    Touched press(GameIo& io, std::int64_t actor, std::uint64_t collect_ms, std::uint64_t reply_ms, const std::string& before) {
        if (click_) return wait(io, reply_ms);
        const auto& s = io.view.session;
        Click k;
        k.collect = collect_ms;
        k.sent = io.now_ms;
        k.request = {s, tag_ + ".open", tag_ + "-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" + std::to_string(++sequence_) + "-open",
                     io.now_ms + collect_ms + 2 * reply_ms, true};
        if (!io.start || !io.start(k.request, "object=" + std::to_string(actor) + ";" + before)) return Touched::working;   // nhật ký còn việc khác: nhịp sau thử lại
        click_ = std::move(k);
        if (ktmcore::session::perform(io.receiver, io.schema, {ktmcore::session::PlayAction::Kind::collect, actor}, io.send) != ktmcore::session::ActionResult::sent)
            return close(io.finish, contracts::RequestPhase::indeterminate, "send failed; no replay") ? Touched::missed : Touched::failed;
        return Touched::working;
    }
    // Chết hoặc bị đưa đi giữa chừng: server đã bỏ lần bấm. false: nhật ký hỏng.
    bool drop(GameIo& io, const std::string& why) { return !click_ || close(io.finish, contracts::RequestPhase::rejected, why); }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) {
        if (frame.command != 50042 || !click_ || !ev.scene.data) return;
        const auto type = ktmcore::state::Entity(*ev.scene.data).number(1);
        if (type == 1 && !click_->started) click_->started = io.now_ms;
        if (type == 2 && click_->started && !click_->stopped) click_->stopped = io.now_ms;
    }
    void interrupted(const contracts::FinishIntent& finish) {
        if (click_) (void)close(finish, contracts::RequestPhase::indeterminate, tag_ + " lost receipt; no replay");
    }

private:
    struct Click { contracts::ProtocolRequest request; std::uint64_t collect = 0, sent = 0, started = 0, stopped = 0; };
    std::string tag_;
    std::uint64_t sequence_ = 0;
    std::optional<Click> click_;

    Touched wait(GameIo& io, std::uint64_t reply_ms) {
        const auto& k = *click_;
        if (k.stopped) {
            const auto ran = k.stopped - k.started;
            const bool whole = ran * 10 >= k.collect * 9;   // chừa cho độ trễ mạng
            const auto note = "server bar ran " + std::to_string(ran) + "/" + std::to_string(k.collect) + " ms";
            if (!close(io.finish, whole ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected, note)) return Touched::failed;
            return whole ? Touched::opened : Touched::missed;
        }
        if (k.started ? io.now_ms < k.request.deadline_monotonic_ms : io.now_ms < k.sent + reply_ms) return Touched::working;
        return close(io.finish, contracts::RequestPhase::rejected, k.started ? "server bar never stopped" : "server started no bar") ? Touched::missed : Touched::failed;
    }
    bool close(const contracts::FinishIntent& finish, contracts::RequestPhase phase, const std::string& receipt) {
        const auto k = *std::exchange(click_, std::nullopt);
        const bool known = phase != contracts::RequestPhase::indeterminate;
        return finish && finish({k.request, phase, known, known}, k.request.session, receipt, false);
    }
};
} // namespace ktmbot::gameplay::activities
