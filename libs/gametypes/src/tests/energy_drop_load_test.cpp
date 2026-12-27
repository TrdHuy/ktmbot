// Bình Tinh Anh, Thủ Lĩnh rơi (KiemTheMobile#330, #331): đọc Config/KT_Drop/EliteEnergyDrop.xml như server (EliteEnergyDrop.cs: Parse). Mã vật phẩm và
// mốc cấp chép từ file thật, chỉ là dữ liệu test.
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

static void build(const fs::path& root) {
    put(root / "Config/KT_Map/MapConfig.xml", R"(<Config><Maps><Map ID="6" MapCode="town" Name="Thạch Cổ Trấn" MapLevel="0" MapType="village" /></Maps></Config>)");
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<Config><Tasks /></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", R"(<Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", R"(<Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" MaxSkillLevel="1" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
</Config>)");
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", R"(<Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
</Config>)");
    const fs::path m = root / "MapConfig/town";
    put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="8300" MapHeight="6800" />)");
    put(m / "Obs.txt", std::string(std::size_t(512) * 512, '\1'));
    put(m / "MapSetting.xml", R"(<Map><Base IsCopyScene="false" /></Map>)");
    put(m / "teleports.xml", R"(<Map><Teleports /></Map>)");
    put(m / "Monsters.xml", R"(<Map><Monsters /></Map>)");
    put(m / "npcs.xml", R"(<Map><NPCs /></Map>)");
    std::string items = "<Config>";
    for (int id : {508, 509, 16001, 16002, 16005, 16006}) items += "<ItemData ItemID=\"" + std::to_string(id) + "\" />";
    put(root / "Config/KT_Item/Other/scriptitem.xml", items + "</Config>");
}

int main() {
    const fs::path base = fs::temp_directory_path() / ("ktmbot-energy-" + std::to_string(std::rand()) + std::to_string(::getpid()));
    const fs::path root = base / "resources/Config", file = root / "Config/KT_Drop/EliteEnergyDrop.xml";
    build(root);
    std::string error;
    const auto load = [&](const std::string& text) {
        put(file, text);
        const auto data = gamedata::load_game_data(root, error);
        check(data != nullptr, "EliteEnergyDrop.xml thế nào thì vẫn nạp được config");
        return data ? data->energy_drop() : contracts::EnergyDrop{};
    };
    const auto none = [](const contracts::EnergyDrop& d) { return d.tiers.empty() && d.daily_limit == 0 && d.elite_rate == 0; };

    const auto before = gamedata::load_game_data(root, error);
    check(before && none(before->energy_drop()), "server chưa có file: bảng rỗng");
    if (!before) { std::cerr << error << "\n"; fs::remove_all(base); return 1; }

    const auto d = load(R"(<EliteEnergyDrop EliteRate="500" LeaderRate="1000" DailyLimit="10">
	<Level Min="30" ItemIDs="16002;16006" />
	<Level Min="0" ItemIDs="16001;16005" />
	<Level Min="90" ItemIDs="508;509" />
</EliteEnergyDrop>)");
    check(d.elite_rate == 500 && d.leader_rate == 1000 && d.daily_limit == 10, "tỷ lệ và trần trong ngày");
    check(d.tiers.size() == 3 && d.tiers[0].min_level == 0 && d.tiers[0].items == std::vector<int>({16001, 16005}) && d.tiers[1].min_level == 30 &&
          d.tiers[1].items == std::vector<int>({16002, 16006}) && d.tiers[2].min_level == 90 && d.tiers[2].items == std::vector<int>({508, 509}), "mốc xếp tăng dần như server");
    const auto after = gamedata::load_game_data(root, error);
    check(after && after->source_sha() != before->source_sha(), "file mới tính vào SHA");

    const std::string head = R"(<EliteEnergyDrop EliteRate="500" LeaderRate="1000" DailyLimit="10">)", tail = "</EliteEnergyDrop>";
    const std::string ok = R"(<Level Min="0" ItemIDs="16001" />)";
    check(!none(load(head + ok + tail)), "bản tối thiểu vẫn đọc được");
    check(none(load(head + tail)), "không mốc nào: server không rơi gì");
    check(none(load(head + ok + ok + tail)), "trùng mốc");
    check(none(load(head + R"(<Level Min="0" ItemIDs="16001;777" />)" + tail)), "vật phẩm server không có");
    check(none(load(head + R"(<Level Min="0" />)" + tail)), "thiếu ItemIDs");
    check(none(load(head + R"(<Level Min="0" ItemIDs="16001;" />)" + tail)), "thừa dấu chấm phẩy");
    check(none(load(R"(<EliteEnergyDrop EliteRate="10001" LeaderRate="1" DailyLimit="10">)" + ok + tail)), "tỷ lệ trên 10000");
    check(none(load(R"(<EliteEnergyDrop EliteRate="1" LeaderRate="1">)" + ok + tail)), "thiếu trần trong ngày");
    check(none(load("<EliteEnergyDrop")), "XML hỏng");

    fs::remove_all(base);
    if (failures) { std::cerr << "gamedata_energy_drop: " << failures << " lỗi\n"; return 1; }
    std::cout << "gamedata_energy_drop: PASS\n";
    return 0;
}
