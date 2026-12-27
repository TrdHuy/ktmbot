#pragma once
// Phần chung của tổ đội thật và gia tộc/bang (contract B6): ghi ý định vào nhật ký trước khi gửi, đóng ý định theo
// trạng thái server. Không phải contract: chỉ cài đặt trong module social dùng.
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace ktmbot::gameplay::social::detail {
struct Intent {
    contracts::ProtocolRequest request;
    std::string kind;            // create, invite, accept, list, apply, open, quit, answer...
    std::int64_t target = 0;     // role, gia tộc hoặc bang mà ý định nhắm tới
};

// Ghi ý định (io.start) rồi gửi gói. Nhật ký từ chối: không gửi, trả nullopt (bên gọi chờ social_retry_ms). Gửi lỗi: đóng indeterminate, không
// gửi lại, trả nullopt.
[[nodiscard]] inline std::optional<Intent> send_intent(GameIo& io, const std::string& capability, std::uint64_t& sequence,
                                                       std::uint64_t timeout_ms, int command, const std::string& body,
                                                       std::string kind, std::int64_t target, const std::string& note,
                                                       const std::string& tag = {}) {
    const auto& s = io.view.session;
    // Mã ý định chỉ nhận chữ, số, '_' và '-' (Store::token, src/persistence/store.hpp): đổi '.' của mã capability.
    std::string prefix = capability;
    if (!tag.empty()) prefix += "-" + tag.substr(0, 16);   // phân biệt hai bên cùng capability (hai Squad của một bot)
    for (char& c : prefix)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) c = '-';
    contracts::ProtocolRequest request{s, capability,
        prefix + "-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" +
            std::to_string(++sequence),
        io.now_ms + timeout_ms, true};
    if (!io.start || !io.send || !io.start(request, note)) return {};
    const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(body.data()), body.size());
    if (!io.send(command, bytes)) {
        if (io.finish)
            (void)io.finish({request, contracts::RequestPhase::indeterminate, false, false}, s,
                            "send failed; no replay", false);
        return {};
    }
    return Intent{std::move(request), std::move(kind), target};
}

// Nhật ký ý định (Store::finish_gameplay_intent) chỉ đóng được confirmed và rejected khi server_observed,
// postcondition_verified và receipt không rỗng; timed_out không ghi được và làm bot bị khóa ở ý định pending. Vì vậy
// rejected ở đây nghĩa là đã đối chiếu trạng thái server: server trả lời từ chối, hoặc hết reply_ms mà trạng thái
// server không đổi theo ý định (lời mời đội, đơn gia tộc không ai trả lời).
inline void close_intent(const contracts::FinishIntent& finish, const Intent& intent, contracts::RequestPhase phase,
                         const std::string& receipt) {
    if (!finish) return;
    const bool observed = phase == contracts::RequestPhase::confirmed || phase == contracts::RequestPhase::rejected;
    (void)finish({intent.request, phase, observed, observed}, intent.request.session, receipt, false);
}
} // namespace ktmbot::gameplay::social::detail
