#pragma once
// Kho bot dùng chung cho manager và worker: bot, lease, cấu hình theo phạm vi, nhật ký ý định.
// Cài đặt SQLite nằm trong module persistence; manager và worker chỉ thấy giao diện này.
#include "protocol.hpp"
#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::contracts {

struct BotRecord {
    std::string id, world, group, account, profile, desired, status;
    std::int64_t role = 0;
};
struct ConfigValue { std::string value, origin; };   // origin: "world:w1", "bot:b1"...
struct Lease { std::string worker; std::int64_t epoch = 0, expires = 0; bool granted = false; };
// Một dòng bảng audit. subject: id bot với hành động của bot (register, desired...), "<scope>:<tên>" với
// behavior_set ("bot:b1", "world:qa", "group:g1"); detail do bên ghi chọn (behavior_set: JSON, config/README.md).
struct AuditRow { std::int64_t id = 0, at_ms = 0; std::string action, subject, detail; };
// Một dòng bảng settings đúng như đã lưu (chưa hợp nhất), cho lệnh behavior-migrate.
struct SettingRow { std::string scope, subject, key, value; };

class Store {
public:
    virtual ~Store() = default;
    // Bot
    virtual void register_bot(const BotRecord& bot) = 0;
    [[nodiscard]] virtual std::optional<BotRecord> bot(const std::string& id) = 0;
    [[nodiscard]] virtual std::vector<BotRecord> bots(const std::string& world = "") = 0;
    virtual void desired(const std::string& id, const std::string& value) = 0;
    virtual bool update_role(const std::string& id, std::int64_t role) = 0;
    virtual void mark_status(const std::string& id, const std::string& status) = 0;
    // Lease: chỉ worker giữ lease mới được gửi gói cho bot đó
    virtual Lease acquire(const std::string& id, const std::string& worker, std::int64_t ttl_ms,
                          std::int64_t max_world_online) = 0;
    virtual bool renew(const std::string& id, const Lease& lease, std::int64_t ttl_ms) = 0;
    [[nodiscard]] virtual bool holds(const std::string& id, const Lease& lease) = 0;
    virtual void release(const std::string& id, const Lease& lease) = 0;
    // Cấu hình theo phạm vi world/group/bot/profile, có lịch sử và rollback
    virtual void config_set(const std::string& scope, const std::string& subject, const std::string& key,
                            const std::string& value, const std::string& actor, bool dry_run) = 0;
    virtual void config_unset(const std::string& scope, const std::string& subject, const std::string& key,
                              const std::string& actor) = 0;
    virtual void config_rollback(std::int64_t revision) = 0;
    [[nodiscard]] virtual std::map<std::string, ConfigValue> effective(const BotRecord& bot) = 0;
    // Nhật ký ý định gameplay: ghi trước khi gửi, đóng khi có kết quả.
    // finish_gameplay_intent với outcome.evidence == Evidence::client_prediction (protocol.hpp): chỉ nhận khi
    // outcome.predicted_for(current), reconciled == false và receipt không rỗng; ghi status "confirmed" hoặc
    // "superseded". Mọi trường hợp khác của client_prediction trả false. Evidence::server giữ luật cũ (không nhận
    // superseded).
    virtual bool start_gameplay_intent(const ProtocolRequest& request, const Lease& lease,
                                       const std::string& before_state) = 0;
    virtual bool finish_gameplay_intent(const ProtocolOutcome& outcome, const SessionIdentity& current,
                                        const Lease& lease, const std::string& receipt, bool reconciled) = 0;
    [[nodiscard]] virtual std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string& bot) = 0;
    [[nodiscard]] virtual std::int64_t audit_count() = 0;
    // ----- Contract config-hanh-vi (config/README.md, mục "Ai ghi, ghi thế nào" và "Chuyển đổi") -----
    // Thân mặc định ném std::logic_error để Store giả trong test cũ còn build; persistence override cả bốn hàm.
    // Ghi một dòng audit (action, subject, detail; at_ms là giờ ghi). Trả id của dòng. action, subject không rỗng.
    virtual std::int64_t audit(const std::string& action, const std::string& subject, const std::string& detail) {
        (void)action; (void)subject; (void)detail;
        throw std::logic_error("Store::audit chưa cài");
    }
    // Các dòng có đúng action; subject rỗng thì mọi subject. Mới nhất trước, nhiều nhất limit dòng.
    [[nodiscard]] virtual std::vector<AuditRow> audits(const std::string& action, const std::string& subject,
                                                       std::size_t limit) {
        (void)action; (void)subject; (void)limit;
        throw std::logic_error("Store::audits chưa cài");
    }
    // Một dòng audit theo id; không có thì nullopt.
    [[nodiscard]] virtual std::optional<AuditRow> audit_row(std::int64_t id) {
        (void)id;
        throw std::logic_error("Store::audit_row chưa cài");
    }
    // Mọi dòng bảng settings (mọi scope, kể cả profile), sắp theo scope, subject, key.
    [[nodiscard]] virtual std::vector<SettingRow> settings() {
        throw std::logic_error("Store::settings chưa cài");
    }
};

} // namespace ktmbot::contracts
