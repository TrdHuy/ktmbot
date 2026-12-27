#pragma once
// Đọc tĩnh script Lua của server để biết nhánh hội thoại nào dẫn tới vào phái, mở cửa hàng, sửa đồ (contract B3), NPC
// dã luyện và nhánh dùng vật phẩm script (contract B4).
// Không chạy Lua: chỉ nhận đúng các mẫu ghi trong AGENTS.md của thư viện; mẫu khác thì bỏ, không đoán. Tách từ và bảng
// hằng dùng chung với travel.cpp (lua_syntax.hpp).
#include "contract/game_data.hpp"
#include "lua_syntax.hpp"

#include <map>
#include <string_view>
#include <vector>

namespace ktmbot::gamedata::lua {

// Một dịch vụ đọc được từ một file Lua, chưa gắn NPC hay vật phẩm.
struct Action {
    contracts::NpcServiceKind kind = contracts::NpcServiceKind::join_faction;
    std::vector<int> selections;           // lựa chọn hội thoại theo thứ tự, trừ lựa chọn phái
    // join_faction: phái cho vào lấy từ đâu.
    enum class FactionFrom { fixed, by_map, chosen } faction_from = FactionFrom::fixed;
    int faction = 0;                       // fixed: mã phái; shop: phái nhánh đòi (contract do-danh-vong), 0 = mọi phái
    int faction_selection_base = 0;        // chosen: lựa chọn = base + mã phái
    int shop = 0;
    int min_level = 0;
    int free_slots = 0;
};

// opener là hàm mở hội thoại: "OnOpen" cho NPC, "OnUse" cho vật phẩm. Script hỏng cấu trúc thì rỗng. enhance chỉ có
// với "OnOpen" (selections rỗng), consume chỉ có với "OnUse" (selections rỗng khi :OnUse xóa thẳng vật phẩm, không
// hội thoại; contract dùng vật phẩm tại chỗ).
[[nodiscard]] std::vector<Action> analyze(std::string_view source, std::string_view opener);

// Bảng Global_NameMapItemPhaiID trong bảng hằng của ScriptGlobal.lua (tables()): mã map -> FactionID. Bảng không có,
// không phải một hằng bảng duy nhất, hoặc có phần tử thiếu FactionID thì rỗng.
[[nodiscard]] std::map<int, int> faction_by_map(const Tables& globals);

} // namespace ktmbot::gamedata::lua
