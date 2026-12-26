// Tiêu chí xong của PR cài đặt bộ đọc (contract B3, architecture §9): phái, nhánh, kỹ năng và dịch vụ NPC/vật phẩm
// đọc từ config và LuaScripts của server. Chỉ build khi bật -DKTMBOT_B3_CRITERIA=ON; PR cài đặt bỏ cờ này.
// Bộ config thu nhỏ dùng đúng tên file, thuộc tính và mẫu Lua của server thật (resources/{Config,LuaScripts}).
// Ca đổi config: server đổi phái của map Chưởng Môn trong ScriptGlobal.lua thì nạp lại thấy ngay, không sửa code.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace ktmbot;
using contracts::NpcService;
using contracts::NpcServiceKind;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

static const char* kMapConfig = R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps>
  <Map ID="6" MapCode="town" Name="Thị trấn" Width="80" Height="80" MapLevel="0" />
  <Map ID="35" MapCode="wild" Name="Dã ngoại" Width="80" Height="80" MapLevel="5" />
</Maps></Config>)";

// Giới tính như Faction.xml thật: Thiếu Lâm (1) chỉ nam, Nga My (5) chỉ nữ, Cái Bang (7) không giới hạn.
static const char* kFactions = R"(<?xml version="1.0" encoding="UTF-8"?>
<Factions>
  <Faction ID="0" Name="Tân thủ" Elemental="0" Gender="-1"></Faction>
  <Faction ID="1" Name="Thiếu Lâm" Elemental="1" Gender="0">
    <Sub ID="1" Name="Đao Thiếu" IsPhysical="1" UseAS="true"><Skill ID="21" /><Skill ID="25" /></Sub>
    <Sub ID="2" Name="Côn Thiếu" IsPhysical="1" UseAS="true"><Skill ID="29" /><Skill ID="25" /></Sub>
  </Faction>
  <Faction ID="5" Name="Nga My" Elemental="3" Gender="1">
    <Sub ID="1" Name="Chưởng Nga" IsPhysical="0" UseAS="true"><Skill ID="95" /></Sub>
  </Faction>
  <Faction ID="7" Name="Cái Bang" Elemental="4" Gender="-1">
    <Sub ID="1" Name="Chưởng Cái" IsPhysical="0" UseAS="true"><Skill ID="128" /><Skill ID="126" /></Sub>
    <Sub ID="2" Name="Côn Cái" IsPhysical="1" UseAS="true"><Skill ID="132" /></Sub>
  </Faction>
</Factions>)";

// Dòng SubID 0 là chỉ số gốc của phái (server dùng); dòng theo SubID là trọng số cộng điểm của nhánh.
// Cái Bang nhánh 2 cố ý không có dòng: trọng số phải là bốn số 0.
static const char* kFactionAttributes = R"(<FactionAttributes>
  <Attribute FactionID="1" SubID="0" StrToPAtk="1" DexToHit="2" DexToDodge="1" DexToPAtk="0" StaToHP="5" IntToMP="1" IntToMAtk="1" StrPerLevel="2" DexPerLevel="3" StaPerLevel="3" IntPerLevel="2" />
  <Attribute FactionID="1" SubID="1" StrToPAtk="1" DexToHit="2" DexToDodge="1" DexToPAtk="0" StaToHP="5" IntToMP="1" IntToMAtk="1" StrPerLevel="4" DexPerLevel="2" StaPerLevel="4" IntPerLevel="0" />
  <Attribute FactionID="1" SubID="2" StrToPAtk="1" DexToHit="2" DexToDodge="1" DexToPAtk="0" StaToHP="5" IntToMP="1" IntToMAtk="1" StrPerLevel="3" DexPerLevel="3" StaPerLevel="4" IntPerLevel="0" />
  <Attribute FactionID="5" SubID="1" StrToPAtk="1" DexToHit="2" DexToDodge="1" DexToPAtk="0" StaToHP="5" IntToMP="1" IntToMAtk="3" StrPerLevel="0" DexPerLevel="0" StaPerLevel="5" IntPerLevel="5" />
  <Attribute FactionID="7" SubID="1" StrToPAtk="1" DexToHit="2" DexToDodge="1" DexToPAtk="0" StaToHP="5" IntToMP="1" IntToMAtk="1" StrPerLevel="0" DexPerLevel="0" StaPerLevel="5" IntPerLevel="5" />
</FactionAttributes>)";

static const char* kSkills = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
  <Skill ID="128" Type="1" FactionID="7" SubID="1" WeaponLimit="0" TargetType="enemy" IsBasicWeaponSkill="false" IsMelee="false" IsPhysical="false" IsDamageSkill="true" AttackRadius="400" MaxSkillLevel="20" RequireLevel="1" Properties="fire" />
  <Skill ID="126" Type="3" FactionID="7" SubID="1" WeaponLimit="0" TargetType="self" IsBasicWeaponSkill="false" IsMelee="false" IsPhysical="false" IsDamageSkill="false" AttackRadius="0" MaxSkillLevel="10" RequireLevel="10" Properties="fire" />
</Config>)";

static const char* kSkillProps = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
  <Skill Name="fire"><Symbol Name="firedamage_v"><SkillLevelValue Level="1" Value="10" /></Symbol></Skill>
</Config>)";

static const char* kScriptIndex = R"(<?xml version="1.0" encoding="utf-8"?>
<ScriptIndex xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
	<Script ID="999999" Dir="PlayerEvent.lua" />
	<Script ID="40" Dir="NPC/AllCity/OngChuTapHoa.lua" />
	<Script ID="41" Dir="NPC/AllCity/LuyenKhiDaiSu.lua" />
	<Script ID="139" Dir="NPC/Common/TrinhBatCo.lua" />
	<Script ID="152" Dir="NPC/Common/ChuongMon.lua" />
	<Script ID="000000" Dir="NPC/Common/BachThuLam.lua" />
	<Script ID="200095" Dir="Item/Common/TuiTanThu.lua"/>
</ScriptIndex>)";

static std::string script_global(int faction_of_town) {
    return R"(Global_FactionID = { None = 0, ShaoLin = 1, EMei = 5, GaiBang = 7 }
Global_FactionName = {
	[Global_FactionID.None] = "Không có",
	[Global_FactionID.ShaoLin] = "Thiếu Lâm",
	[Global_FactionID.EMei] = "Nga My",
	[Global_FactionID.GaiBang] = "Cái Bang",
}
Global_NameMapItemPhaiID={
	[6] = {
		ID = 6, Name = "Thị trấn", PosX = 40, PosY = 40 ,FactionID =)" + std::to_string(faction_of_town) + R"(, secret1 = 3240, secret2= 3241,press =3868
	},
}
)";
}

// Như NPC/Common/ChuongMon.lua: chưa có phái thì OnOpen thêm lựa chọn 1; OnSelection 1 kiểm túi 3 ô rồi vào phái
// của map hiện tại qua self:JoinFaction -> player:JoinFaction.
static const char* kChuongMon = R"(local ChuongMon = Scripts[0000152]
local LenhBaiTayTuyDao = 1234
function ChuongMon:OnOpen(scene, npc, player,otherParams)
	if player:GetFactionID() == 0 then
		local dialog = GUI.CreateNPCDialog()
		dialog:AddText("Chưởng Môn: ...")
		dialog:AddSelection(1, "Sư Phụ, xin nhận của đệ tử một lạy")
		dialog:AddSelection(2, "Để ta suy nghĩ sau")
		dialog:Show(npc, player)
	elseif Global_NameMapItemPhaiID[scene:GetID()] ~= nil then
		local dialog = GUI.CreateNPCDialog()
		dialog:AddSelection(3, "Nhận Ngũ hành ấn")
		dialog:Show(npc, player)
	end
end
function ChuongMon:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 2 then
		GUI.CloseDialog(player)
		return
	end
	if selectionID == 1 then
		if player:GetFactionID() ~= 0 then
			self:ShowDialog(npc, player, "Ngươi đã gia nhập môn phái, không thể gia nhập thêm!")
			return
		end
		if Global_NameMapItemPhaiID[scene:GetID()] == nil then
			self:ShowDialog(npc, player, "Thông tin môn phái bị lỗi, hãy thử lại sau!")
			return
		end
		if Player.HasFreeBagSpaces(player, 3) == false then
			self:ShowDialog(npc, player, "hãy sắp xếp 3 ô trống")
			return
		end
		local factionInfo = Global_NameMapItemPhaiID[scene:GetID()]
		self:JoinFaction(scene, npc, player, factionInfo.FactionID)
		Player.AddItemLua(player, LenhBaiTayTuyDao, 3, -1, 1)
		return
	end
end
function ChuongMon:JoinFaction(scene, npc, player, factionID)
	local ret = player:JoinFaction(factionID)
	if ret == 1 then
		ChuongMon:ShowDialog(npc, player, "Gia nhập phái thành công!")
	end
end
function ChuongMon:ShowDialog(npc, player, text)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddText(text)
	dialog:Show(npc, player)
end
)";

// Như NPC/Common/TrinhBatCo.lua: có hàm JoinFaction nhưng không nhánh hội thoại nào gọi tới (code chết).
static const char* kTrinhBatCo = R"(local TrinhBatCo = Scripts[000139]
function TrinhBatCo:OnOpen(scene, npc, player,otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Hậu Sơn Phục Ngưu")
	dialog:AddSelection(5, "Kết Thúc đối thoại")
	dialog:Show(npc, player)
end
function TrinhBatCo:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 5 then
		GUI.CloseDialog(player)
	end
end
function TrinhBatCo:JoinFaction(scene, npc, player, factionID)
	local ret = player:JoinFaction(factionID)
end
)";

// Như Item/Common/TuiTanThu.lua: chưa có phái thì lựa chọn 1 mở danh sách phái (100 + mã phái).
static const char* kTuiTanThu = R"(local TuiTanThu = Scripts[200095]
function TuiTanThu:OnPreCheckCondition(scene, item, player, otherParams)
    return true
end
function TuiTanThu:OnUse(scene, item, player, otherParams)
	local dialog = GUI.CreateItemDialog()
	if player:GetFactionID()==0 then
		dialog:AddSelection(1,"Gia nhập Môn Phái.")
	else
		dialog:AddSelection(40008, "GiftCode")
	end
	dialog:AddSelection(77777, "Kết thúc đối thoại")
	dialog:Show(item, player)
end
function TuiTanThu:OnSelection(scene, item, player, selectionID, otherParams)
	if selectionID == 77777 then
		GUI.CloseDialog(player)
		return
	end
	if selectionID == 1 then
		local dialog = GUI.CreateItemDialog()
		dialog:AddText("Chọn môn phái muốn gia nhập.")
		for key, value in pairs(Global_FactionName) do
			dialog:AddSelection(100 + key, value)
		end
		dialog:Show(item, player)
		return
	end
	if selectionID >= 100 and selectionID <= #Global_FactionName + 100 then
		TuiTanThu:JoinFaction(scene, item, player, selectionID - 100)
		return
	end
end
function TuiTanThu:JoinFaction(scene, item, player, factionID)
	local ret = player:JoinFaction(factionID)
end
)";

static const char* kShop = R"(local OngChuTapHoa = Scripts[40]
function OngChuTapHoa:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Mua")
	dialog:AddSelection(2, "Kết thúc")
	dialog:Show(npc, player)
end
function OngChuTapHoa:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then
        Player.OpenShop(npc,player,15)
	end
end
)";

static const char* kRepair = R"(local LuyenKhiDaiSu = Scripts[41]
function LuyenKhiDaiSu:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(8, "Sửa trang bị")
	dialog:Show(npc, player)
end
function LuyenKhiDaiSu:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 8 then
		Player.RepairAllItem(player)
	end
end
)";

static void build(const fs::path& resources, int faction_of_town) {
    const fs::path root = resources / "Config";
    put(root / "Config/KT_Map/MapConfig.xml", kMapConfig);
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks>
  <Task ID="136" TaskClass="0" Title="Gia Nhập Môn Phái" PrevTask="-1" NextTask="0" MinLevel="10" SourceNPC="6786" SourceMapCode="-1" DestNPC="6786" DestMapCode="-1" TargetType="9" TargetNPC="-1" TargetMapCode="0" FallPercent="50" TargetNum="1" ScriptID="1000" />
</Tasks></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", kSkills);
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", kSkillProps);
    put(root / "Config/KT_Faction/Faction.xml", kFactions);
    put(root / "Config/KT_Faction/FactionAttributes.xml", kFactionAttributes);
    // Vật phẩm đọc như server Linux (KiemThe/Core/Item/ItemManager.cs:36-90, ItemSetup 674-760): BasicItem, Crafting,
    // SetItem, Other; sửa ở contract B4. TotalItem chỉ có trong cây VLTK/ không được biên dịch, nên vật phẩm ở đó
    // không phải dịch vụ dù có script vào phái.
    put(root / "Config/KT_Item/Other/scriptitem.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfItemData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <ItemData ItemID="781" Name="Túi Tân Thủ" Genre="18" ScriptID="200095" />
  <ItemData ItemID="782" Name="Không có script" Genre="18" ScriptID="-1" />
</ArrayOfItemData>)");
    put(root / "Config/KT_Item/TotalItem/magicscript.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfItemData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <ItemData ItemID="783" Name="Chỉ có trong TotalItem" Genre="18" ScriptID="200095" />
</ArrayOfItemData>)");
    for (const char* code : {"town", "wild"}) {
        const fs::path m = root / "MapConfig" / code;
        put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
        put(m / "Obs.txt", std::string(16, '\1'));
        put(m / "MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Base IsCopyScene="false" /><Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills="" /></Map>)");
        put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
        put(m / "Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
    }
    // Map 6 có trong Global_NameMapItemPhaiID; map 35 không có nên Chưởng Môn ở đó không cho vào phái.
    put(root / "MapConfig/town/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
  <NPC Code="3536" Name="Chưởng Môn" X="40" Y="40" ScriptID="152"/>
  <NPC Code="4038" Name="Trịnh Bát Cô" X="20" Y="20" ScriptID="139" />
  <NPC Code="6786" Name="Bạch Thu Lâm" X="30" Y="30" ScriptID="0" />
  <NPC Code="200" Name="Ông Chủ Tạp Hóa" X="50" Y="50" ScriptID="40" />
  <NPC Code="201" Name="Luyện Khí Đại Sư" X="60" Y="60" ScriptID="41" />
</NPCs></Map>)");
    put(root / "MapConfig/wild/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
  <NPC Code="3537" Name="Chưởng Môn khác" X="40" Y="40" ScriptID="152"/>
</NPCs></Map>)");

    const fs::path lua = resources / "LuaScripts";
    put(lua / "ScriptIndex.xml", kScriptIndex);
    put(lua / "ScriptGlobal.lua", script_global(faction_of_town));
    put(lua / "PlayerEvent.lua", "local PlayerEvent = Scripts[999999]\n");
    put(lua / "NPC/Common/ChuongMon.lua", kChuongMon);
    put(lua / "NPC/Common/TrinhBatCo.lua", kTrinhBatCo);
    put(lua / "NPC/Common/BachThuLam.lua", kTuiTanThu);   // ScriptIndex ID 000000: không NPC nào trỏ tới
    put(lua / "Item/Common/TuiTanThu.lua", kTuiTanThu);
    put(lua / "NPC/AllCity/OngChuTapHoa.lua", kShop);
    put(lua / "NPC/AllCity/LuyenKhiDaiSu.lua", kRepair);
}

static const NpcService* find(const std::vector<NpcService>& all, int npc, int map, int item) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const NpcService& s) { return s.npc == npc && s.map == map && s.item == item; });
    return it == all.end() ? nullptr : &*it;
}

int main() {
    const fs::path resources = fs::temp_directory_path() / ("ktmbot-b3-" + std::to_string(std::rand()) + std::to_string(::getpid())) / "resources";
    build(resources, 5);
    std::string error;
    auto data = gamedata::load_game_data(resources / "Config", error);
    check(data != nullptr, "nạp config thu nhỏ có phái và LuaScripts");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(resources.parent_path()); return 1; }

    // Phái và nhánh từ Faction.xml, trọng số từ FactionAttributes.xml.
    const auto factions = data->factions();
    check(factions.size() == 4 && factions[0].id == 0 && factions[1].id == 1 && factions[2].id == 5 && factions[3].id == 7,
          "mọi phái theo thứ tự Faction.xml, kể cả 0");
    if (factions.size() == 4) {
        const auto& sl = factions[1];
        const auto& em = factions[2];
        const auto& cb = factions[3];
        check(sl.sex_limit == 0 && em.sex_limit == 1 && cb.sex_limit == -1 && factions[0].routes.empty(), "Gender thành sex_limit");
        check(sl.name == "Thiếu Lâm" && cb.element == 4, "tên và ngũ hành");
        check(sl.routes.size() == 2 && sl.routes[1].id == 2 && sl.routes[1].physical && sl.routes[1].skills == std::vector<int>{29, 25},
              "nhánh: ID, IsPhysical, kỹ năng đúng thứ tự");
        check(sl.routes[0].potential_weights == std::array<int, 4>{4, 2, 4, 0}, "trọng số nhánh ngoại công: Str, Dex, Sta, Int theo SubID");
        check(cb.routes.size() == 2 && !cb.routes[0].physical && cb.routes[0].potential_weights == std::array<int, 4>{0, 0, 5, 5},
              "nhánh nội công: không cộng Sức mạnh, Thân pháp");
        check(cb.routes.size() == 2 && cb.routes[1].potential_weights == std::array<int, 4>{0, 0, 0, 0},
              "thiếu dòng FactionAttributes thì không cộng");
        check(em.routes.size() == 1 && em.routes[0].skills == std::vector<int>{95}, "phái một nhánh");
    }

    // Kỹ năng từ SkillData.xml.
    const auto* s128 = data->skill(128);
    const auto* s126 = data->skill(126);
    check(s128 && s128->faction == 7 && s128->route == 1 && s128->require_level == 1 && s128->max_level == 20 && s128->damage && !s128->physical,
          "SkillDef từ SkillData.xml");
    check(s126 && s126->require_level == 10 && s126->max_level == 10 && !s126->damage, "kỹ năng hỗ trợ");
    check(data->skill(99999) == nullptr, "kỹ năng không có thì nullptr");

    // Dịch vụ vào phái đọc từ Lua.
    const auto joins = data->services(NpcServiceKind::join_faction);
    const auto* bag = find(joins, 0, 0, 781);
    check(bag && bag->script == 200095 && bag->selections == std::vector<int>{1} && bag->faction == 0 && bag->faction_selection_base == 100 &&
          bag->min_level == 0 && bag->free_slots == 0, "Túi Tân Thủ: lựa chọn 1 rồi 100 + mã phái");
    const auto* master = find(joins, 3536, 6, 0);
    check(master && master->script == 152 && master->selections == std::vector<int>{1} && master->faction == 5 &&
          master->faction_selection_base == 0 && master->free_slots == 3 && master->min_level == 0,
          "Chưởng Môn: phái theo Global_NameMapItemPhaiID của map, túi trống 3 ô");
    check(!find(joins, 3537, 35, 0), "Chưởng Môn ở map không có trong bảng phái thì không phải dịch vụ");
    check(!find(joins, 4038, 6, 0), "hàm JoinFaction không nhánh hội thoại nào gọi (code chết) thì bỏ");
    check(!find(joins, 6786, 6, 0) && !find(joins, 0, 0, 782), "NPC, vật phẩm không có script thì không có dịch vụ");
    check(!find(joins, 0, 0, 783), "vật phẩm chỉ có trong Config/KT_Item/TotalItem thì server Linux không nạp, không tính");
    check(joins.size() == 2, "chỉ hai dịch vụ vào phái");

    const auto shops = data->services(NpcServiceKind::shop);
    check(shops.size() == 1 && shops[0].npc == 200 && shops[0].map == 6 && shops[0].selections == std::vector<int>{1} && shops[0].shop == 15,
          "cửa hàng: Player.OpenShop(npc, player, 15) sau lựa chọn 1");
    const auto repairs = data->services(NpcServiceKind::repair);
    check(repairs.size() == 1 && repairs[0].npc == 201 && repairs[0].selections == std::vector<int>{8}, "sửa đồ: Player.RepairAllItem sau lựa chọn 8");

    // Server đổi phái của map 6 trong ScriptGlobal.lua: nạp lại thấy ngay, SHA đổi.
    build(resources, 7);
    auto updated = gamedata::load_game_data(resources / "Config", error);
    const auto* moved = updated ? find(updated->services(NpcServiceKind::join_faction), 3536, 6, 0) : nullptr;
    check(moved && moved->faction == 7, "đổi bảng phái trong Lua thì dịch vụ theo phái mới");
    check(updated && updated->source_sha() != data->source_sha(), "file Lua tính vào source_sha");

    // Không có LuaScripts: vẫn nạp được, phái vẫn có, chỉ không có dịch vụ.
    fs::remove_all(resources / "LuaScripts");
    auto bare = gamedata::load_game_data(resources / "Config", error);
    check(bare && bare->factions().size() == 4 && bare->services(NpcServiceKind::join_faction).empty(), "thiếu LuaScripts không phải lỗi nạp");

    fs::remove_all(resources.parent_path());
    if (failures == 0) std::cout << "gamedata-b3=PASS\n";
    return failures == 0 ? 0 : 1;
}
