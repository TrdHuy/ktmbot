// Tiêu chí xong của contract farm quái (KiemTheMobile#331, AGENTS.md mục "Farm quái"). Chạy ở mọi lần build.
// Cấp, máu, số bình lấy từ config server thật (Monsters.xml, EliteEnergyDrop.xml của KiemTheMobile#330), tốc độ hạ lấy từ log bot. Đây là dữ
// liệu test, không phải danh sách bot dùng lúc chạy.
#include "../contract/train.hpp"
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

struct Data final : c::GameData {
    std::string sha = std::string(64, 'f');
    std::vector<c::Gate> none;
    std::map<int, std::vector<c::MonsterSpawn>> maps;
    std::map<int, c::ItemDef> list;
    c::EnergyDrop drop;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int) const override { return nullptr; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return none; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<int> seek_range(int)const override{return 600;}   // KiemTheMobile#322: như dữ liệu server
    std::vector<c::MonsterSpawn> map_spawns(int id) const override { auto it = maps.find(id); return it == maps.end() ? std::vector<c::MonsterSpawn>{} : it->second; }
    const c::ItemDef* item(int id) const override { auto it = list.find(id); return it == list.end() ? nullptr : &it->second; }
    c::EnergyDrop energy_drop() const override { return drop; }
};

// Mỗi cấp quái một map (mã map = cấp), một mã quái (1000 + cấp), ba bãi 20 con.
static Data world() {
    Data d;
    for (auto [level, hp] : {std::pair{5, 134}, {15, 615}, {25, 1675}, {35, 2990}, {45, 4210}, {55, 5770}}) {
        c::MonsterSpawn s; s.map = level; s.monster = 1000 + level; s.level = level; s.ordinary = true; s.max_hp = hp;
        for (int i = 0; i < 3; ++i) s.areas.push_back({{1000 * (i + 1), 1000}, 300, 20});
        d.maps[level] = {s};
    }
    auto bottle = [&](int id, int gather, int make) { c::ItemDef i; i.id = id; i.energy = {gather, make, 0}; d.list[id] = i; };
    bottle(16001, 10, 0); bottle(16005, 0, 10); bottle(16002, 50, 0); bottle(16006, 0, 50); bottle(16003, 100, 0); bottle(16007, 0, 100);
    d.drop = {500, 1000, 10, {{0, {16001, 16005}}, {30, {16002, 16006}}, {50, {16003, 16007}}}};
    return d;
}
static a::TrainView bot(double rate, int level = 55) {
    a::TrainView v; v.level = level; v.rate = rate; v.limit_ms = 120000; v.maps = {5, 15, 25, 35, 45, 55}; return v;
}

static void rules() {
    check(a::kill_exp(55, 55) == 400 && a::kill_exp(50, 55) == 400, "cấp 55: 400");
    check(a::kill_exp(55, 45) == 240, "hơn 10 cấp: 300 * 20 / 25");
    check(a::kill_exp(55, 35) == 80, "hơn 20 cấp: 200 * 10 / 25");
    check(a::kill_exp(55, 15) == 40 && a::kill_exp(55, 5) == 20, "hơn trên 20 cấp: gốc * 2 / 5");
    check(a::kill_exp(45, 55) == 160, "quái cao hơn 10 cấp: 400 * 4 / 10");
    check(a::kill_exp(41, 55) == 1, "quái cao hơn 14 cấp: 1");
    check(a::kill_exp(100, 85) == 1 && a::kill_exp(100, 90) == 850, "bot từ cấp 100: quái dưới cấp 90 chỉ cho 1");
    check(a::kill_exp(20, 9) == 76 && a::kill_exp(12, 8) == 50, "server lấy khóa lớn hơn cấp quái: cấp 9 đã là 100");
    auto d = world();
    check(a::bottle_points(d, 15) == 10 && a::bottle_points(d, 29) == 10 && a::bottle_points(d, 30) == 50 && a::bottle_points(d, 55) == 100, "điểm bình theo mốc cấp");
    d.drop = {}; check(a::bottle_points(d, 55) == 0, "server chưa có luật rơi");
}

static void pick() {
    auto d = world();
    auto at = [&](const a::TrainView& v) { auto s = a::choose_spot(d, v); return s ? std::pair{s->map, s->elite} : std::pair{0, false}; };
    check(at(bot(478)) == std::pair{15, true}, "bot 478: Tinh Anh cấp 15");
    check(at(bot(335)) == std::pair{5, true}, "bot 335: Thủ Lĩnh cấp 15 cần 129 giây, nên về cấp 5");
    check(at(bot(107)) == std::pair{5, true}, "bot 107: Tinh Anh cấp 5");
    check(at(bot(1745)) == std::pair{35, true}, "bot 1745: cấp 35, bình 50 điểm");
    check(at(bot(3367)) == std::pair{55, true}, "bot 3367: cấp 55, bình 100 điểm");
    check(at(bot(70)) == std::pair{55, false}, "bot 70: không hạ nổi Thủ Lĩnh nào, đánh quái thường nhiều kinh nghiệm nhất");
    auto v = bot(478); v.capped = true;
    check(at(v) == std::pair{55, false}, "đủ bình: quái thường cấp 55");
    v.max_monster = 54; check(at(v) == std::pair{45, false}, "chết nhiều ở cấp 55: xuống cấp 45");
    check(at(bot(0)) == std::pair{55, false} && at(bot(0, 50)) == std::pair{45, false}, "chưa có số đo: quái thường không cao hơn cấp bot");
    v = bot(478); v.maps = {55}; check(at(v) == std::pair{55, false}, "chỉ tới được map cấp 55");
    v.maps = {}; check(!a::choose_spot(d, v), "không map nào tới được");
    auto few = world(); for (auto& area : few.maps[15][0].areas) area.count = 9;
    auto s = a::choose_spot(few, bot(478)); check(s && s->map == 5 && s->elite, "bãi dưới 10 con không ra Tinh Anh");
    auto boss = world(); boss.maps[55][0].ordinary = false; v = bot(478); v.capped = true;
    s = a::choose_spot(boss, v); check(s && s->map == 45, "không farm quái đặc biệt");
    auto old = world(); old.drop = {}; s = a::choose_spot(old, bot(478)); check(s && !s->elite && s->map == 55, "server chưa có bình: đánh quái thường");
}

static void share() {
    const auto d = world();
    std::set<int> areas; for (int r = 0; r < 3; ++r) { auto v = bot(478); v.role = r; areas.insert(a::choose_spot(d, v)->area); }
    check(areas.size() == 3, "ba bot ba bãi");
    auto v = bot(478); v.avoid = {{15, 1015, 0}, {15, 1015, 2}};
    for (int r = 0; r < 3; ++r) { v.role = r; check(a::choose_spot(d, v)->area == 1, "tránh bãi có người"); }
    v = bot(478); v.held = {{15, 1015, 0}, {15, 1015, 1}, {15, 1015, 2}};
    check(a::choose_spot(d, v)->map == 5, "mọi bãi cấp 15 bị Tinh Anh quá sức chiếm: về cấp 5");
    v = bot(478); v.capped = true; v.held = {{55, 1055, 0}, {55, 1055, 1}};
    for (int r = 0; r < 3; ++r) { v.role = r; check(a::choose_spot(d, v)->area == 2, "quái thường: lấy bãi trống trước"); }
    v.held.insert({55, 1055, 2}); auto s = a::choose_spot(d, v);
    check(s && s->map == 55 && !s->elite, "hết bãi trống: quay lại bãi có Tinh Anh, chỉ đánh quái thường");
}

static void day() {
    constexpr std::int64_t kDay = 86400000;
    auto b = a::count_bottles({}, 10 * kDay + 5, 2); check(b.day == 10 && b.count == 2, "ngày đầu");
    b = a::count_bottles(b, 11 * kDay - 1, 3); check(b.day == 10 && b.count == 5, "cùng ngày thì cộng dồn");
    b = a::count_bottles(b, 11 * kDay, 0); check(b.day == 11 && b.count == 0, "sang ngày thì đếm lại");
}

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"rules", &rules}, {"pick", &pick}, {"share", &share}, {"day", &day}})
        try { run(); std::cout << "train-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "train-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "train-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
