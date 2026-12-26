#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <cstdint>
    #include <memory>
    #include <set>
    #include <span>
    #include <string>
    #include <vector>

    namespace ktmbot::gameplay::movement {
    // Khóa config hành vi (set_behavior_config): move_wait_ms, max_waypoints, origin_tolerance, arrival_tolerance,
    // stuck_*, route_* (AGENTS.md, mục "Đi đường an toàn").
    [[nodiscard]] std::unique_ptr<Mover> make_mover(std::shared_ptr<const ktmbot::contracts::GameData> data);
    // Contract thú cưỡi: rider khác nullptr thì Mover hỏi Rider trước và trong mỗi chặng đi bộ (AGENTS.md, "Thú cưỡi").
    // nullptr: như make_mover(data).
    struct Ports { Rider* rider = nullptr; };
    [[nodiscard]] std::unique_ptr<Mover> make_mover(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports);

    // ----- Đi đường an toàn: quy tắc thuần (tiêu chí xong: tests/travel_criteria_test.cpp) -----
    // Đồ thị map gồm cổng (GameData::gates) và dịch chuyển bằng NPC (GameData::services(travel), item == 0). Mọi map,
    // NPC, quái tra GameData lúc chạy; không có danh sách map an toàn hay nguy hiểm viết tay (§7).

    // Cấp cao nhất của quái thường (MonsterSpawn::ordinary) trong GameData::map_spawns(map); 0 nếu không có.
    [[nodiscard]] int strongest_ordinary(const ktmbot::contracts::GameData& data, int map);

    // true khi strongest_ordinary(data, map) > level + margin. Boss và quái đặc biệt không tính.
    [[nodiscard]] bool dangerous(const ktmbot::contracts::GameData& data, int map, int level, int margin);

    // Không có giá trị mặc định: người dựng điền đủ mọi trường (Mover lấy từ config hành vi, test ghi tường minh).
    struct RouteRules {
        int level;                           // cấp bot (RoleData trường 5)
        int danger_margin;                   // khóa route_danger_margin
        bool travel;                         // khóa route_travel: false thì chỉ đi cổng
        std::int64_t max_travel_price;       // khóa route_travel_max_price: 0 = chỉ dùng NPC miễn phí
        std::set<int> avoid;                 // map tránh do quan sát (ví dụ vừa chết khi đi xuyên qua), ngoài luật cấp quái
    };

    enum class LegKind : int { gate = 0, npc_travel = 1 };

    // Một chặng: đi tới at trên from_map rồi qua cổng gate, hoặc bấm NPC npc ở at và chọn selections.
    struct RouteLeg {
        LegKind kind = LegKind::gate;
        int from_map = 0, to_map = 0;
        // cổng: tâm cổng (Gate::at); NPC: NpcSpot của npc trên from_map gần điểm bắt đầu chặng nhất (here ở chặng
        // đầu, arrive của chặng trước ở chặng sau)
        contracts::Point at;
        int gate = 0;                        // gate: Gate::code
        int npc = 0;                         // npc_travel: mã NPC (Code)
        std::vector<int> selections;         // npc_travel: NpcService::selections
        contracts::Point arrive;             // nơi đến ở to_map (Gate::arrive hoặc NpcService::arrive)
        std::int64_t price = 0;
        std::string currency;
    };

    struct RoutePlan {
        std::vector<RouteLeg> legs;          // rỗng: không có đường (hoặc đã ở map đích)
        std::vector<int> maps;               // from ... đích, maps.size() == legs.size() + 1 khi có đường
        std::vector<int> unsafe_maps;        // map trung gian dangerous() hoặc trong avoid mà đường vẫn phải đi qua
    };

    // Chọn đường từ from_map (bot đang ở here) tới một map trong goals.
    // Cạnh dùng được:
    //   - cổng: như Mover hiện có (map đích có trong GameData, không phải phụ bản, MapInfo::level <= rules.level, ô đến
    //     đi được, có ô đứng được trong bán kính cổng);
    //   - NPC: services(travel) có item == 0, npc có NpcSpot trên from_map, to_map có trong GameData, không phải phụ
    //     bản, MapInfo::level <= rules.level, price <= rules.max_travel_price; chỉ khi rules.travel.
    // Thứ tự ưu tiên (so từ trên xuống):
    //   1. ít map trung gian nguy hiểm nhất: map khác from_map và không thuộc goals mà dangerous(data, m, level,
    //      danger_margin) hoặc nằm trong avoid; map đích và map đang đứng không tính;
    //   2. ít chặng nhất;
    //   3. ít chặng NPC nhất (cổng không cần hội thoại);
    //   4. tổng price nhỏ nhất;
    //   5. chặng đầu có at gần here nhất; còn ngang nhau thì map, mã cổng/NPC nhỏ hơn trước (kết quả xác định).
    // Không có đường thì legs rỗng. from_map thuộc goals thì legs rỗng, maps = {from_map}.
    [[nodiscard]] RoutePlan plan_route(const ktmbot::contracts::GameData& data, int from_map, contracts::Point here,
                                       std::span<const int> goals, const RouteRules& rules);

    } // namespace ktmbot::gameplay::movement
