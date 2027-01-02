// Tiêu chí xong của contract Thiên Võ Đường (KiemTheMobile#517, AGENTS.md mục cùng tên). Mã phái, map, quái là dữ liệu test.
#include "../contract/dojo.hpp"
#include <iostream>
#include <stdexcept>

namespace c = ktmbot::contracts;
namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
using J = a::DojoJob;
using K = c::DojoStepKind;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static c::DojoStep step(K kind, std::vector<c::DojoFoe> foes = {}) {
    c::DojoStep s;
    s.kind = kind; s.map = 7; s.foes = std::move(foes);
    return s;
}
static c::DojoDef def() {
    c::DojoDef d;
    d.boss = 90; d.calls = {{91, {1, 1}}, {91, {2, 2}}};
    d.stages = {{1, {step(K::choose)}},
                {2, {step(K::kill, {{10, {1, 0}}, {10, {2, 0}}, {10, {3, 0}}}), step(K::kill, {{20, {4, 0}}, {20, {5, 0}}, {21, {6, 0}}})}},
                {3, {step(K::go), step(K::rescue, {{30, {1, 0}}, {30, {2, 0}}}), step(K::reach)}},
                {4, {step(K::kill, {{90, {9, 9}}})}},
                {5, {step(K::join)}}};
    d.kits = {{1, 1, {}}, {1, 2, {}}, {5, 1, {}}, {6, 9, {}}, {8, 1, {}}};
    return d;
}
static c::DojoState at(int stage, int done, int total, c::DojoNext next = c::DojoNext::none) {
    c::DojoState s;
    s.stage = stage; s.done = done; s.total = total; s.next = next;
    return s;
}
static void request() {
    check(a::dojo_request(a::DojoAction::go) == "2:0:0" && a::dojo_request(a::DojoAction::refresh) == "0:0:0", "không kèm phái");
    check(a::dojo_request(a::DojoAction::choose, 9, 2) == "1:9:2" && a::dojo_request(a::DojoAction::join, 9, 2) == "3:9:2", "kèm phái, nhánh");
}
static void kits() {
    std::vector<c::FactionDef> f(4);
    f[0].id = 1; f[0].sex_limit = 0; f[1].id = 5; f[1].sex_limit = 1; f[2].id = 6; f[3].id = 7;
    for (auto& x : f) { x.routes.resize(2); x.routes[0].id = 1; x.routes[1].id = 2; }
    using V = std::vector<g::FactionPick>;
    check(a::dojo_kits(def(), f, 0) == V{{1, 1}, {1, 2}}, "nam: bỏ phái nữ, nhánh lạ, phái lạ");
    check(a::dojo_kits(def(), f, 1) == V{{5, 1}}, "nữ: bỏ phái nam");
}
static void task() {
    const auto d = def();
    const auto is = [&](const c::DojoState& s, J job, int step_no, int done) {
        const auto t = a::dojo_task(d, s);
        return t.job == job && t.done == done && t.step == (step_no < 0 ? nullptr : &d.stages[std::size_t(s.stage - 1)].steps[std::size_t(step_no)]);
    };
    check(is(at(0, 0, 0), J::wait, -1, 0), "đã bái sư");
    check(is(at(1, 0, 0, c::DojoNext::choose), J::choose, -1, 0) && is(at(5, 0, 0, c::DojoNext::join), J::join, -1, 0), "theo next");
    check(is(at(2, 0, 6), J::kill, 0, 0) && is(at(2, 2, 6), J::kill, 0, 2), "bước một");
    check(is(at(2, 3, 6), J::kill, 1, 0) && is(at(2, 5, 6), J::kill, 1, 2), "bước hai, đếm lại từ đầu bước");
    check(is(at(2, 6, 6), J::wait, -1, 0), "đủ thì chờ chặng sau");
    check(is(at(3, 1, 3, c::DojoNext::go), J::go, -1, 0), "vào lại game giữa chặng: đi trước đã");
    check(is(at(3, 0, 3), J::kill, 1, 0) && is(at(3, 2, 3), J::reach, 2, 0), "đã tới nơi: cứu người, rồi tới chỗ hẹn");
    check(is(at(2, 0, 7), J::unknown, -1, 0) && is(at(9, 0, 0), J::unknown, -1, 0), "Dojo.xml của bot khác của server");
}
static void prey() {
    const auto d = def();
    const auto& two = d.stages[1].steps[1];
    auto p = a::dojo_prey(d, two, 0, {});
    check(p && p->monster == 20 && p->kills == 2 && p->areas.size() == 2 && p->areas[0].at.x == 4 && p->areas[0].radius == 0, "mã đầu, đủ chỗ đứng");
    p = a::dojo_prey(d, two, 1, {20, 21});
    check(p && p->monster == 20 && p->kills == 1 && p->areas.size() == 1 && p->areas[0].at.x == 5, "bỏ con đã hạ");
    p = a::dojo_prey(d, two, 0, {21, 77});
    check(p && p->monster == 21 && p->kills == 1, "chỉ thấy cung thủ thì đánh cung thủ");
    p = a::dojo_prey(d, two, 2, {20});
    check(p && p->monster == 20 && p->kills == 1 && p->areas.size() == 2, "chiêu lan hạ lệch thứ tự: con còn đứng đó vẫn phải hạ");
    check(!a::dojo_prey(d, two, 3, {}), "hết");
    const auto& boss = d.stages[3].steps[0];
    p = a::dojo_prey(d, boss, 0, {90});
    check(p && p->monster == 90 && p->kills == 1, "trùm");
    p = a::dojo_prey(d, boss, 0, {90, 91});
    check(p && p->monster == 91 && p->kills == 2 && p->areas.size() == 2, "lâu la trước trùm");
    p = a::dojo_prey(d, two, 0, {91});
    check(p && p->monster == 20, "bước không có trùm thì bỏ qua lâu la");
}
// Cửa chung "đã vào phái chưa" của CoreStateView.
static void gate() {
    struct Role { [[nodiscard]] std::int64_t number(int tag) const { return tag == 4 ? 6 : 0; } };
    struct World { struct { Role role; } character; } world;
    c::ObservedStateView<World> view;
    check(view.joined_faction() == 0 && !view.trying(), "chưa có trạng thái");
    view.server_state = &world;
    check(view.joined_faction() == 6, "không có gói 50155: như cũ");
    auto s = at(3, 0, 3);
    view.dojo = &s;
    check(view.trying() && view.joined_faction() == 0, "đang thử thì chưa vào phái");
    s.stage = 0;
    check(!view.trying() && view.joined_faction() == 6, "đã bái sư");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"request", &request}, {"kits", &kits}, {"task", &task}, {"prey", &prey}, {"gate", &gate}})
        try { run(); std::cout << "dojo-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "dojo-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "dojo-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
