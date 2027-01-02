#pragma once
#include "common.hpp"
#include "dojo.hpp"
#include <cstdint>

namespace ktmcore::session { class World; }

namespace ktmbot::contracts {
// Read-only, borrowed authoritative state. Do not cache across reconnect, tick or lease change.
// The existing ktmcore::session::World remains the state implementation/source of truth.
template<class WorldState>
struct ObservedStateView {
    SessionIdentity session;
    const WorldState* server_state = nullptr;
    std::uint64_t observed_at_monotonic_ms = 0;
    bool resync_required = true;
    // KiemTheMobile#517: nullptr khi phiên này chưa nhận gói 50155 nào, tức nhân vật không ở trong chuỗi.
    const DojoState* dojo = nullptr;

    [[nodiscard]] bool fresh_for(const SessionIdentity& current) const noexcept {
        return same_authority(session, current) && server_state != nullptr &&
               observed_at_monotonic_ms > 0 && !resync_required;
    }
    // Đang ở trong chuỗi Thiên Võ Đường.
    [[nodiscard]] bool trying() const noexcept { return dojo && dojo->stage > 0; }
    // Cửa chung cho câu hỏi "đã vào phái nào": đang thử thì 0, dù thẻ 4 của role mang phái thử. Chỉ việc ra chiêu được đọc thẳng thẻ 4, 45.
    [[nodiscard]] int joined_faction() const {
        return trying() || !server_state ? 0 : int(server_state->character.role.number(4));
    }
};

using CoreStateView = ObservedStateView<ktmcore::session::World>;
} // namespace ktmbot::contracts
