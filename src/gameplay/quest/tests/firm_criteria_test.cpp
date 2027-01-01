// Tiêu chí xong của contract Thương Hội (KiemTheMobile#388, AGENTS.md mục cùng tên): hàm thuần. Số ở đây chỉ là dữ liệu test.
#include "../contract/firm.hpp"
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
namespace q = ktmbot::gameplay::quest;
struct Data final : c::GameData {
    std::string sha = "test";
    std::optional<c::FirmDef> def;
    std::map<int, c::QuestDef> list;
    std::vector<c::GrowPointDef> plants;
    std::vector<c::MonsterSpawn> foes;
    std::map<int, c::ItemDef> items;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int) const override { return nullptr; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { static const std::vector<c::Gate> none; return none; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int id) const override { const auto it = list.find(id); return it == list.end() ? nullptr : &it->second; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<int> quests_of_kind(int kind) const override { std::vector<int> out; for (const auto& [id, q] : list) if (q.kind == kind) out.push_back(id); return out; }
    std::optional<c::FirmDef> firm() const override { return def; }
    std::vector<c::GrowPointDef> grow_points(int code) const override { std::vector<c::GrowPointDef> out; for (const auto& p : plants) if (p.code == code) out.push_back(p); return out; }
    std::vector<c::MonsterSpawn> map_spawns(int map) const override { std::vector<c::MonsterSpawn> out; for (const auto& s : foes) if (s.map == map) out.push_back(s); return out; }
    std::optional<int> seek_range(int) const override { return 600; }
    const c::ItemDef* item(int id) const override { const auto it = items.find(id); return it == items.end() ? nullptr : &it->second; }
};

int main() {
    try {
        // Chữ của NPC, có thẻ màu.
        const auto menu = q::firm_menu("<color=#fff>Tuần này bạn đã hoàn thành :9/40\nSố lượt còn lại :27</color>\n\nNhiệm Vụ :Nộp đồ");
        check(menu.done == 9 && menu.left == 27, "đọc số đã làm, số lượt còn lại");
        const auto info = q::firm_menu("Chủ thương hội : Giúp Thương Hội hoàn thành 40 nhiệm vụ");
        check(!info.done && !info.left, "bảng thông tin không có số lượt");

        // Con canh.
        using G = q::FirmGather;
        const std::vector<q::FirmGuard> two{{800000, 78000}, {800000, 78000}};
        check(q::firm_gather({}, 10000, 0, 120000) == G::go, "không có con canh: hái");
        check(q::firm_gather(two, 10000, 0, 120000) == G::measure, "chưa đo: đánh thử một con");
        check(q::firm_gather(two, 10000, 5000, 120000) == G::cancel, "160 giây một con, quá hunt_max_kill_ms");
        check(q::firm_gather(two, 10000, 10000, 120000) == G::cancel, "sau con đầu còn 80 giây hạ con kia rồi 10 giây hái: con đầu đã mọc lại");
        check(q::firm_gather(two, 10000, 40000, 120000) == G::go, "con đầu chết rồi còn 20 giây hạ con kia, 10 giây hái: kịp");
        check(q::firm_gather({{800000, 0}, {800000, 0}}, 10000, 10000, 120000) == G::go, "không biết lúc mọc lại thì không xét");

        // Điểm bị canh nặng nhất; quái thường và con đứng xa không tính.
        Data d;
        c::QuestDef collect;
        collect.id = 1; collect.kind = int(c::QuestKind::firm); collect.target = c::QuestTarget::collect; collect.target_map = 86; collect.target_id = 1630; collect.target_count = 3;
        d.plants = {{86, 1630, "a", {1000, 1000}}, {86, 1630, "b", {3000, 1000}}, {87, 1630, "map khác", {9000, 1000}}};
        const auto foe = [](int map, int monster, bool ordinary, std::vector<c::SpawnArea> areas) { return c::MonsterSpawn{map, monster, 55, "canh", ordinary, std::move(areas), 800000, 78000}; };
        d.foes = {foe(86, 2966, false, {{{1500, 1000}, 0, 1}, {{2500, 1000}, 0, 1}, {{3000, 1500}, 0, 1}, {{5000, 5000}, 100, 1}}), foe(86, 100, true, {{{1000, 1000}, 0, 5}}),
                  foe(87, 2966, false, {{{9000, 1000}, 0, 1}})};
        const auto guards = q::firm_guards(d, collect);
        check(guards.size() == 2 && guards[0].hp == 800000 && guards[0].respawn_ms == 78000, "điểm b bị hai con canh");

        // Chỗ trả: DestMapCode dương là phải giao trong Tống Kim; 0 và số âm là giao trong thành.
        c::QuestDef letter;
        for (const int map : {0, -2}) { letter.finish_map = map; check(!q::firm_battle_delivery(letter), "giao trong thành"); }
        letter.finish_map = 1635;
        check(q::firm_battle_delivery(letter), "giao trong Tống Kim");

        // Ô túi lúc trả.
        c::FirmDef def;
        def.milestones = {{10, 188, 2}, {20, 189, 5}, {30, 0, 0}};
        d.items[188].stack = 1;
        d.items[189].stack = 4;
        c::QuestDef plain;
        check(q::firm_slots(d, def, plain, 3) == 0, "không phải mốc, không có thưởng món: không cần ô");
        check(q::firm_slots(d, def, plain, 9) == 2, "mốc 10: hai món không cộng dồn");
        check(q::firm_slots(d, def, plain, 19) == 2, "mốc 20: năm món, bốn món một chồng");
        check(q::firm_slots(d, def, plain, 29) == 0, "mốc không có món");
        plain.reward.items = {{7, 3}};
        check(q::firm_slots(d, def, plain, 9) == 3, "cộng ô của thưởng nhiệm vụ");
        std::cout << "firm criteria: PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
