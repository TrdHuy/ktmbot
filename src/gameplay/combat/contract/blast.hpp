#pragma once
// Contract đòn báo trước và chiêu cho mượn (KiemTheMobile#517; AGENTS.md mục "Đòn báo trước"). Hàm thuần. Tiêu chí xong: tests/dojo_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ktmbot::gameplay::combat {
// Vệt tròn của một đòn sắp nổ: gói 50050 có cả trường 6 Radius và 7 Delay (ms). Gói 50051 cùng mã là lúc nổ.
struct Blast { std::int64_t id = 0; ktmbot::contracts::Point at; int radius = 0; std::uint64_t boom_ms = 0; };
inline constexpr int kBlastMargin = 40;                  // đứng ngoài vành chừng này: server tính vị trí trễ hơn bot một chút
inline constexpr std::uint64_t kBlastLateMs = 500;       // không thấy 50051 thì quá giờ nổ chừng này là coi như đã nổ
// nullopt khi radius hoặc delay_ms không dương: khu vực thường, không phải đòn báo trước.
[[nodiscard]] std::optional<Blast> read_blast(std::int64_t id, ktmbot::contracts::Point at, int radius, std::int64_t delay_ms, std::uint64_t now_ms);
// Còn nguy hiểm: now_ms < boom_ms + kBlastLateMs.
[[nodiscard]] bool blast_live(const Blast& blast, std::uint64_t now_ms);
// at cách tâm một vệt còn nguy hiểm không quá radius + kBlastMargin.
[[nodiscard]] bool in_blast(ktmbot::contracts::Point at, const std::vector<Blast>& blasts, std::uint64_t now_ms);
// Chỗ gần me nhất, ngoài mọi vệt còn nguy hiểm, mà open nhận (open: đi thẳng từ me tới đó được). Thử đủ quanh vành, không chỉ hướng thẳng ra. me đang ở
// ngoài thì trả me. Không có chỗ nào: nullopt.
[[nodiscard]] std::optional<ktmbot::contracts::Point> blast_exit(ktmbot::contracts::Point me, const std::vector<Blast>& blasts, std::uint64_t now_ms,
                                                                 const std::function<bool(ktmbot::contracts::Point)>& open);
// Đi thẳng from -> to có chạm vệt còn nguy hiểm nào không, kể cả khi hai đầu đều ở ngoài.
[[nodiscard]] bool crosses_blast(ktmbot::contracts::Point from, ktmbot::contracts::Point to, const std::vector<Blast>& blasts, std::uint64_t now_ms);

// Nội lực server thật sự trừ cho một đòn, thay cho cost khi xét cast_shortage. Chỉ cho chiêu tốn nội lực (SkillDef::cost_type 1).
// lent: số cấp đang mượn của chiêu (45000, trường 9); gói không có trường 9 thì 0.
//  - dojo rỗng, skill không có trong bộ của phái, nhánh trong dojo, hoặc lent là 0 (chiêu của mình, không phải mượn): cost.
//  - Đang trong chuỗi: 0.
//  - Sau bái sư: nhiều nhất max(1, mp_max x def.max_mana_percent / 100).
[[nodiscard]] int trial_cost(const ktmbot::contracts::DojoDef& def, const ktmbot::contracts::DojoState* dojo, int skill, int lent, int cost, std::int64_t mp_max);
} // namespace ktmbot::gameplay::combat
