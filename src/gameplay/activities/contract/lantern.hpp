#pragma once
// Contract Đoán hoa đăng (KiemTheMobile#393, AGENTS.md mục cùng tên): hoạt động "lantern". Hàm thuần bên dưới không gửi gói, không đọc config.
// Tiêu chí xong: tests/lantern_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::activities {
struct LanternPorts { Mover& mover; };
// Activity id "lantern". Khóa activity_lantern. GameData::lantern() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_lantern(std::shared_ptr<const ktmbot::contracts::GameData> data, LanternPorts ports);

// Sự kiện đang mở lúc day_ms (ms từ 0 giờ, giờ máy chủ) của thứ weekday (1..7) thì trả lúc đóng, tính bằng ms trong ngày.
[[nodiscard]] std::optional<std::int64_t> lantern_closes(const ktmbot::contracts::LanternDef& def, int weekday, std::int64_t day_ms);

// Số câu đã hỏi và tối đa, đọc từ lời hội thoại "- Tổng số câu hỏi đã tham gia: <color=green>3/30</color>". nullopt: đây không phải câu hỏi.
[[nodiscard]] std::optional<std::pair<int, int>> lantern_count(const std::string& text);

// Chọn đáp án: phần tử thứ roll % size theo thứ tự tăng của mã. nullopt khi rỗng. Mã đáp án không nói lên đúng sai và bot không được suy từ nó.
[[nodiscard]] std::optional<std::int64_t> lantern_pick(const std::set<std::int64_t>& choices, std::uint64_t roll);

// Chỗ đi tìm kế tiếp: gần me nhất trong số chưa ghé (chỉ số trong spots). Ghé hết rồi thì nullopt, người gọi xóa seen và tìm lại.
[[nodiscard]] std::optional<std::size_t> lantern_next(const std::vector<ktmbot::contracts::Point>& spots, ktmbot::contracts::Point me, const std::set<std::size_t>& seen);
} // namespace ktmbot::gameplay::activities
