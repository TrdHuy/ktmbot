// Tiêu chí xong của phần nhờ giúp trong Thương Hội (KiemTheMobile#468, AGENTS.md mục "Nhờ giúp khi quá sức"). Số ở đây chỉ là dữ liệu test.
#include "../contract/firm.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace q = ktmbot::gameplay::quest;
static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
int main() {
    try {
        constexpr std::uint64_t one = 120000, limit = 600000;
        const std::vector<q::FirmGuard> slow{{800000, 0}}, two{{800000, 78000}, {800000, 78000}};
        check(!q::firm_help({}, 10000, 300, one, limit) && !q::firm_help(slow, 10000, 0, one, limit), "không có con canh; chưa đo sức");
        check(!q::firm_help(slow, 10000, 7000, one, limit), "một mình làm được thì không nhờ");
        const auto kill = q::firm_help(slow, 10000, 300, one, limit);
        check(kill && kill->kill && kill->people == 5, "800.000 máu, mỗi người 300 máu mỗi giây: 4 người mất 11 phút, 5 người mất 9 phút");
        const auto pair = q::firm_help(slow, 10000, 5000, one, limit);
        check(pair && pair->kill && pair->people == 2, "chỉ thiếu một chút thì hai người");
        const auto hold = q::firm_help(two, 10000, 300, one, limit);
        check(hold && !hold->kill && hold->people == 6, "sáu người cũng không hạ kịp trước khi con đầu mọc lại: giữ chân");
        std::cout << "firm-help-criteria=PASS\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "firm-help-criteria=FAIL " << e.what() << "\n"; return 1; }
}
