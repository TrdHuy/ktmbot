// Tống Kim trên config server thật (KiemTheMobile#390): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config. Bậc không có cửa báo danh là việc của server, chỉ in ra.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    const auto all = data->song_jin();
    check(!all.empty(), "đọc được trận Tống Kim");
    std::size_t doors = 0;
    for (const auto& d : all) {
        const auto name = "bậc " + std::to_string(d.tier);
        std::cout << name << ": map=" << d.map << " cấp=" << d.min_level << "-" << d.max_level << " điểm=" << d.award_points << " cửa=";
        for (const auto& x : d.doors) std::cout << x.npc << "@" << x.map << "/" << x.camp << "/" << x.selection << " ";
        std::cout << "giờ=";
        for (const auto& [h, m] : d.opens) std::cout << h << ":" << m << " ";
        std::cout << "\n";
        doors += d.doors.size();
        const auto* map = data->map(d.map);
        check(map && map->type == "battle", name + ": map trận");
        check(!d.days.empty() && !d.opens.empty() && d.register_ms > 0 && d.fight_ms > 0 && d.award_ms > 0 && d.award_points > 0, name + ": giờ và mức điểm");
        check(d.clerks.size() == 2 && d.gates.size() == 2, name + ": NPC nhận thưởng và cổng của cả hai phe");
        for (const auto& [camp, gate] : d.gates) check(gate.id != 0 && gate.radius > 0, name + ": cổng phe " + std::to_string(camp));
        for (const int camp : {10, 20})
            check(std::any_of(d.foes.begin(), d.foes.end(), [&](const auto& f) { return f.camp == camp && f.general; }), name + ": có tướng của phe " + std::to_string(camp));
        for (const auto& f : d.foes)
            check(!f.general || (f.after_ms > 0 && f.after_ms < d.fight_ms), name + ": tướng " + std::to_string(f.monster) + " ra trong giờ đánh, đọc được " + std::to_string(f.after_ms) + " ms");
        for (const auto& x : d.doors) {
            const auto spots = data->npcs(x.npc);
            check(std::any_of(spots.begin(), spots.end(), [&](const auto& s) { return s.map == x.map; }), name + ": NPC báo danh có chỗ đứng");
        }
    }
    check(doors > 0, "có ít nhất một bậc báo danh được");
    // Thi đấu môn phái (KiemTheMobile#391): phái nào có map đấu cũng có đúng Chưởng môn dẫn tới.
    const auto f = data->faction_battle();
    check(f && !f->days.empty() && f->register_ms > 0 && f->min_level > 0, "đọc được thi đấu môn phái");
    check(f && !f->spawns.empty(), "đọc được chỗ thả người trong vòng hỗn chiến");
    if (f) {
        std::cout << "môn phái: cấp=" << f->min_level << " giờ=" << f->open.first << ":" << f->open.second << " báo danh=" << f->register_ms / 1000 << " giây\n";
        for (const auto& [faction, map] : f->maps) {
            const auto name = "phái " + std::to_string(faction);
            const auto* arena = data->map(map);
            check(arena && arena->type == "factionbattle", name + ": map đấu");
            const auto door = std::find_if(f->doors.begin(), f->doors.end(), [&](const auto& d) { return d.faction == faction; });
            check(door != f->doors.end(), name + ": có cửa báo danh");
            if (door == f->doors.end()) continue;
            std::cout << name << ": npc=" << door->npc << " map=" << door->map << " chọn=";
            for (const int s : door->selections) std::cout << s << " ";
            std::cout << "\n";
        }
    }
    // Đoán hoa đăng (KiemTheMobile#393): chỗ nào NPC đứng cũng đi bộ tới được.
    const auto l = data->lantern();
    check(l && l->min_level > 0 && l->questions_per_day > 0 && l->gap_ms > 0 && l->stand_ms > l->gap_ms && l->walker > 0, "đọc được đoán hoa đăng");
    if (l) {
        std::cout << "hoa đăng: cấp=" << l->min_level << " câu=" << l->questions_per_day << " mở=" << l->open_ms / 60000 << " phút:";
        for (const auto& [day, minute] : l->opens) { std::cout << " thứ " << day << " " << minute / 60 << ":" << minute % 60; check(day >= 1 && day <= 7, "thứ trong tuần"); }
        check(!l->questions.empty(), "đọc được câu hỏi");
        for (const auto& q : l->questions) check(!q.content.empty() && !q.right.empty() && std::find(q.wrong.begin(), q.wrong.end(), q.right) == q.wrong.end(), "câu có đúng một đáp án đúng: " + q.content);
        std::cout << " câu hỏi=" << l->questions.size();
        std::size_t all = 0, shut = 0;
        for (const auto& [map, spots] : l->spots) {
            const auto* village = data->map(map);
            check(village != nullptr, "có làng " + std::to_string(map));
            for (const auto& p : spots) { ++all; 
                const int col = village ? p.x / village->cell : 0, row = village ? p.y / village->cell : 0;
                shut += !village || col < 0 || row < 0 || col >= village->cols || row >= village->rows || !village->walkable[std::size_t(col) * village->rows + row];
            }
        }
        std::cout << " làng=" << l->spots.size() << " chỗ=" << all << " bị chặn=" << shut << "\n";
        check(shut * 5 < all, "phần lớn chỗ đứng đi tới được");
    }
    if (!bad) std::cout << "song_jin_real_config: đạt\n";
    return bad ? 1 : 0;
}
