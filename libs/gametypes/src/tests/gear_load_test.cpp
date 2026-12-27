// Tiêu chí xong của contract trang-bi-theo-cap cho bộ đọc (architecture §9): ItemDef::basic đọc <ListBasicProp> theo
// Index, đúng tên thuộc tính của Config/KT_Item/BasicItem/*.xml thật (belt.xml 3214, meleeweapon.xml 3727). Chỉ build khi
// bật -DKTMBOT_GEAR_CRITERIA=ON; PR cài đặt bỏ cờ. Ca đổi config: server đổi BasicPropPA1Max thì nạp lại thấy ngay.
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

static const char* kHeader = R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfItemData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
)";

// Index ghi ngược thứ tự trong file để kiểm bộ đọc sắp theo Index như server (OrderBy(x => x.Index)).
static std::string belt(int max) {
    return std::string(kHeader) + R"(  <ItemData ItemID="3214" Name="Thanh Thú Yêu Đái" Kind="x" QualityPrefix="0" Category="1" Genre="1" Stack="1" DetailType="8" ParticularType="1" Level="3" SuiteID="0" BindType="2" Series="-1" ReqLevel="0" CDType="0" Price="1" ItemValue="1" MakeCost="-1" FightPower="0" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <ListBasicProp BasicPropType="damage_series_resist" BasicPropPA1Min="11" BasicPropPA1Max=")" + std::to_string(max) + R"(" BasicPropPA2Min="-1" BasicPropPA2Max="-1" BasicPropPA3Min="-1" BasicPropPA3Max="-1" Index="1" />
    <ListReqProp ReqPropType="5" ReqPropValue="25" Index="1" />
    <ListReqProp ReqPropType="8" ReqPropValue="0" Index="2" />
    <UnLockInterval>-1</UnLockInterval>
  </ItemData>
  <ItemData ItemID="3727" Name="Thô Bố Triền Thủ" Kind="x" QualityPrefix="0" Category="11" Genre="1" Stack="1" DetailType="1" ParticularType="1" Level="1" SuiteID="0" BindType="2" Series="-1" ReqLevel="0" CDType="0" Price="1" ItemValue="1" MakeCost="-1" FightPower="0" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <ListBasicProp BasicPropType="weapondamagemax_v" BasicPropPA1Min="10" BasicPropPA1Max="10" BasicPropPA2Min="-1" BasicPropPA2Max="-1" BasicPropPA3Min="0" BasicPropPA3Max="0" Index="2" />
    <ListBasicProp BasicPropType="weapondamagemin_v" BasicPropPA1Min="5" BasicPropPA1Max="5" BasicPropPA2Min="-1" BasicPropPA2Max="-1" BasicPropPA3Min="0" BasicPropPA3Max="0" Index="1" />
    <ListReqProp ReqPropType="5" ReqPropValue="10" Index="1" />
  </ItemData>
  <ItemData ItemID="3800" Name="Lan Hoa Bội" Kind="x" Category="1" Genre="1" Stack="1" DetailType="11" ParticularType="1" Level="1" BindType="2" Series="-1" ReqLevel="0" Price="1" ItemValue="1" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <ListBasicProp BasicPropType="adddefense_v" BasicPropPA1Min="3" BasicPropPA1Max="5" Index="1" />
  </ItemData>
  <ItemData ItemID="3459" Name="Táo Hồng Mã" Kind="x" Category="1" Genre="1" Stack="1" DetailType="12" ParticularType="1" Level="1" BindType="2" Series="-1" ReqLevel="0" Price="2400" ItemValue="1" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <RiderProp RidePropType="lifemax_p" RidePropPA1Min="10" RidePropPA1Max="10" />
    <RiderProp RidePropType="fastwalkrun_p" RidePropPA1Min="30" RidePropPA1Max="30" />
  </ItemData>
</ArrayOfItemData>
)";
}

static void build(const fs::path& root, int max) {
    put(root / "Config/KT_Map/MapConfig.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps><Map ID="6" MapCode="town" Name="Thị trấn" Width="80" Height="80" MapLevel="1" MapType="village" /></Maps></Config>)");
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks /></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
</Config>)");
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
</Config>)");
    put(root / "Config/KT_Item/BasicItem/belt.xml", belt(max));
    const fs::path m = root / "MapConfig/town";
    put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
    put(m / "Obs.txt", std::string(16, '\1'));
    put(m / "npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs /></Map>)");
    put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
    put(m / "Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
    put(m / "MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?><MapSetting><Base IsCopyScene="false" FreePK="false" AllowPK="false" />
<Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills="" /></MapSetting>)");
}

int main() {
    const fs::path root = fs::temp_directory_path() / ("ktmbot-gear-load-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    build(root, 15);
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    check(data != nullptr, "nạp config thu nhỏ");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(root); return 1; }

    const auto* belt = data->item(3214);
    check(belt && belt->basic.size() == 1, "thắt lưng có một ListBasicProp");
    if (belt && belt->basic.size() == 1) {
        const auto& p = belt->basic[0];
        check(p.name == "damage_series_resist" && p.min[0] == 11 && p.max[0] == 15, "PA1 Min 11, Max 15");
        check(p.min[1] == -1 && p.max[1] == -1 && p.min[2] == -1 && p.max[2] == -1, "PA2, PA3 -1 như file");
    }
    const auto* hand = data->item(3727);
    check(hand && hand->basic.size() == 2 && hand->basic[0].name == "weapondamagemin_v" && hand->basic[1].name == "weapondamagemax_v",
          "sắp theo Index, không theo thứ tự trong file");
    check(hand && hand->basic.size() == 2 && hand->basic[0].min[2] == 0 && hand->basic[0].max[2] == 0, "PA3 0 giữ nguyên 0");
    const auto* pendant = data->item(3800);
    check(pendant && pendant->basic.size() == 1 && pendant->basic[0].min[0] == 3 && pendant->basic[0].min[1] == -1 &&
          pendant->basic[0].max[2] == -1, "thiếu thuộc tính PA2, PA3 thì -1");
    check(data->item(3214) && data->item(3214)->requirements.size() == 2, "ListReqProp vẫn đọc như cũ");

    // Thú cưỡi (KiemTheMobile#287): tốc của Mã bài là fastwalkrun_p trong RiderProp; món khác bằng 0.
    check(data->item(3459) && data->item(3459)->ride_speed == 30 && belt && belt->ride_speed == 0, "ride_speed đọc từ RiderProp");

    // Server đổi config: Max của thắt lưng thành 20 thì nạp lại thấy ngay.
    build(root, 20);
    auto updated = gamedata::load_game_data(root, error);
    check(updated && updated->item(3214) && updated->item(3214)->basic.size() == 1 && updated->item(3214)->basic[0].max[0] == 20,
          "đổi BasicPropPA1Max thì nạp lại thấy ngay");

    fs::remove_all(root);
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "gamedata_gear PASS\n";
    return 0;
}
