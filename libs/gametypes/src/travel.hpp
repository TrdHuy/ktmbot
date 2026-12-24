#pragma once
// Đọc tĩnh script Lua của server để biết nhánh hội thoại nào gọi player:ChangeScene (contract đi đường an toàn):
// Xa Phu và các NPC dịch chuyển khác. Không chạy Lua: chỉ tính các biểu thức đọc chắc chắn (hằng số, selectionID,
// scene:GetID(), bảng hằng Global_* hoặc bảng local cấp file); điều kiện khác (tiền, phái, cấp, vật phẩm...) thì bỏ
// nhánh đó, không đoán. Luật chi tiết ở AGENTS.md của thư viện.
#include "contract/game_data.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot::gamedata::travel {

// Phần tử bảng hằng: { ID = 1, Name = "...", PosX = 8242, PosY = 675 }; chỉ giữ trường số.
struct Entry { std::map<std::string, std::int64_t> numbers; };
using Table = std::map<std::int64_t, Entry>;
// Bảng hằng cấp file theo tên. nullopt: tên được gán hơn một lần hoặc không đúng dạng [số] = { ... } nên không dùng.
using Tables = std::map<std::string, std::optional<Table>>;

[[nodiscard]] Tables tables(std::string_view source);

// Một đích đọc được: chọn đủ selections (theo thứ tự) thì server gọi ChangeScene(to_map, arrive.x, arrive.y).
struct Hop {
    std::vector<int> selections;
    int to_map = 0;
    contracts::Point arrive;
    std::int64_t price = 0;
    std::string currency;
};

// Các đích mà NPC dùng script này mở được khi đặt ở map scene. globals: bảng của ScriptGlobal.lua; bảng local cùng
// tên trong file script che bảng global. Script không đọc được thì rỗng.
[[nodiscard]] std::vector<Hop> analyze(std::string_view source, int scene, const Tables& globals);

} // namespace ktmbot::gamedata::travel
