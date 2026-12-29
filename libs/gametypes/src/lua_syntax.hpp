#pragma once
// Phần đọc Lua dùng chung cho mọi bộ đọc tĩnh script server (lua.cpp: vào phái, cửa hàng, sửa đồ, dã luyện, dùng vật
// phẩm; travel.cpp: dịch chuyển bằng ChangeScene). Không chạy Lua: chỉ tách từ, chia câu lệnh/khối và đọc bảng hằng.
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gamedata::lua {

// ---------------------------------------------------------------------------------------------------------------
// Tách từ. text trỏ vào source (chuỗi giữ cả dấu nháy), nên source phải sống lâu hơn token.

enum class Kind { name, number, string, symbol };
struct Token {
    Kind kind = Kind::symbol;
    std::string_view text;
    std::optional<std::int64_t> integer;   // số nguyên hệ 10/16 đọc chắc chắn
};

// Chú thích, chuỗi dài "[==[", số hệ 10/16. false khi chuỗi hay chú thích không đóng hoặc file quá lớn.
[[nodiscard]] bool tokenize(std::string_view source, std::vector<Token>& out);
// Từ khóa Lua (and, end, function, ...).
[[nodiscard]] bool keyword(const Token& token);
// Số nguyên vừa kiểu int của token, nếu có.
[[nodiscard]] std::optional<int> int_value(const Token& token);
// Vị trí ngay sau biểu thức con cân bằng ngoặc bắt đầu ở t[i] (một token nếu không mở ngoặc).
[[nodiscard]] std::size_t skip_balanced(const std::vector<Token>& t, std::size_t i);
// Đối số của lời gọi có t[open] == "(": các đoạn [begin, end) ngăn bởi dấu phẩy ở mức ngoài cùng. nullopt nếu không đóng.
[[nodiscard]] std::optional<std::vector<std::pair<std::size_t, std::size_t>>> arguments(const std::vector<Token>& t,
                                                                                        std::size_t open);

// ---------------------------------------------------------------------------------------------------------------
// Cây câu lệnh tối thiểu: if/elseif/else, for, while, do, function, return; còn lại là câu lệnh đơn (gán, gọi hàm).

struct Stmt;
using Block = std::vector<Stmt>;
struct Stmt {
    enum class Type { simple, branch, for_in, loop, block, function, ret } type = Type::simple;
    std::vector<Token> tokens;                 // simple, ret: cả câu; for_in, loop: phần đầu giữa từ khóa và "do"
    std::vector<std::vector<Token>> conds;     // branch: điều kiện của if và từng elseif
    std::vector<Block> blocks;                 // branch: khối theo conds, thêm khối else nếu has_else; khác: blocks[0]
    bool has_else = false;
    std::vector<std::string> name;             // function: a.b:c -> {a, b, c}
    bool method = false;                       // function khai báo bằng ':'
    std::vector<std::string> params;
};

// Cả file thành khối ngoài cùng. File có repeat ... until hoặc không tách được câu lệnh thì nullopt.
[[nodiscard]] std::optional<Block> parse(std::string_view source);

// ---------------------------------------------------------------------------------------------------------------
// Bảng hằng cấp file: Ten = { [số] = { Trường = số, ... }, ... } (ScriptGlobal.lua, bảng local của script).

// Phần tử bảng hằng: { ID = 1, Name = "...", PosX = 8242, PosY = 675 }; chỉ giữ trường số.
struct Entry { std::map<std::string, std::int64_t, std::less<>> numbers; };
using Table = std::map<std::int64_t, Entry>;
// Bảng hằng cấp file theo tên. nullopt: tên được gán hơn một lần hoặc không đúng dạng [số] = { ... } nên không dùng.
using Tables = std::map<std::string, std::optional<Table>, std::less<>>;

[[nodiscard]] Tables tables(const Block& top);
[[nodiscard]] Tables tables(std::string_view source);

// Bảng phẳng cấp file: Ten = { Trường = số, ... } (EnterSceneInfo của Tiêu Dao Cốc). Cùng luật với tables: nullopt khi tên được gán hơn
// một lần, bị sửa trường, hoặc không đúng dạng.
using Records = std::map<std::string, std::optional<Entry>, std::less<>>;
[[nodiscard]] Records records(const Block& top);

} // namespace ktmbot::gamedata::lua
