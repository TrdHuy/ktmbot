// Đo trên config server thật: nhận thư mục resources/Config qua tham số hoặc biến môi trường
// KTMBOT_SERVER_CONFIG. Không có thì thoát 77 (CTest ghi là bỏ qua).
#include "../contract/gamedata.hpp"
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
    std::cout << "thời_gian_nạp=" << ms << "ms\n";
    return 0;
}
