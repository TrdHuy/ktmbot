#pragma once
#include "common.hpp"
#include <cstdint>
#include <string>

namespace ktmbot::contracts {
// A host-level intent/correlation envelope. Encoding/wire commands stay in ktmcore.
struct ProtocolRequest {
    SessionIdentity session;
    std::string capability_id;
    std::string intent_id;
    std::uint64_t deadline_monotonic_ms = 0;
    bool has_side_effect = false;

    [[nodiscard]] bool valid() const noexcept {
        return session.valid() && !capability_id.empty() && !intent_id.empty() &&
               deadline_monotonic_ms > 0;
    }
};

enum class RequestPhase : std::uint8_t {
    not_sent, pending, confirmed, rejected, timed_out, indeterminate,
    // Chỉ cho di chuyển (Evidence::client_prediction): chặng bị thay bằng gói đi mới hoặc gói dừng trước khi tới đích,
    // như client đổi đích khi đuổi mục tiêu hoặc dừng tay. Receipt ghi vị trí dự tính lúc thay.
    superseded
};

// Nguồn bằng chứng khi đóng một ý định.
// - server: gói hoặc trạng thái server trả về. Mặc định, dùng cho mọi capability.
// - client_prediction: chỉ cho capability "b1.move", cùng phiên (không phải đối chiếu sau khi đăng nhập lại).
//   Server KiemThe không gửi gì cho chính role khi nhận đường đi hợp lệ (GameServer KT_TCPHandler_Moving.cs:167-185,
//   ClientManager.cs:551-555). Client thật tin vị trí tự tính: gửi một C107 cho cả đường (Client
//   KTLeaderMovingManager.cs:191-245), đi theo đường với vận tốc tốc_chạy × 15 px/s, đi bộ thì chia 2
//   (GSprite_Moving.cs:77-161, KTGlobal_RoleAttributes.cs:54-57; server cùng công thức KTStoryBoardLogic.cs:129), và
//   chỉ sửa vị trí khi server gửi 161 (GScene_Network.cs:871-916). Bot ghi đúng niềm tin đó:
//     confirmed  khi hết thời gian đi dự tính mà không nhận 161 nào kể từ lúc gửi;
//     superseded khi gửi gói đi mới hoặc gói dừng trước lúc đó.
//   Khi đóng: server_observed = false, postcondition_verified = true (điều kiện sau kiểm theo dự tính), receipt bắt đầu
//   bằng "client-prediction" và ghi đường, tốc chạy, thời gian, vị trí dự tính. Có 161 thì đóng bằng Evidence::server.
enum class Evidence : std::uint8_t { server, client_prediction };

// ACK alone does not imply successful gameplay. Confirmation requires server-observed
// state/result AND a verified postcondition for the same intent and session generation,
// except movement closed by Evidence::client_prediction (see predicted_for).
struct ProtocolOutcome {
    ProtocolRequest request;
    RequestPhase phase = RequestPhase::not_sent;
    bool server_observed = false;
    bool postcondition_verified = false;
    Evidence evidence = Evidence::server;

    [[nodiscard]] bool committed_for(const SessionIdentity& current) const noexcept {
        return request.valid() && same_authority(request.session, current) &&
               phase == RequestPhase::confirmed && server_observed && postcondition_verified;
    }
    // Chặng đi đã đóng theo cách client tin vị trí (Evidence::client_prediction), cùng phiên current.
    [[nodiscard]] bool predicted_for(const SessionIdentity& current) const noexcept {
        return request.valid() && same_authority(request.session, current) && request.capability_id == "b1.move" &&
               evidence == Evidence::client_prediction && !server_observed && postcondition_verified &&
               (phase == RequestPhase::confirmed || phase == RequestPhase::superseded);
    }
    [[nodiscard]] bool needs_reconciliation() const noexcept {
        return phase == RequestPhase::indeterminate;
    }
};

// Loss of acknowledgement is not a reason to replay a side-effecting action.
[[nodiscard]] constexpr RequestPhase on_lost_ack(bool has_side_effect) noexcept {
    return has_side_effect ? RequestPhase::indeterminate : RequestPhase::timed_out;
}
} // namespace ktmbot::contracts
