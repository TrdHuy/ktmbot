// Tiêu chí xong của contract Thương Hội trong Tống Kim (KiemTheMobile#466, AGENTS.md mục "Nhiệm vụ làm trong Tống Kim"): giữ hay hủy.
#include "../contract/firm.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace q = ktmbot::gameplay::quest;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

int main() {
    try {
        using H = q::FirmHold;
        q::FirmHeld letter; letter.battle_only = true; letter.have = letter.count = 1; letter.battle = true;
        check(q::firm_hold(letter) == H::wait_battle, "có thư, còn trận: giữ");
        auto x = letter; x.fresh = false; check(q::firm_hold(x) == H::wait_battle, "chờ trận thì không tính hạn 24 giờ");
        x = letter; x.battle = false; check(q::firm_hold(x) == H::cancel, "hết trận: hủy, không giao trong thành");
        x.source = true; check(q::firm_hold(x) == H::cancel, "hoạt động khác cho món cũng không giúp được");
        x = letter; x.clock = false; x.battle = false; check(q::firm_hold(x) == H::wait_clock, "vừa vào game: chưa kết luận");
        x = letter; x.have = 0; check(q::firm_hold(x) == H::cancel, "mất thư thì không giao được");

        q::FirmHeld token; token.count = 2; token.battle = true;
        check(q::firm_hold(token) == H::wait_battle, "cần lệnh bài, còn trận: giữ");
        x = token; x.have = 1; x.fresh = false; check(q::firm_hold(x) == H::wait_battle, "mới có một cái, trận sau đi tiếp");
        x = token; x.battle = false; check(q::firm_hold(x) == H::cancel, "hết trận: hủy");
        x.have = 2; check(q::firm_hold(x) == H::turn_in, "đủ món: về thành trả, không cần trận");
        x = token; x.clock = false; x.battle = false; check(q::firm_hold(x) == H::wait_clock, "chưa biết giờ");

        q::FirmHeld other; other.count = 10; other.source = true;
        check(q::firm_hold(other) == H::wait_source, "chờ hoạt động khác như trước");
        other.fresh = false; check(q::firm_hold(other) == H::cancel, "24 giờ không thêm món nào: hủy như trước");
        other.battle = true; check(q::firm_hold(other) == H::wait_battle, "nguồn kia không ra món nhưng trận thì còn");
        std::cout << "firm battle criteria: PASS checks=" << checks << "\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
