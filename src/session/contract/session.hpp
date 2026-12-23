#pragma once

    #include "../../../libs/gametypes/src/contract/connection.hpp"
    #include <cstddef>
#include <memory>

    namespace ktmbot::session {
    // max_auth: số lượt đăng nhập SDK cùng lúc (KTM_BOT_MAX_AUTH). Kết nối không tự mở trong open();
    // lần poll() đầu tiên mới bắt đầu.
    [[nodiscard]] std::unique_ptr<contracts::ConnectionPool> make_connection_pool(std::size_t max_auth);
    } // namespace ktmbot::session
