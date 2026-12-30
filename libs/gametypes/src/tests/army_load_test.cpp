// Tiêu chí xong của contract B5 (GameData::quests_of_kind, architecture §9): nhiệm vụ theo TaskClass đọc từ
// SystemTasks.xml của server lúc nạp, không danh sách tay. Tắt mặc định sau cờ KTMBOT_B5_CRITERIA; PR cài đặt bộ đọc bỏ
// điều kiện. Config thu nhỏ dùng đúng tên file và thuộc tính của server thật (bundle/resources KT_Task/SystemTasks.xml);
// mã nhiệm vụ, NPC, quái chỉ là dữ liệu test.
#include "../contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace ktmbot;
using contracts::QuestKind;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

static const char* kMapConfig = R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps>
  <Map ID="6" MapCode="town" Name="Thị trấn" Width="80" Height="80" MapLevel="1" />
  <Map ID="35" MapCode="wild" Name="Dã ngoại" Width="80" Height="80" MapLevel="5" />
</Maps></Config>)";

static std::string map_setting(bool copy) {
    return std::string(R"(<?xml version="1.0" encoding="utf-8"?><Map><Base IsCopyScene=")") + (copy ? "true" : "false") +
           R"(" /><Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills="" /></Map>)";
}

// 80x80, ô 20 -> 4x4 ô; mọi ô đi được trừ ô (3,3).
static std::string obs() { std::string m(16, '\1'); m[3 * 4 + 3] = '\0'; return m; }

static std::string monsters_on_map(int code) {
    return R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters>
  <Monster ID="11" Code=")" + std::to_string(code) + R"(" X="30" Y="50" Radius="15" Num="20" />
  <Monster ID="12" Code=")" + std::to_string(code) + R"(" X="50" Y="30" Radius="15" Num="5" />
</Monsters></Map>)";
}

static std::string monster_catalog(int code, const char* name) {
    return R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters>
  <Monster ID=")" + std::to_string(code) + R"(" Name=")" + name + R"(" MonsterType="0" SeekRange="600" Level="5" />
  <Monster ID="9001" Name="Boss" MonsterType="1" SeekRange="600" Level="9" />
</Monsters></Config>)";
}

// Chính tuyến 119-120 và Nghĩa Quân (TaskClass 2) như SystemTasks.xml thật: 7001 trước 7000 trong file để kiểm thứ tự
// ID tăng dần; 7378 chế đồ (TargetType 10, PropsName 265). extra là nhiệm vụ Nghĩa Quân server thêm sau.
static std::string tasks(int monster, bool extra = false) {
    std::string out = R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks>
  <Task ID="119" TaskClass="0" PrevTask="118" NextTask="120" MinLevel="5" SourceNPC="3583" SourceMapCode="-4" DestNPC="3583" DestMapCode="-4" TargetType="0" TargetNPC="3583" TargetMapCode="-4" PropsName="" FallPercent="0" TargetNum="0" />
  <Task ID="120" TaskClass="0" PrevTask="119" NextTask="0" MinLevel="5" SourceNPC="3583" SourceMapCode="-4" DestNPC="3583" DestMapCode="-4" TargetType="2" TargetNPC=")" + std::to_string(monster) + R"(" TargetMapCode="-4" PropsName="2917" FallPercent="50" TargetNum="8" />
  <Task ID="7001" TaskClass="2" Title="Thợ Đào Đất" PrevTask="-1" NextTask="0" MinLevel="20" MaxLevel="29" SexCondition="0" OccupCondition="0" SourceNPC="3573" SourceMapCode="-5" DestNPC="3573" DestMapCode="-5" TargetType="1" TargetNPC=")" + std::to_string(monster) + R"(" TargetMapCode="35" FallPercent="50" TargetNum="24" Taskaward="" BacKhoa="550" Bac="0" DongKhoa="0" Experienceaward="16000" Point2="10" />
  <Task ID="7000" TaskClass="2" Title="Thợ Xếp Đá" PrevTask="-1" NextTask="0" MinLevel="20" MaxLevel="29" SexCondition="0" OccupCondition="0" SourceNPC="3573" SourceMapCode="-5" DestNPC="3573" DestMapCode="-5" TargetType="1" TargetNPC=")" + std::to_string(monster) + R"(" TargetMapCode="35" FallPercent="50" TargetNum="24" Taskaward="" BacKhoa="550" Bac="0" DongKhoa="0" Experienceaward="16000" Point2="10" />
  <Task ID="7378" TaskClass="2" Title="Thu Thập 2 Ma Đao Thạch Cấp 1" PrevTask="-1" NextTask="0" MinLevel="20" MaxLevel="150" SexCondition="0" OccupCondition="0" SourceNPC="3573" SourceMapCode="0" DestNPC="3573" DestMapCode="0" TargetType="10" TargetNPC="2047" TargetMapCode="54" PropsName="265" FallPercent="50" TargetNum="2" Taskaward="" BacKhoa="820" Bac="0" DongKhoa="0" Experienceaward="30000" Point2="10" />
  <Task ID="2994" TaskClass="4" PrevTask="-1" NextTask="0" MinLevel="20" SourceNPC="2994" SourceMapCode="-5" DestNPC="2994" DestMapCode="-5" TargetType="1" TargetNPC=")" + std::to_string(monster) + R"(" TargetMapCode="35" PropsName="" FallPercent="0" TargetNum="5" />
)";
    if (extra)
        out += R"(  <Task ID="7100" TaskClass="2" Title="Mới" PrevTask="-1" NextTask="0" MinLevel="30" MaxLevel="39" SourceNPC="3573" SourceMapCode="-5" DestNPC="3573" DestMapCode="-5" TargetType="1" TargetNPC=")" + std::to_string(monster) + R"(" TargetMapCode="35" FallPercent="50" TargetNum="30" Experienceaward="20000" />
)";
    return out + "</Tasks></Config>";
}

static const char* kSkills = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
  <Skill ID="2" Type="1" FactionID="3" SubID="1" WeaponLimit="1" TargetType="enemy" IsBasicWeaponSkill="false" IsMelee="false" IsPhysical="false" IsDamageSkill="true" AttackRadius="400" RequireLevel="10" Properties="fire" />
</Config>)";

static const char* kSkillProps = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
  <Skill Name="fire"><Symbol Name="firedamage_v"><SkillLevelValue Level="1" Value="10" /></Symbol></Skill>
</Config>)";

static void build(const fs::path& root, int monster, const char* name, bool extra = false) {
    put(root / "Config/KT_Map/MapConfig.xml", kMapConfig);
    put(root / "Config/KT_Task/SystemTasks.xml", tasks(monster, extra));
    put(root / "Config/KT_Monster/Monsters.xml", monster_catalog(monster, name));
    put(root / "Config/KT_Skill/SkillData.xml", kSkills);
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", kSkillProps);
    for (const char* code : {"town", "wild"}) {
        const fs::path m = root / "MapConfig" / code;
        put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
        put(m / "Obs.txt", obs());
        put(m / "MapSetting.xml", map_setting(false));
    }
    put(root / "MapConfig/town/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs><NPC Code="3500" Name="Tửu lâu" X="10" Y="10" /></NPCs></Map>)");
    put(root / "MapConfig/wild/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs><NPC Code="3583" Name="Hứa Sĩ Vĩ" X="20" Y="20" /></NPCs></Map>)");
    put(root / "MapConfig/town/teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports><Teleport Code="1" To="35" ToX="15" ToY="15" X="60" Y="60" Radius="100" /></Teleports></Map>)");
    put(root / "MapConfig/wild/teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports><Teleport Code="2" To="6" ToX="45" ToY="45" X="5" Y="5" Radius="100" /></Teleports></Map>)");
    put(root / "MapConfig/town/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
    put(root / "MapConfig/wild/Monsters.xml", monsters_on_map(monster));
}

int main() {
    const fs::path root = fs::temp_directory_path() / ("ktmbot-gamedata-army-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    build(root, 2010, "Thợ Xếp Đá");
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    check(data != nullptr, "nạp config thu nhỏ");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(root); return 1; }

    const auto army = data->quests_of_kind(int(QuestKind::army));
    check(army == std::vector<int>({7000, 7001, 7378}), "Nghĩa Quân: mọi nhiệm vụ TaskClass 2, ID tăng dần");
    bool same_kind = true, same_npc = true;
    for (int id : army) {
        const auto* q = data->quest(id);
        same_kind = same_kind && q && q->kind == int(QuestKind::army);
        same_npc = same_npc && q && q->accept_npc == 3573 && q->finish_npc == 3573;
    }
    check(same_kind, "quest(id) của từng ID có kind army");
    check(same_npc, "NPC nhận, trả lấy từ SourceNPC, DestNPC");
    const auto* craft = data->quest(7378);
    check(craft && craft->target == contracts::QuestTarget::crafting && craft->target_items.size() == 1 &&
          craft->target_items[0].item == 265 && craft->target_count == 2 && craft->max_level == 150,
          "nhiệm vụ chế đồ: PropsName, TargetNum, MaxLevel");
    check(data->quests_of_kind(int(QuestKind::main)) == std::vector<int>({119, 120}), "chính tuyến theo loại");
    check(data->quests_of_kind(int(QuestKind::pirate)) == std::vector<int>({2994}), "loại khác không lẫn vào Nghĩa Quân");
    check(data->quests_of_kind(int(QuestKind::firm)).empty() && data->quests_of_kind(99).empty(), "loại không có nhiệm vụ thì rỗng");
    check(data->main_line() == std::vector<int>({119, 120}), "main_line không đổi");

    // Server thêm nhiệm vụ Nghĩa Quân: nạp lại thấy ngay, không có danh sách phải sửa.
    fs::remove_all(root);
    build(root, 2010, "Thợ Xếp Đá", true);
    auto updated = gamedata::load_game_data(root, error);
    check(updated && updated->quests_of_kind(int(QuestKind::army)) == std::vector<int>({7000, 7001, 7100, 7378}),
          "nhiệm vụ mới có trong danh sách sau khi nạp lại");
    check(updated && updated->quest(7100) && updated->quest(7100)->min_level == 30, "nhiệm vụ mới đủ trường");

    fs::remove_all(root);
    if (failures == 0) std::cout << "gamedata-army=PASS\n";
    return failures == 0 ? 0 : 1;
}
