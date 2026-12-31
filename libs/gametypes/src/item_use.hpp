#pragma once
// Đọc tĩnh script Lua của vật phẩm: dùng một món được bao nhiêu tinh lực, hoạt lực; mở một rương được món gì (KiemTheMobile#331). Không chạy
// Lua. Chỉ nhận đúng các dạng ghi ở AGENTS.md mục "Bình tinh lực, hoạt lực và rương"; dạng khác thì trả nullopt, không đoán.
#include "lua_syntax.hpp"

#include <map>
#include <optional>
#include <string_view>
#include <vector>

namespace ktmbot::gamedata::lua {

// Số điểm script cộng: item:GetExtParam(param), by_level[cấp vật phẩm - 1], hoặc flat cho mọi cấp (chỉ lệnh bài). Cả ba trống là không cộng loại này.
struct Points {
    int param = 0;
    std::vector<int> by_level;
    int flat = 0;
    // Điểm của một món cụ thể; 0 khi món không có tham số đó hoặc cấp ngoài bảng.
    [[nodiscard]] int of(int level, const std::map<int, int>& ext) const;
};
struct Energy { Points gather, make; int per_day = 0; };
// Từ :OnUse. nullopt khi script không cộng điểm nào, hoặc có chỗ không đọc chắc được.
[[nodiscard]] std::optional<Energy> energy(std::string_view source);

// Chỉ số ListExtPram của (Genre, DetailType, ParticularType, Level) món nhận được và của số lượng.
struct Opens { int genre = 0, detail = 0, particular = 0, level = 0, count = 0; };
// Từ :OnSelection. nullopt khi không đúng một lần Player.FindItemID và một lần Player.AddItemLua của món đó.
[[nodiscard]] std::optional<Opens> opens(std::string_view source);

// Lệnh bài (KiemTheMobile#438), từ :OnUse. nullopt khi không đúng một lần Player.AddRetupeValue với điểm đọc được, món không mất, hoặc trần mỗi
// ngày không đọc được. Lời gọi nằm trong "for k, v in pairs(bảng) do if HẰNG == k then ... end end" vẫn tính là một lần: khóa của bảng không trùng nhau.
struct Repute { Points points; int per_day = 0; };
[[nodiscard]] std::optional<Repute> repute(std::string_view source);
// :OnSelection mở rương ngẫu nhiên của chính món đó: Player.OpenRandomBox(player, item:GetID()).
[[nodiscard]] bool opens_random(std::string_view source);

} // namespace ktmbot::gamedata::lua
