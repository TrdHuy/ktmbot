#pragma once

    #include "../../../libs/gametypes/src/contract/behavior_config.hpp"
    #include "../../../libs/gametypes/src/contract/store.hpp"
    #include <ostream>
    #include <string>
    #include <string_view>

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
    // Lệnh một lần `ktmbot-manager behavior-migrate <botstore> <dir> [<knowledge_dir> <world>]` (config/README.md, mục
    // "Chuyển đổi"). table là nội dung <dir>/behavior.migrate.json: đổi tên khóa settings cũ và cách đọc policy.txt,
    // file ngưỡng (không viết các tên đó trong code). Chuyển mọi dòng Store::settings() có khóa hành vi sang file ghi đè
    // qua behavior.write (actor migrate, mỗi file một dòng audit behavior_set), rồi xóa các dòng đó. knowledge_dir khác
    // rỗng thì gộp thêm các file của bảng vào worlds/<world>.json, chỉ giữ khóa khác behavior.default.json. Kiểm hết
    // (dry run) trước khi ghi: lỗi thì in từng lỗi ra log, không ghi file nào, không xóa dòng nào, trả 1. Xong trả 0.
    int behavior_migrate(contracts::Store& store, contracts::BehaviorFiles& behavior, std::string_view table,
                         const std::string& knowledge_dir, const std::string& world, std::ostream& log);
    } // namespace ktmbot::manager
