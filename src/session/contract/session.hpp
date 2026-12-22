#pragma once

    #include "../../contract/connection.hpp"
    #include <memory>

    namespace ktmbot::session {
    // Không tự kết nối trong hàm dựng; lần poll() đầu tiên mới bắt đầu.
    [[nodiscard]] std::unique_ptr<contracts::GameConnection> make_game_connection(const contracts::ConnectionConfig& config);
    } // namespace ktmbot::session
