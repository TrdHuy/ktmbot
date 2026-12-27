#pragma once
// Bộ đọc JSON nhỏ của manager (phần cài đặt, không phải contract): đọc thân request, file ghi đè, detail audit và bảng
// behavior.migrate.json. Giữ thứ tự khóa và đoạn văn bản gốc của từng giá trị để ghi lại nguyên văn.
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::manager::json {

enum class Kind : std::uint8_t { null, boolean, number, string, array, object };

struct Value {
    Kind kind = Kind::null;
    bool boolean = false;
    double number = 0;
    std::string text;                                       // string đã giải mã
    std::string raw;                                        // văn bản JSON gốc của giá trị
    std::vector<Value> items;                               // array
    std::vector<std::pair<std::string, Value>> members;     // object, theo thứ tự
    [[nodiscard]] const Value* get(std::string_view key) const;
};

// false và error khi JSON hỏng, khóa trùng hoặc sâu quá 32.
[[nodiscard]] bool parse(std::string_view text, Value& out, std::string& error);
// Chuỗi JSON có dấu nháy.
[[nodiscard]] std::string quote(std::string_view text);
// Hai giá trị bằng nhau theo nghĩa JSON (số so theo giá trị, object không kể thứ tự).
[[nodiscard]] bool equal(const Value& a, const Value& b);

} // namespace ktmbot::manager::json
