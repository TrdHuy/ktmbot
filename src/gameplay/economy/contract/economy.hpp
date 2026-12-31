#pragma once
// Contract của module economy: mua bán ở NPC, mặc trang bị, cường hóa, chế đồ (B4). Mọi vật phẩm, cửa hàng, công
// thức tra GameData lúc chạy, không đọc file luật, không danh sách duyệt tay (§7). Quy tắc thuần bên dưới không gửi
// gói, để test độc lập; luồng gói tin, xác nhận và khóa chính sách ở AGENTS.md của module.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::economy {
struct Ports { Mover& mover; };
[[nodiscard]] std::unique_ptr<Buyer> make_buyer(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                Ports ports);

// B4. Outfitter đi tới NPC qua Mover, mua Huyền Tinh qua Buyer. clicks: không dùng (bán, mặc, cường hóa không phải
// click vật phẩm) nhưng giữ để mở vật phẩm script về sau; được để nullptr.
struct OutfitterPorts { Mover& mover; Buyer& buyer; ClickClock* clicks = nullptr; };
[[nodiscard]] std::unique_ptr<Outfitter> make_outfitter(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                        OutfitterPorts ports);

// B4. Crafter mua nguyên liệu qua Buyer (đi tới NPC qua Buyer); chế đồ không cần NPC (KT_TCPHandler_Crafting.cs:34).
// clicks: nhịp dùng vật phẩm chung của bot (uống bình, mở rương; KiemTheMobile#331); nullptr thì Crafter không uống, không mở.
struct CrafterPorts { Buyer& buyer; ClickClock* clicks = nullptr; };
[[nodiscard]] std::unique_ptr<Crafter> make_crafter(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                    CrafterPorts ports);

// ----- Thương Hội (KiemTheMobile#388, AGENTS.md mục cùng tên; tiêu chí xong: tests/firm_reserve_test.cpp) -----
// Hai hàm chỉ gọi khi activity_firm bật. Server không có GameData::firm(), hoặc level dưới mức vào, thì không giữ gì.
// Món phải nộp và số nhiều nhất một nhiệm vụ Thương Hội hợp cấp đòi. Crafter chỉ dùng phần dư.
[[nodiscard]] std::map<int, int> firm_reserve(const ktmbot::contracts::GameData& data, int level);
// Uy danh giữ lại khi đổi bạc: số lớn hơn giữa configured (mount_exchange_prestige_keep) và mức vào Thương Hội.
[[nodiscard]] std::int64_t firm_prestige_keep(const ktmbot::contracts::GameData& data, int level, std::int64_t configured);

// ----- Quy tắc thuần (tiêu chí xong: tests/b4_criteria_test.cpp) -----

// Nhân vật đang mặc thử, như server truyền vào KPlayerEquipBody.IsCanUsing (route, level, faction, series, sex).
struct Wearer { int level = 0; int faction = 0; int route = 0; int series = 0; int sex = 0; };

// true khi item là trang bị (genre 1–4) và mọi ItemRequirement thỏa như IsCanUsing (KPlayerEquipBody.cs:1320-1372):
// 1 nhánh bằng, 5 cấp >= value, 6 phái bằng, 7 ngũ hành bằng, 8 giới tính bằng; loại khác bỏ qua.
[[nodiscard]] bool can_wear(const ktmbot::contracts::ItemDef& item, const Wearer& who);

// Vị trí mặc theo DetailType, đúng bảng g_anEquipPos của server (ItemManager.cs:29: chỉ số là DetailType, giá trị
// KE_EQUIP_POSITION). -1 nếu không phải trang bị hoặc DetailType ngoài bảng.
[[nodiscard]] int equip_slot(const ktmbot::contracts::ItemDef& item);

// Giá trị (tài phú) của một trang bị ở cấp cường hóa forge, đúng ItemManager.ItemValueCalculation
// (ItemManager.cs:861-1018) với DetailType <= 11:
//   magic thứ k (1-based, theo ItemDef::magic): t[k] = floor(magic_position_rate[k] / 100 * magic_value[(name, level)])
//     (thiếu rate thì 1; thiếu magic_value thì bỏ, không có t[k]); total = value + tổng t[k];
//   mọi cặp (i, j), kể cả i == j, có t[i], t[j], combine_source[name_i] = s và combine_target[name_j] có phần tử s:
//     total += floor((t[i] + t[j]) * (sqrt(combine_target[name_j][s]) / 10 - 1) * level_i * level_j / 400);
//   total = floor(total / 100 * level_rate); total = floor(total / 100 * type_rate);
//   total += floor(tổng enhance_value[0..forge] / 100 * type_rate). Khóa thiếu trong bảng coi là 0.
// DetailType > 11 hoặc không phải trang bị: ItemDef::value. Vật phẩm không có: 0.
[[nodiscard]] std::int64_t equip_value(const ktmbot::contracts::GameData& data, int item, int forge);

// Loại vũ khí (Category) mà kỹ năng tấn công của nhánh cần, lấy từ WeaponLimit của kỹ năng trong SkillData.xml (contract
// trang-bi-theo-cap): mọi weapon_limit khác 0 của SkillDef có damage, target_enemy, type khác 3 trong route.skills,
// KỂ CẢ 11. Server (KTSkillManager.cs:306-350): WeaponLimit 0 mọi vũ khí; 11 (emKEQUIP_WEAPON_CATEGORY_HAND) cho tay
// không hoặc vũ khí Category 11 (Triền Thủ), cầm vũ khí loại khác thì từ chối Unsuitable_Weapon; số khác bắt buộc cầm
// đúng Category. Ví dụ Cái Bang nhánh Chưởng Cái (128, 131, 134 đều WeaponLimit 11) trả {11}: cầm kiếm thì server từ
// chối kỹ năng 128 và bot chỉ đánh thường. Rỗng nghĩa là nhánh không đòi loại vũ khí. Không có danh sách phái hay vũ
// khí viết tay: phái đổi kỹ năng trong config thì kết quả đổi theo.
[[nodiscard]] std::set<int> route_weapon_categories(const ktmbot::contracts::GameData& data,
                                                    const ktmbot::contracts::FactionRoute& route);
// Vũ khí weapon (nullptr là tay không) có dùng được mọi kỹ năng của tập categories không, đúng phép kiểm của server ở
// trên: categories rỗng thì luôn true; tay không chỉ true khi categories chứa 11; có vũ khí thì true khi Category của nó
// thuộc categories.
[[nodiscard]] bool weapon_fits(const ktmbot::contracts::ItemDef* weapon, const std::set<int>& categories);

// Một món trong túi hoặc đang mặc. slot = -1 khi ở túi, khác -1 là vị trí đang mặc (KE_EQUIP_POSITION).
// Contract trang-bi-theo-cap thêm cuối struct (khởi tạo aggregate cũ vẫn đúng):
//  - rolled: độ lệch chỉ số cơ bản server ghi trong GoodsData.Props của chính món (rolled_basic), 3 phần tử cho mỗi
//    ItemDef::basic theo thứ tự (PA1, PA2, PA3), -1 là PA không có. Rỗng khi chưa biết (ví dụ món đang bán ở cửa hàng).
//  - bound: GoodsData.Binding == 1 (món khóa).
struct Gear {
    std::int64_t db = 0; int item = 0; int forge = 0; int slot = -1;
    std::vector<int> rolled = {};
    bool bound = false;
};

// Đọc độ lệch chỉ số cơ bản từ GoodsData.Props (chuỗi base64 của protobuf ItemGenByteData, ItemDef.cs:9-34; server
// đọc lại ở KItem.cs:470-475): trả BasicPropValue (trường 2, int32 lặp, nhận cả dạng packed lẫn không packed; số âm
// mã hóa varint 10 byte như protobuf-net). Chuỗi rỗng, base64 hỏng hoặc protobuf hỏng trả rỗng.
[[nodiscard]] std::vector<int> rolled_basic(std::string_view props);
// Tổng chỉ số cơ bản thật của một món: với mỗi ItemDef::basic thứ i và mỗi PA k có min > 0 (đúng điều kiện server tạo
// giá trị), cộng min[k] + d với d = rolled[3 * i + k] nếu có và nằm trong [0, max[k] - min[k]], còn lại d = 0 (món
// chưa biết Props coi như chỉ số thấp nhất của mẫu, bảo thủ). Không phải trang bị trả 0.
[[nodiscard]] std::int64_t basic_total(const ktmbot::contracts::ItemDef& item, const std::vector<int>& rolled);

// Điểm so đồ (contract trang-bi-theo-cap), dùng chung cho mặc, bán và mua: so theo thứ tự từ điển
//   level: ItemDef::level (bậc của mẫu, cấp món; bậc cao hơn đòi cấp nhân vật cao hơn qua ListReqProp 5);
//   value: equip_value(data, item, forge) (tài phú server: thuộc tính xanh/ẩn và cường hóa);
//   basic: basic_total(item, rolled) (chỉ số cơ bản thật của món).
// Đồ trắng có ItemValue 1 nên value bằng 0 ở mọi bậc (floor(1 / 100 * level_rate)), vì vậy không thể dùng một mình
// equip_value: bot cấp 27 sẽ không bao giờ thay đồ cấp 1 bằng đồ cấp 2–3. Vật phẩm không có trả {0, 0, 0}.
// Mã bài (DetailType 12, contract thú cưỡi) chỉ để đi nhanh: `level` là ItemDef::ride_speed thay cho bậc của mẫu.
struct GearScore {
    int level = 0; std::int64_t value = 0; std::int64_t basic = 0;
    friend auto operator<=>(const GearScore&, const GearScore&) = default;
};
[[nodiscard]] GearScore gear_score(const ktmbot::contracts::GameData& data, const Gear& gear);

// Chọn đồ nên mặc: với mỗi vị trí, món trong túi can_wear có gear_score lớn nhất, chỉ chọn khi lớn hơn hẳn món đang
// mặc ở vị trí đó (hoặc vị trí trống). Vị trí vũ khí: chỉ xét vũ khí weapon_fits(weapon_categories), và vũ khí đang mặc
// không weapon_fits thì coi như vị trí trống. Bằng nhau chọn db nhỏ hơn. Trả (db món trong túi, vị trí) theo vị trí
// tăng dần.
[[nodiscard]] std::vector<std::pair<std::int64_t, int>> better_equipment(const ktmbot::contracts::GameData& data,
                                                                         const Wearer& who,
                                                                         const std::set<int>& weapon_categories,
                                                                         const std::vector<Gear>& owned);
// Vũ khí nên tháo (contract trang-bi-theo-cap): db của vũ khí đang mặc khi weapon_categories chứa 11 (tay không dùng
// được kỹ năng), vũ khí đó không weapon_fits và trong túi không có vũ khí can_wear nào weapon_fits. Còn lại nullopt.
// Outfitter chỉ tháo khi cũng không mua được vũ khí hợp (AGENTS.md).
[[nodiscard]] std::optional<std::int64_t> weapon_to_remove(const ktmbot::contracts::GameData& data, const Wearer& who,
                                                           const std::set<int>& weapon_categories,
                                                           const std::vector<Gear>& owned);

// Server cho bán vào NPC (KT_TCPHandler_Shop.cs:341-375): không phải Ngũ Hành Ấn (DetailType 16), forge < 8, không có
// hạn dùng (expires = false). Giá nhận về là price / 2, bạc khóa nếu món khóa.
[[nodiscard]] bool sellable(const ktmbot::contracts::ItemDef& item, int forge, bool expires);
// Đồ thừa nên bán (bảo thủ, chỉ trang bị; contract trang-bi-theo-cap): trang bị trong túi sellable, và hoặc không bao
// giờ mặc được theo phái, nhánh, ngũ hành, giới tính (bỏ qua yêu cầu cấp vì cấp còn tăng), hoặc có gear_score NHỎ HƠN
// HẲN món đang mặc cùng vị trí (cùng điểm so đồ với mặc). Vì vậy món mặc được (theo phái, nhánh, ngũ hành, giới tính)
// không bị bán khi tốt hơn hoặc bằng món đang mặc cùng vị trí (kể cả món cấp cao chưa đủ cấp mặc) hoặc khi vị trí đó
// đang trống. Không bao giờ bán:
//  - món đang mặc;
//  - Mã bài (DetailType 12), kể cả chậm hơn con đang mặc: con đang mặc có thể có hạn dùng và biến mất;
//  - món nằm trong keep (vật phẩm nhiệm vụ, nguyên liệu, vũ khí nhánh người gọi cần giữ);
//  - đồ tặng phái và đồ thưởng: món khóa (Gear::bound) có thuộc tính xanh/ẩn (ItemDef::magic khác rỗng). Server tạo đồ
//    tặng khi vào phái ở trạng thái khóa (ItemManager.AddFactionItem, ItemManager.cs:3001-3100, IsBinding 1), ví dụ
//    Thô Bố Triền Thủ xanh 10151 của Cái Bang; mã món nằm trong code server, không có trong config nên nhận theo
//    thuộc tính, không theo danh sách.
// Trả db theo thứ tự owned.
[[nodiscard]] std::vector<std::int64_t> surplus_equipment(const ktmbot::contracts::GameData& data, const Wearer& who,
                                                          const std::vector<Gear>& owned, const std::set<int>& keep);

// ----- Mua trang bị theo cấp (contract trang-bi-theo-cap) -----

// Tên vị trí dùng trong khóa config gear_slot_priority <-> KE_EQUIP_POSITION: head 0, body 1, belt 2, weapon 3, foot 4,
// cuff 5, amulet 6, ring 7, necklace 8, pendant 9, horse 10 (Entities/Enumeration.cs:474-566). Tên lạ trả -1; vị trí ngoài
// 0..10 trả chuỗi rỗng (cửa hàng không bán đồ các vị trí đó).
[[nodiscard]] int slot_by_name(std::string_view name);
[[nodiscard]] std::string_view slot_name(int slot);

// Điều kiện mua của người gọi (Outfitter dựng từ trạng thái nhân vật, đồ thị cổng và config hành vi).
struct GearShopping {
    std::vector<int> slots;                       // gear_slot_priority đổi sang vị trí, theo thứ tự ưu tiên
    std::map<int, int> map_hops;                  // map được tới -> số chặng cổng từ map đang đứng (0 là map đang đứng)
    std::map<std::string, std::int64_t> money;    // số dư theo ShopOffer::currency ("bound_silver", "silver")
    bool allow_silver = false;                    // trade_money = bound_then_silver
    std::int64_t max_spend = 0;                   // buy_max_spend
    std::int64_t reserve = 0;                     // số dư còn lại sau khi mua không dưới mức này
                                                  // (buy_gear_basic_reserve cho cả empty_slot và upgrade)
    // Contract trang-bi-theo-cap (thứ tự bước): any như trước; empty_slot chỉ vị trí trống (bước "lấp ô trống");
    // upgrade chỉ vị trí đã có món (bước "nâng bậc"). Thêm cuối struct để khởi tạo aggregate cũ vẫn đúng.
    // Contract do-danh-vong: repute chỉ món cần danh vọng (bước "đồ danh vọng"), vị trí trống hoặc đã có món đều xét.
    enum class Need { any, empty_slot, upgrade, repute } need = Need::any;
    // Contract do-danh-vong. repute: cấp danh vọng theo DBID (repute_levels). repute_kinds: khóa repute_gear_kinds đổi
    // sang DBID, theo thứ tự ưu tiên; rỗng là mọi loại. Chỉ dùng khi need = repute.
    std::map<int, int> repute;
    std::vector<int> repute_kinds;
};
struct GearPurchase { ktmbot::contracts::ShopOffer offer; int slot = -1; GearScore score; };

// ----- Thứ tự bước, dịp mua, luật tiền (contract trang-bi-theo-cap, owner chốt hướng ưu tiên tăng sức mạnh) -----

// Các bước lo trang bị, theo thứ tự danh mục (cũng là thứ tự owner chốt):
//   weapon      vũ khí đúng cho kỹ năng chính: mặc vũ khí weapon_fits trong túi, không có thì mua (buy_weapon), không
//               mua được mà kỹ năng cho tay không thì tháo vũ khí sai loại;
//   bag         mặc món trong túi tốt hơn món đang mặc (better_equipment, mọi vị trí);
//   empty_slot  mua món cho vị trí trống (buy_gear, GearShopping::Need::empty_slot);
//   upgrade     mua món bậc cao hơn ở cửa hàng thường (buy_gear, GearShopping::Need::upgrade);
//   repute      (contract do-danh-vong) mua đồ danh vọng: món cần danh vọng đã đủ mức (repute_gear,
//               GearShopping::Need::repute);
//   enhance     cường hóa (enhance).
// Thứ tự danh mục: weapon, bag, empty_slot, upgrade, repute, enhance (repute thêm cuối enum để giá trị cũ giữ nguyên).
enum class GearStep { weapon, bag, empty_slot, upgrade, enhance, repute };
// Tên bước trong khóa gear_steps <-> GearStep. Tên lạ trả nullopt.
[[nodiscard]] std::optional<GearStep> gear_step_by_name(std::string_view name);
[[nodiscard]] std::string_view gear_step_name(GearStep step);
// Thứ tự bước Outfitter xét: các tên trong order theo thứ tự (tên lạ, tên trùng bỏ qua), rồi các bước chưa có theo thứ
// tự danh mục (như activity_order). Outfitter làm bước đầu tiên có việc; mỗi lần một việc. Ngoại lệ duy nhất là mua gom
// ở cửa hàng đang đứng (KiemTheMobile#243, xem gear_wishlist).
[[nodiscard]] std::vector<GearStep> gear_steps(const std::vector<std::string>& order);

// Dịp được đi mua (khóa buy_gear_occasions). Ngoài dịp, Outfitter vẫn mặc đồ trong túi (bước bag, mặc vũ khí có sẵn),
// tháo vũ khí sai loại và bán, nhưng không mua, không cường hóa, không bỏ hoạt động để đi tới NPC.
//   login         lần đầu thấy nhân vật trong một phiên kết nối;
//   level_up      cấp server báo (RoleData 5) lớn hơn cấp đã thấy trong phiên;
//   faction_join  phái server báo (RoleData 4) từ 0 sang khác 0;
//   weak          bot_weak (dưới đây) đúng;
//   town          đang đứng ở map có MapType thuộc buy_gear_town_map_types: chỉ NPC cùng map (0 chặng).
// login, level_up, faction_join, weak mở một "lượt mua": NPC trong buy_gear_max_hops chặng; lượt đóng khi Outfitter
// không còn việc mua hay cường hóa nào (kế hoạch trống), hoặc khi mất kết nối.
enum class GearOccasion { login, level_up, faction_join, weak, town };
[[nodiscard]] std::optional<GearOccasion> gear_occasion_by_name(std::string_view name);

// Cổng sẵn sàng (khóa ready_gate, ready_gate_checks; owner chốt: nâng sức mạnh tối đa theo cấp hiện tại trước khi đi
// đánh). Khi ready_gate bật, Outfitter mở "lượt sẵn sàng" lúc OutfitSignals::hunt_task đổi sang một nhiệm vụ săn khác 0
// chưa thấy (bắt đầu săn, giết quái) và lúc cấp tăng. Trong lượt:
//   - points trong ready_gate_checks và OutfitSignals::points_pending: Outfitter giữ lượt (wants_turn true, không gửi
//     gì) để Builder cộng xong điểm rồi hoạt động mới chạy tiếp;
//   - các bước weapon, bag, empty_slot, upgrade có trong ready_gate_checks chạy như lượt mua (NPC trong
//     buy_gear_max_hops chặng, luật tiền), theo thứ tự gear_steps; bước không có trong ready_gate_checks không chạy
//     trong lượt này (trừ khi lượt mua của một dịp cũng đang mở);
//   - mở lượt ghi main-outfit=READY-CHECK task=<hunt_task>; lượt đóng khi các bước đó không còn việc. Outfitter ghi
//     một dòng nhật ký
//     main-outfit=READY task=<hunt_task> result=ready                    (đã đủ mọi tiêu chí), hoặc
//     main-outfit=READY task=<hunt_task> result=limited reason=<lý do>   (đã tối đa trong khả năng), lý do là
//     money item=<ItemID> price=<giá> step=<weapon|empty_slot|upgrade> reserve=<khoản giữ của bước đó> (món của bước
//     đó có bán nhưng chưa đủ tiền sau khoản giữ của chính bước đó) hoặc
//     no_shop slots=<tên vị trí,...> (vị trí còn trống hoặc vũ khí sai loại mà không có cửa hàng trong tầm bán món mặc
//     được).
// Trong lượt sẵn sàng Outfitter đứng trước hoạt động như mọi lượt khác của nó (bộ não), nên bot không đánh khi chưa xong.

// Bot yếu so với quái: deaths là thời điểm (ms) các lần nhân vật chết (RoleData 16 từ > 0 về <= 0) kể từ khi lượt mua
// gần nhất của dịp weak đóng. Đúng khi
//   deaths_needed > 0 và số phần tử của deaths trong (now - window_ms, now] không dưới deaths_needed
//   (khóa weak_deaths, weak_deaths_window_ms), hoặc
//   kill_ms > 0 và fight_ms >= kill_ms. KiemTheMobile#298 đã bỏ khóa weak_kill_ms: Outfitter luôn đưa kill_ms = 0, quái đánh quá lâu
//   nay báo qua OutfitSignals::power_need.
struct WeakRule { int deaths_needed = 0; std::uint64_t window_ms = 0; std::uint64_t kill_ms = 0; };
[[nodiscard]] bool bot_weak(const std::vector<std::uint64_t>& deaths, std::uint64_t now_ms, std::uint64_t fight_ms,
                            const WeakRule& rule);

// Luật tiền. Mọi lần mua (vũ khí, trang bị, đồ danh vọng, Huyền Tinh) và tiền công cường hóa trả bạc khóa trước, hết
// thì bạc thường khi trade_money = bound_then_silver, và số dư loại tiền trả sau khi trả không dưới khoản giữ của
// bước (KiemTheMobile#264): weapon, empty_slot và upgrade giữ buy_gear_basic_reserve; repute và enhance giữ
// buy_gear_reserve. Hai khoản tính riêng cho từng loại tiền, không cộng dồn. Bước đồ danh vọng và enhance chỉ tiêu
// phần "dư" của một loại tiền:
//   supplies_short (OutfitSignals) thì 0, trừ tiền công ghép Huyền Tinh khi túi hết sạch ô (KiemTheMobile#380, AGENTS.md);
//   còn lại max(0, balance - reserve - waiting), reserve = buy_gear_reserve, waiting = giá (sau giảm) của món bước weapon/empty_slot/upgrade
//   đang chờ đủ tiền cùng loại tiền (món đầu tiên các bước đó chọn khi coi như đủ tiền mà giá cộng khoản giữ của chính
//   bước đó vượt số dư; không có thì 0).
// Nghĩa là bot để dành cho món của bước 1–4 trước rồi mới cường hóa.
[[nodiscard]] std::int64_t spare_money(std::int64_t balance, std::int64_t reserve, std::int64_t waiting,
                                       bool supplies_short);
// ----- Bạc thường cho Mã bài (contract thú cưỡi, KiemTheMobile#287) -----
// Tiệm Ngựa chỉ nhận bạc thường mà bot lên cấp gần như chỉ kiếm bạc khóa. Chủ Thương Hội đổi bạc khóa ra bạc thường 1:1
// (FirmTaskManager.cs:548-598): mỗi phần 10.000 bạc tốn 1 uy danh, một lần 1 đến 5 phần, trần 120.000 mỗi tuần. Đây là luật server.
inline constexpr std::int64_t kExchangeUnit = 10000;
inline constexpr int kExchangeMaxUnits = 5;
// Con Mã bài rẻ nhất để lấp ô ngựa trống, KHÔNG xét số dư: cùng luật ứng viên, món bán, trần max_spend, map_hops với gear_to_buy ở vị trí
// 10, need = empty_slot; chỉ khác là lấy đơn giá sau giảm thấp nhất, bằng giá thì ngựa nhanh hơn, rồi ít chặng hơn. Đang mặc
// hoặc trong túi đã có con mặc được thì nullopt.
[[nodiscard]] std::optional<GearPurchase> cheapest_mount(const ktmbot::contracts::GameData& data, const Wearer& who,
                                                         const std::vector<Gear>& owned, const GearShopping& shopping);
// Số phần nên đổi: ít nhất đủ bù short_silver (giá + khoản giữ - bạc thường đang có). 0 khi không thiếu, cần quá kExchangeMaxUnits phần,
// spare_bound (bạc khóa dư theo spare_money) không đủ, hoặc sau khi đổi uy danh còn dưới prestige_keep.
[[nodiscard]] int exchange_units(std::int64_t short_silver, std::int64_t spare_bound, std::int64_t prestige,
                                 std::int64_t prestige_keep);

// Món nên mua (một món mỗi lần): đi theo shopping.slots, vị trí đầu tiên có món mua được thì trả món đó.
//  - Hiện có ở vị trí = max(gear_score món đang mặc, món trong túi can_wear cùng vị trí); vũ khí chỉ tính món
//    weapon_fits. Không có món nào thì vị trí trống. need = empty_slot bỏ vị trí không trống; need = upgrade bỏ vị
//    trí trống.
//  - Ứng viên: ItemDef trong items() có equip_slot là vị trí đó, can_wear(who), vũ khí thì weapon_fits, và
//    gear_score(Gear{0, id, 0, -1}) (rolled rỗng: chỉ số thấp nhất của mẫu) lớn hơn hẳn hiện có (vị trí trống thì mọi
//    món).
//  - Món bán của ứng viên: offers(id) bỏ restricted, bỏ đổi vật phẩm (barter_item != 0), currency "bound_silver" hoặc
//    "silver" khi allow_silver, map có trong map_hops, đơn giá sau giảm (price - price * discount / 100) không quá
//    max_spend và đơn giá + reserve không quá money[currency].
//    Contract do-danh-vong thay "bỏ restricted" bằng: need khác repute thì offer_open(o, who.faction, {}) (món của cửa
//    hàng phái bot được mua, món cần danh vọng thì không); need = repute thì chỉ món repute != -1,
//    offer_open(o, who.faction, shopping.repute) và repute_kinds rỗng hoặc chứa o.repute.
//  - Chọn gear_score lớn nhất, rồi ít chặng hơn, rẻ hơn, bạc khóa trước, (map, npc, shop, offer) nhỏ hơn. need = repute
//    thì sau gear_score xét vị trí của o.repute trong repute_kinds (sớm hơn trước), rồi như trên.
// nullopt khi không vị trí nào có món mua được.
[[nodiscard]] std::optional<GearPurchase> gear_to_buy(const ktmbot::contracts::GameData& data, const Wearer& who,
                                                      const std::set<int>& weapon_categories,
                                                      const std::vector<Gear>& owned, const GearShopping& shopping);
// Món nên mua cho từng vị trí: với mỗi vị trí của shopping.slots, theo thứ tự đó, món gear_to_buy trả khi slots chỉ có
// vị trí ấy; vị trí không có món mua được thì bỏ qua. Phần tử đầu luôn là kết quả của gear_to_buy(shopping).
//
// Outfitter dùng để mua gom ở cửa hàng đang đứng (KiemTheMobile#243). Khi việc kế tiếp là bước empty_slot hoặc upgrade
// mua món ở NPC mà bot không đứng cạnh, xét các món muốn mua (coi như đủ tiền) của hai bước này theo gear_steps rồi
// gear_slot_priority, và mua món đầu tiên bán ở NPC đang đứng (cùng map, cách NPC không quá arrival_tolerance) thỏa:
//   - ngân sách của loại tiền trả = số dư - buy_gear_basic_reserve - giá mọi ô trống chưa mua - giá vũ khí đúng loại
//     đang mua được; ngân sách âm thì không gom bằng loại tiền đó;
//   - chỗ túi = số ô trống, bớt một ô khi còn ô trống trang bị chưa mua (món ô trống cần một ô để nhận rồi mới mặc);
//   - món nâng cấp đi qua theo thứ tự, vừa ngân sách và chỗ túi thì trừ giá và một ô (đồ cũ nằm lại túi) dù bán ở đâu;
//     không vừa thì bỏ qua. Món nâng cấp vừa và bán ở NPC đang đứng thì mua. Món ô trống bán ở đây thì mua.
// Không có món nào thỏa thì giữ việc kế tiếp như thứ tự cũ. Nhờ vậy gom không làm mất món mà thứ tự ưu tiên sẽ mua.
[[nodiscard]] std::vector<GearPurchase> gear_wishlist(const ktmbot::contracts::GameData& data, const Wearer& who,
                                                      const std::set<int>& weapon_categories,
                                                      const std::vector<Gear>& owned, const GearShopping& shopping);

// ----- Đồ danh vọng (contract do-danh-vong) -----
// Cấp danh vọng server báo: RoleData.Repute (role tag 59, List<ReputeInfo{1 DBID, 2 Level, 3 Exp}>), cập nhật bằng gói
// 50069 CMD_KT_UPDATE_REPUTE (ktmcore đã áp vào role). DBID -> Level; mục hỏng (thiếu DBID hoặc Level) bỏ qua.
[[nodiscard]] std::map<int, int> repute_levels(const ktmcore::session::World& world);
// Bot mua được món này ở phái faction với danh vọng repute: không other_limits, không đổi vật phẩm (barter_item == 0),
// o.faction == 0 hoặc bằng faction, và o.repute == -1 hoặc repute[o.repute] >= o.repute_level (không có mục DBID thì
// chưa đủ: server lỗi khi không có mục, ShopManager.cs:342-349). Món restricted mà không do danh vọng hay phái
// (repute == -1, faction == 0) thì coi như other_limits: không mua.
[[nodiscard]] bool offer_open(const ktmbot::contracts::ShopOffer& o, int faction, const std::map<int, int>& repute);
// Khóa repute_gear_kinds (chuỗi DBID, ví dụ "101") đổi sang DBID theo thứ tự; chuỗi không phải số nguyên dương, trùng
// thì bỏ qua.
[[nodiscard]] std::vector<int> repute_kinds(const std::vector<std::string>& names);

// Cường hóa: cấp tối đa theo Level của mẫu, đúng ItemEnhance.CalcMaxEnhanceTimes (ItemEnhance.cs:40-74): <=3 là 4,
// <=6 là 8, <=8 là 12, <=9 là 14, còn lại 16 nếu artifact, 14 nếu không. Trang bị DetailType ngoài 1..11 trả 0.
[[nodiscard]] int max_forge(const ktmbot::contracts::ItemDef& item);
// Huyền Tinh: genre 18, detail 1, particular 1 hoặc 114 (ItemEnhance.IsHuyenTinh, ItemEnhance.cs:77-87).
[[nodiscard]] bool is_crystal(const ktmbot::contracts::ItemDef& item);
struct EnhanceQuote { std::int64_t money = 0; int prob = 0; int true_prob = 0; };
// Báo giá cường hóa từ forge lên forge + 1 với các Huyền Tinh crystals (ItemID, có thể lặp), đúng
// ItemEnhance.GetEnhItem (ItemEnhance.cs:558-635), kể cả phép chia nguyên type_rate / 100 của server:
//   need = enhance_value[forge + 1]; cost = (type_rate / 100 chia nguyên) * need; money = floor(cost * 0.1);
//   cost -= money; true_prob = floor(tổng value của crystals / cost * 100); prob = min(true_prob, 100).
// nullopt khi không phải trang bị 1..11, forge >= max_forge, có món không phải Huyền Tinh, hoặc cost <= 0.
// Server từ chối khi true_prob < 10 hoặc > 120 (DoEnhItem); người gọi tự kiểm.
[[nodiscard]] std::optional<EnhanceQuote> enhance_quote(const ktmbot::contracts::GameData& data, int item, int forge,
                                                        const std::vector<int>& crystals);

// ----- Ghép Huyền Tinh (KiemTheMobile#380, AGENTS.md mục "Ghép Huyền Tinh") -----
// Báo giá ghép các viên crystals (ItemID, có thể lặp) thành một viên, đúng ItemEnhance.ComposeItem (ItemEnhance.cs:808-893):
//   total = tổng value; money = total / 10 (chia nguyên). low là Huyền Tinh thường (particular 1) cấp cao nhất có value <= total, high là viên
//   trên nó một cấp. high_percent = (total - low.value) * 100 / (high.value - low.value), làm tròn gần nhất; còn lại ra low.
// nullopt khi rỗng, có món không phải Huyền Tinh, money <= 0, hoặc không có low hay high (từ cấp cao nhất trở lên server không ghép).
struct ComposeQuote { std::int64_t money = 0; int low = 0; int high = 0; int high_percent = 0; };
[[nodiscard]] std::optional<ComposeQuote> compose_quote(const ktmbot::contracts::GameData& data, const std::vector<int>& crystals);

// Các viên nên ghép thành một để trống ô túi nhiều nhất mà viên ra vẫn dùng được. bag: Huyền Tinh trong túi, mỗi dòng là một ô một viên
// {db, ItemID}. step_cost: giá trị bước cường hóa rẻ nhất còn chờ, sau khi trừ tiền công (cost của enhance_quote).
//  - Viên trần: Huyền Tinh thường (particular 1) cấp cao nhất mà một viên không vượt 120 % step_cost. Vượt thì server chê "quá nhiều".
//  - Lấy từ viên value nhỏ, bằng nhau thì db nhỏ, chừng nào tổng còn NHỎ HƠN HẲN value của viên trần. Vì vậy viên ra không bao giờ lớn hơn viên trần.
//  - Ít nhất hai viên và compose_quote phải có kết quả; không thì rỗng. Trả db theo thứ tự lấy.
struct CrystalSlot { std::int64_t db = 0; int item = 0; };
[[nodiscard]] std::vector<std::int64_t> crystals_to_compose(const ktmbot::contracts::GameData& data, const std::vector<CrystalSlot>& bag,
                                                            double step_cost);

// Một bước chế: chạy recipe times lần.
// open khác 0 (khi đó recipe = 0): mở vật phẩm open times lần, theo ItemDef::opens (KiemTheMobile#331).
struct CraftStep { int recipe = 0; int times = 0; int open = 0; };
// Kế hoạch để túi có count món item. skill_levels: cấp kỹ năng sống server báo; thiếu kỹ năng nào thì coi là cấp 1
// (server mặc định cấp 1 cho kỹ năng 1..11, KPlayer_Data.cs:1053-1066). bag: số món đang có. Chọn công thức có
// products chứa item với rate lớn nhất (bằng nhau thì ID nhỏ), skill_level <= cấp hiện có, cost = 0 hoặc
// allow_cost, và không có nguyên liệu nào là vật phẩm đang lập (item hoặc vật phẩm cha trong lần đệ quy này).
// Nguyên liệu thiếu thì lập kế hoạch chế đệ quy (sâu tối đa 4), bước nguyên liệu đứng trước. times = số món còn
// thiếu, nguyên liệu cần = times * Number; không bù cho Rate < 100: Crafter lập lại kế hoạch sau mỗi 50059.
//  - feasible: các bước đủ đưa túi tới count (kể cả khi đã đủ sẵn: steps rỗng).
//  - missing khác rỗng: có nguyên liệu không chế được, phải mua đủ missing rồi lập lại; khi đó steps rỗng.
//  - feasible false và missing rỗng: không có công thức nào ra item với kỹ năng hiện có.
// KiemTheMobile#331:
//  - Món không có công thức nào ra thẳng mà có vật phẩm mở ra nó (ItemDef::opens): cần số rương = phần thiếu chia opens.count, làm tròn lên.
//    Dùng rương có trong túi trước, còn thiếu thì lập kế hoạch chế rương; bước mở đứng cuối. Nhiều loại rương thì có sẵn trong túi trước, rồi mã nhỏ.
//  - gather, make: tổng tinh lực, hoạt lực các bước cần, kể cả khi còn missing. plan_craft không so với điểm đang có; Crafter so.
//  - need_skill, need_level: nghề và cấp còn thiếu, 0 khi không thiếu. Đặt khi item (hoặc rương mở ra nó) chỉ có công thức ở cấp cao hơn; khi đó
//    missing rỗng. Cũng đặt khi nguyên liệu không có ở offers mà chỉ có công thức ở cấp cao hơn; nguyên liệu đó vẫn nằm trong missing.
//    Nhiều nghề cùng thiếu thì lấy cái gặp đầu tiên, mỗi vật phẩm lấy công thức cấp thấp nhất.
struct CraftPlan { std::vector<CraftStep> steps; std::vector<ktmbot::contracts::ItemCount> missing; bool feasible = false;
                   int gather = 0, make = 0; int need_skill = 0, need_level = 0; };
[[nodiscard]] CraftPlan plan_craft(const ktmbot::contracts::GameData& data, int item, int count,
                                   const std::map<int, int>& skill_levels, const std::map<int, std::int64_t>& bag,
                                   bool allow_cost);

// Món nên mua cho item: trong offers(item) bỏ restricted, bỏ món đổi vật phẩm (barter_item != 0), chỉ tiền tệ
// "bound_silver", thêm "silver" khi allow_silver; chọn đơn giá sau giảm nhỏ nhất (price - price * discount / 100,
// chia nguyên như ShopManager.cs:310-311), bằng nhau thì bạc khóa trước rồi (map, npc, shop, offer) nhỏ hơn.
// nullopt nếu không có.
[[nodiscard]] std::optional<ktmbot::contracts::ShopOffer> cheapest_offer(const ktmbot::contracts::GameData& data,
                                                                         int item, bool allow_silver);

// ----- Luyện nghề, chế sẵn đồ Nghĩa Quân (KiemTheMobile#331, AGENTS.md mục "Luyện nghề, chế đồ Nghĩa Quân") -----
// Món Nghĩa Quân có thể đòi ở cấp này: nhiệm vụ của quests_of_kind(QuestKind::army) có target crafting, min_level <= level, và level <=
// max_level khi max_level khác 0. Mỗi món lấy số lượng lớn nhất, xếp theo mã món.
[[nodiscard]] std::vector<ktmbot::contracts::ItemCount> army_crafts(const ktmbot::contracts::GameData& data, int level);
struct CraftStock {
    std::int64_t gather = 0, make = 0;        // tinh lực (RoleData 22), hoạt lực (RoleData 23)
    std::map<int, int> skills;                // cấp nghề, thiếu là 1
    std::map<int, std::int64_t> bag;
};
// Việc chế lúc rảnh, dạng CraftGoal (count là số món phải có trong túi khi xong). nullopt: không có gì để làm lúc này.
//  1. Chế sẵn: trong các món wanted mà đủ cấp nghề và túi chưa đủ một lượt nộp, lấy món tốn ít điểm nhất (gather + make), bằng nhau thì mã
//     nhỏ. Đủ điểm thì trả món đó. Không đủ thì nullopt: để dành điểm, không luyện.
//  2. Luyện nghề, khi mọi món đủ cấp nghề đã có sẵn một lượt: trong các nghề còn món wanted chưa đủ cấp, lấy nghề cấp thấp nhất, bằng nhau
//     thì mã nhỏ. Nghề của món là nghề ra rương, kể cả khi thứ còn thiếu là cấp gia công nguyên liệu: chế rương bậc dưới cũng luyện gia công. Bài luyện là rương của một món wanted thuộc nghề đó, chế được ở cấp hiện có, tốn ít điểm nhất cho mỗi kinh nghiệm nghề
//     (kể cả điểm gia công nguyên liệu), bằng nhau thì công thức cấp cao hơn. Đủ điểm thì trả {rương, số đang có + 1}; không thì nullopt.
//  3. Mọi nghề đã đủ cấp thì không luyện nữa.
[[nodiscard]] std::optional<CraftGoal> spare_craft(const ktmbot::contracts::GameData& data,
                                                   const std::vector<ktmbot::contracts::ItemCount>& wanted, const CraftStock& stock);
// Rương luyện nghề thừa nên bán: rương mở ra món wanted; túi đã có đủ một lượt món đó thì mọi rương là thừa, chưa đủ thì giữ một rương.
[[nodiscard]] std::vector<ktmbot::contracts::ItemCount> surplus_boxes(const ktmbot::contracts::GameData& data,
    const std::vector<ktmbot::contracts::ItemCount>& wanted, const std::map<int, std::int64_t>& bag);
} // namespace ktmbot::gameplay::economy
