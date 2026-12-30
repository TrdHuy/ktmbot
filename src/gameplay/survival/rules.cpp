// Quy tắc thuần của survival (contract B4): thuốc, thức ăn, buff hồi phục, quyền dùng vật phẩm theo map và nơi
// hồi sinh "về thành". Mọi thứ tra GameData (ItemDef, MapInfo, NewbieVillages), không danh sách duyệt tay.
#include "contract/survival.hpp"
#include <algorithm>
#include <set>
#include <string_view>

namespace ktmbot::gameplay::survival {
namespace {
// ItemManager.cs:2915-2990: thuốc (IsMedicine) tạo buff BuffID với các MedicineProp. Bốn thuộc tính hồi phục:
// lifepotion_v/manapotion_v (bình), lifegrow_v/managrow_v (thức ăn).
struct Recovery { bool food = false; int resource = 0; };
std::optional<Recovery> recovery(std::string_view magic) {
    if (magic == "lifepotion_v") return Recovery{false, 0};
    if (magic == "manapotion_v") return Recovery{false, 1};
    if (magic == "lifegrow_v") return Recovery{true, 0};
    if (magic == "managrow_v") return Recovery{true, 1};
    return {};
}
bool recovers(const contracts::ItemDef& item) {
    if (item.genre != 17) return false;
    return std::any_of(item.effects.begin(), item.effects.end(),
                       [](const auto& e) { return e.value > 0 && recovery(e.magic).has_value(); });
}
} // namespace

std::vector<Consumable> consumables(const contracts::GameData& data) {
    std::vector<Consumable> out;
    for (const auto& item : data.items()) {
        if (item.genre != 17 || !item.consumed || item.script != 0) continue;
        for (const auto& effect : item.effects) {
            const auto kind = recovery(effect.magic);
            if (!kind || effect.value <= 0) continue;
            out.push_back({item.id, kind->food, kind->resource, effect.value, effect.duration_ms, item.buff, item.req_level});
            break;
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.item < b.item; });
    return out;
}

std::vector<int> recovery_buffs(const contracts::GameData& data) {
    std::set<int> buffs;
    for (const auto& item : data.items())
        if (item.buff > 0 && recovers(item)) buffs.insert(item.buff);
    return {buffs.begin(), buffs.end()};
}

bool usable_here(const contracts::GameData& data, int map, int item) {
    const auto* info = data.map(map);
    if (!info || !info->allow_use_item) return false;
    return std::find(info->banned_items.begin(), info->banned_items.end(), item) == info->banned_items.end();
}

std::vector<contracts::RevivePoint> revive_destinations(const contracts::GameData& data, int map) {
    // KT_TCPHandler_Revive.cs:120-156: lựa chọn 1 ở map thường đưa về GetPlayerDefaultRelivePos (NewbieVillages),
    // không theo map chết. Phụ bản, Tống Kim, Môn phái chiến, map có sự kiện thì server tự xử lý.
    static constexpr std::string_view ordinary[] = {"village", "city", "faction", "fight"};
    const auto* info = data.map(map);
    // Du Long Các (KiemTheMobile#389) là phụ bản nhưng server chờ người chơi bấm "Về thành" (:93-122), không tự đưa ra.
    if (const auto duel = data.you_long(); info && duel && duel->map == map) return data.revive_points();
    if (!info || info->copy_scene) return {};
    if (std::find(std::begin(ordinary), std::end(ordinary), info->type) == std::end(ordinary)) return {};
    return data.revive_points();
}
} // namespace ktmbot::gameplay::survival
