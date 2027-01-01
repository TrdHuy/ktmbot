// Quân doanh trên config server thật (KiemTheMobile#396): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config. Dữ liệu trước KiemTheMobile#459 chỉ là mẫu: phải coi như không có hoạt động, không lỗi nạp.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace c = ktmbot::contracts;
int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    const auto d = data->military_camp();
    if (!d) { std::cout << "gamedata military_camp real config: không có Quân doanh (dữ liệu trước KiemTheMobile#459): PASS\n"; return 0; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    const auto* town = data->map(d->gate_map);
    std::cout << "cấp=" << d->min_level << " lượt ngày=" << d->rounds_per_day << " mức chính tuyến mỗi tuần=" << d->main_awards << " đội từ=" << d->min_members << " npc=" << d->gate_npc << " ở map=" << d->gate_map << " (" << d->gate.x << "," << d->gate.y << ")\n";
    check(town && !town->copy_scene && town->team.create && town->team.invite && town->team.leave, "chỗ hẹn lập và rời đội được");
    std::set<c::CampTaskKind> kinds;
    std::set<int> maps, choices;
    for (const auto& e : d->events) {
        std::size_t tasks = 0;
        for (const auto& s : e.stages) tasks += s.tasks.size();
        std::cout << e.name << ": map=" << e.map << " lựa chọn=" << (e.selections.empty() ? 0 : e.selections.front()) << " tầng=" << e.stages.size() << " nhiệm vụ=" << tasks << " dòng thưởng=" << e.awards.size()
                  << " ra bằng npc=" << e.leave_npc << " số bước=" << e.leave.size() << "\n";
        const auto* m = data->map(e.map);
        check(m && m->allow_attack && e.map != d->gate_map, e.name + ": đánh được");
        check(!e.selections.empty() && choices.insert(e.selections.front()).second && maps.insert(e.map).second, e.name + ": mỗi phó bản một map, một lựa chọn");
        check(!e.leave.empty(), e.name + ": có NPC đưa ra");
        for (const bool main : {true, false}) check(std::any_of(e.awards.begin(), e.awards.end(), [&](const auto& a) { return a.main == main && a.min_level <= d->min_level && a.exp > 0; }), e.name + ": cấp nào cũng có thưởng");
        for (const auto& s : e.stages) for (const auto& t : s.tasks) {
            kinds.insert(t.kind);
            for (const auto& f : t.foes) check(f.hp + f.hp_per_level * d->min_level > 0 && data->seek_range(f.monster).has_value(), t.name + ": quái có trong danh mục");
            for (const auto& [item, count] : t.items) check(data->item(item) != nullptr && count > 0, t.name + ": món có trong danh mục");
            for (const int id : t.after) check(std::any_of(s.tasks.begin(), s.tasks.end(), [&](const auto& o) { return o.id == id; }), t.name + ": nhiệm vụ trước có trong tầng");
        }
    }
    check(kinds.contains(c::CampTaskKind::loot) && kinds.contains(c::CampTaskKind::unlucky), "dữ liệu mới có quái rơi đồ và đoán số xui");
    check(d->rounds_per_day > 0 && d->min_members > 1, "lượt mỗi ngày, số người tối thiểu");
    std::cout << "gamedata military_camp real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
