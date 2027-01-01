// Thương Hội trên config server thật (KiemTheMobile#388): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config. In nguồn của từng món phải nộp để đối chiếu.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>

namespace c = ktmbot::contracts;
int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    const auto def = data->firm();
    if (!def) {
        for (const int id : data->quests_of_kind(int(c::QuestKind::firm))) for (const auto& t : data->quest(id)->target_items)
            check(data->droppers(t.item).empty() && data->boxes_with(t.item).empty(), "server không có Thương Hội thì không có nguồn");
        std::cout << "server chưa có FirmTask.xml: coi như không có Thương Hội\n";
        return bad ? 1 : 77;
    }
    std::cout << "cấp=" << def->min_level << " uy danh=" << def->min_prestige << " lượt mỗi tuần=" << def->week_limit << " mốc=" << def->milestones.size() << "\n";
    check(def->min_level > 0 && def->min_prestige > 0 && def->week_limit > 0 && !def->milestones.empty(), "đủ số");
    for (const auto& m : def->milestones) check(m.count > 0 && m.count <= def->week_limit && (m.item == 0 || data->item(m.item)), "mốc " + std::to_string(m.count));
    const auto ids = data->quests_of_kind(int(c::QuestKind::firm));
    check(!ids.empty(), "có nhiệm vụ");
    std::set<int> places;
    for (const int id : ids) {
        const auto& q = *data->quest(id);
        for (const auto& n : data->npcs(q.accept_npc)) if (data->map(n.map)) places.insert(n.map);
        check(q.accept_npc > 0 && q.accept_npc == q.finish_npc && !data->npcs(q.accept_npc).empty(), "NPC của " + std::to_string(id));
        check(q.target_items.size() == 1 && data->item(q.target_items[0].item), "món của " + std::to_string(id));
        std::cout << id << " loại=" << int(q.target) << " cấp=" << q.min_level << "-" << q.max_level << " món=" << (q.target_items.empty() ? 0 : q.target_items[0].item) << "x" << q.target_count;
        if (q.finish_map > 0) {   // DestMapCode dương: phải giao trong Tống Kim, nên NPC trả phải đứng ở map của mọi trận
            std::cout << " giao trong Tống Kim";
            const auto spots = data->npcs(q.finish_npc);
            for (const auto& b : data->song_jin())
                check(std::any_of(spots.begin(), spots.end(), [&](const auto& n) { return n.map == b.map; }), "map " + std::to_string(b.map) + " có NPC trả của " + std::to_string(id));
        }
        if (q.target == c::QuestTarget::transfer_item && !q.target_items.empty()) {
            std::cout << " quái rơi:";
            for (const int m : data->droppers(q.target_items[0].item)) std::cout << " " << m;
            std::cout << " rương:";
            for (const int b : data->boxes_with(q.target_items[0].item)) std::cout << " " << b;
            const auto from = data->droppers(q.target_items[0].item);
            const auto drops = [&](const std::vector<c::XoyoFoe>& foes) { return std::any_of(foes.begin(), foes.end(), [&](const auto& f) { return std::binary_search(from.begin(), from.end(), f.monster); }); };
            std::set<std::pair<int, int>> valley, hall;   // (độ khó, map); (cấp thấp nhất của cửa, map)
            if (const auto x = data->xoyo()) for (const auto& s : x->maps) if (s.kill_only && drops(s.foes)) valley.insert({s.difficulty, s.map});
            if (const auto h = data->bai_hu_tang()) for (const auto& d : h->doors) {
                std::set<int> seen;
                for (int map = d.map; map && seen.insert(map).second;) {
                    const auto s = std::find_if(h->stages.begin(), h->stages.end(), [&](const auto& t) { return t.map == map; });
                    if (s == h->stages.end()) break;
                    if (drops(s->foes)) hall.insert({d.min_level, map});
                    map = s->next_map;
                }
            }
            for (const auto& [hard, map] : valley) std::cout << " TiêuDao(độ " << hard << ", map " << map << ")";
            for (const auto& [level, map] : hall) std::cout << " BạchHổ(cửa " << level << ", map " << map << ")";
            int pirates = 0;
            for (const int other : data->quests_of_kind(int(c::QuestKind::pirate))) for (const auto& r : data->quest(other)->reward.items) if (r.item == q.target_items[0].item) ++pirates;
            if (pirates) std::cout << " HảiTặc(" << pirates << " nhiệm vụ)";
        }
        if (q.target == c::QuestTarget::collect) {
            int points = 0;
            std::cout << " map=" << q.target_map << " con canh:";
            for (const auto& p : data->grow_points(q.target_id)) if (p.map == q.target_map) {
                ++points; int guards = 0; std::int64_t hp = 0; std::uint64_t respawn = 0;
                for (const auto& s : data->map_spawns(q.target_map)) if (!s.ordinary) for (const auto& a : s.areas)
                    if (std::hypot(double(a.at.x - p.at.x), double(a.at.y - p.at.y)) <= data->seek_range(s.monster).value_or(0) + a.radius) { guards += a.count; hp += s.max_hp; respawn = s.respawn_ms; }
                std::cout << " " << guards << "(máu " << hp << ", mọc lại " << respawn << " ms)";
                check(!guards || respawn > 0, "con canh có lúc mọc lại");
            }
            check(points > 0, "có điểm hái cho " + std::to_string(id));
        }
        std::cout << "\n";
    }
    // Rương nào mở ra được món phải nộp thì đúng là rương ngẫu nhiên bot mở được.
    for (const int id : ids) for (const auto& t : data->quest(id)->target_items) for (const int b : data->boxes_with(t.item))
        check(data->item(b) && data->item(b)->random_box.free_slots > 0, "rương " + std::to_string(b));
    std::cout << "NPC ở " << places.size() << " map\n";
    if (!bad) std::cout << "gamedata_firm_real_config=PASS\n";
    return bad ? 1 : 0;
}
