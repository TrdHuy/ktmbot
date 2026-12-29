// player_only_skills với config server thật (KiemTheMobile#336): với mọi nhánh, chiêu chỉ để người chơi bấm không trùng chiêu bot tự ra
// (attack_skills, support_skills), và in thanh trống sẽ nhận gì. Đối số 1: resources/Config; không có thì bỏ qua (mã 77).
#include "../contract/combat.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <algorithm>
#include <iostream>
#include <string>

using namespace ktmbot;
namespace k = ktmbot::gameplay::combat;
static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static bool has(const std::vector<int>& list, int id) { return std::find(list.begin(), list.end(), id) != list.end(); }

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]).empty()) { std::cout << "player_skills_real_config: bỏ qua (không có KTMBOT_SERVER_CONFIG)\n"; return 77; }
    std::string error;
    const auto data = gamedata::load_game_data(argv[1], error);
    if (!data) { std::cerr << "không nạp được config: " << error << "\n"; return 1; }
    bool tang_mon = false;
    for (const auto& faction : data->factions())
        for (const auto& route : faction.routes) {
            k::CastContext ctx;
            ctx.faction = faction.id; ctx.route = route.id;
            // Đã học mọi chiêu của nhánh, cầm đúng vũ khí mà chiêu đánh đầu tiên của nhánh đòi.
            for (const int id : route.skills) {
                ctx.learned[id] = 1;
                if (const auto* def = data->skill(id); def && def->damage && def->weapon_limit && ctx.weapon_category == -1)
                    ctx.weapon_category = def->weapon_limit;
            }
            const auto player = k::player_only_skills(*data, ctx);
            // Không loại vũ khí nào làm bot ra các chiêu này.
            std::vector<int> bot;
            for (const int id : route.skills)
                if (const auto* def = data->skill(id)) {
                    auto armed = ctx; armed.weapon_category = def->weapon_limit;
                    for (const int used : k::attack_skills(*data, armed)) bot.push_back(used);
                    for (const int used : k::support_skills(*data, armed)) bot.push_back(used);
                }
            auto attack = k::attack_skills(*data, ctx);
            if (data->basic_attack() && !attack.empty()) attack.pop_back();
            auto wanted = attack;
            for (const int id : k::support_skills(*data, ctx)) if (!data->skill(id)->aura) wanted.push_back(id);
            for (const int id : player) wanted.push_back(id);
            std::cout << "phái " << faction.id << " nhánh " << route.id << ": player_only=";
            for (const int id : player) {
                const auto* def = data->skill(id);
                std::cout << " " << id << (def->target_enemy ? "(khống chế" : "(khinh công") << ",cấp " << def->require_level
                          << ",vũ khí " << def->weapon_limit << ")";
                check(!has(bot, id), "bot tự ra chiêu " + std::to_string(id));
            }
            std::cout << "; thanh=";
            const auto bar = k::fill_skill_bar({}, wanted);
            for (const int id : bar) std::cout << " " << id;
            std::cout << "\n";
            // Ca chạy thật của contract: Đường Môn đã học 64 và 71, cùng các chiêu đánh tới cấp 50.
            if (has(player, 64) && has(player, 71)) {
                tang_mon = true;
                auto real = ctx; real.learned.clear();
                for (const int id : route.skills)
                    if (const auto* def = data->skill(id); def && def->require_level <= 50) real.learned[id] = 1;
                auto used = k::attack_skills(*data, real);
                used.pop_back();
                for (const int id : k::support_skills(*data, real)) if (!data->skill(id)->aura) used.push_back(id);
                for (const int id : k::player_only_skills(*data, real)) used.push_back(id);
                std::cout << "  tới cấp 50, thanh trống:";
                for (const int id : k::fill_skill_bar({}, used)) std::cout << " " << id;
                std::cout << "\n";
            }
        }
    check(tang_mon, "có nhánh đặt cả 64 và 71");
    return failures ? 1 : 0;
}
