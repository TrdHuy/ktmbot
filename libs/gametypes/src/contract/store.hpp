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

// status do worker ghi (mark_status): starting (đang vào game), online (trong game), disconnected (phiên kết thúc do mất
// kết nối thật, server đóng, đăng nhập lỗi hay lỗi phiên trong bot, trong khi desired vẫn là online: bot ở ngoài game
// và CHỜ người vận hành tắt rồi bật lại, không tự vào lại), quarantined (bộ não dừng, bot vẫn đứng trong game),
// config_invalid, offline (người vận hành tắt hoặc worker thoát). Contract "luôn ở trong game" bỏ recovering.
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
// Bản config hành vi worker đang chạy cho một bot (contract bản config đang chạy, config/README.md mục "Bản đang
// chạy"). Worker ghi, manager đọc để dashboard hiện đúng giá trị bot đang dùng cả khi file trên đĩa đang sai.
struct RunningBehavior {
    std::string bot, worker;          // id bot; worker_id của worker đang chạy bot
    std::string sha;                  // BehaviorConfig::sha() của bản đang áp cho bộ não
    std::string values;               // BehaviorConfig::json() của bản đó: {"<khóa>":{"value","origin"}} theo thứ tự schema
    std::int64_t applied_ms = 0;      // giờ hệ thống (ms) lúc set_behavior_config bản này
    std::int64_t checked_ms = 0;      // giờ hệ thống (ms) lần cuối worker nạp file của bot (hợp lệ hay sai)
    bool file_ok = true;              // lần nạp cuối hợp lệ; false: file đang sai, bot giữ bản sha
    std::string problems = "[]";      // JSON mảng [{"origin","key","reason"}] của lần nạp cuối; "[]" khi file_ok
};

// ----- Contract thao tác treo (KiemTheMobile#250) -----
// Một ý định chưa có kết quả, đủ dữ liệu để bộ não phán quyết (Brain::judge_intent) và dashboard giải thích.
struct OpenIntent {
    // Đúng quyền lúc ghi: bot, world, role, lease_epoch, connection_generation, capability_id, intent_id;
    // has_side_effect = true, deadline_monotonic_ms = 1. Dòng cũ không có quyền trong nhật ký thì lease_epoch = 0
    // (request.valid() sai): không đối chiếu được, chỉ người vận hành gỡ được.
    ProtocolRequest request;
    RequestPhase phase = RequestPhase::indeterminate;   // pending hoặc indeterminate
    std::string before_state, receipt;                  // nguyên văn lúc ghi và lúc phiên cũ kết thúc
    std::int64_t at_ms = 0;                             // giờ hệ thống (ms) lúc ghi ý định
};
// Người vận hành xác nhận đã kiểm nhân vật và gỡ một ý định treo. actor: ai gỡ (dashboard ghi "<tên nhập>@<IP>");
// note: đã kiểm gì. Cả hai bắt buộc, không có ký tự điều khiển; actor tối đa 64 byte, note tối đa 500 byte.
struct IntentRelease { std::string bot, intent_id, actor, note; };
enum class ReleaseOutcome : std::uint8_t {
    released,
    not_found,   // bot không có ý định treo với mã này (sai mã, đã đóng, đã gỡ)
    running,     // bot đang được đặt "online" hoặc còn lease sống: phải dừng bot trước
    invalid      // thiếu hoặc sai actor, note
};

// Kho tạm thời không ghi hoặc đọc được vì tiến trình khác đang giữ khóa (KiemTheMobile#275). Lời gọi ném lỗi này chưa đổi
// gì trong kho; gọi lại y nguyên sau đó là an toàn.
struct StoreBusy : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Báo lỗi, chung cho mọi hàm của Store (KiemTheMobile#275):
//   - Bận (SQLITE_BUSY, SQLITE_LOCKED, kể cả khi chuẩn bị câu lệnh, BEGIN và COMMIT): ném StoreBusy.
//   - Lỗi khác (hỏng file, sai schema, hết đĩa, đọc lỗi giữa chừng...): ném std::runtime_error không phải StoreBusy, lý do có
//     thông báo của SQLite.
//   - Không bao giờ trả kết quả thiếu, rỗng hay false thay cho lỗi: false, nullopt, danh sách rỗng chỉ có nghĩa đã đọc
//     xong và đúng là như vậy. Riêng holds và renew: false nghĩa là đã biết chắc, không phải "không đọc được".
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
    // Lease: chỉ worker giữ lease mới được gửi gói cho bot đó. Quyền gắn với đúng cặp (worker, epoch): acquire của worker
    // khác chỉ được khi lease đã quá hạn hoặc đã trả và luôn tăng epoch, nên cặp cũ mất quyền vĩnh viễn.
    virtual Lease acquire(const std::string& id, const std::string& worker, std::int64_t ttl_ms,
                          std::int64_t max_world_online) = 0;
    // Gia hạn thêm ttl_ms từ lúc gọi (KiemTheMobile#261). true khi lease của bot vẫn là đúng worker và epoch này và chưa bị
    // trả (release), KỂ CẢ khi đã quá hạn: chưa ai nhận thì quyền chưa đổi chủ. false khi worker khác đã nhận, epoch đã
    // đổi hoặc lease đã trả; khi đó không cách nào lấy lại bằng lease cũ. Kiểm và ghi là một thao tác nguyên tử với acquire
    // của tiến trình khác: đúng một bên thắng.
    virtual bool renew(const std::string& id, const Lease& lease, std::int64_t ttl_ms) = 0;
    // true chỉ khi renew trả true được VÀ còn hạn. Quá hạn thì false tới khi renew thành công; start_gameplay_intent,
    // finish_gameplay_intent cũng đòi còn hạn.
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
    // ----- Contract thao tác treo (KiemTheMobile#250) -----
    // Thân mặc định ném std::logic_error như các contract dưới; persistence override cả hai hàm.
    // Mọi ý định pending/indeterminate của bot, cũ trước.
    [[nodiscard]] virtual std::vector<OpenIntent> open_intents(const std::string& bot) {
        (void)bot;
        throw std::logic_error("Store::open_intents chưa cài");
    }
    // Trong một giao dịch: kiểm bot đã dừng, đổi status của ý định thành "released" (giữ nguyên before_state và
    // server_result) và ghi một dòng audit action "intent_released", subject là id bot, detail là JSON
    // {"actor","note","intent","operation","status","at_ms","before","receipt"} với status, before, receipt trước khi gỡ.
    // Khác released thì không ghi gì. Đây là đường duy nhất đóng ý định mà không có bằng chứng server.
    [[nodiscard]] virtual ReleaseOutcome release_intent(const IntentRelease& release) {
        (void)release;
        throw std::logic_error("Store::release_intent chưa cài");
    }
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
    // ----- Contract bản config đang chạy (config/README.md, mục "Bản đang chạy") -----
    // Thân mặc định ném std::logic_error như trên; persistence override cả ba hàm.
    // Ghi đè bản đang chạy của row.bot (mỗi bot một dòng). Không ghi audit: đây là trạng thái, không phải lần sửa.
    virtual void put_running_behavior(const RunningBehavior& row) {
        (void)row;
        throw std::logic_error("Store::put_running_behavior chưa cài");
    }
    // Bản đang chạy của bot; chưa có (hoặc đã xóa) thì nullopt.
    [[nodiscard]] virtual std::optional<RunningBehavior> running_behavior(const std::string& bot) {
        (void)bot;
        throw std::logic_error("Store::running_behavior chưa cài");
    }
    // Xóa bản đang chạy của bot khi worker thôi chạy bot đó. Chỉ xóa khi dòng hiện tại do đúng worker này ghi
    // (worker khác đã nhận bot thì giữ nguyên). Không có dòng thì không làm gì.
    virtual void clear_running_behavior(const std::string& bot, const std::string& worker) {
        (void)bot; (void)worker;
        throw std::logic_error("Store::clear_running_behavior chưa cài");
    }
    // ----- Contract trí nhớ qua lần khởi động lại (KiemTheMobile#363; src/worker/AGENTS.md, mục cùng tên) -----
    // Thân mặc định ném std::logic_error như trên; persistence override cả hai hàm. Store không hiểu nội dung: part là tên phần
    // (id hoạt động), text là văn bản bộ não đưa, không có ký tự NUL.
    // Mọi phần đang lưu của bot; chưa có thì rỗng.
    [[nodiscard]] virtual std::map<std::string, std::string> memory(const std::string& bot) {
        (void)bot;
        throw std::logic_error("Store::memory chưa cài");
    }
    // Ghi đè một phần; text rỗng thì xóa phần đó. true: đã ghi (hoặc đã xóa, không có gì để xóa cũng là true). false: lease này
    // không còn giữ bot (như holds), không đổi gì. Kiểm lease và ghi là một thao tác nguyên tử. Không ghi audit.
    virtual bool put_memory(const std::string& bot, const Lease& lease, const std::string& part, const std::string& text) {
        (void)bot; (void)lease; (void)part; (void)text;
        throw std::logic_error("Store::put_memory chưa cài");
    }
};

} // namespace ktmbot::contracts
