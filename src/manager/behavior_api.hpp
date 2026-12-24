#pragma once
// API /behavior* của manager (phần cài đặt): đọc, ghi file config hành vi qua BehaviorFiles, audit behavior_set qua
// Store. Bảng lệnh ở config/README.md, mục "API manager".
#include "contract/manager.hpp"
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

// Ghi một file ghi đè và dòng audit behavior_set. Dùng chung cho API, rollback và behavior-migrate.
struct Written { int status = 500; contracts::BehaviorWrite result; };
[[nodiscard]] Written write_audited(contracts::Store& store, contracts::BehaviorFiles& files, contracts::BehaviorScope scope,
                                    const std::string& subject, const std::string& patch, const std::string& base,
                                    const std::string& actor, bool dry_run);

} // namespace ktmbot::manager::behavior
