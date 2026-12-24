// Tiêu chí xong của PR cài đặt bộ đọc (contract hái vật, architecture §9): điểm thu thập đọc từ
// MapConfig/<MapCode>/GrowPoints.xml của server (KTGrowPointManager.cs:30-55, GrowPointXML.cs:49-60). Bật bằng
// -DKTMBOT_GATHER_CRITERIA=ON tới khi bộ đọc cài xong; PR cài đặt bỏ cờ. Config thu nhỏ dùng đúng tên file và thuộc tính
// của server thật (thẻ chép từ MapConfig/qingluodao/GrowPoints.xml); mã map, điểm, vật phẩm chỉ là dữ liệu test.
// Ca đổi config: server dời điểm hay đổi thời gian thu thập thì nạp lại thấy ngay, không sửa code.
#include "../contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace ktmbot;
using contracts::GrowPointDef;
using contracts::QuestTarget;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

static const char* kMapConfig = R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps>
  <Map ID="6" MapCode="town" Name="Thạch Cổ Trấn" MapLevel="0" MapType="village" />
  <Map ID="55" MapCode="qingluodao" Name="Thanh Loa Đảo" MapLevel="0" MapType="fight" />
  <Map ID="66" MapCode="talin_2" Name="Tháp Lâm 2" MapLevel="0" MapType="fight" />
  <Map ID="70" MapCode="broken" Name="Map thiếu Obs.txt" MapLevel="0" MapType="fight" />
</Maps></Config>)";

static const char* kSkills = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" MaxSkillLevel="1" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
</Config>)";
static const char* kSkillProps = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
</Config>)";

// Như SystemTasks.xml:103 (nhiệm vụ 199 "Địa Căn Thảo 2/2"), bỏ các thuộc tính lời thoại.
static const char* kTasks = R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks>
  <Task ID="199" TaskClass="0" Title="Địa Căn Thảo 2/2" PrevTask="-1" NextTask="0" MinLevel="20" MaxLevel="150" SexCondition="0" OccupCondition="0" SourceNPC="18" SourceMapCode="55" DestNPC="18" DestMapCode="55" TargetType="7" TargetNPC="1552" TargetMapCode="55" PropsName="2504" FallPercent="50" TargetNum="5" Taskaward="" BacKhoa="200" Bac="0" DongKhoa="0" Experienceaward="120000" />
</Tasks></Config>)";

static std::string grow_points(int first_x, const std::string& collect) {
    return R"(<?xml version="1.0" encoding="utf-8"?>
<Map>
	<GrowPoints>
	 <GrowPoint Code="1552" Name="Địa Căn Thảo" PosX=")" + std::to_string(first_x) + R"(" PosY="2707" RespawnTime="20000" CollectTick=")" + collect + R"(" InteruptIfTakeDamage="true" ScriptID="300001" />
	 <GrowPoint Code="1548" Name="Thổ Phục Linh" PosX="100" PosY="200" RespawnTime="-100" CollectTick="3000" InteruptIfTakeDamage="false" ScriptID="-1" />
	 <GrowPoint Code="1552" Name="Địa Căn Thảo" PosX="3327" PosY="2512" RespawnTime="-1" CollectTick="5000" InteruptIfTakeDamage="true" ScriptID="300001" />

	</GrowPoints>
</Map>)";
}

static void build(const fs::path& root, int first_x, const std::string& collect = "5000") {
    put(root / "Config/KT_Map/MapConfig.xml", kMapConfig);
    put(root / "Config/KT_Task/SystemTasks.xml", kTasks);
    put(root / "Config/KT_Monster/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", kSkills);
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", kSkillProps);
    for (const char* code : {"town", "qingluodao", "talin_2", "broken"}) {
        const fs::path m = root / "MapConfig" / code;
        put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="8300" MapHeight="6800" />)");
        put(m / "Obs.txt", std::string(std::size_t(512) * 512, '\1'));
        put(m / "MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Base IsCopyScene="false" /></Map>)");
        put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
        put(m / "Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
        put(m / "npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs /></Map>)");
    }
    // Map 70 thiếu Obs.txt nên không được nạp: điểm của nó không tính.
    fs::remove(root / "MapConfig/broken/Obs.txt");
    put(root / "MapConfig/broken/GrowPoints.xml", grow_points(10, "5000"));
    put(root / "MapConfig/qingluodao/GrowPoints.xml", grow_points(first_x, collect));
    put(root / "MapConfig/talin_2/GrowPoints.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<Map><GrowPoints>
	<GrowPoint Code="1552" Name="Địa Căn Thảo" PosX="500" PosY="600" RespawnTime="30000" CollectTick="4000" InteruptIfTakeDamage="false" ScriptID="300001" />
</GrowPoints></Map>)");
    // Map 6 không có GrowPoints.xml: như server, không phải lỗi.
}

int main() {
    const fs::path base = fs::temp_directory_path() / ("ktmbot-gather-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    const fs::path root = base / "resources/Config";
    build(root, 3039);
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    check(data != nullptr, "nạp config thu nhỏ có GrowPoints.xml (map 6 không có file vẫn nạp được)");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(base); return 1; }

    // Nhiệm vụ thu thập: target_id là Code của điểm, target_items đúng một món PropsName.
    const auto* q = data->quest(199);
    check(q && q->target == QuestTarget::collect && q->target_id == 1552 && q->target_map == 55 && q->target_count == 5 &&
          q->target_items.size() == 1 && q->target_items[0].item == 2504 && q->target_items[0].count == 5,
          "nhiệm vụ 199: collect, điểm 1552 ở map 55, 5 món 2504");

    // grow_points(code): theo map tăng dần rồi thứ tự trong file; map 70 không nạp nên không có.
    const auto herb = data->grow_points(1552);
    check(herb.size() == 3, "grow_points(1552): 2 điểm map 55 + 1 điểm map 66, không có map 70");
    if (herb.size() == 3) {
        const GrowPointDef& a = herb[0];
        check(a.map == 55 && a.code == 1552 && a.name == "Địa Căn Thảo" && a.at.x == 3039 && a.at.y == 2707 &&
              a.collect_ms == 5000 && a.respawn_ms == 20000 && a.script == 300001 && a.interrupt_on_damage,
              "điểm đầu map 55: đủ trường như GrowPointXML.Parse");
        check(herb[1].map == 55 && herb[1].at.x == 3327 && herb[1].respawn_ms == -1, "RespawnTime -1 giữ nguyên");
        check(herb[2].map == 66 && herb[2].at.x == 500 && herb[2].collect_ms == 4000 && herb[2].respawn_ms == 30000 &&
              !herb[2].interrupt_on_damage, "map 66 sau map 55");
    }
    const auto other = data->grow_points(1548);
    check(other.size() == 1 && other[0].map == 55 && other[0].script == 0 && other[0].respawn_ms == -100 &&
          !other[0].interrupt_on_damage && other[0].collect_ms == 3000, "ScriptID -1 thành 0, RespawnTime -100 giữ nguyên");
    check(data->grow_points(9999).empty() && data->grow_points(0).empty(), "mã không có: rỗng");
    const auto sha = data->source_sha();

    // Server dời điểm và đổi thời gian thu thập: nạp lại thấy ngay, SHA đổi theo (GrowPoints.xml tính vào SHA).
    build(root, 3100, "6000");
    auto moved = gamedata::load_game_data(root, error);
    check(moved && moved->grow_points(1552).size() == 3 && moved->grow_points(1552)[0].at.x == 3100 &&
          moved->grow_points(1552)[0].collect_ms == 6000 && moved->source_sha() != sha, "đổi config: nạp lại theo config mới");

    // Thiếu thuộc tính bắt buộc: lỗi nạp như GrowPointXML.Parse ném lỗi.
    put(root / "MapConfig/qingluodao/GrowPoints.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<Map><GrowPoints><GrowPoint Code="1552" Name="x" PosX="1" PosY="1" RespawnTime="1" ScriptID="1" InteruptIfTakeDamage="true" /></GrowPoints></Map>)");
    check(gamedata::load_game_data(root, error) == nullptr && !error.empty(), "thiếu CollectTick: lỗi nạp, có lý do");

    fs::remove_all(base);
    if (failures) { std::cerr << "gamedata_gather: " << failures << " lỗi\n"; return 1; }
    std::cout << "gamedata_gather: PASS\n";
    return 0;
}
