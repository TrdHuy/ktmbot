#pragma once
// Chỉ dùng trong test của module viewer, không thuộc contract: thay đồng hồ đơn điệu (ms) của hub
// để kiểm hạn chờ phiên mới mà không phải đợi thật. Truyền hàm rỗng để dùng lại đồng hồ thật.
#include <cstdint>
#include <functional>

namespace ktmbot::viewer::testing {
void set_clock(std::function<std::uint64_t()> now);
} // namespace ktmbot::viewer::testing
