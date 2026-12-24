#pragma once
// Parser XML tối thiểu cho config server: cây phần tử, thuộc tính và nội dung chữ trực tiếp (đã bỏ khoảng trắng hai đầu).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gamedata::xml {

struct Element {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<Element> children;
    std::string text;                      // chữ trực tiếp trong thẻ, ví dụ <ShopItem>821</ShopItem>; rỗng nếu chỉ có khoảng trắng

    // nullptr nếu không có thuộc tính này.
    [[nodiscard]] const std::string* attribute(std::string_view key) const;
    // Phần tử con trực tiếp đầu tiên có tên này.
    [[nodiscard]] const Element* child(std::string_view tag) const;
};

// Đọc cả tài liệu (UTF-8, có hoặc không BOM). Trả false và ghi lý do khi XML hỏng.
[[nodiscard]] bool parse(std::string_view text, Element& root, std::string& error);

} // namespace ktmbot::gamedata::xml
