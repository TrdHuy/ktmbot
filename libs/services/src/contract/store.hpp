#pragma once
// Kho bot dùng chung cho manager và worker: bot, lease, cấu hình theo phạm vi, nhật ký ý định.
// Cài đặt SQLite nằm trong module persistence; manager và worker chỉ thấy giao diện này.
#include "../../../gametypes/src/contract/protocol.hpp"
#include <cstdint>
#include <map>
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
    // Nhật ký ý định gameplay: ghi trước khi gửi, đóng khi có kết quả
    virtual bool start_gameplay_intent(const ProtocolRequest& request, const Lease& lease,
                                       const std::string& before_state) = 0;
    virtual bool finish_gameplay_intent(const ProtocolOutcome& outcome, const SessionIdentity& current,
                                        const Lease& lease, const std::string& receipt, bool reconciled) = 0;
    [[nodiscard]] virtual std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string& bot) = 0;
    [[nodiscard]] virtual std::int64_t audit_count() = 0;
};

} // namespace ktmbot::contracts
