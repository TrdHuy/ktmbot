#pragma once
// Config hành vi gameplay của bot (contract config-hanh-vi, chi tiết ở config/README.md).
//
// - Khóa, kiểu, khoảng, nhóm và mô tả tiếng Việt: config/behavior.schema.json.
// - Giá trị mặc định: chỉ trong behavior.default.json (owner duyệt qua PR). Header này và phần cài đặt không chứa
//   khóa hay giá trị mặc định nào: module đọc khóa nào thì khóa đó phải có trong schema.
// - Mỗi bot có file ghi đè riêng bots/<bot_id>.json, chỉ chứa khóa khác mặc định. Hợp nhất theo thứ tự
//   default → worlds/<world>.json → groups/<group>.json → bots/<bot_id>.json, lớp sau đè lớp trước theo từng khóa.
// - Config sai schema thì không có BehaviorConfig: bot không chạy với config sai (xem BehaviorFiles).
//
// Thay `Behavior` (behavior.hpp) và `PolicyValues`, cả hai đã xóa ở bước 8 (config/README.md "Chuyển đổi").
#include "store.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot::contracts {

// Phiên bản schema code này hiểu. Khác "x-version" của file schema thì không nạp. Tăng khi thêm, bớt, đổi tên hoặc
// đổi kiểu khóa (kèm bước chuyển file ghi đè cũ, config/README.md mục "Đổi schema").
// 2: thêm party_mode, party_partner. 3: journal_keep_days, journal_max_mb (nhật ký, #110). 4: activity_army, army_* (B5,
// #94). 5: gather_* (hái vật, #97). 6: B6 đi theo đội trưởng, gia tộc, bang hội (follow_*, social_retry_ms, family_*,
// guild_*; party_partner tối đa 5, #100). Thứ tự merge #107 → #110 → #94 → #97 → #100. 7: trang bị theo cấp (buy_gear,
// gear_slot_priority, buy_gear_max_hops, buy_gear_reserve; contract trang-bi-theo-cap). 8: đồ danh vọng (repute_gear,
// repute_gear_kinds, bước repute của gear_steps; contract do-danh-vong). 9: khoản giữ riêng cho vũ khí
// đúng loại và ô trống (buy_gear_basic_reserve; KiemTheMobile#264). 10: số đòn bị quái khác chắn thì dời chỗ
// (hunt_blocked_limit; KiemTheMobile#276),
// số lần thử mặc, tháo, bán một món (outfit_try_max; KiemTheMobile#277). 11, 12: Hải Tặc, đội Hải Tặc (pirate_*).
// 13: thú cưỡi (mount_*, vị trí horse của gear_slot_priority; KiemTheMobile#287).
// 14: người điều khiển bot (control_*; KiemTheMobile#294).
// 15: tối đa bao lâu một con quái (hunt_max_kill_ms, hunt_probe_ms, hunt_kill_slack_percent; bỏ hunt_max_actions, weak_kill_ms;
// KiemTheMobile#298).
// 16: tự tổ đội hạ trùm chính tuyến (boss_party, boss_party_help_ms; KiemTheMobile#318).
// 17: hủy nhiệm vụ Nghĩa Quân không làm được (army_cancel_row_max; KiemTheMobile#327). 18: farm quái (activity_train; KiemTheMobile#331).
// 21: Tiêu Dao Cốc (activity_xoyo, xoyo_*; KiemTheMobile#387).
// 22: nhận quà hằng ngày (gift_claim; KiemTheMobile#386).
// 23: Du Long Các (activity_you_long; KiemTheMobile#389).
// 24: Bí Cảnh (activity_mi_jing, mi_jing_*; KiemTheMobile#392).
// 26: Bạch Hổ Đường (activity_bai_hu_tang, bai_hu_tang_stronger_percent; KiemTheMobile#394). 25 dành cho Tống Kim (#390).
// 25: Tống Kim (activity_song_jin, song_jin_per_day; KiemTheMobile#390).
// 26: để cho Bạch Hổ Đường (KiemTheMobile#394). 27: Thi đấu môn phái (activity_faction_battle, activity_order có thêm faction_battle; KiemTheMobile#391).
// 28: mở rương ngẫu nhiên, dùng lệnh bài (use_rewards; KiemTheMobile#438).
// 29: Đoán hoa đăng (activity_lantern, lantern_random_answer, activity_order có thêm lantern; KiemTheMobile#393).
// 30: nhận thư có quà (mail_claim; KiemTheMobile#454).
// 31: Tần Lăng (activity_emperor_tomb, emperor_tomb_minutes; emperor_tomb xuống cuối activity_order; KiemTheMobile#397).
// 32: Vượt ải gia tộc (activity_family_fuben, family_fuben_*, activity_order có thêm family_fuben), family_mode có thêm found, family_member (KiemTheMobile#395).
// 33: Thương Hội (activity_firm; KiemTheMobile#388).
// 34: Quân doanh (activity_military_camp, military_camp_party_*; KiemTheMobile#396).
// 35: Tranh đoạt lãnh thổ (activity_guild_war, activity_order có thêm guild_war; KiemTheMobile#398).
// 36: rao tìm tổ đội (party_shout, party_shout_again_ms, party_seats_kept, party_hold_ms; KiemTheMobile#467).
// 37: nhờ giúp, đi giúp qua chat (help_ask, help_wait_ms, help_go, help_people, help_max_hops, help_max_ms, help_per_person_hour; KiemTheMobile#468).
// 38: Thương Hội trong Tống Kim (song_jin_loot, firm_song_jin; KiemTheMobile#466).
// 39: Thiên Võ Đường (activity_dojo; KiemTheMobile#517).
inline constexpr int kBehaviorSchemaVersion = 39;

enum class BehaviorType : std::uint8_t {
    boolean,   // JSON true/false
    integer,   // JSON số nguyên trong [minimum, maximum]
    number,    // JSON số thực hữu hạn trong [minimum, maximum]
    choice,    // JSON chuỗi thuộc enum
    list       // JSON mảng chuỗi: thuộc enum hoặc khớp pattern, không trùng, số phần tử trong [min_items, max_items]
};
// behavior: lựa chọn lối chơi, dashboard hiện ở nhóm của nó. technical: thời gian chờ server và ngân sách tính toán,
// dashboard hiện ở mục "Nâng cao".
enum class BehaviorKind : std::uint8_t { behavior, technical };

struct BehaviorOption { std::string value, label; };   // một giá trị của enum và nhãn tiếng Việt ("x-enum-labels")

// Một khóa trong "properties" của schema.
struct BehaviorKey {
    std::string key;
    std::string group;                        // "x-group", phải có trong BehaviorSchema::groups
    std::string label;                        // "x-label", tiếng Việt, ngắn
    std::string description;                  // "description", tiếng Việt
    std::string unit;                         // "x-unit" ("ms", "%", "bạc"...), có thể rỗng
    BehaviorType type = BehaviorType::boolean;
    BehaviorKind kind = BehaviorKind::behavior;
    double minimum = 0, maximum = 0;          // integer, number
    std::vector<BehaviorOption> options;      // choice; list có enum
    std::string pattern;                      // list không có enum: regex ECMAScript cho từng phần tử
    bool ordered = false;                     // list: "x-ordered", thứ tự có nghĩa (activity_order)
    std::size_t min_items = 0, max_items = 0; // list
};
struct BehaviorGroup { std::string id, label; };
// Ràng buộc trên bản hợp nhất ("x-checks"): tổng giá trị các khóa số trong left <op> (right rỗng ? value : giá trị
// khóa right * factor); op là ">", ">=", "<", "<=". JSON: "left" là tên một khóa hoặc mảng tên khóa; có "right" thì
// không có "value" và ngược lại. when_key khác rỗng ("when": {"key", "equals"}) thì chỉ kiểm khi khóa choice when_key
// bằng when_equals (ví dụ bốn tỉ lệ potential_manual_* chỉ kiểm khi potential_mode = manual).
struct BehaviorCheck {
    std::vector<std::string> left;
    std::string op, right;
    double factor = 1, value = 0;
    std::string when_key, when_equals;
    std::string message;
};

struct BehaviorSchema {
    int version = 0;                          // "x-version"
    std::string sha;                          // SHA-256 hex của nội dung file schema
    std::string text;                         // nội dung file schema đúng như đã đọc (manager trả ở GET /behavior/schema)
    std::vector<BehaviorGroup> groups;        // theo thứ tự trong file (thứ tự hiện trên dashboard)
    std::vector<BehaviorKey> keys;            // theo thứ tự trong file
    std::vector<BehaviorCheck> checks;
    [[nodiscard]] const BehaviorKey* find(std::string_view key) const;   // nullptr nếu không có
};

// Một lỗi: nguồn ("schema", "default", "world:<w>", "group:<g>", "bot:<id>"), khóa ("" nếu lỗi cả file) và lý do
// tiếng Việt cho người vận hành, ví dụ {"bot:b1", "food_min", "food_min phải là số nguyên từ 0 đến 50"}.
struct BehaviorProblem { std::string origin, key, reason; };

// Một lớp config: nội dung JSON object (khóa → giá trị), nguồn và đường dẫn file (để báo lỗi).
struct BehaviorLayer { std::string origin, path, json; };

// Bản config hiệu lực đã kiểm đủ theo schema: MỌI khóa của schema đều có giá trị (lấy từ default nếu không lớp nào ghi
// đè). Không đổi sau khi tạo; khi file đổi thì cả bản được thay. Đọc khóa không có trong schema hoặc sai kiểu là lỗi
// lập trình: ném std::logic_error (test của module bắt được ngay, không có giá trị dự phòng).
class BehaviorConfig {
public:
    virtual ~BehaviorConfig() = default;
    [[nodiscard]] virtual bool flag(std::string_view key) const = 0;                          // boolean
    [[nodiscard]] virtual std::int64_t integer(std::string_view key) const = 0;               // integer
    [[nodiscard]] virtual double number(std::string_view key) const = 0;                      // number hoặc integer
    [[nodiscard]] virtual const std::string& choice(std::string_view key) const = 0;          // choice
    [[nodiscard]] virtual const std::vector<std::string>& list(std::string_view key) const = 0;  // list
    // Nguồn của giá trị đang dùng: "default", "world:<w>", "group:<g>" hoặc "bot:<id>".
    [[nodiscard]] virtual const std::string& origin(std::string_view key) const = 0;
    // SHA-256 hex của bản hiệu lực (JSON chuẩn hóa, khóa theo thứ tự schema). Worker ghi vào log và trace.
    [[nodiscard]] virtual const std::string& sha() const = 0;
    // {"<khóa>":{"value":<giá trị>,"origin":"<nguồn>"},...} theo thứ tự schema, cho log và dashboard.
    [[nodiscard]] virtual std::string json() const = 0;
    [[nodiscard]] virtual const BehaviorSchema& schema() const = 0;
};

struct BehaviorResult {
    std::shared_ptr<const BehaviorConfig> config;   // nullptr khi có lỗi
    std::vector<BehaviorProblem> problems;          // rỗng khi config có giá trị
    [[nodiscard]] bool ok() const noexcept { return config != nullptr && problems.empty(); }
};

// ----- Hàm thuần (không đọc file) -----

// Đọc schema. false và error (tiếng Việt) khi: JSON hỏng; "x-version" khác kBehaviorSchemaVersion; khóa không có
// "type", "description", "x-label", "x-group" (có trong "x-groups") hoặc "x-kind"; integer/number thiếu "minimum" hay
// "maximum"; choice không có "enum"; list không có "items" với "enum" hoặc "pattern"; có từ khóa "default" ở bất kỳ đâu
// (giá trị mặc định chỉ nằm trong behavior.default.json); dùng từ khóa JSON Schema ngoài tập trên; "x-checks" nhắc tới
// khóa không có hoặc không phải số, hay "when" nhắc tới khóa không phải choice hoặc giá trị không có trong enum.
[[nodiscard]] bool parse_behavior_schema(std::string_view json, BehaviorSchema& out, std::string& error);

// Kiểm một lớp: là JSON object, mọi khóa có trong schema, đúng kiểu, trong khoảng. complete = true (lớp default) thì
// thêm một lỗi cho mỗi khóa của schema bị thiếu. Không kiểm "x-checks" (cần bản hợp nhất).
[[nodiscard]] std::vector<BehaviorProblem> check_behavior_layer(const BehaviorSchema& schema, const BehaviorLayer& layer,
                                                                bool complete);

// Hợp nhất. layers[0] phải là lớp default và đủ mọi khóa; lớp sau đè lớp trước theo từng khóa (list thay cả danh sách,
// không nối). Kiểm từng lớp như check_behavior_layer rồi kiểm "x-checks" trên bản hợp nhất (nguồn lỗi là lớp cuối cùng
// đặt một trong hai khóa). Có lỗi bất kỳ thì config = nullptr và problems liệt kê đủ mọi lỗi, không dừng ở lỗi đầu.
[[nodiscard]] BehaviorResult merge_behavior(const BehaviorSchema& schema, std::span<const BehaviorLayer> layers);

// JSON merge patch (RFC 7396) lên nội dung một lớp ghi đè: khóa có giá trị thì đặt, khóa là null thì xóa (về giá trị của
// lớp dưới). Trả nội dung mới đã chuẩn hóa (khóa theo thứ tự schema, thụt 2 dấu cách, xuống dòng cuối) hoặc nullopt và
// problems (patch không phải object, khóa lạ, sai kiểu, ngoài khoảng).
[[nodiscard]] std::optional<std::string> patch_behavior_layer(const BehaviorSchema& schema, std::string_view current,
                                                              std::string_view patch,
                                                              std::vector<BehaviorProblem>& problems);

// ----- Thư mục config hành vi -----
//
// <dir>/behavior.schema.json   bản cài từ config/ của repo, chỉ đọc
// <dir>/behavior.default.json  bản cài từ config/ của repo, chỉ đọc (owner duyệt qua PR)
// <dir>/worlds/<world>.json    ghi đè theo world (tùy chọn)
// <dir>/groups/<group>.json    ghi đè theo nhóm (tùy chọn)
// <dir>/bots/<bot_id>.json     ghi đè riêng từng bot (tùy chọn); chỉ khóa khác lớp dưới
//
// Tên world, nhóm, bot dùng làm tên file chỉ gồm [A-Za-z0-9_.-], dài 1–64, không bắt đầu bằng dấu chấm; tên khác bị
// từ chối (không ghép đường dẫn từ chuỗi lạ).
enum class BehaviorScope : std::uint8_t { world, group, bot };

struct BehaviorWrite {
    bool ok = false;                          // đã ghi (hoặc dry_run và hợp lệ)
    bool conflict = false;                    // base_sha khác nội dung hiện tại: không ghi, người sửa phải tải lại
    std::string before_sha, after_sha;        // SHA-256 hex nội dung file trước và sau ("" nếu chưa có file)
    std::string json;                         // nội dung file sau khi ghi
    std::vector<BehaviorProblem> problems;
};

class BehaviorFiles {
public:
    virtual ~BehaviorFiles() = default;
    [[nodiscard]] virtual const BehaviorSchema& schema() const = 0;
    // Đọc các lớp của bot theo thứ tự trên (file không có thì bỏ qua lớp đó) rồi merge_behavior. File có mà không đọc
    // được hoặc JSON hỏng là lỗi của lớp đó.
    [[nodiscard]] virtual BehaviorResult load(const BotRecord& bot) const = 0;
    // Dấu thay đổi của mọi file load(bot) đọc (đường dẫn, có hay không, mtime ns, kích thước). Rẻ, không đọc nội dung.
    // Khác lần trước thì gọi lại load(bot).
    [[nodiscard]] virtual std::string stamp(const BotRecord& bot) const = 0;
    // Nội dung file ghi đè ("{}\n" nếu chưa có).
    [[nodiscard]] virtual std::string read(BehaviorScope scope, const std::string& subject) const = 0;
    // Tên world, nhóm hoặc bot đang có file ghi đè ở scope đó, theo thứ tự chữ cái (KiemTheMobile#298, behavior-migrate dùng để bỏ
    // khóa đã xóa). File tên không hợp lệ thì bỏ qua. Thân mặc định để BehaviorFiles giả trong test cũ còn build.
    [[nodiscard]] virtual std::vector<std::string> overrides(BehaviorScope scope) const { (void)scope; return {}; }
    // Nội dung behavior.default.json đúng như đã đọc lúc mở (manager trả ở GET /behavior/default, chỉ đọc). Thân mặc
    // định ném std::logic_error để BehaviorFiles giả trong test cũ còn build; bản cài của libs/gametypes override.
    [[nodiscard]] virtual std::string defaults() const { throw std::logic_error("BehaviorFiles::defaults chưa cài"); }
    // Chỉ manager gọi. Áp patch (patch_behavior_layer) lên file hiện tại; base_sha rỗng thì không kiểm xung đột. Kiểm
    // lớp mới, rồi kiểm bản hợp nhất: scope bot thì với đúng bot (bản ghi trong store), world/group thì default + lớp
    // mới. Hợp lệ và không dry_run thì ghi nguyên tử (file tạm cùng thư mục, fsync, rename); patch làm file rỗng thì
    // xóa file. Không bao giờ ghi file không hợp lệ.
    [[nodiscard]] virtual BehaviorWrite write(BehaviorScope scope, const std::string& subject, std::string_view patch,
                                              const std::string& base_sha, const BotRecord* bot, bool dry_run) = 0;
};

// Mở thư mục config hành vi. Schema hoặc default không có, sai, hay default thiếu khóa thì trả nullptr và problems:
// không có bản dự phòng trong code, chương trình gọi phải dừng với lỗi rõ ràng.
[[nodiscard]] std::unique_ptr<BehaviorFiles> open_behavior_files(const std::string& dir,
                                                                 std::vector<BehaviorProblem>& problems);

} // namespace ktmbot::contracts
