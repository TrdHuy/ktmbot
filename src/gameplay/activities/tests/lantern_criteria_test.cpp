// Tiêu chí xong của contract Đoán hoa đăng (KiemTheMobile#393, AGENTS.md mục cùng tên). Số chép từ KnowledgeChallenge.xml và Activity.xml ngày
// 31/12/2026: dữ liệu test, không phải số bot dùng lúc chạy.
#include "../contract/lantern.hpp"
#include <iostream>
#include <stdexcept>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static constexpr std::int64_t minute = 60000;

static void hours() {
    c::LanternDef d;
    d.opens = {{1, 21 * 60}, {5, 21 * 60}}; d.open_ms = 50 * minute;
    const auto open = 21 * 60 * minute, close = open + 50 * minute;
    check(a::lantern_closes(d, 1, open) == close && a::lantern_closes(d, 5, close - 1) == close, "thứ Hai, thứ Sáu");
    check(!a::lantern_closes(d, 1, open - 1) && !a::lantern_closes(d, 5, close), "ngoài giờ");
    check(!a::lantern_closes(d, 2, open) && !a::lantern_closes(d, 7, open), "ngày khác");
}
static void words() {
    check(a::lantern_count("ĐOÁN HOA ĐĂNG<br>- Tổng số câu hỏi đã tham gia: <color=green>3/30</color><br>Câu hỏi lượt này: 1/2 là mấy?") == std::pair(3, 30), "đọc số câu");
    check(!a::lantern_count("") && !a::lantern_count("Mời bằng hữu chọn 1/2") && !a::lantern_count("Tổng số câu hỏi đã tham gia: không rõ"), "không phải câu hỏi");
}
static void answer() {   // hai câu trùng lời, khác đáp án: có thật trong KnowledgeChallenge.xml
    const std::vector<c::LanternQuestion> q{{"Vĩnh Lạc Trấn thông sang môn phái nào?", "Võ Đang", {"Minh giáo", "Đoàn Thị", "Đường Môn"}},
                                            {"Vĩnh Lạc Trấn thông sang môn phái nào?", "Thiếu Lâm", {"Minh giáo", "Đoàn Thị", "Đường Môn"}},
                                            {"Có bao nhiêu phái dùng Đao?", "5", {"4", "6", "7"}}};
    const std::string head = "ĐOÁN HOA ĐĂNG<br>Câu hỏi lượt này:<br>", town = head + "Vĩnh Lạc Trấn thông sang môn phái nào?<br>";
    check(a::lantern_answer(q, town, {{-4, "Đường Môn"}, {-3, "Võ Đang"}, {-2, "Minh giáo"}, {-1, "Đoàn Thị"}}) == -3, "theo chữ, không theo mã");
    check(a::lantern_answer(q, town, {{-4, "Đường Môn"}, {-3, "Đoàn Thị"}, {-2, "Minh giáo"}, {-1, "Thiếu Lâm"}}) == -1, "câu trùng lời: theo các đáp án");
    check(a::lantern_answer(q, head + "Có bao nhiêu phái dùng Đao?", {{-1, "4"}, {-2, "5"}, {-3, "6"}, {-4, "7"}}) == -2, "câu khác");
    check(!a::lantern_answer(q, head + "Câu mới?", {{-1, "4"}, {-2, "5"}, {-3, "6"}, {-4, "7"}}) && !a::lantern_answer(q, town, {}) && !a::lantern_answer({}, town, {{-1, "Võ Đang"}}), "không nhận ra câu");
}
static void pick() {
    const std::set<std::int64_t> four{-4, -3, -2, -1};
    std::set<std::int64_t> got;
    for (std::uint64_t i = 0; i < 4; ++i) got.insert(*a::lantern_pick(four, i));
    check(got == four && a::lantern_pick(four, 5) == a::lantern_pick(four, 1), "chọn được mọi đáp án như nhau");
    check(!a::lantern_pick({}, 7), "không có đáp án");
}
static void search() {
    const std::vector<c::Point> spots{{0, 0}, {1000, 0}, {5000, 0}};
    check(a::lantern_next(spots, {900, 0}, {}) == 1u && a::lantern_next(spots, {900, 0}, {1}) == 0u && a::lantern_next(spots, {900, 0}, {0, 1}) == 2u, "gần nhất chưa ghé");
    check(!a::lantern_next(spots, {0, 0}, {0, 1, 2}) && !a::lantern_next({}, {0, 0}, {}), "ghé hết");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"hours", &hours}, {"words", &words}, {"answer", &answer}, {"pick", &pick}, {"search", &search}})
        try { run(); std::cout << "lantern-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cout << "lantern-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "lantern-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad != 0;
}
