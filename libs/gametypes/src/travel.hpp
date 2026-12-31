#pragma once
// Đọc tĩnh script Lua của server để biết nhánh hội thoại nào gọi player:ChangeScene (contract đi đường an toàn):
// Xa Phu và các NPC dịch chuyển khác. Không chạy Lua: chỉ tính các biểu thức đọc chắc chắn (hằng số, selectionID,
// scene:GetID(), bảng hằng Global_* hoặc bảng local cấp file); điều kiện khác (tiền, phái, cấp, vật phẩm...) thì bỏ
// nhánh đó, không đoán. Tách từ, cây câu lệnh và bảng hằng dùng chung lua_syntax.hpp. Luật chi tiết ở AGENTS.md.
#include "contract/game_data.hpp"
#include "lua_syntax.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gamedata::travel {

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
[[nodiscard]] std::vector<Hop> analyze(std::string_view source, int scene, const lua::Tables& globals);

// NPC mở một sự kiện bằng EventManager.<event>(player, số) (Tiêu Dao Cốc: XoYo_Begin, KiemTheMobile#387).
struct EventEntry {
    std::map<int, int> selections;                // số truyền cho sự kiện -> lựa chọn ở hội thoại đầu tiên. Rỗng: script không mở sự kiện này
    std::vector<std::pair<int, int>> open_hours;  // [từ, tới) theo System.GetHour(): giờ mà mọi lựa chọn trên có trong hội thoại.
                                                  // Rỗng: có giờ không đọc chắc chắn, hoặc các lựa chọn mở khác giờ nhau
};
// Các lựa chọn ở hội thoại đầu tiên mà bấm vào thì script gọi object.method(npc, player), theo thứ tự hội thoại; gồm cả lựa chọn chỉ hiện ở một số lúc (Quan Lãnh Thổ,
// KiemTheMobile#398: tuyên chiến và nhận thưởng).
[[nodiscard]] std::vector<int> call_choices(std::string_view source, int scene, const lua::Tables& globals, std::string_view object, std::string_view method);
[[nodiscard]] EventEntry event_entry(std::string_view source, int scene, const lua::Tables& globals, std::string_view event);

// Chuỗi lựa chọn ngắn nhất (tối đa 3 bước) dẫn tới một lời gọi EventManager.<event>(...) (Bí Cảnh: MiJing_Begin, KiemTheMobile#392). Điều kiện
// không đọc được thì coi là có thể đi. Rỗng: không có.
[[nodiscard]] std::vector<int> event_path(std::string_view source, int scene, const lua::Tables& globals, std::string_view event);

// Như event_path, cho lời gọi EventManager.<event>(player, số) có nhiều số (Quân doanh, KiemTheMobile#396): số, có thể là 0 -> lựa chọn ở hội thoại đầu tiên.
[[nodiscard]] std::map<int, int> event_choices(std::string_view source, int scene, const lua::Tables& globals, std::string_view event);

// Cửa theo cấp của map scene (Bạch Hổ Đường, KiemTheMobile#394): bảng local Ten = { [scene] = { RequireLevel = {Min, Max}, EnterScene = {SceneID, ...} } }
// và nhánh "selectionID == n" gọi ChangeScene. Chỉ đọc token; thiếu một phần thì nullopt.
struct LevelGate { int selection = 0, to_map = 0, min_level = 0, max_level = 0; };
[[nodiscard]] std::optional<LevelGate> level_gate(std::string_view source, int scene);

// NPC báo danh Tống Kim (KiemTheMobile#390): bậc -> lựa chọn ở hội thoại đầu tiên dẫn tới Player.JoinSongJinBattle(npc, player, side, bậc). Chỉ tính lựa
// chọn OnOpen có đưa ra; lựa chọn chỉ còn trong OnSelection thì bỏ.
[[nodiscard]] std::map<int, int> battle_doors(std::string_view source, int scene, const lua::Tables& globals, std::string_view side);

// Chưởng môn mở thi đấu môn phái (KiemTheMobile#391): chuỗi lựa chọn ngắn nhất từ OnOpen tới Player.JoinFactionBattle(npc, player). Rỗng: script không dẫn tới.
[[nodiscard]] std::vector<int> faction_battle_path(std::string_view source, int scene, const lua::Tables& globals);

} // namespace ktmbot::gamedata::travel
