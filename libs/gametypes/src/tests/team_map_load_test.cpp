// Tiêu chí xong của contract B6 cho bộ đọc (architecture §9): quyền tổ đội của map (MapInfo::team) đọc từ thẻ <Team>
// của MapSetting.xml như server (GameMap.cs:375-381), thay bảng map viết tay trong party.txt của lượt chạy QA. Chỉ
// build khi bật -DKTMBOT_B6_CRITERIA=ON; PR cài đặt bộ đọc bỏ cờ cho test này.
// Ca đổi config: server đổi một cờ trong MapSetting.xml thì nạp lại thấy ngay, không sửa code.
#include "../contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace ktmbot;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

static const char* kMapConfig = R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps>
  <Map ID="6" MapCode="town" Name="Thị trấn" Width="80" Height="80" MapLevel="1" />
  <Map ID="35" MapCode="wild" Name="Dã ngoại" Width="80" Height="80" MapLevel="5" />
  <Map ID="40" MapCode="arena" Name="Lôi đài" Width="80" Height="80" MapLevel="1" />
</Maps></Config>)";

// Thẻ <Team> đúng tên thuộc tính của MapConfig/*/MapSetting.xml thật.
static std::string setting(const std::string& team) {
    return R"(<?xml version="1.0" encoding="utf-8"?><MapSetting><Base IsCopyScene="false" FreePK="false" AllowPK="false" />
<Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills="" />)" + team + "</MapSetting>";
}
static std::string team(bool allow, bool create, bool invite, bool kick, bool leave, bool join, bool change) {
    auto b = [](bool v) { return v ? "\"true\"" : "\"false\""; };
    return std::string("<Team AllowTeam=") + b(allow) + " AllowCreateTeam=" + b(create) + " AllowInviteToTeam=" + b(invite) +
           " AllowKickFromTeam=" + b(kick) + " AllowLeaveTeam=" + b(leave) + " AllowJoinTeam=" + b(join) +
           " AllowChangeTeamLeader=" + b(change) + " />";
}

static void build(const fs::path& root, bool town_create) {
    put(root / "Config/KT_Map/MapConfig.xml", kMapConfig);
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks /></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
</Config>)");
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
</Config>)");
    for (const char* code : {"town", "wild", "arena"}) {
        const fs::path m = root / "MapConfig" / code;
        put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
        put(m / "Obs.txt", std::string(16, '\1'));
        put(m / "npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs /></Map>)");
        put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
        put(m / "Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
    }
    // town: mọi quyền (trừ create theo tham số); wild: cho đội nhưng cấm rời, đổi đội trưởng; arena: không có thẻ <Team>.
    put(root / "MapConfig/town/MapSetting.xml", setting(team(true, town_create, true, true, true, true, true)));
    put(root / "MapConfig/wild/MapSetting.xml", setting(team(true, true, true, false, false, true, false)));
    put(root / "MapConfig/arena/MapSetting.xml", setting(""));
}

int main() {
    const fs::path root = fs::temp_directory_path() / ("ktmbot-team-map-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    build(root, true);
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    check(data != nullptr, "nạp config thu nhỏ");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(root); return 1; }

    const auto* town = data->map(6);
    const auto* wild = data->map(35);
    const auto* arena = data->map(40);
    check(town && wild && arena, "đủ ba map");
    if (town && wild && arena) {
        const auto& t = town->team;
        check(t.allow && t.create && t.invite && t.join && t.leave && t.kick && t.change_leader, "town: mọi quyền tổ đội true");
        const auto& w = wild->team;
        check(w.allow && w.create && w.invite && w.join && !w.leave && !w.kick && !w.change_leader,
              "wild: đọc đúng từng thuộc tính (AllowLeaveTeam, AllowKickFromTeam, AllowChangeTeamLeader = false)");
        const auto& a = arena->team;
        check(!a.allow && !a.create && !a.invite && !a.join && !a.leave && !a.kick && !a.change_leader,
              "thiếu thẻ <Team> thì mọi quyền false, nạp vẫn được");
    }

    // Server đổi config: town cấm lập đội thì nạp lại thấy ngay.
    const auto before = data->source_sha();
    build(root, false);
    auto updated = gamedata::load_game_data(root, error);
    check(updated && updated->map(6) && !updated->map(6)->team.create && updated->map(6)->team.invite,
          "đổi AllowCreateTeam trong MapSetting.xml thì nạp lại thấy ngay");
    check(updated && updated->source_sha() != before, "MapSetting.xml tính vào source_sha");

    fs::remove_all(root);
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "gamedata_team_map PASS\n";
    return 0;
}
