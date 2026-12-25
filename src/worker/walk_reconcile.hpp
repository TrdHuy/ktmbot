#pragma once
// Bước đi dở của phiên trước (KiemTheMobile#250): dựng lại đúng ProtocolRequest gốc để đóng qua
// Store::finish_gameplay_intent(reconciled = true). Hàm thuần, không gửi gói nào.
//
// Store::unresolved_intents chỉ trả mã và trạng thái, nên lease và thế hệ kết nối của phiên cũ đọc từ mã do Mover đặt:
// "main-<lease>-<thế hệ>-<số>-move" (mover.cpp, intent()). Đọc sai cũng không đóng nhầm: Store chỉ đóng khi lease, thế
// hệ, world, role và loại "b1.move" khớp đúng dòng đã ghi trước khi gửi.
#include "../../libs/gametypes/src/contract/protocol.hpp"
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ktmbot::worker {

// nullopt: không phải bước đi, hoặc là bước đi của chính lease hiện tại (việc của bộ não đang chạy).
[[nodiscard]] inline std::optional<contracts::ProtocolRequest> earlier_walk(const std::string& intent_id,
                                                                            const contracts::SessionIdentity& current) {
    constexpr std::string_view prefix = "main-", suffix = "-move";
    std::string_view rest = intent_id;
    if (!rest.starts_with(prefix) || !rest.ends_with(suffix) || rest.size() <= prefix.size() + suffix.size()) return {};
    rest = rest.substr(prefix.size(), rest.size() - prefix.size() - suffix.size());
    std::uint64_t part[3]{};
    for (int i = 0; i < 3; ++i) {
        const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), part[i]);
        if (error != std::errc{} || !part[i]) return {};
        rest.remove_prefix(std::size_t(end - rest.data()));
        if (i == 2) break;
        if (!rest.starts_with('-')) return {};
        rest.remove_prefix(1);
    }
    if (!rest.empty() || part[0] >= current.lease_epoch) return {};
    auto session = current;
    session.lease_epoch = part[0];
    session.connection_generation = part[1];
    return contracts::ProtocolRequest{std::move(session), "b1.move", intent_id, 1, true};
}

} // namespace ktmbot::worker
