// Đo trên config server thật: nhận thư mục resources/Config qua tham số hoặc biến môi trường
// KTMBOT_SERVER_CONFIG. Không có thì thoát 77 (CTest ghi là bỏ qua).
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>

int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) {
        std::cout << "bỏ qua: không có config server thật\n";
        return 77;
    }
    const auto begin = std::chrono::steady_clock::now();
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }

    // Contract không liệt kê được map và NPC, nên đếm bằng cách dò theo mã.
    int maps = 0;
    std::size_t npcs = 0;
    for (int id = 0; id <= 100'000; ++id) {
        maps += data->map(id) != nullptr;
        npcs += data->npcs(id).size();
    }
    std::cout << "nạp=" << ms << "ms sha=" << data->source_sha() << "\nmap=" << maps << " npc=" << npcs
              << " cổng=" << data->gates().size() << " chính_tuyến=" << data->main_line().size() << "\n";
    std::map<int, int> seeks;
    for (int id = 0; id <= 100'000; ++id) if (const auto seek = data->seek_range(id)) ++seeks[*seek];
    std::cout << "SeekRange:";
    for (const auto& [seek, count] : seeks) std::cout << " " << seek << ": " << count;
    std::cout << "\n";
    for (const auto& spawn : data->spawns(2010))
        std::cout << "spawns(2010): map=" << spawn.map << " vùng=" << spawn.areas.size() << " level=" << spawn.level << " tên=" << spawn.name << "\n";
    if (const auto* q = data->quest(120))
        std::cout << "quest(120): target=" << static_cast<int>(q->target) << " target_id=" << q->target_id << " item=" << q->target_item
                  << " drop=" << q->drop_percent << " count=" << q->target_count << "\n";
    // Thưởng đọc được của chính tuyến: dòng "other=1" là thưởng không biết trước, bot sẽ không trả nhiệm vụ đó.
    int unknown = 0;
    for (const int id : data->main_line()) if (const auto* q = data->quest(id); q && q->reward.other) {
        if (unknown++ < 5) std::cout << "quest(" << id << "): reward other=1 items=" << q->reward.items.size() << "\n";
    }
    std::cout << "main_line: " << data->main_line().size() << " nhiệm vụ, thưởng không biết trước=" << unknown << "\n";
    // Contract B5: số nhiệm vụ mỗi loại (TaskClass) và NPC nhận/trả của Nghĩa Quân.
    for (int kind = 0; kind <= 5; ++kind) std::cout << "quests_of_kind(" << kind << ")=" << data->quests_of_kind(kind).size() << "\n";
    std::set<int> army_npcs;
    for (const int id : data->quests_of_kind(2)) if (const auto* q = data->quest(id)) { army_npcs.insert(q->accept_npc); army_npcs.insert(q->finish_npc); }
    for (const int npc : army_npcs) std::cout << "army npc=" << npc << " spots=" << data->npcs(npc).size() << "\n";
    if (const auto* a = data->basic_attack()) std::cout << "basic_attack: id=" << a->id << " range=" << a->range << "\n";
    else std::cout << "basic_attack: không có\n";

    // B3: phái, nhánh nội/ngoại công, kỹ năng và dịch vụ đọc từ LuaScripts.
    using ktmbot::contracts::NpcServiceKind;
    const auto factions = data->factions();
    int physical = 0, magical = 0, skills = 0, missing = 0;
    for (const auto& f : factions) {
        std::cout << "phái " << f.id << " " << f.name << " giới_tính=" << f.sex_limit << " ngũ_hành=" << f.element;
        for (const auto& r : f.routes) {
            (r.physical ? physical : magical) += 1;
            for (const int s : r.skills) (data->skill(s) ? skills : missing) += 1;
            std::cout << " | nhánh " << r.id << " " << r.name << (r.physical ? " ngoại" : " nội") << " kỹ_năng=" << r.skills.size()
                      << " tiềm_năng=" << r.potential_weights[0] << "/" << r.potential_weights[1] << "/" << r.potential_weights[2] << "/"
                      << r.potential_weights[3];
        }
        std::cout << "\n";
    }
    std::cout << "factions: " << factions.size() << " phái, nhánh ngoại=" << physical << " nội=" << magical
              << ", kỹ năng nhánh có trong SkillData=" << skills << " thiếu=" << missing << "\n";
    const auto joins = data->services(NpcServiceKind::join_faction);
    for (const auto& s : joins) {
        std::cout << "vào_phái: script=" << s.script;
        if (s.item) std::cout << " vật_phẩm=" << s.item;
        else std::cout << " npc=" << s.npc << " map=" << s.map;
        std::cout << " lựa_chọn=";
        for (const int n : s.selections) std::cout << n << ",";
        if (s.faction_selection_base) std::cout << " phái=" << s.faction_selection_base << "+mã";
        else std::cout << " phái=" << s.faction;
        std::cout << " cấp>=" << s.min_level << " ô_trống=" << s.free_slots << "\n";
    }
    const auto shops = data->services(NpcServiceKind::shop);
    const auto repairs = data->services(NpcServiceKind::repair);
    std::set<int> shop_ids, shop_scripts;
    std::size_t shop_items = 0, repair_items = 0;
    for (const auto& s : shops) { shop_ids.insert(s.shop); shop_scripts.insert(s.script); shop_items += s.item != 0; }
    for (const auto& s : repairs) repair_items += s.item != 0;
    std::cout << "services: vào_phái=" << joins.size() << " cửa_hàng=" << shops.size() << " (mở bằng vật phẩm " << shop_items
              << ", mã cửa hàng khác nhau " << shop_ids.size() << ", script " << shop_scripts.size() << ") sửa_đồ=" << repairs.size()
              << " (mở bằng vật phẩm " << repair_items << ")\n";
    // Theo script: số dịch vụ cửa hàng / sửa đồ, để đối chiếu với LuaScripts.
    std::map<int, std::pair<int, std::set<int>>> per_script;
    for (const auto& s : shops) { ++per_script[s.script].first; per_script[s.script].second.insert(s.shop); }
    std::cout << "cửa_hàng theo script (script:số NPC-map×nhánh:mã):";
    for (const auto& [script, v] : per_script) {
        std::cout << " " << script << ":" << v.first << ":";
        for (const int id : v.second) std::cout << id << (id == *v.second.rbegin() ? "" : "/");
    }
    std::set<int> repair_scripts;
    for (const auto& s : repairs) repair_scripts.insert(s.script);
    std::cout << "\nsửa_đồ theo script:";
    for (const int script : repair_scripts) std::cout << " " << script;
    std::cout << "\n";

    // B4: vật phẩm, món bán, giá trị trang bị, chế đồ, hồi sinh, kỹ năng tấn công theo nhánh.
    const auto items = data->items();
    std::map<int, int> genres;
    std::size_t offers = 0, restricted = 0, barter = 0, offer_items = 0, scripted = 0, medicine = 0;
    std::map<std::string, std::size_t> currencies;
    for (const auto& item : items) {
        ++genres[item.genre];
        scripted += item.script > 0;
        medicine += !item.effects.empty();
        const auto list = data->offers(item.id);
        offer_items += !list.empty();
        for (const auto& o : list) { ++offers; restricted += o.restricted; barter += o.barter_item != 0; ++currencies[o.currency]; }
    }
    std::cout << "items: " << items.size() << " vật phẩm (có script " << scripted << ", có MedicineProp " << medicine << "), theo genre:";
    for (const auto& [genre, n] : genres) std::cout << " " << genre << ":" << n;
    std::cout << "\noffers: " << offers << " món bán cho " << offer_items << " vật phẩm (restricted " << restricted << ", đổi vật phẩm "
              << barter << "), theo tiền:";
    for (const auto& [c, n] : currencies) std::cout << " " << c << ":" << n;
    std::cout << "\n";
    if (const auto* food = data->item(128)) {
        std::cout << "item(128): " << food->name << " genre=" << food->genre << " price=" << food->price << " buff=" << food->buff;
        for (const auto& e : food->effects) std::cout << " " << e.magic << "=" << e.value << "/" << e.duration_ms << "ms";
        std::cout << "\n";
    }
    {
        const auto food_offers = data->offers(128);
        std::set<int> food_maps;
        for (const auto& o : food_offers) food_maps.insert(o.map);
        std::cout << "offers(128): " << food_offers.size() << " món ở " << food_maps.size() << " map";
        std::set<std::string> shown;
        for (const auto& o : food_offers)
            if (shown.insert(o.currency).second)
                std::cout << " | map=" << o.map << " npc=" << o.npc << " shop=" << o.shop << " offer=" << o.offer << " giá=" << o.price << " "
                          << o.currency << " giảm=" << o.discount << " lựa_chọn=" << (o.selections.empty() ? 0 : o.selections.front());
        std::cout << "\n";
    }
    const auto values = data->equip_values();
    std::cout << "equip_values: type_rate=" << values.type_rate.size() << " level_rate=" << values.level_rate.size()
              << " enhance_value=" << values.enhance_value.size() << " magic_value=" << values.magic_value.size()
              << " combine=" << values.combine_source.size() << "/" << values.combine_target.size() << "\n";
    const auto recipes = data->recipes();
    std::size_t random_recipes = 0;
    for (const auto& r : recipes) random_recipes += r.products.size() > 1;
    std::cout << "life_skills=" << data->life_skills().size() << " recipes=" << recipes.size() << " (nhiều sản phẩm ngẫu nhiên "
              << random_recipes << ")\n";
    std::cout << "enhance=" << data->services(NpcServiceKind::enhance).size()
              << " consume=" << data->services(NpcServiceKind::consume).size() << "\n";
    std::cout << "revive_points:";
    for (const auto& r : data->revive_points()) std::cout << " map " << r.map << " (" << r.at.x << ", " << r.at.y << ")";
    std::cout << "\n";
    if (const auto* m = data->map(38))
        std::cout << "map(38): type=" << m->type << " allow_use_item=" << m->allow_use_item << " banned=" << m->banned_items.size()
                  << " revive_at_pos=" << m->allow_revive_at_pos << " -> hồi sinh về thành: điểm của revive_points()\n";
    // B6: quyền tổ đội của map 6 và số map cấm đội (AllowTeam = false), tra theo mã map, không danh sách tay.
    using ktmbot::contracts::MapInfo;
    const auto team_line = [](const MapInfo& m) {
        std::cout << "map(" << m.id << ") team: allow=" << m.team.allow << " create=" << m.team.create
                  << " invite=" << m.team.invite << " join=" << m.team.join << " leave=" << m.team.leave
                  << " kick=" << m.team.kick << " change_leader=" << m.team.change_leader << "\n";
    };
    if (const auto* m = data->map(6)) team_line(*m);
    int no_team = 0;
    const MapInfo* first_no_team = nullptr;
    for (int id = 1; id < 10000; ++id)
        if (const auto* m = data->map(id); m && !m->team.allow) { ++no_team; if (!first_no_team) first_no_team = m; }
    std::cout << "map cấm đội: " << no_team << "\n";
    if (first_no_team) team_line(*first_no_team);
    // Kỹ năng tấn công của từng nhánh (tra FactionRoute::skills, không tra FactionID của SkillData): Type khác 3 và -1,
    // đánh kẻ địch, có sát thương; in kèm WeaponLimit (Category vũ khí phải cầm).
    for (const auto& f : factions)
        for (const auto& r : f.routes) {
            std::cout << "tấn_công phái " << f.id << " " << f.name << " / nhánh " << r.id << " " << r.name << ":";
            std::map<int, int> weapons;
            for (const int id : r.skills) {
                const auto* sk = data->skill(id);
                if (!sk || sk->type == 3 || sk->type == -1 || !sk->target_enemy || !sk->damage) continue;
                std::cout << " " << id << "(cấp " << sk->require_level << ", vũ_khí " << sk->weapon_limit << ", tầm " << sk->range << ")";
                ++weapons[sk->weapon_limit];
            }
            std::cout << " | vũ khí theo Category:";
            for (const auto& [category, n] : weapons) {
                if (category == 0) { std::cout << " 0=mọi vũ khí"; continue; }
                std::size_t count = 0, sold = 0;
                for (const auto& item : items) {
                    if (item.genre < 1 || item.genre > 4 || (item.detail != 1 && item.detail != 2) || item.category != category) continue;
                    ++count;
                    const auto list = data->offers(item.id);
                    sold += std::any_of(list.begin(), list.end(), [](const auto& o) { return !o.restricted && o.barter_item == 0; });
                }
                std::cout << " " << category << "=" << count << " món (bán ở NPC " << sold << ")";
            }
            std::cout << "\n";
        }
    std::cout << "thời_gian_nạp=" << ms << "ms\n";
    // Đi đường an toàn: số dịch vụ travel, các đích từ map 6 và quái theo map của ca chạy thật (6, 1, 38).
    const auto travel = data->services(ktmbot::contracts::NpcServiceKind::travel);
    std::set<int> travel_npcs;
    for (const auto& s : travel) travel_npcs.insert(s.npc);
    std::cout << "travel: " << travel.size() << " dịch vụ, " << travel_npcs.size() << " NPC\n";
    for (const auto& s : travel) if (s.map == 6) {
        std::cout << "travel map 6: npc=" << s.npc << " script=" << s.script << " to=" << s.to_map << " arrive=" << s.arrive.x << ","
                  << s.arrive.y << " price=" << s.price << " chọn";
        for (int sel : s.selections) std::cout << " " << sel;
        std::cout << "\n";
    }
    for (const int map : {6, 1, 38}) {
        std::cout << "map_spawns(" << map << "):";
        for (const auto& s : data->map_spawns(map)) std::cout << " " << s.monster << "(cấp " << s.level << (s.ordinary ? "" : ", đặc biệt") << ")";
        std::cout << "\n";
    }
    // Contract nội lực: loại và chi phí theo cấp của vài kỹ năng Minh Giáo và đòn thường.
    for (const int id : {194, 199, 205, 1}) {
        const auto* sk = data->skill(id);
        if (!sk) { std::cout << "chi_phí " << id << ": không có\n"; continue; }
        std::cout << "chi_phí " << id << ": cost_type=" << sk->cost_type << " cost(" << sk->cost.size() << "):";
        for (const int c : sk->cost) std::cout << " " << c;
        std::cout << "\n";
    }
    return 0;
}
