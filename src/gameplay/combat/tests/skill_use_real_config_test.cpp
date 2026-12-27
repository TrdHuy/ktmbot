// support_skills với config server thật (KiemTheMobile#336): SkillDef::target_self đọc từ SkillData.xml, và hai vòng sáng của ca thật QA 175
// (Tôi Độc Thuật 61, A La Hán Thần Công 25) được chọn. Đối số 1: resources/Config; không có thì bỏ qua (mã 77).
#include "../contract/combat.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <algorithm>
#include <iostream>
#include <string>

using namespace ktmbot;
static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]).empty()) { std::cout << "skill_use_real_config: bỏ qua (không có KTMBOT_SERVER_CONFIG)\n"; return 77; }
    std::string error;
    const auto data = gamedata::load_game_data(argv[1], error);
    if (!data) { std::cerr << "không nạp được config: " << error << "\n"; return 1; }
    for (const int id : {61, 25, 177}) check(data->skill(id) && data->skill(id)->target_self, "target_self của " + std::to_string(id));
    for (const int id : {24, 21, 98}) check(data->skill(id) && !data->skill(id)->target_self, "không phải target_self: " + std::to_string(id));
    int with_aura = 0;
    bool poison = false, arhat = false;
    for (const auto& faction : data->factions())
        for (const auto& route : faction.routes) {
            gameplay::combat::CastContext ctx;
            ctx.faction = faction.id; ctx.route = route.id;
            for (const int id : route.skills)
                if (const auto* def = data->skill(id); def && def->require_level <= 50) ctx.learned[id] = 1;
            const auto skills = gameplay::combat::support_skills(*data, ctx);
            std::cout << "phái " << faction.id << " nhánh " << route.id << ":";
            for (const int id : skills) std::cout << " " << id;
            std::cout << "\n";
            if (skills.empty()) continue;
            with_aura += data->skill(skills.front())->aura;
            poison = poison || skills.front() == 61;
            arhat = arhat || skills.front() == 25;
            for (std::size_t i = 1; i < skills.size(); ++i) check(!data->skill(skills[i])->aura, "chỉ một vòng sáng");
        }
    check(with_aura > 0 && poison && arhat, "có nhánh dùng 61 và nhánh dùng 25");
    return failures ? 1 : 0;
}
