// Tiêu chí xong của contract đội Hải Tặc: MonsterSpawn::max_hp đọc MaxHP từ KT_Monster/Monsters.xml, kể cả quái không thường.
// Khung config thu nhỏ như army_load_test.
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
  <Monster ID="13" Code="9001" X="50" Y="30" Radius="15" Num="1" />
  <Monster ID="14" Code="9002" X="50" Y="30" Radius="15" Num="1" />
</Monsters></Map>)";
}

static std::string monster_catalog(int code, const char* name) {
    return R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters>
  <Monster ID=")" + std::to_string(code) + R"(" Name=")" + name + R"(" MonsterType="4" SeekRange="600" MaxHP="507800" Level="5" />
  <Monster ID="9001" Name="Boss" MonsterType="1" SeekRange="600" Level="9" />
  <Monster ID="9002" Name="Hỏng" MonsterType="1" SeekRange="600" MaxHP="nhiều" Level="9" />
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
    const fs::path root = fs::temp_directory_path() / ("ktmbot-gamedata-hp-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    build(root, 2010, "Hải tặc");
    std::string error;
    const auto data = gamedata::load_game_data(root, error);
    check(data != nullptr, ("nạp config: " + error).c_str());
    if (data) {
        const auto spawns = data->spawns(2010);
        check(!spawns.empty() && spawns[0].max_hp == 507800 && !spawns[0].ordinary, "MaxHP của quái không thường");
        for (int code : {9001, 9002}) {
            const auto unknown = data->spawns(code);
            check(!unknown.empty() && unknown[0].max_hp == 0, "MaxHP thiếu hoặc hỏng: 0, vẫn nạp được");
        }
    }
    // KiemTheMobile#363: hải tặc 3015 đặt ở ô bị chặn (714, 4089), server cho nó hiện ra ở ô đi được bên cạnh.
    // Map 1280x1280, 64x64 ô: chỉ đi được từ cột 20 (x >= 400).
    std::string mask(64 * 64, '\0');
    for (int x = 20; x < 63; ++x) for (int y = 0; y < 63; ++y) mask[std::size_t(x * 64 + y)] = '\1';
    const auto wild = [&](const char* spots) {
        put(root / "MapConfig/wild/Obs.xml", R"(<Obs OriginGridSizeXNum="64" OriginGridSizeYNum="64" MapWidth="1280" MapHeight="1280" />)");
        put(root / "MapConfig/wild/Obs.txt", mask);
        put(root / "MapConfig/wild/Monsters.xml", std::string("<Map><Monsters>") + spots + "</Monsters></Map>");
        return gamedata::load_game_data(root, error);
    };
    const auto blocked = wild(R"(<Monster ID="1" Code="2010" X="210" Y="610" Radius="40" Num="1" />
        <Monster ID="2" Code="9001" X="610" Y="610" Radius="40" Num="1" />)");
    check(blocked != nullptr, ("nạp map có ô chặn: " + error).c_str());
    if (blocked) {
        const auto open = [&](const contracts::SpawnArea& a) { return a.at.x >= 400 && a.at.x < 1260 && a.at.y >= 0 && a.at.y < 1260; };
        const auto s = blocked->spawns(2010);
        check(s.size() == 1 && s[0].areas.size() == 1 && open(s[0].areas[0]), "chỗ xuất hiện là ô đi được");
        // Hình vuông ô 8..12 x 28..32; cột c cách cột 20 đúng 20-c ô, hướng (+,+) thử trước: hiện ra ở hàng y+20-c, tức 36..44.
        check(!s.empty() && s[0].areas[0].at.x == 410 && std::abs(s[0].areas[0].at.y - 810) + s[0].areas[0].radius >= 80 &&
              s[0].areas[0].radius <= 160, "đúng chỗ server đặt, bán kính phủ hết");
        const auto fine = blocked->spawns(9001);
        check(fine.size() == 1 && fine[0].areas.size() == 1 && fine[0].areas[0].at.x == 610 && fine[0].areas[0].radius == 40, "tâm đi được: giữ nguyên");
        check(blocked->map_spawns(35).size() == 2 && blocked->map_spawns(35)[0].areas[0].at.x == s[0].areas[0].at.x, "map_spawns cùng dữ liệu");
    }
    mask.assign(64 * 64, '\0');
    const auto none = wild(R"(<Monster ID="1" Code="2010" X="210" Y="610" Radius="40" Num="1" />)");
    check(none && none->spawns(2010).size() == 1 && none->spawns(2010)[0].areas.size() == 1 && none->spawns(2010)[0].areas[0].at.x == 210,
          "không ô nào đi được: giữ nguyên, nạp vẫn xong");
#ifdef KTMBOT_SEEK_CRITERIA
    // KiemTheMobile#322: seek_range đọc cột SeekRange như server; thiếu hoặc hỏng ở bất kỳ quái nào là lỗi nạp, nói rõ quái nào.
    const auto seek = [&](const std::string& column) {
        error.clear();
        put(root / "Config/KT_Monster/Monsters.xml", R"(<Config><Monster ID="2010" Name="Hải tặc" MonsterType="4" SeekRange="750" Level="5" />
  <Monster ID="7000" Name="Không đặt ở map nào" MonsterType="0" )" + column + R"( Level="5" /></Config>)");
        return gamedata::load_game_data(root, error);
    };
    const auto normal = seek(R"(SeekRange="300")");
    check(normal && normal->seek_range(2010) == 750 && normal->seek_range(7000) == 300, "mỗi quái một tầm, kể cả quái không đặt ở map nào");
    check(normal && !normal->seek_range(4444), "mã không có trong danh mục: không có số nào");
    for (const auto& [text, value] : {std::pair{"0", 0}, {"1", 1}, {"-5", 0}, {" 600 ", 600}, {"2147483647", 2147483647}}) {
        const auto one = seek("SeekRange=\"" + std::string(text) + "\"");
        check(one && one->seek_range(7000) == value, (std::string("SeekRange=") + text + " " + error).c_str());
    }
    for (const char* column : {"", R"(SeekRange="")", R"(SeekRange="xa")", R"(SeekRange="600.5")", R"(SeekRange="2147483648")"})
        check(!seek(column) && error.find("7000") != std::string::npos && error.find("SeekRange") != std::string::npos,
              ("không nạp, lỗi nêu mã quái và tên cột: " + std::string(column) + " -> " + error).c_str());
#endif
    fs::remove_all(root);
    if (failures == 0) std::cout << "gamedata-monster-hp=PASS\n";
    return failures == 0 ? 0 : 1;
}
