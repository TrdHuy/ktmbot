#pragma once
// Bộ đọc JSON tối thiểu cho config hành vi (phần cài đặt, không phải contract). Giữ thứ tự khóa của object để báo lỗi
// và chuẩn hóa theo thứ tự file; từ chối khóa trùng, dữ liệu thừa sau giá trị, độ sâu quá 64.
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gametypes::json {

enum class Kind : std::uint8_t { null, boolean, number, string, array, object };

struct Value {
    Kind kind = Kind::null;
    bool boolean = false;
    double number = 0;
    bool integral = false;            // number viết không có phần thập phân/số mũ và vừa int64
    std::int64_t integer = 0;         // khi integral
    std::string text;                 // string
    std::vector<Value> items;         // array
    std::vector<std::pair<std::string, Value>> members;   // object, theo thứ tự trong file
    [[nodiscard]] const Value* get(std::string_view key) const;
};

// false và error (tiếng Việt, có vị trí byte) khi JSON hỏng.
[[nodiscard]] bool parse(std::string_view text, Value& out, std::string& error);
// Chuỗi JSON có dấu nháy, thoát ký tự điều khiển, giữ nguyên UTF-8.
[[nodiscard]] std::string quote(std::string_view text);
// Số dạng ngắn nhất đọc lại đúng giá trị; số nguyên thì không có ".0".
[[nodiscard]] std::string number_text(double value);
// Ghi gọn (không dấu cách), object theo thứ tự members.
void write(const Value& value, std::string& out);

} // namespace ktmbot::gametypes::json
