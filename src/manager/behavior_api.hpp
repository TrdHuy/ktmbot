#pragma once
// API /behavior* của manager (phần cài đặt): đọc, ghi file config hành vi qua BehaviorFiles, audit behavior_set qua
// Store. Bảng lệnh ở config/README.md, mục "API manager".
#include "contract/manager.hpp"
#include <chrono>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace ktmbot::manager {
// Kho bận (KiemTheMobile#275): làm lại tới 1 giây rồi ném StoreBusy. Chỉ bọc việc mà StoreBusy nghĩa là chưa ghi gì.
template<class F> auto patient(F&& work) -> decltype(work()) {
    for (const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(1);;) {
        try { return work(); }
        catch (const contracts::StoreBusy&) { if (std::chrono::steady_clock::now() >= until) throw; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}
} // namespace ktmbot::manager

namespace ktmbot::manager::behavior {

using Query = std::map<std::string, std::string>;

// Trả nullopt nếu path không phải /behavior*.
[[nodiscard]] std::optional<Response> route(contracts::Store& store, contracts::BehaviorFiles& files,
                                            const std::string& method, const std::string& path, const Query& query,
                                            const std::string& body);

// {"problems":[{"origin","key","reason"},...]}
[[nodiscard]] std::string problems_json(const std::vector<contracts::BehaviorProblem>& problems);
[[nodiscard]] std::string sha256_hex(std::string_view text);
[[nodiscard]] bool parse_scope(const std::string& text, contracts::BehaviorScope& scope);
[[nodiscard]] std::string scope_name(contracts::BehaviorScope scope);

// Ghi một file ghi đè và dòng audit behavior_set. Dùng chung cho API, rollback và behavior-migrate. orphan: file của bot không
// còn trong store vẫn ghi được (chỉ behavior-migrate dùng, để dọn khóa đã bỏ).
struct Written { int status = 500; contracts::BehaviorWrite result; };
[[nodiscard]] Written write_audited(contracts::Store& store, contracts::BehaviorFiles& files, contracts::BehaviorScope scope,
                                    const std::string& subject, const std::string& patch, const std::string& base,
                                    const std::string& actor, bool dry_run, bool orphan = false);

} // namespace ktmbot::manager::behavior
