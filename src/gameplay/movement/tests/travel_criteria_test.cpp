// Tiêu chí xong của contract đi đường an toàn (contract/movement.hpp, architecture §9). Chạy ở mọi lần build (PR cài
// đặt đã bỏ cờ KTMBOT_TRAVEL_CRITERIA). GameData giả dựng lại tình huống chạy thật: bot cấp 12 ở map 6 cần tới
// map 38; đi cổng thì phải xuyên qua map quái cấp cao (101, 90), còn Xa Phu đưa sang thôn 1 rồi đi cổng 1 -> 38.
// Mã map, NPC, quái chỉ là dữ liệu test, không phải danh sách duyệt tay.
#include "../contract/movement.hpp"
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace c = ktmbot::contracts;
namespace mv = ktmbot::gameplay::movement;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }

namespace {
class FakeData final : public c::GameData {
public:
    FakeData() {
        // 400x400, ô 20: 20 ô mỗi chiều, đệm lên 32 như Obs.txt; mọi ô đi được.
        for (int id : {6, 1, 38, 101, 90, 40, 50, 102}) {
            c::MapInfo m; m.id = id; m.width = 400; m.height = 400; m.cell = 20; m.cols = 32; m.rows = 32;
            m.walkable.assign(32 * 32, 1); m.type = (id == 6 || id == 1) ? "village" : "fight";
            m.level = id == 50 ? 20 : 0;   // map 50 cần cấp 20
            maps_[id] = m;
        }
        auto gate = [&](int from, int code, int to) { gates_.push_back({from, code, {200, 200}, 100, to, {200, 200}}); };
        gate(6, 1, 101); gate(101, 2, 38);              // đường cổng ngắn: qua 101 (quái cấp 60)
        gate(6, 3, 40); gate(40, 4, 90); gate(90, 5, 38);  // đường cổng dài: qua 40 (cấp 10) và 90 (cấp 55)
        gate(6, 6, 50); gate(50, 7, 38);                // map 50 cần cấp 20
        gate(1, 8, 38);                                 // thôn 1 -> 38
        spawn(38, 2204, 15, true); spawn(101, 3000, 60, true); spawn(101, 9001, 90, false);
        spawn(90, 3100, 55, true); spawn(40, 2100, 10, true); spawn(102, 9002, 90, false);
        npcs_[3698] = {{6, 3698, {100, 100}}, {6, 3698, {300, 300}}, {1, 3698, {200, 200}}};
        npcs_[4100] = {{6, 4100, {120, 120}}};
        travel(3698, 6, 1, {102, 1}, 0, "");
        travel(3698, 1, 6, {102, 6}, 0, "");
        travel(4100, 6, 38, {1}, 500, "silver");        // NPC thu phí, đi thẳng 6 -> 38
        travel(7777, 6, 38, {1}, 0, "");                // NPC không có vị trí trên map 6: không dùng được
        c::NpcService item; item.kind = c::NpcServiceKind::travel; item.item = 496; item.selections = {1905, 1915, 38};
        item.to_map = 38; item.arrive = {200, 200};
        services_.push_back(item);                      // Truyền Tống Phù: Mover chưa dùng travel mở bằng vật phẩm
    }
    const std::string& source_sha() const override { return sha_; }
    const c::MapInfo* map(int id) const override { auto it = maps_.find(id); return it == maps_.end() ? nullptr : &it->second; }
    std::vector<c::NpcSpot> npcs(int npc) const override { auto it = npcs_.find(npc); return it == npcs_.end() ? std::vector<c::NpcSpot>{} : it->second; }
    const std::vector<c::Gate>& gates() const override { return gates_; }
    std::vector<c::MonsterSpawn> spawns(int monster) const override {
        std::vector<c::MonsterSpawn> out;
        for (const auto& [map, list] : spawns_) for (const auto& s : list) if (s.monster == monster) out.push_back(s);
        return out;
    }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<c::NpcService> services(c::NpcServiceKind kind) const override {
        return kind == c::NpcServiceKind::travel ? services_ : std::vector<c::NpcService>{};
    }
    std::vector<c::MonsterSpawn> map_spawns(int map) const override {
        auto it = spawns_.find(map); return it == spawns_.end() ? std::vector<c::MonsterSpawn>{} : it->second;
    }
private:
    void spawn(int map, int monster, int level, bool ordinary) {
        c::MonsterSpawn s; s.map = map; s.monster = monster; s.level = level; s.ordinary = ordinary;
        s.areas.push_back({{200, 200}, 50, 10});
        spawns_[map].push_back(s);
    }
    void travel(int npc, int map, int to, std::vector<int> selections, std::int64_t price, std::string currency) {
        c::NpcService s; s.kind = c::NpcServiceKind::travel; s.script = 13; s.npc = npc; s.map = map;
        s.selections = std::move(selections); s.to_map = to; s.arrive = {200, 200}; s.price = price; s.currency = std::move(currency);
        services_.push_back(s);
    }
    std::string sha_;
    std::map<int, c::MapInfo> maps_;
    std::vector<c::Gate> gates_;
    std::map<int, std::vector<c::NpcSpot>> npcs_;
    std::map<int, std::vector<c::MonsterSpawn>> spawns_;
    std::vector<c::NpcService> services_;
};

bool contains(const std::vector<int>& maps, int map) { for (int m : maps) if (m == map) return true; return false; }
} // namespace

int main() {
    const FakeData data;
    const std::vector<int> goal{38};

    // Cấp quái theo map: chỉ quái thường, boss không tính.
    check(mv::strongest_ordinary(data, 101) == 60 && mv::strongest_ordinary(data, 6) == 0 &&
          mv::strongest_ordinary(data, 102) == 0, "strongest_ordinary bỏ boss");
    check(mv::dangerous(data, 101, 12, 5) && !mv::dangerous(data, 38, 12, 5) && mv::dangerous(data, 38, 9, 5) &&
          !mv::dangerous(data, 40, 12, 5) && !mv::dangerous(data, 102, 1, 0), "dangerous: quái thường > cấp + biên");

    // Ca chạy thật: cấp 12, mặc định. Xa Phu 6 -> 1 (vị trí NPC gần bot nhất), rồi cổng 1 -> 38; không qua map nguy hiểm.
    mv::RouteRules rules; rules.level = 12;
    auto plan = mv::plan_route(data, 6, {290, 290}, goal, rules);
    check(plan.maps == std::vector<int>{6, 1, 38} && plan.legs.size() == 2 && plan.unsafe_maps.empty(), "cấp 12: 6 > 1 > 38");
    if (plan.legs.size() == 2) {
        const auto& npc = plan.legs[0];
        check(npc.kind == mv::LegKind::npc_travel && npc.npc == 3698 && npc.from_map == 6 && npc.to_map == 1 &&
              npc.selections == std::vector<int>{102, 1} && npc.at.x == 300 && npc.at.y == 300 && npc.price == 0,
              "chặng 1: Xa Phu 3698, lựa chọn 102 rồi 1, vị trí NPC gần bot");
        check(plan.legs[1].kind == mv::LegKind::gate && plan.legs[1].gate == 8 && plan.legs[1].from_map == 1 &&
              plan.legs[1].to_map == 38, "chặng 2: cổng 1 -> 38");
    }

    // Cho trả tiền: NPC thu phí đi thẳng một chặng.
    auto paid_rules = rules; paid_rules.max_travel_price = 500;
    plan = mv::plan_route(data, 6, {290, 290}, goal, paid_rules);
    check(plan.maps == std::vector<int>{6, 38} && plan.legs.size() == 1 && plan.legs[0].npc == 4100 &&
          plan.legs[0].price == 500 && plan.legs[0].currency == "silver", "max_travel_price 500: NPC thu phí");

    // Tắt NPC: chỉ còn cổng, đường nào cũng qua một map nguy hiểm, chọn đường ít chặng và báo unsafe.
    auto gates_only = rules; gates_only.travel = false;
    plan = mv::plan_route(data, 6, {290, 290}, goal, gates_only);
    check(plan.maps == std::vector<int>{6, 101, 38} && plan.unsafe_maps == std::vector<int>{101}, "route_travel tắt: unsafe 101");

    // Không có map nguy hiểm: ngang chặng thì ưu tiên cổng (không cần hội thoại).
    auto wide = rules; wide.danger_margin = 100;
    plan = mv::plan_route(data, 6, {290, 290}, goal, wide);
    check(plan.maps == std::vector<int>{6, 101, 38} && plan.unsafe_maps.empty(), "ngang chặng: cổng trước NPC");

    // Map tránh do quan sát cộng vào luật cấp quái.
    auto avoid = wide; avoid.travel = false; avoid.avoid = {101};
    plan = mv::plan_route(data, 6, {290, 290}, goal, avoid);
    check(plan.maps == std::vector<int>{6, 40, 90, 38} && plan.unsafe_maps.empty(), "avoid 101: đi vòng 40 > 90");

    // Không bao giờ dùng map cần cấp cao hơn bot, NPC không có vị trí, travel mở bằng vật phẩm.
    for (const auto& r : {rules, gates_only, wide, avoid}) {
        const auto p = mv::plan_route(data, 6, {290, 290}, goal, r);
        check(!contains(p.maps, 50), "map 50 (cần cấp 20) không có trong đường của cấp 12");
        for (const auto& leg : p.legs) check(leg.npc != 7777, "NPC không có NpcSpot không được chọn");
    }

    // Đã ở đích; đích không tới được.
    plan = mv::plan_route(data, 38, {200, 200}, goal, rules);
    check(plan.legs.empty() && plan.maps == std::vector<int>{38}, "đã ở map đích");
    const std::vector<int> nowhere{999};
    plan = mv::plan_route(data, 6, {200, 200}, nowhere, rules);
    check(plan.legs.empty() && plan.maps.empty(), "không có đường");

    // Khóa chính sách.
    std::string error;
    mv::RouteRules read;
    check(mv::route_rules({}, read, error) && read.travel && read.danger_margin == 5 && read.max_travel_price == 0,
          "thiếu khóa: mặc định");
    check(mv::route_rules({{"route_travel", "disabled"}, {"route_danger_margin", "0"}, {"route_travel_max_price", "1000"}}, read, error) &&
          !read.travel && read.danger_margin == 0 && read.max_travel_price == 1000, "đọc đủ ba khóa");
    error.clear();
    check(!mv::route_rules({{"route_danger_margin", "51"}}, read, error) && !error.empty(), "biên ngoài khoảng");
    error.clear();
    check(!mv::route_rules({{"route_travel", "yes"}}, read, error) && !error.empty(), "route_travel sai giá trị");
    error.clear();
    check(!mv::route_rules({{"route_travel_max_price", "-1"}}, read, error) && !error.empty(), "giá âm");

    if (failures == 0) std::cout << "movement_travel_criteria=PASS\n";
    return failures == 0 ? 0 : 1;
}
