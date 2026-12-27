#pragma once

    #include "../../../libs/gametypes/src/contract/store.hpp"
    #include <memory>
    #include <string>

    namespace ktmbot::persistence {
    // Tạo file và schema nếu chưa có. Lỗi mở hoặc migrate thì ném std::runtime_error.
    [[nodiscard]] std::unique_ptr<contracts::Store> open_store(const std::string& path);
    } // namespace ktmbot::persistence
