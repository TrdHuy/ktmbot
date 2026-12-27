// Tiêu chí xong của contract luyện nghề, chế đồ Nghĩa Quân (KiemTheMobile#331, AGENTS.md mục cùng tên). Build khi bật KTMBOT_CRAFT_CRITERIA; PR cài
// đặt bỏ cờ. Mã, cấp, điểm, kinh nghiệm của rương lấy từ LifeSkill.xml thật; nguyên liệu gộp lại một loại mỗi bậc cho gọn. Đây là dữ liệu test, không phải danh sách bot dùng.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
using namespace fake;
namespace e = ktmbot::gameplay::economy;

struct Craft final : c::GameData {
    std::string sha = std::string(64, 'c');
    std::vector<c::Gate> none;
    std::map<int, c::ItemDef> list;
    std::vector<c::RecipeDef> recipe_list;
    std::vector<c::LifeSkillDef> skill_list;
    std::map<int, c::QuestDef> quests;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int) const override { return nullptr; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return none; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int id) const override { auto it = quests.find(id); return it == quests.end() ? nullptr : &it->second; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<int> quests_of_kind(int kind) const override { std::vector<int> out; for (auto& [id, q] : quests) if (q.kind == kind) out.push_back(id); return out; }
    const c::ItemDef* item(int id) const override { auto it = list.find(id); return it == list.end() ? nullptr : &it->second; }
    std::vector<c::ItemDef> items() const override { std::vector<c::ItemDef> out; for (auto& [id, i] : list) out.push_back(i); return out; }
    std::vector<c::RecipeDef> recipes() const override { return recipe_list; }
    std::vector<c::LifeSkillDef> life_skills() const override { return skill_list; }
};

// Nghề 6 (Vũ khí) và 7 (Phòng cụ), hai bậc rương mỗi nghề, một nguyên liệu gia công mỗi bậc (nghề 1).
static Craft world() {
    Craft d;
    auto item = [&](int id, int stack, c::ItemOpens opens = {}) { c::ItemDef i; i.id = id; i.genre = 18; i.stack = stack; i.price = 1; i.opens = opens; d.list[id] = i; };
    for (int id : {265, 266, 275, 276}) item(id, 10);
    item(301, 1, {265, 10}); item(302, 1, {266, 10}); item(311, 1, {275, 10}); item(312, 1, {276, 10});
    for (int id : {2204, 2205, 2214, 2215}) item(id, 100);
    auto recipe = [&](int id, int skill, int level, int cost, int exp, c::ItemCount in, int out) {
        c::RecipeDef r; r.id = id; r.skill = skill; r.skill_level = level; r.cost = cost; r.exp = exp; r.materials = {in}; r.products = {{out, 100, 1}}; d.recipe_list.push_back(r);
    };
    recipe(11, 1, 1, 5, 100, {2204, 1}, 2214); recipe(12, 1, 10, 15, 300, {2205, 1}, 2215);
    recipe(1296, 6, 1, 5, 100, {2214, 1}, 301); recipe(1297, 6, 10, 15, 300, {2215, 1}, 302);
    recipe(1306, 7, 1, 5, 100, {2214, 1}, 311); recipe(1307, 7, 10, 15, 300, {2215, 1}, 312);
    for (auto [id, gene] : {std::pair{1, 1}, {6, 0}, {7, 0}}) { c::LifeSkillDef s; s.id = id; s.gene = gene; s.max_level = 120; d.skill_list.push_back(s); }
    auto quest = [&](int id, int level, int need) {
        c::QuestDef q; q.id = id; q.kind = int(c::QuestKind::army); q.min_level = level; q.max_level = 150; q.target = c::QuestTarget::crafting; q.target_items = {{need, 2}}; d.quests[id] = q;
    };
    quest(7378, 20, 265); quest(7379, 30, 266); quest(7382, 20, 275); quest(7383, 30, 276);
    return d;
}

static void plan() {
    const auto d = world();
    auto p = e::plan_craft(d, 265, 2, {{6, 1}}, {{2214, 5}}, true);
    check(p.feasible && p.steps.size() == 2 && p.steps[0].recipe == 1296 && p.steps[0].times == 1 && p.steps[1].open == 301 && p.steps[1].times == 1 && p.steps[1].recipe == 0,
          "265 không có công thức: chế rương 301 rồi mở");
    check(p.make == 5 && p.gather == 0, "nguyên liệu có sẵn: chỉ tốn 5 hoạt lực");
    p = e::plan_craft(d, 265, 2, {}, {{301, 1}}, true);
    check(p.feasible && p.steps.size() == 1 && p.steps[0].open == 301 && p.make == 0, "có rương trong túi thì chỉ mở");
    p = e::plan_craft(d, 265, 12, {}, {{301, 1}, {2214, 1}}, true);
    check(p.feasible && p.steps.size() == 2 && p.steps[1].times == 2, "12 món cần hai rương: một trong túi, một chế");
    p = e::plan_craft(d, 265, 2, {}, {{265, 2}}, true); check(p.feasible && p.steps.empty(), "đủ món thì không làm gì");
    p = e::plan_craft(d, 265, 2, {}, {}, true);
    check(!p.feasible && p.missing.size() == 1 && p.missing[0].item == 2204 && p.gather == 5 && p.make == 5, "thiếu nguyên liệu thô vẫn biết tổng điểm: 5 tinh lực, 5 hoạt lực");
    p = e::plan_craft(d, 266, 2, {{6, 7}}, {{2215, 5}}, true);
    check(!p.feasible && p.missing.empty() && p.need_skill == 6 && p.need_level == 10, "thiếu cấp nghề thì nói nghề nào, cấp mấy");
}

static void trade() {
    auto d = world();
    auto p = e::plan_craft(d, 266, 2, {{1, 9}, {6, 10}}, {}, true);
    check(!p.feasible && p.need_skill == 1 && p.need_level == 10 && p.missing.size() == 1 && p.missing[0].item == 2215, "nghề gia công thấp, nguyên liệu không bán: báo nghề gia công");
}

static void wanted() {
    const auto d = world();
    auto w = e::army_crafts(d, 20); check(w.size() == 2 && w[0].item == 265 && w[0].count == 2 && w[1].item == 275, "cấp 20: hai món bậc 1");
    check(e::army_crafts(d, 55).size() == 4 && e::army_crafts(d, 19).empty(), "theo khoảng cấp của nhiệm vụ");
}

static void spare() {
    const auto d = world(); const auto want = e::army_crafts(d, 55);
    auto next = [&](e::CraftStock s) { auto g = e::spare_craft(d, want, s); return g ? std::pair{g->item, g->count} : std::pair{0, 0}; };
    check(next({5, 5, {}, {}}) == std::pair{265, 2}, "chế sẵn món rẻ nhất, bằng nhau thì mã nhỏ");
    check(next({5, 5, {}, {{265, 2}}}) == std::pair{275, 2}, "có 265 rồi thì tới 275");
    check(next({4, 100, {}, {{265, 2}}}) == std::pair{0, 0}, "thiếu tinh lực: để dành, không luyện");
    check(next({100, 100, {}, {{265, 10}, {275, 10}}}) == std::pair{301, 1}, "đủ món bậc 1: luyện nghề 6 trước");
    check(next({100, 100, {{6, 9}, {7, 8}}, {{265, 10}, {275, 10}, {311, 3}}}) == std::pair{311, 4}, "nghề thấp hơn đi trước, làm thêm một rương");
    check(next({4, 4, {}, {{265, 10}, {275, 10}}}) == std::pair{0, 0}, "không đủ điểm thì chờ");
    check(next({500, 500, {{1, 10}, {6, 10}, {7, 4}}, {{265, 10}, {275, 10}}}) == std::pair{266, 2}, "vừa mở bậc 2: chế sẵn trước khi luyện tiếp");
    check(next({500, 500, {{1, 9}, {6, 10}, {7, 10}}, {{265, 10}, {275, 10}}}) == std::pair{301, 1}, "thiếu cấp gia công: luyện tiếp bằng rương bậc dưới, không kẹt");
    check(next({500, 500, {{1, 10}, {6, 10}, {7, 10}}, {{265, 2}, {266, 2}, {275, 2}, {276, 2}}}) == std::pair{0, 0}, "đủ cấp, đủ món: giữ điểm");
    check(next({500, 500, {{1, 10}, {6, 10}, {7, 10}}, {{265, 2}, {266, 1}, {275, 2}, {276, 2}}}) == std::pair{266, 2}, "vừa nộp xong thì bù");
}

static void surplus() {
    const auto d = world(); const auto want = e::army_crafts(d, 55);
    auto s = e::surplus_boxes(d, want, {{265, 2}, {301, 4}, {311, 3}, {2214, 9}});
    check(s.size() == 2 && s[0].item == 301 && s[0].count == 4 && s[1].item == 311 && s[1].count == 2, "đủ 265 thì bán hết rương 301; chưa có 275 thì giữ một rương 311; không bán nguyên liệu");
    check(e::surplus_boxes(d, want, {{275, 1}, {311, 1}}).empty(), "một rương cuối thì giữ");
}

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"plan", &plan}, {"trade", &trade}, {"wanted", &wanted}, {"spare", &spare}, {"surplus", &surplus}})
        try { run(); std::cout << "craft-criteria " << name << "=PASS\n"; }
        catch (const std::exception& x) { ++bad; std::cerr << "craft-criteria " << name << "=FAIL " << x.what() << "\n"; }
    std::cout << "craft-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
