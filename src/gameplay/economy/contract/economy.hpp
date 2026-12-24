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
#include <utility>
#include <vector>

namespace ktmbot::gameplay::economy {
struct Ports { Mover& mover; };
[[nodiscard]] std::unique_ptr<Buyer> make_buyer(const PolicyValues& policy,
                                                std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                Ports ports);

// B4. Outfitter đi tới NPC qua Mover, mua Huyền Tinh qua Buyer. clicks: không dùng (bán, mặc, cường hóa không phải
// click vật phẩm) nhưng giữ để mở vật phẩm script về sau; được để nullptr.
struct OutfitterPorts { Mover& mover; Buyer& buyer; ClickClock* clicks = nullptr; };
[[nodiscard]] std::unique_ptr<Outfitter> make_outfitter(const PolicyValues& policy,
                                                        std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                        OutfitterPorts ports);

// B4. Crafter mua nguyên liệu qua Buyer (đi tới NPC qua Buyer); chế đồ không cần NPC (KT_TCPHandler_Crafting.cs:34).
struct CrafterPorts { Buyer& buyer; };
[[nodiscard]] std::unique_ptr<Crafter> make_crafter(const PolicyValues& policy,
                                                    std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                    CrafterPorts ports);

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

// Loại vũ khí (Category) mà kỹ năng tấn công của nhánh cần: mọi weapon_limit khác 0 và khác 11 của SkillDef có
// damage, target_enemy, type khác 3 trong route.skills. Rỗng nghĩa là nhánh không đòi loại vũ khí.
[[nodiscard]] std::set<int> route_weapon_categories(const ktmbot::contracts::GameData& data,
                                                    const ktmbot::contracts::FactionRoute& route);

// Một món trong túi hoặc đang mặc. slot = -1 khi ở túi, khác -1 là vị trí đang mặc (KE_EQUIP_POSITION).
struct Gear { std::int64_t db = 0; int item = 0; int forge = 0; int slot = -1; };
// Chọn đồ nên mặc: với mỗi vị trí, món trong túi can_wear có equip_value lớn nhất, chỉ chọn khi lớn hơn hẳn món đang
// mặc ở vị trí đó (hoặc vị trí trống). Vị trí vũ khí: khi weapon_categories khác rỗng chỉ xét vũ khí có Category
// thuộc tập này, và vũ khí đang mặc không thuộc tập thì coi như giá trị 0. Bằng nhau chọn db nhỏ hơn. Trả
// (db món trong túi, vị trí) theo vị trí tăng dần.
[[nodiscard]] std::vector<std::pair<std::int64_t, int>> better_equipment(const ktmbot::contracts::GameData& data,
                                                                         const Wearer& who,
                                                                         const std::set<int>& weapon_categories,
                                                                         const std::vector<Gear>& owned);

// Server cho bán vào NPC (KT_TCPHandler_Shop.cs:341-375): không phải Ngũ Hành Ấn (DetailType 16), forge < 8, không có
// hạn dùng (expires = false). Giá nhận về là price / 2, bạc khóa nếu món khóa.
[[nodiscard]] bool sellable(const ktmbot::contracts::ItemDef& item, int forge, bool expires);
// Đồ thừa nên bán (bảo thủ, chỉ trang bị): trang bị trong túi sellable, và hoặc không bao giờ mặc được theo phái,
// nhánh, giới tính (bỏ qua yêu cầu cấp vì cấp còn tăng), hoặc có equip_value không lớn hơn món đang mặc cùng vị trí.
// Không bán món đang mặc, món nằm trong keep (vật phẩm nhiệm vụ, nguyên liệu người gọi cần giữ). Trả db theo thứ tự
// owned.
[[nodiscard]] std::vector<std::int64_t> surplus_equipment(const ktmbot::contracts::GameData& data, const Wearer& who,
                                                          const std::vector<Gear>& owned, const std::set<int>& keep);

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

// Một bước chế: chạy recipe times lần.
struct CraftStep { int recipe = 0; int times = 0; };
// Kế hoạch để túi có count món item. skill_levels: cấp kỹ năng sống server báo; thiếu kỹ năng nào thì coi là cấp 1
// (server mặc định cấp 1 cho kỹ năng 1..11, KPlayer_Data.cs:1053-1066). bag: số món đang có. Chọn công thức có
// products chứa item với rate lớn nhất (bằng nhau thì ID nhỏ), skill_level <= cấp hiện có, cost = 0 hoặc
// allow_cost, và không có nguyên liệu nào là vật phẩm đang lập (item hoặc vật phẩm cha trong lần đệ quy này).
// Nguyên liệu thiếu thì lập kế hoạch chế đệ quy (sâu tối đa 4), bước nguyên liệu đứng trước. times = số món còn
// thiếu, nguyên liệu cần = times * Number; không bù cho Rate < 100: Crafter lập lại kế hoạch sau mỗi 50059.
//  - feasible: các bước đủ đưa túi tới count (kể cả khi đã đủ sẵn: steps rỗng).
//  - missing khác rỗng: có nguyên liệu không chế được, phải mua đủ missing rồi lập lại; khi đó steps rỗng.
//  - feasible false và missing rỗng: không có công thức nào ra item với kỹ năng hiện có.
struct CraftPlan { std::vector<CraftStep> steps; std::vector<ktmbot::contracts::ItemCount> missing; bool feasible = false; };
[[nodiscard]] CraftPlan plan_craft(const ktmbot::contracts::GameData& data, int item, int count,
                                   const std::map<int, int>& skill_levels, const std::map<int, std::int64_t>& bag,
                                   bool allow_cost);

// Món nên mua cho item: trong offers(item) bỏ restricted, bỏ món đổi vật phẩm (barter_item != 0), chỉ tiền tệ
// "bound_silver", thêm "silver" khi allow_silver; chọn đơn giá sau giảm nhỏ nhất (price - price * discount / 100,
// chia nguyên như ShopManager.cs:310-311), bằng nhau thì bạc khóa trước rồi (map, npc, shop, offer) nhỏ hơn.
// nullopt nếu không có.
[[nodiscard]] std::optional<ktmbot::contracts::ShopOffer> cheapest_offer(const ktmbot::contracts::GameData& data,
                                                                         int item, bool allow_silver);
} // namespace ktmbot::gameplay::economy
