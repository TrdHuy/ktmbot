// Tiêu chí xong của contract nhận thư có quà (KiemTheMobile#454, AGENTS.md mục cùng tên).
#include "../contract/mail.hpp"
#include "harness.hpp"

namespace a = ktmbot::gameplay::activities;
using t::check;
using R = a::MailReply;

static void replies() {
    check(a::read_mail_reply(17, 9, "1:17:9") == R::given, "được");
    check(a::read_mail_reply(17, 9, "-125:17:9") == R::bag_short, "túi thiếu ô");
    for (const char* no : {"-100:17:9", "-120:17:9", "-121:17:9", "-140:17:9"}) check(a::read_mail_reply(17, 9, no) == R::refused, "từ chối");
    for (const char* bad : {"", "1", "1:17", "1:18:9", "1:17:8", "x:17:9", "1:17:9:0", "0:17:9"}) check(a::read_mail_reply(17, 9, bad) == R::malformed, bad);
}
static void slots() {
    const auto stack = [](int item) { return item == 1026 ? 100 : 1; };
    check(a::mail_slots({}, stack) == 0, "chỉ có tiền: không cần ô");
    check(a::mail_slots({{1026, 5}}, stack) == 1, "một chồng");
    check(a::mail_slots({{590, 3}}, stack) == 3, "món không chồng: mỗi cái một ô, server chỉ đếm một");
    check(a::mail_slots({{1026, 101}, {590, 1}}, stack) == 3, "chồng thứ hai và món khác");
    check(a::mail_slots({{7, 2}}, [](int) { return 0; }) == 2, "giới hạn chồng hỏng: coi như 1");
}
int main() {
    try { replies(); slots(); } catch (const std::exception& e) { std::cerr << "gameplay-mail-criteria=FAIL " << e.what() << "\n"; return 1; }
    std::cout << "gameplay-mail-criteria=PASS\n";
}
