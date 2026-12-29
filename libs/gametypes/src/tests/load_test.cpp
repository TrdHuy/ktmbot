// Test hành vi của load_game_data (tiêu chí xong cho cài đặt module gamedata, architecture §9).
// Dựng một config server thu nhỏ trong thư mục tạm, đúng tên file và thuộc tính của server thật.
// Ca "Gấu Bố": server đổi mã quái của nhiệm vụ thì nạp lại là thấy quái mới, không có danh sách nào phải sửa.
#include "../contract/gamedata.hpp"
#include <cstdio>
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

static std::string tasks(int monster) {
    return R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks>
  <Task ID="119" TaskClass="0" PrevTask="118" NextTask="120" MinLevel="5" SourceNPC="3583" SourceMapCode="-4" DestNPC="3583" DestMapCode="-4" TargetType="0" TargetNPC="3583" TargetMapCode="-4" PropsName="" FallPercent="0" TargetNum="0" />
  <Task ID="120" TaskClass="0" PrevTask="119" NextTask="0" MinLevel="5" SourceNPC="3583" SourceMapCode="-4" DestNPC="3583" DestMapCode="-4" TargetType="2" TargetNPC=")" + std::to_string(monster) + R"(" TargetMapCode="-4" PropsName="2917" FallPercent="50" TargetNum="8" />
  <Task ID="300" TaskClass="1" PrevTask="-1" NextTask="0" MinLevel="20" MaxLevel="59" SexCondition="1" OccupCondition="3" SourceNPC="3583" SourceMapCode="35" DestNPC="3583" DestMapCode="35" TargetType="3" TargetNPC="3583" TargetMapCode="35" PropsName="2492,2493" FallPercent="0" TargetNum="2" TargetPos="7278|3285" QuestionTable="" Experienceaward="160000" Bac="500" BacKhoa="1120" DongKhoa="0" Taskaward="3141,1#3375,2,1#3385,1,1#3395,1,1" OtherTaskaward="" RandomTaskaward="" />
  <Task ID="301" TaskClass="1" PrevTask="300" NextTask="0" MinLevel="20" SourceNPC="3583" SourceMapCode="35" DestNPC="3583" DestMapCode="35" TargetType="8" TargetNPC="3583" TargetMapCode="35" PropsName="" FallPercent="0" TargetNum="0" TargetPos="-1|-1" QuestionTable="Hỏi?|Sai&#xA;#Đúng" Taskaward="3141" />
</Tasks></Config>)";
}

static const char* kSkills = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
  <Skill ID="2" Type="1" FactionID="3" SubID="1" WeaponLimit="1" TargetType="enemy" IsBasicWeaponSkill="false" IsMelee="false" IsPhysical="false" IsDamageSkill="true" AttackRadius="400" RequireLevel="10" Properties="fire" />
</Config>)";

static const char* kSkillProps = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
  <Skill Name="fire"><Symbol Name="firedamage_v"><SkillLevelValue Level="1" Value="10" /></Symbol></Skill>
</Config>)";

static void build(const fs::path& root, int monster, const char* name) {
    put(root / "Config/KT_Map/MapConfig.xml", kMapConfig);
    put(root / "Config/KT_Task/SystemTasks.xml", tasks(monster));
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
    const fs::path root = fs::temp_directory_path() / ("ktmbot-gamedata-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    build(root, 2010, "Gấu Con");
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    check(data != nullptr, "nạp config thu nhỏ");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(root); return 1; }

    check(data->source_sha().size() == 64, "source_sha là SHA-256 hex");
    const auto* wild = data->map(35);
    check(wild && wild->level == 5 && wild->cols == 4 && wild->rows == 4 && wild->cell == 20 && wild->allow_attack && !wild->copy_scene, "MapInfo từ MapConfig, Obs, MapSetting");
    check(wild && wild->walkable.size() == 16 && wild->walkable[0] == 1 && wild->walkable[3 * 4 + 3] == 0, "lưới đi được theo cột như Obs.txt");
    check(data->npcs(3583).size() == 1 && data->npcs(3583)[0].map == 35, "NPC từ npcs.xml của map");
    check(data->gates().size() == 2, "cổng của mọi map");
    const auto* q = data->quest(120);
    check(q && q->target == contracts::QuestTarget::monster_drop && q->target_id == 2010 && q->target_count == 8 &&
          q->target_item == 2917 && q->drop_percent == 50 && q->target_map <= 0, "QuestDef monster_drop từ SystemTasks");
    // Các trường điều kiện, vật phẩm, vị trí, câu đố, thưởng (#56).
    const auto* buy = data->quest(300);
    check(buy && buy->max_level == 59 && buy->sex == 1 && buy->faction == 3 && buy->prev == 0, "điều kiện nhận; PrevTask -1 thành 0");
    check(buy && buy->target_items.size() == 2 && buy->target_items[0].item == 2492 && buy->target_items[1].item == 2493 &&
          buy->target_items[1].count == 2, "PropsName nhiều món, mỗi món TargetNum");
    check(buy && buy->target_pos && buy->target_pos->x == 7278 && buy->target_pos->y == 3285, "TargetPos x|y");
    check(buy && buy->reward.exp == 160000 && buy->reward.silver == 500 && buy->reward.bound_silver == 1120 &&
          buy->reward.items.size() == 4 && buy->reward.items[3].item == 3395 && buy->reward.items[1].item == 3375 && buy->reward.items[1].count == 2 && !buy->reward.other,
          "thưởng từ Experienceaward, Bac, BacKhoa, Taskaward");
    const auto* quiz = data->quest(301);
    check(quiz && !quiz->target_pos && quiz->question.find("#Đúng") != std::string::npos && quiz->answers == std::vector<int>{2},
          "TargetPos -1|-1 là không có; QuestionTable giữ nguyên văn");
    check(quiz && quiz->reward.other && quiz->reward.items.empty(), "Taskaward dạng lạ thì coi là thưởng không biết trước");
    check(q && q->target_items.size() == 1 && q->target_items[0].item == 2917 && q->max_level == 0, "monster_drop cũng có target_items; thiếu MaxLevel là 0");
    const auto spawns = data->spawns(2010);
    check(spawns.size() == 1 && spawns[0].map == 35 && spawns[0].ordinary && spawns[0].areas.size() == 2 &&
          spawns[0].areas[0].radius == 15 && spawns[0].name == "Gấu Con", "vùng quái từ Monsters.xml của map");
    const auto* attack = data->basic_attack();
    check(attack && attack->id == 1 && attack->range == 140, "đòn đánh thường chọn theo thuộc tính");

    // Server đổi Gấu Con thành Gấu Bố (mã khác): nạp lại thấy ngay, không có danh sách phải sửa.
    fs::remove_all(root);
    build(root, 2099, "Gấu Bố");
    auto updated = gamedata::load_game_data(root, error);
    check(updated && updated->quest(120) && updated->quest(120)->target_id == 2099, "nhiệm vụ trỏ quái mới");
    check(updated && updated->spawns(2099).size() == 1 && updated->spawns(2010).empty(), "quái mới có vùng xuất hiện, quái cũ không còn");
    check(updated && data->source_sha() != updated->source_sha(), "SHA đổi khi config đổi");

    // Thiếu file bắt buộc thì báo lỗi, không trả dữ liệu dở dang.
    fs::remove(root / "Config/KT_Task/SystemTasks.xml");
    check(gamedata::load_game_data(root, error) == nullptr && !error.empty(), "thiếu SystemTasks.xml thì lỗi");

    fs::remove_all(root);
    if (failures == 0) std::cout << "gamedata-load=PASS\n";
    return failures == 0 ? 0 : 1;
}
