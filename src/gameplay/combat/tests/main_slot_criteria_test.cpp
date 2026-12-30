// Tiêu chí xong của contract ô chính trên thanh kỹ năng (KiemTheMobile#414).
#include "../contract/combat.hpp"
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <vector>
namespace k = ktmbot::gameplay::combat;
using V = std::vector<int>;
static int checks = 0;
static void check(bool ok, const char* what) { ++checks; if (!ok) throw std::runtime_error(what); }
int main() try {
    using C = std::map<int, std::int64_t>;
    // Bot trong ticket: 199 hồi 3 giây, 198 hồi 10 giây, 194 không hồi.
    check(k::main_slot_skill({198, 199, 194}, C{{198, 10000}, {199, 3000}, {194, 0}}) == 194, "chiêu đánh liên tục được, dù đứng sau");
    check(k::main_slot_skill({24, 21}, C{}) == 24, "không chiêu nào hồi: chiêu đứng trước");
    check(k::main_slot_skill({198, 199}, C{{198, 10000}, {199, 3000}}) == 199, "chiêu nào cũng hồi: chiêu hồi nhanh nhất");
    check(k::main_slot_skill({198, 199}, C{{198, 3000}, {199, 3000}}) == 198, "hồi bằng nhau: chiêu đứng trước");
    check(k::main_slot_skill({}, C{}) == 0, "chưa học chiêu nào");

    const V attacks{198, 199, 194, 72, 4, 1};
    const V bar{199, 194, 198, -1, -1, -1, -1, -1, -1, -1};
    check(k::set_main_slot(bar, 194, attacks) == V{194, 199, 198, -1, -1, -1, -1, -1, -1, -1}, "đổi chỗ với chiêu đang ở ô 1");
    check(k::set_main_slot(bar, 199, attacks) == bar, "đã đúng thì giữ nguyên");
    check(k::set_main_slot(bar, 72, attacks) == V{72, 194, 198, 199, -1, -1, -1, -1, -1, -1}, "chưa có trên thanh: chiêu cũ sang ô trống");
    check(k::set_main_slot(bar, 0, attacks) == bar, "không có chiêu chính thì giữ nguyên");
    check(k::set_main_slot({}, 194, attacks) == V{194, -1, -1, -1, -1, -1, -1, -1, -1, -1}, "server chưa có thanh: đủ mười ô");
    const V full{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    check(k::set_main_slot(full, 194, attacks) == full, "thanh đầy: không xóa chiêu nào của người chơi");
    check(k::set_main_slot(full, 4, attacks) == V{4, 2, 3, 1, 5, 6, 7, 8, 9, 10}, "thanh đầy nhưng có sẵn: vẫn đổi chỗ được");
    check(k::set_main_slot({64, 199, -1}, 194, attacks) == V{64, 199, -1, -1, -1, -1, -1, -1, -1, -1}, "ô 1 là chiêu người chơi tự đặt: không động vào");
    std::cout << "gameplay-combat-main-slot=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "gameplay-combat-main-slot=FAIL " << e.what() << "\n";
    return 1;
}
