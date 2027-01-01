#pragma once
// Dọn túi trước khi đi (KiemTheMobile#490, AGENTS.md mục "Tần Lăng", "Vượt ải gia tộc"): hoạt động đòi số ô qua bag_slots() rồi chờ một lát để
// Outfitter lấy lượt. Outfitter đang bán, ghép thì bộ não không hỏi tới hoạt động, nên hết lượt của nó là đã quá hạn chờ: dọn tới đâu đi tới đó.
#include "mail_box.hpp"
#include <cstdint>
#include <optional>

namespace ktmbot::gameplay::activities {
class BagTidy {
    std::optional<std::uint64_t> until_;
public:
    static constexpr std::uint64_t kWaitMs = 10000;
    static constexpr const char* kWhy = "dọn túi trước khi đi";
    [[nodiscard]] static std::string lacking(int floor) { return "túi cần trống " + std::to_string(floor) + " ô"; }
    // Đúng: còn chờ. enough: túi đã đủ ô muốn có.
    [[nodiscard]] bool wait(std::uint64_t now, bool enough) {
        if (enough) { until_.reset(); return false; }
        if (!until_) until_ = now + kWaitMs;
        return now < *until_;
    }
    void reset() { until_.reset(); }
};
} // namespace ktmbot::gameplay::activities
