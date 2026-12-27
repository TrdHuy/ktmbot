// Tiêu chí xong của PR cài đặt module build (contract B3, architecture §9): ba quy tắc thuần trong contract/build.hpp.
// Chỉ build khi bật -DKTMBOT_B3_CRITERIA=ON; PR cài đặt bỏ cờ này. Dữ liệu giả lấy đúng giá trị của config server
// (Faction.xml, FactionAttributes.xml), nhưng mã phái và dịch vụ chỉ là dữ liệu test, không phải danh sách duyệt tay.
#include "../contract/build.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace b = ktmbot::gameplay::build;

static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

struct Data final : c::GameData {
    std::string sha = std::string(64, 'd');
    std::map<int, c::MapInfo> maps;
    std::vector<c::Gate> gate_list;
    std::vector<c::FactionDef> faction_list;
    std::map<int, c::SkillDef> skill_list;
    std::vector<c::NpcService> joins;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int id) const override { auto it = maps.find(id); return it == maps.end() ? nullptr : &it->second; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<c::FactionDef> factions() const override { return faction_list; }
    const c::SkillDef* skill(int id) const override { auto it = skill_list.find(id); return it == skill_list.end() ? nullptr : &it->second; }
    std::vector<c::NpcService> services(c::NpcServiceKind kind) const override {
        return kind == c::NpcServiceKind::join_faction ? joins : std::vector<c::NpcService>{};
    }
};

static c::FactionRoute route(int id, bool physical, std::array<int, 4> weights, std::vector<int> skills = {}) {
    c::FactionRoute r;
    r.id = id; r.physical = physical; r.potential_weights = weights; r.skills = std::move(skills);
    return r;
}

static c::NpcService npc_join(int npc, int map, int faction) {
    c::NpcService s;
    s.kind = c::NpcServiceKind::join_faction; s.script = 152; s.npc = npc; s.map = map; s.selections = {1}; s.faction = faction; s.free_slots = 3;
    return s;
}

static void eligible() {
    Data d;
    d.maps[9].id = 9; d.maps[16].id = 16; d.maps[15].id = 15;
    d.faction_list = {{0, "Tân thủ", 0, -1, {}}, {1, "Thiếu Lâm", 1, 0, {}}, {5, "Nga My", 3, 1, {}},
                      {7, "Cái Bang", 4, -1, {}}, {9, "Võ Đang", 5, -1, {}}};
    d.joins = {npc_join(3600, 9, 1), npc_join(6771, 16, 5), npc_join(3537, 15, 7)};
    check(b::eligible_factions(d, 0, {}) == std::vector<int>{1, 7}, "nam: bỏ phái chỉ nữ, bỏ phái 0, bỏ phái không có dịch vụ");
    check(b::eligible_factions(d, 1, {}) == std::vector<int>{5, 7}, "nữ: bỏ phái chỉ nam");

    // Dịch vụ NPC đặt ở map GameData không có thì không tính.
    d.maps.erase(15);
    check(b::eligible_factions(d, 0, {}) == std::vector<int>{1}, "NPC ở map không nạp được thì không tính");

    // Dịch vụ chọn phái trong hội thoại (Túi Tân Thủ) mở mọi phái hợp giới tính, kể cả phái không có Chưởng Môn.
    c::NpcService bag;
    bag.kind = c::NpcServiceKind::join_faction; bag.script = 200095; bag.item = 781; bag.selections = {1}; bag.faction_selection_base = 100;
    d.joins.push_back(bag);
    check(b::eligible_factions(d, 0, {}) == std::vector<int>{1}, "không có vật phẩm trong túi thì dịch vụ vật phẩm không dùng được");
    check(b::eligible_factions(d, 0, {12, 781}) == std::vector<int>{1, 7, 9}, "dịch vụ chọn phái trong hội thoại");

    // Server đổi giới tính của phái trong Faction.xml: kết quả đổi theo, không có bảng nào phải sửa.
    d.faction_list[1].sex_limit = -1;
    check(b::eligible_factions(d, 1, {781}) == std::vector<int>{1, 5, 7, 9}, "giới tính tra từ dữ liệu");
}

static void potential() {
    // Nhánh nội công (Nga My, Cái Bang chưởng...): Sta 5, Int 5.
    const auto inner = route(1, false, {0, 0, 5, 5});
    check(b::split_potential(inner, 10) == std::array<int, 4>{0, 0, 5, 5}, "nội công: chia đều Ngoại công, Nội công; không cộng Sức mạnh");
    check(b::split_potential(inner, 7) == std::array<int, 4>{0, 0, 4, 3}, "điểm dư bằng nhau thì ô đứng trước");
    // Nhánh ngoại công (Đao Thiếu): Str 4, Dex 2, Sta 4.
    const auto outer = route(1, true, {4, 2, 4, 0});
    check(b::split_potential(outer, 10) == std::array<int, 4>{4, 2, 4, 0}, "ngoại công: không cộng Nội công");
    check(b::split_potential(outer, 3) == std::array<int, 4>{1, 1, 1, 0}, "điểm dư cho phần lẻ lớn nhất");
    check(b::split_potential(outer, 0) == std::array<int, 4>{} && b::split_potential(outer, -5) == std::array<int, 4>{}, "không có điểm");
    check(b::split_potential(route(2, true, {0, 0, 0, 0}), 10) == std::array<int, 4>{}, "không có trọng số thì không cộng");
}

static void skills() {
    Data d;
    d.skill_list[128] = {128, 7, 1, 1, 20, false, true};    // RequireLevel 1, tối đa 20
    d.skill_list[126] = {126, 7, 1, 10, 10, false, false};  // RequireLevel 10, tối đa 10
    d.skill_list[127] = {127, 7, 1, 20, 10, false, true};   // RequireLevel 20
    const auto r = route(1, false, {0, 0, 5, 5}, {128, 999, 126, 127});
    using Plan = std::vector<std::pair<int, int>>;
    // Cấp 10: trần 128 là 10, trần 126 là 1, 127 chưa học được.
    check(b::plan_skill_points(d, r, 10, 9, {{128, 0}, {126, 0}, {127, 0}}) == Plan{{128, 9}}, "cộng kỹ năng đầu tới trần trước");
    check(b::plan_skill_points(d, r, 10, 13, {{128, 1}, {126, 0}, {127, 0}}) == Plan{{128, 9}, {126, 1}}, "hết trần thì sang kỹ năng sau");
    check(b::plan_skill_points(d, r, 10, 5, {{128, 10}, {126, 1}}) == Plan{}, "mọi kỹ năng đã tới trần thì không cộng");
    check(b::plan_skill_points(d, r, 10, 5, {{126, 0}}) == Plan{{126, 1}}, "server chưa cho cộng kỹ năng nào thì bỏ qua kỹ năng đó");
    check(b::plan_skill_points(d, r, 30, 0, {{128, 0}}) == Plan{}, "không có điểm");
}

int main() {
    try {
        eligible();
        potential();
        skills();
        std::cout << "gameplay-build-b3=PASS checks=" << checks << "\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "gameplay-build-b3=FAIL " << e.what() << "\n";
        return 1;
    }
}
