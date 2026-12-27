// Tiêu chí xong của contract "Bảng kỹ năng" (AGENTS.md combat). Mã chiêu là của Minh Giáo nhánh chùy.
#include "../contract/combat.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

int main() try {
    namespace k = ktmbot::gameplay::combat;
    using V = std::vector<int>;
    check(k::choose_skills({199, 194, 198}, {}, {}) == V{199, 194, 198}, "không chỉ định: giữ nguyên");
    check(k::choose_skills({199, 194, 198}, {198, 194}, {}) == V{198, 194, 199}, "ưu tiên đứng đầu đúng thứ tự, còn lại giữ thứ tự");
    check(k::choose_skills({199, 194, 198}, {}, {199}) == V{194, 198}, "chiêu bị tắt không dùng");
    check(k::choose_skills({199, 194}, {199}, {199}) == V{194}, "vừa ưu tiên vừa tắt: tắt");
    check(k::choose_skills({194}, {21, 199}, {24}) == V{194}, "chiêu không có trong danh sách dùng được: bỏ qua");
    check(k::choose_skills({199, 194}, {}, {194, 199}).empty(), "tắt hết: rỗng, Hunter thêm đòn thường");

    const V bar{194, 199, -1, -1, -1, -1, -1, -1, -1, -1}, learned{194, 199, 198};
    check(k::pin_skill_bar(bar, {}, learned) == bar, "không chỉ định ô nào: giữ nguyên");
    check(k::pin_skill_bar(bar, {{1, 198}}, learned) == V{198, 199, -1, -1, -1, -1, -1, -1, -1, -1}, "ô chỉ định đè chiêu đang ở đó");
    check(k::pin_skill_bar(bar, {{1, 199}}, learned) == V{199, -1, -1, -1, -1, -1, -1, -1, -1, -1}, "chiêu đang ở ô khác: ô kia thành trống");
    check(k::pin_skill_bar(bar, {{1, 199}, {2, 199}}, learned) == V{199, 199, -1, -1, -1, -1, -1, -1, -1, -1}, "hai ô cùng chỉ định một chiêu: giữ cả hai");
    check(k::pin_skill_bar(bar, {{3, 202}}, learned) == bar, "chưa học: bỏ qua");
    check(k::pin_skill_bar({}, {{10, 194}}, learned) == V{-1, -1, -1, -1, -1, -1, -1, -1, -1, 194}, "server chưa có thanh: đủ mười ô");
    std::cout << "gameplay-combat-skill-panel=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "gameplay-combat-skill-panel=FAIL " << e.what() << "\n";
    return 1;
}
