#pragma once
// Contract Bí Cảnh (KiemTheMobile#392, AGENTS.md mục cùng tên): hoạt động "mi_jing".
// Hàm thuần bên dưới không gửi gói, không đọc config. Tiêu chí xong: tests/mi_jing_criteria_test.cpp.
#include "xoyo.hpp"   // xoyo_meeting: giờ hẹn dùng chung

namespace ktmbot::gameplay::activities {
// squad: một Squad riêng. buyer: chỉ để đếm bản đồ trong túi, không bao giờ gọi buy.
struct MiJingPorts { Mover& mover; Hunter& hunter; Squad& squad; const Buyer& buyer; };
// Activity id "mi_jing". Khóa activity_mi_jing, mi_jing_*. GameData::mi_jing() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_mi_jing(std::shared_ptr<const ktmbot::contracts::GameData> data, MiJingPorts ports);

inline constexpr int kMiJingMisses = 2;     // hẹn mà không vào được chừng này lần trong ngày thì thôi tới ngày mai

// Hôm nay (theo giờ máy chủ) đã vào mấy lượt, hẹn hỏng mấy lần.
struct MiJingDay { int rounds = 0; int misses = 0; };
[[nodiscard]] bool mi_jing_left(const ktmbot::contracts::MiJingDef& def, const MiJingDay& day);

// Mọi quái thường (boss sai), máu hp + hp_per_level * level, hạ xong trong limit_ms với rate máu mỗi giây.
// rate <= 0, hoặc không có quái thường nào: sai.
[[nodiscard]] bool mi_jing_fit(const ktmbot::contracts::MiJingDef& def, int level, double rate, std::uint64_t limit_ms);

// Chỗ quái thường của người thứ index trong count người: cắt danh sách theo thứ tự trong file (các chỗ gần nhau đứng cạnh nhau) thành count
// đoạn liền, dài hơn kém nhau nhiều nhất một; mọi chỗ thuộc đúng một người. count nhiều hơn số chỗ, hoặc index ngoài [0, count): cả danh sách.
[[nodiscard]] std::vector<ktmbot::contracts::SpawnArea> mi_jing_share(const ktmbot::contracts::MiJingDef& def, int index, int count);
} // namespace ktmbot::gameplay::activities
