// Tiêu chí xong của contract "luôn ở trong game" cho Hunter (owner chốt 24/12/2026). Chỉ build khi bật
// -DKTMBOT_IN_GAME_CRITERIA=ON; PR cài đặt bỏ cờ cho test này. Fixture chép từ mana_criteria_test.cpp (Minh Giáo cầm
// chùy, quái 2204 ở map 38).
//
// Server trả 0 (None) hoặc 7 (No_Target_Found) cho đòn: trước đây Hunter trả TickResult::reload (bot vào lại game).
// Client chỉ báo lỗi và đổi mục tiêu (KTTCPSkilManager.cs:160-225, ChangeAutoFightTarget). Hunter bỏ mục tiêu đó,
// đánh tiếp ở nhịp sau, không dừng săn và không bao giờ xin đăng nhập lại.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
using namespace t;
namespace g = ktmbot::gameplay;
namespace k = ktmbot::gameplay::combat;

static c::SkillDef attack(int id, int require, int weapon, int range, std::vector<int> cost) {
    c::SkillDef s; s.id = id; s.type = 1; s.damage = true; s.target_enemy = true; s.require_level = require;
    s.weapon_limit = weapon; s.range = range; s.max_level = 20; s.cost_type = 1; s.cost = std::move(cost);
    return s;
}
static std::vector<int> cost194() {
    std::vector<int> v{2, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    while (v.size() < 50) v.push_back(20);
    return v;
}
// Minh Giáo nhánh chùy như hunter_test.cpp: 194 cần chùy, đòn thường 1 (tay không) và 6 (chùy) không tốn gì
// (Properties="normalattack" không có skill_cost_v).
static std::shared_ptr<Data> minh() {
    auto d = std::make_shared<Data>(); d->add_map(38, 10);
    d->monsters.push_back({38, 2204, 12, "Quái", true, {{{300, 300}, 100, 5}}});
    d->attack = c::AttackSkill{1, 140, 0};
    d->skill_list = {{1, attack(1, 0, 11, 140, {})}, {6, attack(6, 0, 16, 140, {})}, {194, attack(194, 10, 16, 80, cost194())}};
    c::FactionRoute mace; mace.id = 1; mace.skills = {194};
    c::FactionDef f; f.id = 11; f.routes = {mace}; d->faction_list = {f};
    c::ItemDef mace_item; mace_item.id = 3727; mace_item.genre = 1; mace_item.category = 16; d->item_list[3727] = mace_item;
    return d;
}
struct Fight {
    MockMover m; World w; std::unique_ptr<g::Hunter> h;
    explicit Fight(I mana) {
        auto schema = s::build_schema({{"c2_g_use_skill", "int int int int int", {}}, {"g2_c_use_skill_result", "int int int", {}},
                                       {"skill_result", "int int int int int", {}}});
        check(bool(schema), "schema thử"); w.schema = *schema;
        h = g::combat::make_hunter(minh(), {m});
        h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000})"));
        w.bind(38, 300, 300, {}, 12, 11);
        auto& role = w.receiver.world.character.role;
        s::List rows; for (int id : {1, 6, 194}) rows.push_back(s::Value{s::Object{{2, {I(id)}}, {3, {I(1)}}}});
        std::erase_if(role.fields, [](const auto& f) { return f.first == 28; }); role.fields.emplace_back(28, s::Value{std::move(rows)});
        role.set(18, mana);
        std::vector<s::Object> bag{{{1, {I(9001)}}, {2, {I(3727)}}, {3, {I(3)}}, {4, {I(0)}}, {7, {I(0)}}, {9, {I(1)}}, {10, {I(1)}}, {11, {I(0)}}}};
        check(w.receiver.world.goods.storage.replace(0, std::move(bag)), "túi đồ thử (cầm chùy)");
        w.receiver.world.population.monsters[101] = std::make_shared<ktmcore::state::Entity>(s::Object{
            {1, {I(101)}}, {6, {I(360)}}, {7, {I(300)}}, {9, {I(320)}}, {11, {I(2204)}}, {12, {I(2)}}});
        check(h->hunt({38, 2204, 5, 0, 0, "184"}), "nhận mục tiêu săn quái 2204");
    }
    void mana(I value) { w.receiver.world.character.role.set(18, value); }
    // Kỹ năng của gói đánh (45009) kế tiếp; 0 nếu không gửi gói nào.
    I cast() {
        const auto before = w.frames.size();
        for (int i = 0; i < 12 && w.frames.size() == before; ++i) w.tick(*h);
        if (w.frames.size() == before || w.frames.back().command != 45009) return 0;
        auto row = s::decode_message(w.schema, "c2_g_use_skill", w.frames.back().body, {1});
        check(bool(row), "gói đánh giải mã được");
        for (const auto& [tag, value] : *row) if (tag == 1) return std::get<I>(value.data);
        return 0;
    }
    void hit() {
        w.message(*h, 45009, "g2_c_use_skill_result", {{1, {I(19)}}});
        w.message(*h, 45014, "skill_result", {{1, {I(17)}}, {2, {I(101)}}, {3, {I(4)}}, {4, {I(48)}}, {5, {I(272)}}});
        w.tick(*h, 10);
    }
};

int main() try {
    for (I code : {I(7), I(0)}) {
        Fight f(100);
        check(f.cast() == 194, "gửi đòn");
        f.w.message(*f.h, 45009, "g2_c_use_skill_result", {{1, {code}}});
        const auto r = f.w.tick(*f.h, 10);
        check(r == c::TickResult::working || r == c::TickResult::idle, "ack " + std::to_string(code) + ": không dừng săn");
        f.w.now += 5000;
        check(f.cast() != 0, "ack " + std::to_string(code) + ": nhịp sau đánh tiếp");
        check(f.h->status().reason.find("reload") == std::string::npos, "không có lý do vào lại game");
    }
    std::cout << "combat-in-game-criteria=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << "\n";
    return 1;
}
