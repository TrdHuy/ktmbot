// Tiêu chí xong của contract Tần Lăng (KiemTheMobile#397, AGENTS.md mục cùng tên). Số chép từ EmperorTomb.xml và Activity.xml ngày 01/01/2027: dữ liệu
// test, không phải số bot dùng lúc chạy.
#include "../contract/emperor_tomb.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static constexpr std::int64_t kMinute = 60000, kHour = 60 * kMinute, kDay = 24 * kHour;

static c::EmperorTombDef server() {
    c::EmperorTombDef d;
    d.min_level = 100; d.duration_ms = 7200000; d.monster_level = 115; d.map = 1536; d.enter = {3991, 6362};
    d.opens_at = 18 * 60; d.open_ms = 22 * kHour;
    d.pearl = 796;
    c::EmperorTombStage one, two, three;
    one.map = 1536; one.respawn_ms = 40000;
    one.foes = {{2270, {6240, 5275}, 845440, 225, false}, {2427, {6569, 5274}, 845440, 225, false}, {2427, {6163, 3973}, 845440, 225, false},
                {2429, {5403, 2796}, 22222000, 3100, true}};
    one.gates = {{{9792, 524}, 1537, {4887, 6763}}};
    two.map = 1537; two.pearls = 1; three.map = 1538; three.pearls = 2;
    d.stages = {one, two, three};
    return d;
}
static void cycle() {
    const auto d = server();
    const auto at = [&](std::int64_t day, std::int64_t in) { return a::emperor_tomb_cycle(d, day * kDay + in); };
    check(at(9, 18 * kHour) && at(9, 18 * kHour)->from == 9 * kDay + 18 * kHour && at(9, 18 * kHour)->left_ms == 22 * kHour, "vừa mở");
    check(!at(9, 18 * kHour - 1) && !at(9, 16 * kHour) && !at(9, 17 * kHour), "16:00 tới 18:00 là đóng");
    const auto night = at(10, 2 * kHour);
    check(night && night->from == 9 * kDay + 18 * kHour && night->left_ms == 14 * kHour, "qua nửa đêm vẫn là chu kỳ cũ");
    check(at(10, 16 * kHour - 1)->left_ms == 1, "sát giờ đóng");
    auto day = d;
    day.opens_at = 8 * 60; day.open_ms = 2 * kHour;
    check(a::emperor_tomb_cycle(day, 5 * kDay + 9 * kHour)->left_ms == 1 * kHour && !a::emperor_tomb_cycle(day, 5 * kDay + 10 * kHour), "đọc số của server, không viết cứng");
}
static void left() {
    const auto d = server();
    check(a::emperor_tomb_left(d, 0, 0) == 7200000 && a::emperor_tomb_left(d, 0, 7000000) == 200000 && a::emperor_tomb_left(d, 0, 9000000) == 0, "hết thời gian server cho");
    check(a::emperor_tomb_left(d, 30, 0) == 1800000 && a::emperor_tomb_left(d, 30, 1700000) == 100000 && a::emperor_tomb_left(d, 30, 1800001) == 0, "người vận hành cho ít hơn");
    check(a::emperor_tomb_left(d, 600, 0) == 7200000, "không bao giờ hơn server");
}
static void seconds() {
    check(a::emperor_tomb_seconds("TIME|7200") == 7200u && a::emperor_tomb_seconds("TIME|0") == 0u, "bảng của server");
    for (const char* bad : {"", "TIME|", "TIME|-5", "TIME|12x", "7200", "Đã kết thúc!"}) check(!a::emperor_tomb_seconds(bad), bad);
}
static void fit() {
    const auto d = server();   // 845440 + 225 * 115 = 871315
    check(a::emperor_tomb_fit(d, d.stages[0], 7261, 120000) && !a::emperor_tomb_fit(d, d.stages[0], 7260, 120000), "tính cả phần máu theo cấp, không tính trùm");
    check(!a::emperor_tomb_fit(d, d.stages[0], 0, 120000) && !a::emperor_tomb_fit(d, {}, 9999999, 120000), "chưa đo, không có quái: không đi");
}
static void spots() {
    const auto d = server().stages[0];
    check(a::emperor_tomb_spots(d, 2427, {}).size() == 2 && a::emperor_tomb_spots(d, 2270, {}).size() == 1, "theo mã quái");
    check(a::emperor_tomb_spots(d, 2429, {}).empty(), "trùm không bao giờ là chỗ đánh");
    const auto clear = a::emperor_tomb_spots(d, 2427, {{{5403, 2796}, 1500, 0}});
    check(clear.size() == 1 && clear[0].at.x == 6569, "bỏ chỗ trong vòng của trùm");
}
static void pearls() {
    const auto d = server();
    constexpr std::int64_t van = 10000;
    const auto need = [&](int stage, std::int64_t wealth) { return a::emperor_tomb_pearls(d.stages[std::size_t(stage)], wealth); };
    check(need(1, 0) == 1 && need(1, 24000 * van - 1) == 1 && need(2, 0) == 2, "tài phú thấp: đúng số trong file");
    check(need(1, 24000 * van) == 2 && need(1, 60000 * van) == 3 && need(1, 120000 * van) == 5 && need(1, 300000 * van) == 9, "nhân theo bậc tài phú");
    check(need(2, 300000 * van) == 18 && need(0, 300000 * van) == 0, "tầng ba gấp đôi, tầng một không tốn");
}
static void fast() {
    const auto d = server().stages[0];
    check(a::emperor_tomb_pack(d, 600) == 2 && a::emperor_tomb_pack(d, 100) == 1 && a::emperor_tomb_pack({}, 600) == 0, "nhóm đông nhất, không tính trùm");
    std::vector<std::uint64_t> kills;
    for (std::uint64_t at = 1000; at <= 121000; at += 20000) kills.push_back(at);   // 2 con mỗi lượt 40 giây
    check(a::emperor_tomb_fast(2, 40000, 1000, 121000, kills), "giữ nhịp 2 con mỗi lượt qua 3 lượt");
    check(!a::emperor_tomb_fast(2, 40000, 1001, 121000, kills), "chưa đánh đủ 3 lượt thì chưa tin");
    check(!a::emperor_tomb_fast(3, 40000, 1000, 121000, kills), "nhóm đông hơn thì nhịp đó chưa đủ");
    check(!a::emperor_tomb_fast(2, 40000, 1000, 151000, kills), "nghỉ tay thì nhịp tụt");
    check(!a::emperor_tomb_fast(0, 40000, 0, 999999, kills) && !a::emperor_tomb_fast(2, 0, 0, 999999, kills), "thiếu dữ liệu: không");
}
static void stay() {
    const a::TombClimb go{true, true, 1, 1, 400000, 100000};
    check(a::emperor_tomb_stay(go).empty(), "đủ cả: lên");
    const auto no = [&](auto change, const std::string& word) {
        auto x = go; change(x);
        const auto why = a::emperor_tomb_stay(x);
        check(why.find(word) != std::string::npos, word + ": " + why);
    };
    no([](auto& x) { x.fast = false; }, "chưa dọn nhanh");
    no([](auto& x) { x.fit = false; }, "quá sức");
    no([](auto& x) { x.pearls_have = 0; }, "có 0, cần 1");
    no([](auto& x) { x.left_ms = 399999; }, "đủ giờ");
    no([](auto& x) { x.road_ms.reset(); }, "đường");
    auto paid = go;
    paid.pearls_need = paid.pearls_have = 0;
    check(a::emperor_tomb_stay(paid).empty(), "đã trả trong ngày thì không cần châu");
}
// Map 2000 x 2000: tường dọc ở x 1000, hở hai chỗ: y dưới 200 và y trên 1800.
static c::MapInfo ground() {
    c::MapInfo m;
    m.id = 1; m.width = m.height = 2000; m.cols = m.rows = 100;
    m.walkable.assign(10000, 1);
    for (int y = 10; y < 90; ++y) m.walkable[50 * 100 + std::size_t(y)] = 0;
    return m;
}
static bool through(const a::TombRoad& road, c::Point from, c::SpawnArea ring) {
    for (const auto to : road.points) {
        for (int i = 0; i <= 100; ++i)
            if (std::hypot(from.x + (to.x - from.x) * i / 100.0 - ring.at.x, from.y + (to.y - from.y) * i / 100.0 - ring.at.y) < ring.radius - 20) return true;
        from = to;
    }
    return false;
}
static void roads() {
    const auto m = ground();
    const c::Point west{500, 500}, east{1500, 500};
    const c::SpawnArea north{{1000, 100}, 300, 0}, south{{1000, 1900}, 300, 0};
    const auto near = a::emperor_tomb_road(m, west, east, {}, {});
    check(near && near->length > 1100 && near->length < 1500 && near->points.back().x == 1500 && near->points.back().y == 500, "đường ngắn nhất, qua khe gần");
    const auto around = a::emperor_tomb_road(m, west, east, {north}, {});
    check(around && around->length > 2500 && !through(*around, west, north), "trùm đứng ở khe gần: đi khe xa");
    const auto careful = a::emperor_tomb_road(m, west, east, {}, {north});
    check(careful && !through(*careful, west, north), "chỗ trùm có thể ra: đi vòng khi có đường vòng");
    const auto forced = a::emperor_tomb_road(m, west, east, {south}, {north});
    check(forced && through(*forced, west, north) && !through(*forced, west, south), "hết đường vòng thì qua chỗ trùm có thể ra, không qua trùm");
    check(!a::emperor_tomb_road(m, west, east, {north, south}, {}), "trùm chặn cả hai khe: không có đường");
    check(a::emperor_tomb_road(m, west, {1010, 500}, {}, {}).has_value() && !a::emperor_tomb_road(m, west, {5000, 500}, {}, {}), "cổng ở ô bị chặn: đứng cạnh; ngoài map: không");
    const c::SpawnArea boss{{600, 500}, 400, 0};
    const auto flee = a::emperor_tomb_refuge(m, west, {boss});
    check(flee && !flee->points.empty() && std::hypot(flee->points.back().x - 600, flee->points.back().y - 500) >= 400 && flee->length < 500, "chạy ra khỏi vòng theo đường ngắn");
    check(!a::emperor_tomb_refuge(m, west, {{{600, 500}, 5000, 0}}), "không có chỗ nào ngoài vòng");
    const std::vector<c::SpawnArea> spots{{{300, 900}, 0, 1}, {{1010, 900}, 0, 1}, {{1700, 900}, 0, 1}};
    check(a::emperor_tomb_field(m, west, spots, {}).size() == 3, "không có trùm: tới được hết, kể cả quái ở ô bị chặn");
    const auto mine = a::emperor_tomb_field(m, west, spots, {north, south});
    check(mine.size() == 2 && mine.back().at.x == 1010, "bãi của mình: chỗ không phải đi qua trùm");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"cycle", &cycle}, {"left", &left}, {"seconds", &seconds}, {"fit", &fit}, {"spots", &spots}, {"pearls", &pearls}, {"fast", &fast}, {"stay", &stay}, {"roads", &roads}})
        try { run(); std::cout << "emperor-tomb-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cout << "emperor-tomb-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "emperor-tomb-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad != 0;
}
