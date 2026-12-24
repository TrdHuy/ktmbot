// Tiêu chí xong của PR cài đặt bộ đọc (contract nội lực, architecture §9): SkillDef::cost_type và SkillDef::cost đọc từ
// SkillData.xml và SkillPropertiesLua.xml, nội suy theo cấp đúng như server (SkillConfigAttribute.MakeChildLevel,
// SkillConfigAttribute.cs:110-159; SkillDataEx.cs:407-455). Chỉ build khi bật -DKTMBOT_MANA_CRITERIA=ON; PR cài đặt bỏ
// cờ cho test này. 194 và 199 chép đúng mốc của config server QA (Minh Giáo nhánh chùy); 900, 901 là mốc giả để thử
// cấp dưới mốc đầu, kéo dài sau mốc cuối và một mốc duy nhất. Ca đổi config: server đổi mốc thì nạp lại thấy ngay.
#include "../contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using namespace ktmbot;

static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

// Đòn thường 1 giữ đúng mẫu load_attack đang nhận (b3_load_test.cpp). 3 (sinh lực) trỏ tới Properties không có trong
// file; 4 không ghi SkillCostType.
static const char* kSkills = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
  <Skill ID="194" Type="1" FactionID="0" SubID="0" WeaponLimit="16" TargetType="enemy" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" AttackRadius="80" RequireLevel="10" MaxSkillLevel="20" SkillCostType="1" Properties="kaitianshi" />
  <Skill ID="199" Type="1" FactionID="0" SubID="0" WeaponLimit="0" TargetType="enemy" IsMelee="false" IsPhysical="true" IsDamageSkill="true" IsArua="false" AttackRadius="520" RequireLevel="30" MaxSkillLevel="20" SkillCostType="1" Properties="kunhuyunxiao" />
  <Skill ID="900" Type="1" FactionID="0" SubID="0" WeaponLimit="0" TargetType="enemy" IsDamageSkill="true" AttackRadius="300" RequireLevel="1" MaxSkillLevel="20" SkillCostType="2" Properties="giamoc" />
  <Skill ID="901" Type="1" FactionID="0" SubID="0" WeaponLimit="0" TargetType="enemy" IsDamageSkill="true" AttackRadius="300" RequireLevel="1" MaxSkillLevel="20" SkillCostType="1" Properties="motmoc" />
  <Skill ID="3" Type="1" FactionID="0" SubID="0" WeaponLimit="0" TargetType="enemy" IsDamageSkill="true" AttackRadius="300" RequireLevel="1" MaxSkillLevel="20" SkillCostType="0" Properties="khongco" />
  <Skill ID="4" Type="1" FactionID="0" SubID="0" WeaponLimit="0" TargetType="enemy" IsDamageSkill="true" AttackRadius="300" RequireLevel="1" MaxSkillLevel="20" Properties="motmoc" />
</Config>)";

// kaitianshi giữ cả symbol khác và Value ID="2" để chắc chỉ lấy skill_cost_v, Value ID="1".
static std::string skill_props(int kaitianshi_level1) {
    return std::string(R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
  <Skill Name="kaitianshi">
    <Symbol Name="appenddamage_p"><Value ID="1"><SkillLevelValue Level="1" Value="100" /><SkillLevelValue Level="20" Value="170" /></Value></Symbol>
    <Symbol Name="skill_cost_v">
      <Value ID="1">
        <SkillLevelValue Level="20" Value="20" />
        <SkillLevelValue Level="1" Value=")") + std::to_string(kaitianshi_level1) + R"(" />
        <SkillLevelValue Level="21" Value="20" />
      </Value>
      <Value ID="2"><SkillLevelValue Level="1" Value="999" /></Value>
    </Symbol>
  </Skill>
  <Skill Name="kunhuyunxiao">
    <Symbol Name="skill_cost_v"><Value ID="1"><SkillLevelValue Level="1" Value="10" /><SkillLevelValue Level="10" Value="50" /><SkillLevelValue Level="11" Value="50" /></Value></Symbol>
  </Skill>
  <Skill Name="giamoc">
    <Symbol Name="skill_cost_v"><Value ID="1"><SkillLevelValue Level="5" Value="10" /><SkillLevelValue Level="7" Value="16" /></Value></Symbol>
  </Skill>
  <Skill Name="motmoc">
    <Symbol Name="skill_cost_v"><Value ID="1"><SkillLevelValue Level="1" Value="7" /></Value></Symbol>
  </Skill>
</Config>)";
}

static void build(const fs::path& root, int kaitianshi_level1) {
    put(root / "Config/KT_Map/MapConfig.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps><Map ID="38" MapCode="wild" Name="Dã ngoại" Width="80" Height="80" MapLevel="10" /></Maps></Config>)");
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks /></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", kSkills);
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", skill_props(kaitianshi_level1));
    const fs::path m = root / "MapConfig" / "wild";
    put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
    put(m / "Obs.txt", std::string(16, '\1'));
    put(m / "MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Base IsCopyScene="false" /><Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills="" /></Map>)");
    put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
    put(m / "Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
    put(m / "npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs /></Map>)");
}

static std::vector<int> repeat(std::vector<int> head, int value) {
    while (head.size() < 50) head.push_back(value);
    return head;
}

int main() {
    const fs::path base = fs::temp_directory_path() / ("ktmbot-skill-cost-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    const fs::path root = base / "resources" / "Config";
    build(root, 2);
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    check(data != nullptr, "nạp config thu nhỏ có SkillPropertiesLua.xml: " + error);
    if (!data) { fs::remove_all(base); return 1; }

    const auto* k194 = data->skill(194);
    check(k194 && k194->cost_type == 1, "194: SkillCostType 1 (nội lực)");
    // Mốc 1:2, 20:20, 21:20 như config thật. Giữa hai mốc: 2 + 18/19 * (L - 1) tính bằng float rồi cắt phần lẻ.
    const std::vector<int> want194 = repeat({2, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20}, 20);
    check(k194 && k194->cost == want194, "194: chi phí theo cấp 1..50 (cấp 2 là 2 vì 2,947 cắt còn 2; cấp 21..50 là 20)");

    const auto* k199 = data->skill(199);
    const std::vector<int> want199 = repeat({10, 14, 18, 23, 27, 32, 36, 41, 45, 50}, 50);
    check(k199 && k199->cost_type == 1 && k199->cost == want199, "199: mốc 1:10, 10:50, 11:50 như config thật");

    // Cấp dưới mốc đầu là 0; sau mốc cuối kéo tiếp theo độ dốc đoạn cuối (3 mỗi cấp), không dừng ở mốc cuối.
    const auto* k900 = data->skill(900);
    std::vector<int> want900{0, 0, 0, 0, 10, 13, 16};
    while (want900.size() < 50) want900.push_back(want900.back() + 3);
    check(k900 && k900->cost_type == 2 && k900->cost == want900, "900: thể lực, dưới mốc đầu 0, kéo dài sau mốc cuối");
    check(k900 && k900->cost.size() == 50 && k900->cost.back() == 145, "900: cấp 50 là 16 + 3 * 43");

    const auto* k901 = data->skill(901);
    check(k901 && k901->cost == std::vector<int>(50, 7), "901: một mốc thì mọi cấp bằng mốc đó");

    const auto* k1 = data->skill(1);
    check(k1 && k1->cost_type == 1 && k1->cost.empty(), "đòn thường normalattack: không có skill_cost_v nên không tốn");
    check(data->basic_attack() && data->basic_attack()->id == 1, "đòn thường vẫn nạp như cũ");
    const auto* k3 = data->skill(3);
    check(k3 && k3->cost_type == 0 && k3->cost.empty(), "Properties không có trong file: cost rỗng, giữ cost_type 0");
    const auto* k4 = data->skill(4);
    check(k4 && k4->cost_type == -1 && k4->cost == std::vector<int>(50, 7), "thiếu SkillCostType: cost_type -1");

    // Server đổi mốc đầu của kaitianshi: nạp lại thấy ngay, không sửa code, không danh sách kỹ năng.
    build(root, 4);
    auto changed = gamedata::load_game_data(root, error);
    check(changed && changed->skill(194) && !changed->skill(194)->cost.empty() && changed->skill(194)->cost.front() == 4, "đổi SkillPropertiesLua.xml thì chi phí đổi");
    check(changed && data->source_sha() != changed->source_sha(), "SkillPropertiesLua.xml tính vào source_sha");

    fs::remove_all(base);
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "gamedata-skill-cost=PASS\n";
    return 0;
}
