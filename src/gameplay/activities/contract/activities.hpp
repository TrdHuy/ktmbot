#pragma once

    #include "../../../../libs/capabilities/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::activities {
    // Chọn hoạt động: giữ hoạt động hiện tại nếu đang bận; nếu không, lấy hoạt động đứng đầu ranked mà ready.
    // Trả "" nếu không có hoạt động nào được chạy.
    [[nodiscard]] std::string choose_activity(const std::vector<std::string>& ranked, const std::string& current,
                                              bool safe_to_switch,
                                              const std::function<bool(const std::string&)>& ready);
    } // namespace ktmbot::gameplay::activities
