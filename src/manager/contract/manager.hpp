#pragma once

    #include "../../../libs/gametypes/src/contract/behavior_config.hpp"
    #include "../../../libs/gametypes/src/contract/store.hpp"
    #include <string>

    namespace ktmbot::manager {
    struct Response { int status = 500; std::string body; };
    // Xử lý một request HTTP thô. secret rỗng thì từ chối mọi request.
    [[nodiscard]] Response handle_request(contracts::Store& store, const std::string& request, const std::string& secret);
    // Lắng nghe 127.0.0.1:port tới khi bị dừng. Trả mã thoát.
    int serve(contracts::Store& store, int port, const std::string& secret);
    // Contract config-hanh-vi: như trên, thêm API /behavior* đọc và ghi file config hành vi qua behavior (AGENTS.md của
    // manager, mục "API config hành vi"). Manager là bên duy nhất ghi file ghi đè; mỗi lần ghi có một dòng audit.
    [[nodiscard]] Response handle_request(contracts::Store& store, contracts::BehaviorFiles& behavior,
                                          const std::string& request, const std::string& secret);
    int serve(contracts::Store& store, contracts::BehaviorFiles& behavior, int port, const std::string& secret);
    } // namespace ktmbot::manager
