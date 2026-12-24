// Đo trên config server thật: nhận thư mục resources/Config qua tham số hoặc biến môi trường
// KTMBOT_SERVER_CONFIG. Không có thì thoát 77 (CTest ghi là bỏ qua).
#include "../contract/gamedata.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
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
    return 0;
}
