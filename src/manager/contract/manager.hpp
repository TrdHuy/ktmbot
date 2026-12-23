#pragma once

    #include "../../../libs/gametypes/src/contract/store.hpp"
    #include <string>

    namespace ktmbot::manager {
    struct Response { int status = 500; std::string body; };
    // Xử lý một request HTTP thô. secret rỗng thì từ chối mọi request.
    [[nodiscard]] Response handle_request(contracts::Store& store, const std::string& request, const std::string& secret);
    // Lắng nghe 127.0.0.1:port tới khi bị dừng. Trả mã thoát.
    int serve(contracts::Store& store, int port, const std::string& secret);
    } // namespace ktmbot::manager
