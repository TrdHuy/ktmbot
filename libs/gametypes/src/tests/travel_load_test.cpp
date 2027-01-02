// Tiêu chí xong của PR cài đặt bộ đọc (contract đi đường an toàn, architecture §9): quái theo map (map_spawns) và
// dịch chuyển bằng NPC (NpcServiceKind::travel) đọc từ config và LuaScripts của server. Chạy ở mọi lần build
// (PR cài đặt đã bỏ cờ KTMBOT_TRAVEL_CRITERIA). Bộ config thu nhỏ dùng đúng tên file, thuộc tính và mẫu Lua của
// server thật (NPC/Common/XaPhu.lua chép nguyên phần OnOpen/OnSelection, bảng Global_* như ScriptGlobal.lua); mã map,
// NPC, quái chỉ là dữ liệu test, không phải danh sách duyệt tay.
// Ca đổi config: server đổi tọa độ trong ScriptGlobal.lua thì nạp lại thấy ngay, không sửa code.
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
  <Map ID="6" MapCode="town" Name="Thạch Cổ Trấn" Width="80" Height="80" MapLevel="0" MapType="village" />
  <Map ID="1" MapCode="town2" Name="Vân Trung Trấn" Width="80" Height="80" MapLevel="0" MapType="village" />
  <Map ID="5" MapCode="town3" Name="Giang Tân Thôn" Width="80" Height="80" MapLevel="0" MapType="village" />
  <Map ID="1616" MapCode="capital" Name="Hoàng Thành" Width="80" Height="80" MapLevel="0" MapType="city" />
  <Map ID="38" MapCode="wild" Name="Trấn Đông Mộ Viên" Width="80" Height="80" MapLevel="0" MapType="fight" />
  <Map ID="101" MapCode="deep" Name="Dã ngoại cấp cao" Width="80" Height="80" MapLevel="0" MapType="fight" />
</Maps></Config>)";

// Danh mục quái: 2204 quái thường cấp 15, 3000 quái thường cấp 60, 9001 boss cấp 90.
static const char* kMonsterCatalog = R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters>
  <Monster ID="2204" Name="Quái bãi 15" MonsterType="0" SeekRange="600" Level="15" />
  <Monster ID="3000" Name="Quái bãi 60" MonsterType="0" SeekRange="600" Level="60" />
  <Monster ID="9001" Name="Boss" MonsterType="1" SeekRange="600" Level="90" />
</Monsters></Config>)";

static const char* kSkills = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
</Config>)";

static const char* kSkillProps = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
</Config>)";

static const char* kScriptIndex = R"(<?xml version="1.0" encoding="utf-8"?>
<ScriptIndex xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
	<Script ID="13" Dir="NPC/Common/XaPhu.lua" />
	<Script ID="900" Dir="NPC/Test/XaPhuThuPhi.lua" />
	<Script ID="901" Dir="NPC/Test/VeMonPhai.lua" />
</ScriptIndex>)";

// Như ScriptGlobal.lua:274-339, 670-695 (rút gọn). 23 và 224 không có trong MapConfig thu nhỏ nên phải bị bỏ.
static std::string script_global(int village1_x) {
    return R"(Global_NameMapItemPhaiID={
	[224] = { ID = 224, Name = "Minh Giáo ", PosX = 4901, PosY = 2699 ,FactionID =11 },
}
Global_NameMapPhaiID={
	[224] = { ID = 224, Name = "Minh Giáo ", PosX = 4901, PosY = 2699 },
}
Global_NameMapThanhID ={
	[23] = { ID = 23, Name = "Biện Kinh Phủ", PosX = 4041, PosY = 2443 },
}
Global_NameMapThonID={
	[5] ={ ID =5, Name = "Giang Tân Thôn" , PosX =6141, PosY = 2227 },
	[6] = { ID = 6, Name = "Thạch Cổ Trấn ", PosX =5880, PosY = 861 },
	[1] = { ID = 1, Name = "Vân Trung Trấn", PosX =)" + std::to_string(village1_x) + R"(, PosY = 675 },
}
)";
}

// Chép từ NPC/Common/XaPhu.lua của server (bỏ chú thích đầu file).
static const char* kXaPhu = R"LUA(local PhuXa = Scripts[000013]
function PhuXa:OnOpen(scene, npc, player,otherParams)
	local dialog = GUI.CreateNPCDialog()
	if scene:GetID()==1616 then
		dialog:AddText("Về Tân Thủ Thôn ")
		dialog:AddSelection(100012,"Về Thôn Ngay")
		dialog:AddSelection(100,"Không cần")
		dialog:Show(npc, player)
	else
		dialog:AddText("Ngươi muốn đi đâu ?")
		dialog:AddSelection(101,"Thành Thị")
		dialog:AddSelection(102,"Tân Thủ Thôn")
		dialog:AddSelection(103,"Môn Phái")
		dialog:AddSelection(10011, "Dịch chuyển đến Hoàng Thành liên Server")
		dialog:AddSelection(100,"Không cần")
		dialog:Show(npc, player)
	end
end
function PhuXa:OnSelection(scene, npc, player, selectionID, otherParams)
	if   selectionID == 100 then
		GUI.CloseDialog(player)
	elseif selectionID == 101 then
		local dialog = GUI.CreateNPCDialog()
		dialog:AddText("Ngươi muốn đi đâu ?")
		for key ,value in pairs (Global_NameMapThanhID) do
			if key ~= scene:GetID() then
				dialog:AddSelection(key,value.Name)
			end
		end
		dialog:Show(npc,player)
	elseif selectionID == 102 then
		local dialog = GUI.CreateNPCDialog()
		dialog:AddText("Ngươi muốn đi đâu ?")
		for key ,value in pairs (Global_NameMapThonID) do
			if value.ID ~= scene:GetID() then
				dialog:AddSelection(key,value.Name)
			end
		end
		dialog:Show(npc, player)
	elseif selectionID == 103 then
		local dialog = GUI.CreateNPCDialog()
		dialog:AddText("Ngươi muốn đi đâu ?")
  		  for key ,value in pairs (Global_NameMapPhaiID) do
			if key ~= scene:GetID() then
				dialog:AddSelection(key,value.Name)
			end
		end
		dialog:Show(npc, player)
	end
	if Global_NameMapThanhID[selectionID] ~= nil then
		player:ChangeScene(Global_NameMapThanhID[selectionID].ID,Global_NameMapThanhID[selectionID].PosX,Global_NameMapThanhID[selectionID].PosY)
		GUI.CloseDialog(player)
	elseif Global_NameMapThonID[selectionID] ~= nil then
		player:ChangeScene(Global_NameMapThonID[selectionID].ID,Global_NameMapThonID[selectionID].PosX,Global_NameMapThonID[selectionID].PosY)
		GUI.CloseDialog(player)
	elseif Global_NameMapPhaiID[selectionID] ~= nil then
		player:ChangeScene(Global_NameMapPhaiID[selectionID].ID,Global_NameMapPhaiID[selectionID].PosX,Global_NameMapPhaiID[selectionID].PosY)
		GUI.CloseDialog(player)
	end
	if selectionID == 10011 then
		player:ChangeScene(1616, 7545, 4454)
		GUI.CloseDialog(player)
		return
	end
	if selectionID == 100012 then
		player:ChangeScene(5, 6141, 2227)
		GUI.CloseDialog(player)
		return
	end
end
)LUA";

// Mẫu giả (server hiện không có Xa Phu thu phí) để kiểm luật giá: lựa chọn 1 trừ 500 bạc (MoneyType 1) rồi đổi map;
// lựa chọn 2 có CheckMoney (điều kiện không mô hình hóa) nên phải bỏ.
static const char* kPaid = R"LUA(local XaPhuThuPhi = Scripts[900]
function XaPhuThuPhi:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Đi Trấn Đông Mộ Viên (500 bạc)")
	dialog:AddSelection(2, "Đi dã ngoại cấp cao")
	dialog:Show(npc, player)
end
function XaPhuThuPhi:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then
		Player.MinusMoney(player, 1, 500)
		player:ChangeScene(38, 970, 1023)
		GUI.CloseDialog(player)
		return
	end
	if selectionID == 2 then
		if Player.CheckMoney(player, 1) < 1000 then
			GUI.CloseDialog(player)
			return
		end
		player:ChangeScene(101, 40, 40)
		GUI.CloseDialog(player)
	end
end
)LUA";

// Như nhánh "Rời khỏi đây" của NPC/Common/TruyenTongMonPhai.lua: đích tùy phái của người chơi, không đọc chắc chắn.
static const char* kFactionReturn = R"LUA(local VeMonPhai = Scripts[901]
function VeMonPhai:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1,"Rời khỏi đây")
	dialog:Show(npc, player)
end
function VeMonPhai:OnSelection(scene, npc, player, selectionID,otherParams)
	if selectionID == 1 then
		for key ,value in pairs (Global_NameMapItemPhaiID) do
			if value.FactionID == player:GetFactionID() then
				player:ChangeScene(value.ID,value.PosX,value.PosY)
			end
		end
	end
end
)LUA";

static std::string spawn_list(const std::string& body) {
    return R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters>)" + body + "</Monsters></Map>";
}

static void build(const fs::path& resources, int village1_x) {
    const fs::path root = resources / "Config";
    put(root / "Config/KT_Map/MapConfig.xml", kMapConfig);
    // Như nhiệm vụ 137 của ca chạy thật: săn 2204 ở map 38, nhận và trả ở NPC map 6.
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks>
  <Task ID="137" TaskClass="0" PrevTask="-1" NextTask="0" MinLevel="10" SourceNPC="3698" SourceMapCode="6" DestNPC="3698" DestMapCode="6" TargetType="1" TargetNPC="2204" TargetMapCode="38" PropsName="" FallPercent="0" TargetNum="10" />
</Tasks></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", kMonsterCatalog);
    put(root / "Config/KT_Skill/SkillData.xml", kSkills);
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", kSkillProps);
    for (const char* code : {"town", "town2", "town3", "capital", "wild", "deep"}) {
        const fs::path m = root / "MapConfig" / code;
        put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
        put(m / "Obs.txt", std::string(16, '\1'));
        put(m / "MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Base IsCopyScene="false" /></Map>)");
        put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
        put(m / "Monsters.xml", spawn_list(""));
        put(m / "npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs /></Map>)");
    }
    // Map 6, 1, 1616 có Xa Phu (3698, script 13); map 1 có thêm NPC thu phí (4100) và NPC về môn phái (4000).
    put(root / "MapConfig/town/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
	<NPC Code="3698" Name="Xa Phu" X="40" Y="20" ScriptID="13" />
	<NPC Code="3698" Name="Xa Phu" X="60" Y="60" ScriptID="13" />
</NPCs></Map>)");
    put(root / "MapConfig/town2/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
	<NPC Code="3698" Name="Xa Phu" X="40" Y="40" ScriptID="13" />
	<NPC Code="4100" Name="Xa Phu thu phí" X="20" Y="20" ScriptID="900" />
	<NPC Code="4000" Name="Truyền Tống Môn Phái" X="60" Y="20" ScriptID="901" />
</NPCs></Map>)");
    put(root / "MapConfig/capital/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
	<NPC Code="3698" Name="Xa Phu" X="40" Y="40" ScriptID="13" />
</NPCs></Map>)");
    put(root / "MapConfig/wild/Monsters.xml", spawn_list(R"(
  <Monster ID="1" Code="2204" X="30" Y="30" Radius="10" Num="20" />
  <Monster ID="2" Code="2204" X="50" Y="50" Radius="10" Num="20" />)"));
    put(root / "MapConfig/deep/Monsters.xml", spawn_list(R"(
  <Monster ID="1" Code="9001" X="30" Y="30" Radius="10" Num="1" />
  <Monster ID="2" Code="3000" X="50" Y="50" Radius="10" Num="20" />)"));

    const fs::path lua = resources / "LuaScripts";
    put(lua / "ScriptIndex.xml", kScriptIndex);
    put(lua / "ScriptGlobal.lua", script_global(village1_x));
    put(lua / "NPC/Common/XaPhu.lua", kXaPhu);
    put(lua / "NPC/Test/XaPhuThuPhi.lua", kPaid);
    put(lua / "NPC/Test/VeMonPhai.lua", kFactionReturn);
}

static std::vector<NpcService> at(const std::vector<NpcService>& all, int npc, int map) {
    std::vector<NpcService> out;
    for (const auto& s : all) if (s.npc == npc && s.map == map) out.push_back(s);
    return out;
}
static const NpcService* to(const std::vector<NpcService>& list, int map) {
    const auto it = std::find_if(list.begin(), list.end(), [&](const NpcService& s) { return s.to_map == map; });
    return it == list.end() ? nullptr : &*it;
}

// Tiêu Dao Cốc (KiemTheMobile#387). Hai script rút gọn từ XoYoChuanSongRen_ChengShi.lua và XoYo_BaoMing_ZhaoKan.lua; mã map là của bộ thu nhỏ.
static const char* kXoyoGo = R"LUA(local XoYoChuanSongRen_ChengShi = Scripts[902]
local EnterSceneInfo = {
	SceneID = 5,
	PosX = 1869,
	PosY = 817,
}
function XoYoChuanSongRen_ChengShi:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Đưa ta đến Tiêu Dao Cốc")
	dialog:AddSelection(100, "Ta chỉ ghé qua thôi")
	dialog:Show(npc, player)
end
function XoYoChuanSongRen_ChengShi:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 100 then
		GUI.CloseDialog(player)
		return
	end
	if selectionID == 1 then
		player:ChangeScene(EnterSceneInfo.SceneID, EnterSceneInfo.PosX, EnterSceneInfo.PosY)
	end
end
)LUA";
static const char* kXoyoRegister = R"LUA(local XoYo_BaoMing_ZhaoKan = Scripts[903]
function XoYo_BaoMing_ZhaoKan:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	if self:IsRegisterTime() == true then
		dialog:AddSelection(1, "Vào <color=yellow>Tiêu Dao Cốc (dễ)</color>")
		dialog:AddSelection(3, "Vào <color=yellow>Tiêu Dao Cốc (khó)</color>")
	end
	dialog:AddSelection(100, "Ta chỉ ghé qua...")
	dialog:Show(npc, player)
end
function XoYo_BaoMing_ZhaoKan:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 or selectionID == 3 then
		if self:IsRegisterTime() == false then
			return
		end
		EventManager.XoYo_Begin(player, selectionID)
		return
	end
end
function XoYo_BaoMing_ZhaoKan:IsRegisterTime()
	local nHour = System.GetHour()
	if nHour >= 0 and nHour < 2 then
		return true
	end
	if nHour >= 12 and nHour < 23 then
		return true
	end
end
)LUA";
static void you_long(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto file = [&](const char* item) {
        put(resources / "Config/Config/KT_CopyScenes/YouLong.xml", std::string(R"(<?xml version="1.0" encoding="utf-8"?>
<YouLong EventID="13" Duration="3600000" RequireLevel="51" LimitRoundPerDay="19" KickOutIfNoChallengeFor="350000" RequireItem=")") + item + R"(">
  <Map ID="101" EnterPosX="941" EnterPosY="563" /><NPC ID="3690" PosX="715" PosY="647" />
  <Boss ID="3689" PosX="716" PosY="648" BaseHP="10000" HPIncreaseEachLevel="1000" /><Awards Count="20" MaxTryTime="4" />
</YouLong>)");
    };
    check(load() && !load()->you_long(), "server không có YouLong.xml: rỗng");
    file("1026");
    check(load() && !load()->you_long(), "không NPC nào mở: rỗng");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex><Script ID="904" Dir="NPC/Duel.lua" /></ScriptIndex>)");
    put(resources / "LuaScripts/NPC/Duel.lua", R"(local N = Scripts[904]
function N:OnOpen(scene, npc, player, o) local d = GUI.CreateNPCDialog() d:AddSelection(1, "a") d:AddSelection(3, "b") d:Show(npc, player) end
function N:OnSelection(scene, npc, player, id, o)
  if id == 1 then Player.OpenShop(npc, player, 166)
  elseif id == 3 then local ret = EventManager.YouLong_CheckCondition(player) if ret ~= "OK" then return end EventManager.YouLong_Begin(player) end
end)");
    put(resources / "Config/MapConfig/town2/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
  <NPC Code="3571" Name="Long" X="30" Y="30" ScriptID="904" /></NPCs></Map>)");
    const auto data = load();
    const auto y = data ? data->you_long() : std::nullopt;
    check(y.has_value(), "đọc được Du Long Các");
    if (!y) return;
    check(y->entry_npc == 3571 && y->entry_selection == 3, "NPC vào tìm theo script");
    check(y->min_level == 51 && y->fights_per_day == 19 && y->ticket_item == 1026 && y->idle_kick_ms == 350000 && y->map == 101 && y->host_npc == 3690 &&
          y->host_at.x == 715 && y->boss == 3689 && y->boss_at.y == 648 && y->boss_hp == 10000 && y->boss_hp_per_level == 1000 && y->again_max == 4, "đủ trường");
    file("sai");
    check(load() && !load()->you_long(), "file sai: rỗng, bot vẫn chạy");
}
static void xoyo(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->xoyo(), "server không có XoYo.xml: rỗng, không phải lỗi nạp");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex>
	<Script ID="902" Dir="CopyScene/XoYo/Go.lua" /><Script ID="903" Dir="CopyScene/XoYo/Register.lua" /></ScriptIndex>)");
    put(resources / "LuaScripts/CopyScene/XoYo/Go.lua", kXoyoGo);
    put(resources / "LuaScripts/CopyScene/XoYo/Register.lua", kXoyoRegister);
    put(resources / "Config/MapConfig/town2/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
  <NPC Code="3237" Name="Triệu Khản" X="30" Y="30" ScriptID="902" /></NPCs></Map>)");
    put(resources / "Config/MapConfig/town3/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
  <NPC Code="3238" Name="Triệu Khản" X="40" Y="30" ScriptID="903" /></NPCs></Map>)");
    const auto file = [&](const char* duration) {
        put(resources / "Config/Config/KT_CopyScenes/XoYo.xml", std::string(R"(<?xml version="1.0" encoding="utf-8"?>
<XoYo EventID="11" LimitMember="1" RequireLevel="50" LimitRoundEachDay="2" MaxStage="5">
  <Repute><Stage Difficulty="1" OneRound="1" TwoRound="1" ThreeRound="1" FourRound="1" FiveRound="2" LossRound="1" /></Repute>
  <RegisterMap ID="5" EnterPosX="1869" EnterPosY="817" />
  <WaitingMap ID="38" EnterPosX="2044" EnterPosY="1259" />
  <Map ID="101" Type="KillMonster" Duration=")") + duration + R"(" EnterPosX="40" EnterPosY="20" Difficulty="1">
    <Monster ID="2204" PosX="20" PosY="30" BaseHP="5770" HPIncreaseEachLevel="225" AIType="5" SpawnAfter="-1" />
    <Boss ID="9001" PosX="50" PosY="60" BaseHP="342000" HPIncreaseEachLevel="1000" AIType="3" SpawnAfter="-1" />
  </Map>
  <Map ID="101" Type="UnlockTriggerAndKillMonster" Duration="600000" EnterPosX="40" EnterPosY="20" Difficulty="3" />
</XoYo>)");
    };
    file("300000");
    const auto data = load();
    check(bool(data), error.c_str());
    if (!data) return;
    const auto go = data->services(NpcServiceKind::travel);
    check(go.size() == 1 && go[0].npc == 3237 && go[0].map == 1 && go[0].to_map == 5 && go[0].selections == std::vector<int>{1} &&
          go[0].arrive.x == 1869 && go[0].arrive.y == 817 && go[0].price == 0, "bảng { Trường = số }: đọc được đường tới phòng báo danh");
    const auto x = data->xoyo();
    check(x.has_value(), "đọc được XoYo.xml");
    if (!x) return;
    check(x->min_level == 50 && x->rounds_per_day == 2 && x->stages == 5 && x->register_map == 5 && x->waiting_map == 38, "cấp, lượt, số ải, hai map");
    check(x->register_npc == 3238 && x->selections == std::map<int, int>{{1, 1}, {3, 3}}, "NPC ghi danh tìm theo script, không theo mã viết tay");
    check(x->open_hours == std::vector<std::pair<int, int>>{{0, 2}, {12, 23}}, "giờ mở đọc từ script");
    check(x->rewards.at(1) == std::vector<int>{1, 1, 1, 1, 2}, "thưởng từng ải");
    check(x->maps.size() == 2 && x->maps[0].kill_only && !x->maps[1].kill_only && x->maps[1].difficulty == 3, "hai ải cùng map, đúng thứ tự");
    const auto& s = x->maps.at(0);
    check(s.map == 101 && s.difficulty == 1 && s.duration_ms == 300000 && s.enter.x == 40 && s.foes.size() == 2 && !s.foes[0].boss &&
          s.foes[0].monster == 2204 && s.foes[0].at.y == 30 && s.foes[0].hp == 5770 && s.foes[0].hp_per_level == 225 && s.foes[1].boss &&
          s.foes[1].hp == 342000, "quái, trùm, máu, chỗ đứng");
    file("480000");
    const auto changed = load();
    check(changed && changed->xoyo() && changed->xoyo()->maps.at(0).duration_ms == 480000 && changed->source_sha() != data->source_sha(),
          "server đổi XoYo.xml: nạp lại thấy ngay");
    auto shut = std::string(kXoyoRegister);
    shut.replace(shut.find("nHour < 23"), 10, "Dong() < 23");
    put(resources / "LuaScripts/CopyScene/XoYo/Register.lua", shut);
    const auto unread = load();
    check(unread && unread->xoyo() && unread->xoyo()->open_hours.empty(), "giờ mở không đọc chắc chắn: rỗng, không đoán một nửa");
}

// Bí Cảnh (KiemTheMobile#392): chuỗi hai lựa chọn, NPC ở map có mã nhỏ nhất, không phải phụ bản.
const char* const kMiJing = R"LUA(
local Npc = Scripts[000917]
function Npc:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Mua")
	dialog:AddSelection(2, "Bí Cảnh")
	dialog:Show(npc, player)
end
function Npc:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then
		Player.OpenShop(npc, player, 37)
	elseif selectionID == 2 then
		local dialog = GUI.CreateNPCDialog()
		dialog:AddSelection(3, "Vào")
		dialog:AddSelection(50, "Thôi")
		dialog:Show(npc, player)
	elseif selectionID == 3 then
		local ret = EventManager.MiJing_CheckCondition(player)
		if ret ~= "OK" then
			return
		end
		EventManager.MiJing_Begin(player)
	end
end
)LUA";
// Thiên Võ Đường (KiemTheMobile#517).
static void dojo(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->dojo(), "server không có Dojo.xml: rỗng, không phải lỗi nạp");
    const std::string file = R"(<?xml version="1.0" encoding="utf-8"?>
<Dojo Enable="true" SkillLevel="10" MaxManaPercent="4" NextTask="137"><Maps><Map ID="1" X="1" Y="2" /></Maps><Strikes /><Enemies />
<Boss ID="278" CallLife="50" CallTargets="2278:2" CallPoints="5,6;7,8" />
<Stages><Stage ID="1" Name="Một" Level="2"><Step Type="choose" Map="1" X="1" Y="2" /></Stage>
<Stage ID="2" Name="Hai" Level="3"><Step Type="kill" Map="1" X="3" Y="4" Targets="83:2;278:1" Points="10,11;12,13;14,15" /><Step Type="reach" Map="1" X="9" Y="9" Radius="150" /><Reward Items="100:20" /></Stage></Stages>
<Kits><Kit Faction="1" Route="2" Skills="21,24" Weapon="1" /></Kits></Dojo>)";
    const auto path = resources / "Config/Config/KT_Activity/Dojo.xml";
    put(path, file);
    const auto data = load();
    const auto d = data ? data->dojo() : std::nullopt;
    check(d.has_value(), "đọc được Dojo.xml");
    if (!d) return;
    check(d->skill_level == 10 && d->max_mana_percent == 4 && d->boss == 278 && d->calls.size() == 2 && d->calls[1].monster == 2278 && d->calls[1].at.x == 7, "thuộc tính, trùm, lâu la");
    check(d->stages.size() == 2 && d->stages[0].steps[0].kind == contracts::DojoStepKind::choose && d->stages[0].steps[0].at.y == 2, "chặng, bước");
    const auto& kill = d->stages[1].steps[0];
    check(kill.count() == 3 && kill.foes[1].monster == 83 && kill.foes[1].at.y == 13 && kill.foes[2].monster == 278 && kill.foes[2].at.x == 14, "Targets trải ra từng con, ghép đúng chỗ");
    check(d->stages[1].steps[1].count() == 1 && d->stages[1].steps[1].radius == 150, "reach đếm 1");
    check(d->kits.size() == 1 && d->kits[0].route == 2 && d->kits[0].skills == std::vector<int>{21, 24}, "bộ thử");
    for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{{R"(Enable="true")", R"(Enable="false")"}, {"10,11;12,13;14,15", "10,11;12,13"}, {R"(Type="reach")", R"(Type="fly")"}}) {
        auto text = file;
        text.replace(text.find(from), from.size(), to);
        put(path, text);
        const auto other = load();
        check(other && !other->dojo(), ("coi như không có Dojo.xml: " + to).c_str());
    }
    fs::remove(path);
}
static void mi_jing(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->mi_jing(), "server không có MiJing.xml: rỗng, không phải lỗi nạp");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex><Script ID="917" Dir="NPC/QuanQuanNhu.lua" /></ScriptIndex>)");
    put(resources / "LuaScripts/NPC/QuanQuanNhu.lua", kMiJing);
    const auto npc = [](int x) { return R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs><NPC Code="2711" Name="Quan" X=")" + std::to_string(x) + R"(" Y="30" ScriptID="917" /></NPCs></Map>)"; };
    put(resources / "Config/MapConfig/town3/npcs.xml", npc(40));
    put(resources / "Config/MapConfig/town2/npcs.xml", npc(30));
    const std::string file = R"(<?xml version="1.0" encoding="utf-8"?>
<MiJing EventID="12" Duration="7200000" RequireLevel="80" LimitRoundPerDay="2"><MapInfo ID="343" EnterPosX="1" EnterPosY="2" /><MapItem ID="590" />
<Monsters><Monster ID="2038" PosX="935" PosY="1432" BaseHP="1675" HPIncreaseEachLevel="132" AIType="0" />
<Monster ID="21048" PosX="726" PosY="1065" BaseHP="134000" HPIncreaseEachLevel="10520" AIType="1" /></Monsters></MiJing>)";
    put(resources / "Config/Config/KT_CopyScenes/MiJing.xml", file);
    const auto data = load();
    const auto d = data ? data->mi_jing() : std::nullopt;
    check(d.has_value(), "đọc được MiJing.xml");
    if (!d) return;
    check(d->min_level == 80 && d->rounds_per_day == 2 && d->duration_ms == 7200000 && d->map == 343 && d->ticket == 590, "điều kiện vào");
    check(d->foes.size() == 2 && !d->foes[0].boss && d->foes[1].boss && d->foes[0].at.x == 935 && d->foes[0].hp == 1675 && d->foes[0].hp_per_level == 132, "quái");
    check(d->selections == std::vector<int>{2, 3} && d->gate_npc == 2711 && d->gate_map == 1, "chuỗi lựa chọn, NPC ở map có mã nhỏ nhất");
    put(resources / "Config/Config/KT_CopyScenes/MiJing.xml", file.substr(0, file.find("<Monsters>")) + "</MiJing>");
    const auto broken = load();
    check(broken && !broken->mi_jing(), "file thiếu quái: coi như không có, không phải lỗi nạp");
}

// Bạch Hổ Đường (KiemTheMobile#394): cửa đọc từ script Lua, giờ từ Activity.xml, tầng từ BaiHuTang.xml.
static void bai_hu_tang(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->bai_hu_tang(), "server không có BaiHuTang.xml: rỗng, không phải lỗi nạp");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex><Script ID="917" Dir="NPC/HuWei.lua" /></ScriptIndex>)");
    const std::string lua = R"LUA(
local HuWei = Scripts[917]
local Details = {
	[1] = { RequireLevel = {Min = 60, Max = 89}, EnterScene = { SceneID = 226, PosX = 1449, PosY = 821, }, },
	[99] = { RequireLevel = {Min = 90, Max = 200}, EnterScene = { SceneID = 234, PosX = 1449, PosY = 821, }, },
}
function HuWei:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 100 then
		return
	end
	if selectionID == 1 then
		if EventManager.BaiHuTang_HasCompletedToday(player) == true then
			return
		end
		player:ChangeScene(Details[scene:GetID()].EnterScene.SceneID, 1, 2)
	end
end
)LUA";
    put(resources / "LuaScripts/NPC/HuWei.lua", lua);
    put(resources / "Config/Config/KT_Activity/Activity.xml", R"(<?xml version="1.0" encoding="utf-8"?><Activities>
<Activity ID="100" Type="1" Time="08;50_11;50" DurationTicks="600000" /><Activity ID="101" Type="1" Time="09;00_12;00" DurationTicks="1200000" /></Activities>)");
    const std::string file = R"(<?xml version="1.0" encoding="utf-8"?><BaiHuTang ID="10"><Prepare><Activity ActivityID="100" ActivityLevel="80" MapIDs="226" /></Prepare>
<Round1><Activity ActivityID="101" ActivityLevel="80" MapIDs="226;227" /><Activity ActivityID="106" ActivityLevel="120" MapIDs="234" />
<Monsters><Monster IDs="101_2660;106_2662" PosX="969" PosY="1287" BaseHP="1000" HPIncreaseEachLevel="300" /></Monsters>
<Boss IDs="101_2661;106_2663" RandomPos="2684_1441;2019_1810" BaseHP="10000" HPIncreaseEachLevel="100000" SpawnAfter="300000" />
<Teleport PosX="4240" PosY="2116" Radius="100" /><OutMapInfo><Map FromMapID="226" OutMapID="225" /></OutMapInfo>
<NextMapInfo><Map FromMapID="226" NextMapID="230" /></NextMapInfo></Round1></BaiHuTang>)";
    put(resources / "Config/Config/KT_GameEvents/BaiHuTang.xml", file);
    const auto data = load();
    const auto d = data ? data->bai_hu_tang() : std::nullopt;
    check(d.has_value(), "đọc được Bạch Hổ Đường");
    if (!d) return;
    check(d->register_at == std::vector<int>{530, 710} && d->register_ms == 600000, "giờ báo danh");
    check(d->doors.size() == 1 && d->doors[0].hall_map == 1 && d->doors[0].npc == 2711 && d->doors[0].map == 226 && d->doors[0].selections == std::vector<int>{1} &&
          d->doors[0].min_level == 60 && d->doors[0].max_level == 89, "cửa, cấp, lựa chọn");
    check(d->stages.size() == 2 && d->stages[0].map == 226 && d->stages[0].next_map == 230 && d->stages[0].out_map == 225 && d->stages[0].starts == std::vector<int>{540, 720} &&
          d->stages[0].boss_after_ms == 300000 && d->stages[0].exit.x == 4240, "tầng; hoạt động không có trong Activity.xml thì bỏ");
    check(d->stages[0].foes.size() == 3 && d->stages[0].foes[0].monster == 2660 && !d->stages[0].foes[0].boss && d->stages[0].foes[2].boss && d->stages[0].foes[2].at.x == 2019 &&
          d->stages[0].foes[2].monster == 2661, "quái thường, mỗi chỗ trùm một dòng");
    put(resources / "LuaScripts/NPC/HuWei.lua", "-- trống\n");
    const auto shut = load();
    check(shut && !shut->bai_hu_tang(), "không đọc được cửa: coi như không có");
}

// Vượt ải gia tộc (KiemTheMobile#395): lựa chọn mở phó bản chỉ hiện với tộc trưởng nên nằm trong một if của OnOpen.
static void family_fuben(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->family_fuben(), "server không có FamilyFuBen.xml: rỗng, không phải lỗi nạp");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex><Script ID="200" Dir="NPC/MaXuyenSon.lua" /></ScriptIndex>)");
    put(resources / "LuaScripts/NPC/MaXuyenSon.lua", R"LUA(
local MaXuyenSon = Scripts[200]
function MaXuyenSon:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(3, "Đổi phần thưởng")
	if player:GetFamilyID() > 0 and player:GetFamilyRank() == Global_FamilyRank.Master then
		dialog:AddSelection(4, "Bắt đầu Vượt ải gia tộc")
	end
	dialog:Show(npc, player)
end
function MaXuyenSon:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 3 then
		return
	end
	if selectionID == 4 then
		local ret = EventManager.FamilyFuBen_CheckCondition(player)
		if ret ~= "OK" then
			self:ShowDialog(npc, player, ret)
			return
		end
		EventManager.FamilyFuBen_Begin(player)
		return
	end
end
)LUA");
    const auto npc = [](int x) { return R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs><NPC Code="2955" Name="Mã" X=")" + std::to_string(x) + R"(" Y="30" ScriptID="200" /></NPCs></Map>)"; };
    put(resources / "Config/MapConfig/town3/npcs.xml", npc(40));
    put(resources / "Config/MapConfig/town2/npcs.xml", npc(30));
    const auto file = [&](const std::string& coin, const std::string& extra) {
        put(resources / "Config/Config/KT_CopyScenes/FamilyFuBen.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<FamilyFuBen><Config EventID="14" Duration="7200000" PrepareDuration="60000" MaxParticipatedTimesPerWeek="2" MinLevel="80" />
<Map MapID="101" EnterPosX="65" EnterPosY="31" /><Item FamilyCoinItemID="371" )" + coin + R"( /><GameRule>
<Step ID="1"><Boss ID="6754" PosX="98" PosY="76" BaseHP="600000" HPIncreaseEachLevel="7" /><Boss ID="6754" PosX="139" PosY="52" BaseHP="600000" HPIncreaseEachLevel="0" />
<Teleport PosX="12" PosY="66" ToMapID="-1" ToPosX="13" ToPosY="70" /></Step>
<Step ID="2">)" + extra + R"(<Teleport PosX="149" PosY="81" ToMapID="-1" ToPosX="-1" ToPosY="-1" /></Step></GameRule></FamilyFuBen>)");
    };
    file(R"(FamilyCoinPerBoss="4")", "");
    const auto data = load();
    const auto d = data ? data->family_fuben() : std::nullopt;
    check(d.has_value(), "đọc được FamilyFuBen.xml");
    if (!d) return;
    check(d->min_level == 80 && d->rounds_per_week == 2 && d->prepare_ms == 60000 && d->duration_ms == 7200000 && d->map == 101 && d->enter.x == 65, "điều kiện, map");
    check(d->bosses.size() == 2 && d->bosses[0].monster == 6754 && d->bosses[0].at.x == 98 && d->bosses[0].hp_per_level == 7 && d->bosses[1].at.y == 52, "trùm đúng thứ tự");
    check(d->exit && d->exit->x == 149 && d->coin == 371 && d->coin_per_boss == 4, "cổng ra là cổng về chỗ báo danh, đồng mỗi trùm");
    check(d->selections == std::vector<int>{4} && d->gate_npc == 2955 && d->gate_map == 1 && d->gate.x == 30, "lựa chọn của tộc trưởng, chỗ hẹn ở map có mã nhỏ nhất");
    file("", "");
    const auto old = load();
    check(old && old->family_fuben() && old->family_fuben()->coin_per_boss == 0, "dữ liệu cũ không có FamilyCoinPerBoss: 0, vẫn đọc được");
    file("", R"(<Trigger ID="1" PosX="1" PosY="1" />)");
    const auto odd = load();
    check(odd && !odd->family_fuben(), "phó bản có cơ quan: coi như không có, không phải lỗi nạp");
}

// Quân doanh (KiemTheMobile#396): lựa chọn truyền số thứ tự phó bản (selectionID - 1), nhiệm vụ của MilitaryCamp.xml, NPC đưa ra chỉ có trong file đó.
static void military_camp(const fs::path& resources) {
    using K = contracts::CampTaskKind;
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->military_camp(), "server không có MilitaryCamp.xml: rỗng, không phải lỗi nạp");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex><Script ID="139" Dir="NPC/Common/TrinhBatCo.lua" /><Script ID="13" Dir="NPC/Common/XaPhu.lua" /></ScriptIndex>)");
    const auto script = [&](const std::string& begin) {
        put(resources / "LuaScripts/NPC/Common/TrinhBatCo.lua", R"LUA(
local TrinhBatCo = Scripts[000139]
function TrinhBatCo:OnOpen(scene, npc, player,otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Một")
	dialog:AddSelection(2, "Hai")
	dialog:AddSelection(5, "Kết Thúc đối thoại")
	dialog:Show(npc, player)
end
function TrinhBatCo:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 5 then
		GUI.CloseDialog(player)
	end
	if selectionID >= 1 and selectionID <= 2 then
		local nIndex = selectionID - 1
		local strRet = EventManager.MilitaryCamp_CheckCondition(player, nIndex)
		if strRet ~= "OK" then
			dialog:Show(npc, player)
			return
		end
		)LUA" + begin + R"LUA((player, nIndex)
		return
	end
end
)LUA");
    };
    script("EventManager.MilitaryCamp_Begin");
    put(resources / "Config/MapConfig/town3/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs><NPC Code="4038" Name="T" X="40" Y="30" ScriptID="139" /></NPCs></Map>)");
    put(resources / "Config/MapConfig/town2/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs><NPC Code="4038" Name="T" X="30" Y="30" ScriptID="139" /></NPCs></Map>)");
    const auto event = [](int map, const std::string& tasks) {
        return R"(<Event ID="1" Name="Phó bản )" + std::to_string(map) + R"(" Duration="5400000"><Config MapID=")" + std::to_string(map) + R"(" EnterPosX="10" EnterPosY="10" OutMapID="1" OutPosX="1" OutPosY="1" />
<Award Kind="Main" MinLevel="90" Exp="1500000" Silver="5000" Repute="3" /><Award Kind="Daily" MinLevel="110" Exp="3000000000" /><NPCs><NPC ID="3698" PosX="20" PosY="20" ScriptID="13" /></NPCs>
<Stage ID="1"><Tasks>)" + tasks + R"(</Tasks><Monsters><Monster ID="2204" PosX="5" PosY="5" BaseHP="-10" HPIncreaseEachLevel="1" /></Monsters>
<Teleports><Teleport PosX="60" PosY="60" ToPosX="10" ToPosY="70" SpawnImmediate="false" /></Teleports><Triggers><Trap PosX="30" PosY="70" Radius="20" /><KeyTrigger ID="4019" TriggerID="1" ObstacleTriggerID="4" Name="Cơ quan" PosX="12" PosY="30" CollectTick="5000" /><KeyTrigger ID="4019" TriggerID="2" ObstacleTriggerID="5" Name="Cơ quan cũ" PosX="12" PosY="34" CollectTick="5000" /><ObstacleTrigger ID="4016" TriggerID="4" Name="Cửa" PosX="40" PosY="40" ToX="44" ToY="44" Radius="9" BackX="36" BackY="36" /><ObstacleTrigger ID="4016" TriggerID="5" Name="Cửa không chặn" PosX="40" PosY="40" ToX="44" ToY="44" /></Triggers></Stage></Event>)";
    };
    const std::string tasks = R"(<Task ID="1" Name="Hái" Type="1" RequireTasks="-1"><Target Items="371_5" RequireAllMembers="true" /><GrowPoints ID="4169" Name="Hoa" CollectTick="2000" ItemID="371"><Position PosX="11" PosY="12" /><Position PosX="13" PosY="14" /></GrowPoints></Task>
<Task ID="2" Name="Trùm" Type="2" RequireTasks="1"><Boss ID="9001" PosX="30" PosY="30" BaseHP="600000" HPIncreaseEachLevel="7" /><ChildBoss ID="9002" PosX="31" PosY="30" BaseHP="6" HPIncreaseEachLevel="7" /><ChildBoss ID="9003" PosX="31" PosY="31" BaseHP="6" HPIncreaseEachLevel="7" /></Task>
<Task ID="3" Name="Bấm lần lượt" Type="6" RequireTasks="1;2"><IndexTriggers><Position PosX="41" PosY="1" /><Position PosX="42" PosY="2" /><Trigger ID="9" Name="Hai" CollectTick="500" Order="2" /><Trigger ID="9" Name="Một" CollectTick="500" Order="1" /></IndexTriggers></Task>
<Task ID="4" Name="Đoán" Type="8" RequireTasks="3"><NPC ID="77" Name="Nữ" PosX="50" PosY="50" /></Task>
<Task ID="5" Name="Quân bài" Type="11" RequireTasks="-1" Chest="2"><DropMonster ID="2204" /><Target Items="372_5" RequireAllMembers="true" /></Task>
<Task ID="6" Name="Số xui" Type="12" RequireTasks="5"><NPC ID="78" Name="Du" PosX="51" PosY="50" /><Config MinNumber="1" MaxNumber="99" Choices="3" Rounds="3" AnswerTicks="60000" Chest="2" UnluckyChest="2" /></Task>)";
    const auto file = [&](const std::string& first, const std::string& second) {
        put(resources / "Config/Config/KT_CopyScenes/MilitaryCamp.xml", R"(<?xml version="1.0" encoding="utf-8"?><MilitaryCamp><Condition RequireLevel="90" LimitMembers="4" RoundsPerDay="4" MainAwardsPerWeek="3" DailySilverPerWeek="2" /><Chests><Chest ID="2" Name="Rương" Items="1_100_0" /></Chests>)" + first + second + "</MilitaryCamp>");
    };
    file(event(101, tasks), event(38, tasks));
    const auto data = load();
    const auto d = data ? data->military_camp() : std::nullopt;
    check(d.has_value(), "đọc được MilitaryCamp.xml");
    if (!d) return;
    check(d->min_level == 90 && d->min_members == 4 && d->rounds_per_day == 4 && d->main_awards == 3 && d->daily_silver == 2 && d->chests.at(2) == "Rương" && d->events.size() == 2, "điều kiện");
    check(d->gate_map == 1 && d->gate_npc == 4038 && d->gate.x == 30 && d->events[0].selections == std::vector<int>{1} && d->events[1].selections == std::vector<int>{2}, "lựa chọn n đưa tới phó bản n - 1, chỗ hẹn ở map có mã nhỏ nhất");
    const auto& e = d->events[0];
    check(e.map == 101 && e.awards.size() == 2 && e.awards[0].main && e.awards[0].silver == 5000 && e.awards[0].repute == 3 && !e.awards[1].main && e.awards[1].exp == 3000000000LL && e.awards[1].min_level == 110 && e.duration_ms == 5400000 && e.leave_npc == 3698 && e.leave_at.x == 20 && !e.leave.empty(), "phó bản, NPC đưa ra");
    const auto& t = e.stages.front().tasks;
    check(t.size() == 6 && t[0].kind == K::collect && t[0].each_member && t[0].items == std::vector<std::pair<int, int>>{{371, 5}} && t[0].spots.size() == 2 && t[0].triggers.front().collect_ms == 2000, "thu thập");
    check(t[1].kind == K::boss && t[1].foes.front().boss && t[1].foes.size() == 1 && t[1].guards.size() == 2 && t[1].foes.front().hp_per_level == 7 && t[2].after == std::vector<int>{1, 2}, "trùm, nhiệm vụ trước");
    check(t[2].triggers[0].name == "Một" && t[2].spots[0].x == 42 && t[2].triggers[1].name == "Hai" && t[2].spots[1].x == 41, "cơ quan xếp theo Order, chỗ đứng đi theo");
    check(t[3].npc == 77 && t[3].at.x == 50 && !e.stages.front().portals.front().at_start && e.stages.front().traps.front().radius == 20 && e.stages.front().foes.size() == 1, "NPC, cổng, bẫy, quái của tầng");
    check(t[4].kind == K::loot && t[4].drop == 2204 && t[4].items.front().second == 5 && t[4].each_member && t[4].chest == 2 && e.stages.front().foes.front().hp == -10, "quái rơi đồ, máu gốc âm");
    check(t[5].kind == K::unlucky && t[5].npc == 78 && t[5].choices == 3 && t[5].chest == 2, "đoán số xui");
    const auto& doors = e.stages.front().barriers;
    check(doors.size() == 1 && doors[0].name == "Cửa" && doors[0].radius == 9 && doors[0].back.x == 36 && doors[0].key.name == "Cơ quan" && doors[0].key.collect_ms == 5000 && doors[0].key_at.y == 30, "chỉ cửa có Radius mới chặn đường");
    check(e.stages.front().revive.x == 10, "không ghi chỗ sống lại: chỗ vào");
    // Dữ liệu cũ chỉ là mẫu: script chưa gọi MilitaryCamp_Begin, hoặc nhiệm vụ không có mục tiêu.
    script("GUI.CloseDialog");
    const auto closed = load();
    check(closed && !closed->military_camp(), "không NPC nào mở: coi như không có, không phải lỗi nạp");
    script("EventManager.MilitaryCamp_Begin");
    file(event(101, R"(<Task ID="1" Name="Mẫu" Type="1" RequireTasks="-1" />)"), event(38, tasks));
    const auto sample = load();
    check(sample && !sample->military_camp(), "dữ liệu mẫu: coi như không có, không phải lỗi nạp");
}

// Tranh đoạt lãnh thổ (KiemTheMobile#398): lựa chọn 4 và 3 của Quan Lãnh Thổ cùng một lời gọi, mỗi lúc chỉ hiện một.
static void guild_war(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->guild_war(), "server không có GuildWarConfig.xml: rỗng, không phải lỗi nạp");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex><Script ID="16" Dir="NPC/Common/QuanLanhTho.lua" /></ScriptIndex>)");
    const auto script = [&](const std::string& call) {
        put(resources / "LuaScripts/NPC/Common/QuanLanhTho.lua", R"LUA(
local QuanLanhTho = Scripts[000016]
function QuanLanhTho:OnOpen(scene, npc, player, otherParams)
	local State = Player.CheckGuildWarState();
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Từ điển")
	if State == 1 or State == 2 then
		dialog:AddSelection(4, "Tuyên Chiến")
	elseif State == 5 then
		dialog:AddSelection(3, "Phần thưởng")
	end
	dialog:AddSelection(7, "Ta không mua nữa")
	dialog:Show(npc, player)
end
function QuanLanhTho:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 4 or selectionID == 3  then
		)LUA" + call + R"LUA(
	end
	if selectionID == 7 then
		GUI.CloseDialog(player)
	end
end
)LUA");
    };
    script("Player.NpcGuildWarBattle(npc,player)");
    put(resources / "Config/MapConfig/town2/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs><NPC Code="3406" Name="Q" X="30" Y="30" ScriptID="16" /></NPCs></Map>)");
    const auto file = [&](const std::string& times) {
        const std::string pillar = R"(<ObjectPostion Name="Trụ" ID="3424" Posx="20" PosY="20" IsMonster="false" /><ObjectPostion Name="Lính" ID="3413" Posx="25" PosY="25" IsMonster="true" />)";
        put(resources / "Config/Config/KT_Battle/GuildWarConfig.xml", R"(<?xml version="1.0" encoding="utf-8"?><GuildWardConfig>
<WarMapConfigs MapID="1" MapName="Thôn" FightMapID="38" Star="2">)" + pillar + R"(</WarMapConfigs><WarMapConfigs MapID="38" MapName="Đất" FightMapID="-1" Star="2">)" + pillar +
R"(</WarMapConfigs><WarMapConfigs MapID="9999" MapName="Không nạp" FightMapID="-1" Star="2">)" + pillar + R"(</WarMapConfigs>)" + times +
R"(<NearMapConfig MapId="38" MapName="Đất"><NearMap>1</NearMap><NearMap>9999</NearMap></NearMapConfig></GuildWardConfig>)");
    };
    const std::string times = R"(<DayOfWeek>6</DayOfWeek><DayOfWeek>7</DayOfWeek><OpenTime Hours="20" Minute="5" /><Activity SIGN_UP_DULATION="300" WAR_DULATION="3000" WAR_STOP="300" WAR_CLEAR="200" />)";
    file(times);
    const auto data = load();
    const auto d = data ? data->guild_war() : std::nullopt;
    check(d.has_value(), "đọc được GuildWarConfig.xml");
    if (!d) return;
    check(d->lands.size() == 2 && d->lands[0].fight_map == 38 && d->lands[0].village() && !d->lands[1].village() && d->lands[1].fight_map == 38, "thôn đánh ở map khác, đất ngoài đánh tại chỗ, bỏ map không nạp");
    check(d->lands[0].pillar == 3424 && d->lands[0].pillars.size() == 1 && d->lands[0].name == "Thôn", "long trụ, không lấy lính");
    check(d->days == std::vector<int>{6, 7} && d->open == std::pair{20, 5} && d->register_ms == 300000 && d->war_ms == 3000000 && d->last_ms == 300000 && d->award_ms == 200000, "giờ");
    check(d->near.at(38) == std::vector<int>{1, 9999}, "liền kề");
    auto choices = d->selections; std::sort(choices.begin(), choices.end());
    check(choices == std::vector<int>{3, 4} && !d->clerks.empty() && d->clerks.front().npc == 3406 && d->clerks.front().at.x == 30, "Quan Lãnh Thổ và hai lựa chọn");
    file("");
    const auto sample = load();
    check(sample && !sample->guild_war(), "thiếu giờ: coi như không có, không phải lỗi nạp");
    file(times);
    script("GUI.CloseDialog(player)");
    const auto closed = load();
    check(closed && !closed->guild_war(), "NPC không còn gọi: coi như không có, không phải lỗi nạp");
}

// Tần Lăng (KiemTheMobile#397): giờ từ Activity.xml, tầng đầu từ EmperorTomb.xml, NPC vào ở npcs.xml, NPC ra chỉ có trong EmperorTomb.xml.
static void emperor_tomb(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const auto none = load();
    check(none && !none->emperor_tomb(), "server không có EmperorTomb.xml: rỗng, không phải lỗi nạp");
    put(resources / "LuaScripts/ScriptIndex.xml", R"(<?xml version="1.0" encoding="utf-8"?><ScriptIndex><Script ID="13" Dir="NPC/Common/XaPhu.lua" /><Script ID="917" Dir="NPC/Tomb.lua" /></ScriptIndex>)");
    put(resources / "LuaScripts/NPC/Tomb.lua", R"LUA(
local Tomb = Scripts[917]
function Tomb:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Vào")
	dialog:AddSelection(100, "Thôi")
	dialog:Show(npc, player)
end
function Tomb:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then
		local ret = EventManager.EmperorTomb_EnterMap_CheckCondition(player)
		if ret ~= "OK" then
			return
		end
		EventManager.EmperorTomb_MoveToMap(player)
	end
end
)LUA");
    put(resources / "Config/Config/KT_Activity/Activity.xml", R"(<?xml version="1.0" encoding="utf-8"?><Activities>
<Activity ID="400" Type="1" Time="18;00" DurationTicks="79230000" /><Activity ID="402" Type="1" Time="16;00" DurationTicks="-1" /></Activities>)");
    const auto stage = [](int id, int map, int exit_script) {
        return "<Stage ID=\"" + std::to_string(id) + "\" MapID=\"" + std::to_string(map) + "\" RequireNightPearl=\"" + std::to_string(id - 1) + "\"><SafeZones><Zone PosX=\"10\" PosY=\"20\" Radius=\"30\" /></SafeZones><NPCs><NPC ID=\"3698\" PosX=\"40\" PosY=\"20\" ScriptID=\"" +
               std::to_string(exit_script) + R"(" /></NPCs><Monsters><Monster ID="2270" PosX="1" PosY="2" BaseHP="845440" HPIncreaseEachLevel="225" RespawnTicks="40000" /></Monsters>
<MiniBoss MinDuration="1" MaxDuration="2"><Boss ID="2429" PosX="3" PosY="4" BaseHP="5" HPIncreaseEachLevel="6" /><Boss ID="2429" PosX="7" PosY="8" BaseHP="5" HPIncreaseEachLevel="6" /></MiniBoss>
<BigBoss><Boss ID="2474" PosX="9" PosY="9" BaseHP="5" HPIncreaseEachLevel="6" SpawnAt="9:00" /></BigBoss><Teleports><Teleport Name="Cửa" PosX="50" PosY="60" ToMapID=")" + std::to_string(map == 6 ? 101 : 6) + R"(" ToPosX="70" ToPosY="80" /></Teleports></Stage>)";
    };
    const auto file = [&](int exit_script) {
        put(resources / "Config/Config/KT_GameEvents/EmperorTomb.xml", R"(<?xml version="1.0" encoding="utf-8"?><EmperorTomb><Config LimitLevel="100" DurationPerDay="7200000" NightPearlItemID="796" MonsterLevel="115" />
<Event><Relive MapID="6" PosX="11" PosY="12" />)" + stage(1, 6, exit_script) + stage(2, 101, exit_script) + stage(3, 98765, exit_script) + "</Event></EmperorTomb>");
    };
    file(13);
    const auto data = load();
    const auto d = data ? data->emperor_tomb() : std::nullopt;
    check(d.has_value(), "đọc được Tần Lăng");
    if (!d) return;
    check(d->min_level == 100 && d->duration_ms == 7200000 && d->monster_level == 115 && d->map == 6 && d->enter.x == 11, "các số, tầng của Relive");
    check(d->opens_at == 18 * 60 && d->open_ms == 22 * 3600000ull, "mở 18:00, đóng 16:00 hôm sau, trước DurationTicks");
    const auto& foes = d->stages.at(0).foes;
    check(foes.size() == 4 && !foes[0].boss && foes[0].monster == 2270 && foes[1].boss && foes[2].at.x == 7 && foes[3].monster == 2474 && foes[3].boss, "chỉ quái, trùm của tầng đó");
    check(d->pearl == 796 && d->stages.size() == 2 && d->stages[0].map == 6 && d->stages[0].pearls == 0 && d->stages[1].map == 101 && d->stages[1].pearls == 1, "các tầng, bỏ từ tầng thiếu map");
    const auto& gate = d->stages[0].gates.at(0);
    check(d->stages[0].respawn_ms == 40000 && gate.at.x == 50 && gate.to_map == 101 && gate.arrive.y == 80, "cổng, giờ hồi sinh");
    check(d->safe.size() == 1 && d->safe[0].radius == 30, "khu an toàn");
    check(!d->doors.empty() && std::all_of(d->doors.begin(), d->doors.end(), [](const auto& x) {
        return x.map != 6 && x.npc == 2711 && x.at.x > 0 && x.selections == std::vector<int>{1} && x.to_map == 6; }), "mọi NPC vào");
    check(d->doors.front().map == 1, "NPC vào ở map 1");
    check(d->exit.npc == 3698 && d->exit.at.x == 40 && !d->exit.selections.empty() && d->exit.to_map == 1, "NPC ra: ưu tiên thành có NPC vào");
    file(917);
    const auto stuck = load();
    check(stuck && !stuck->emperor_tomb(), "không có lối ra: coi như không có");
}

// Thương Hội (KiemTheMobile#388): FirmTask.xml, nguồn của món phải nộp, lúc mọc lại của con canh.
static void firm(const fs::path& resources) {
    std::string error;
    auto load = [&] { return gamedata::load_game_data(resources / "Config", error); };
    const fs::path root = resources / "Config";
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks>
  <Task ID="8009" TaskClass="3" PrevTask="-1" NextTask="0" MinLevel="60" SourceNPC="3698" SourceMapCode="6" DestNPC="3698" DestMapCode="6" TargetType="5" TargetNPC="0" TargetMapCode="0" PropsName="645" FallPercent="0" TargetNum="2" />
</Tasks></Config>)");
    put(root / "Config/KT_Drop/DropBuild.xml", R"(<?xml version="1.0" encoding="utf-8"?><ArrayOfDropProfile><DropProfile DropProfileID="a" ItemID="645" Rate="10" /><DropProfile DropProfileID="a" ItemID="700" Rate="10" />
<DropProfile DropProfileID="b" ItemID="645" Rate="0" /></ArrayOfDropProfile>)");
    put(root / "Config/KT_Drop/MapDropProfile.xml", R"(<?xml version="1.0" encoding="utf-8"?><ArrayOfMapDropInfo><MapDropInfo MonsterID="3000" DropProfile="a" /><MapDropInfo MonsterID="2204" DropProfile="b" />
<MapDropInfo MonsterID="2204" DropProfile="a" /><MapDropInfo MonsterID="9001" DropProfile="a" /></ArrayOfMapDropInfo>)");
    put(root / "MapConfig/deep/Monsters.xml", spawn_list(R"(
  <Monster ID="1" Code="9001" X="30" Y="30" Radius="10" Num="1" Timeslot="78" />
  <Monster ID="2" Code="3000" X="30" Y="30" Radius="10" Num="1" Timeslot="-1" />)"));
    const auto none = load();
    check(none && !none->firm() && none->droppers(645).empty(), "server cũ không có FirmTask.xml: rỗng, không phải lỗi nạp");
    const auto file = root / "Config/KT_Task/FirmTask.xml";
    put(file, R"(<?xml version="1.0" encoding="utf-8"?><FirmTask MinLevel="60" MinPrestige="50" WeekLimit="40" FastToken="500">
<Milestone Count="40" Exp="1" Prestige="40" ItemID="189" ItemNumber="2" /><Milestone Count="10" Exp="1" Prestige="0" ItemID="188" ItemNumber="3" /></FirmTask>)");
    const auto data = load();
    const auto d = data ? data->firm() : std::nullopt;
    check(d && d->min_level == 60 && d->min_prestige == 50 && d->week_limit == 40 && d->milestones.size() == 2 && d->milestones[0].count == 10 && d->milestones[0].item == 188 &&
          d->milestones[0].number == 3 && d->milestones[1].count == 40, "điều kiện, số lượt, mốc theo thứ tự");
    check(data && data->droppers(645) == std::vector<int>{3000, 9001} && data->droppers(700).empty(), "quái rơi: dòng đầu của từng quái, chỉ món phải nộp");
    for (const auto& s : data ? data->map_spawns(101) : std::vector<contracts::MonsterSpawn>{})
        check(s.respawn_ms == (s.monster == 9001 ? 78000u : 0u), "Timeslot đổi ra ms");
    put(file, R"(<FirmTask MinLevel="x" />)");
    const auto broken = load();
    check(broken && !broken->firm(), "file sai: coi như không có, vẫn nạp được phần còn lại");
}

int main() {
    const fs::path resources = fs::temp_directory_path() / ("ktmbot-travel-" + std::to_string(std::rand()) + std::to_string(::getpid())) / "resources";
    build(resources, 8242);
    std::string error;
    auto data = gamedata::load_game_data(resources / "Config", error);
    check(data != nullptr, "nạp config thu nhỏ có Xa Phu và quái theo map");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(resources.parent_path()); return 1; }

    // Quái theo map: cùng nội dung spawns(monster), theo mã quái tăng dần; boss vẫn có nhưng ordinary = false.
    const auto deep = data->map_spawns(101);
    check(deep.size() == 2 && deep[0].monster == 3000 && deep[0].ordinary && deep[0].level == 60 &&
          deep[1].monster == 9001 && !deep[1].ordinary && deep[1].level == 90, "map_spawns(101): quái thường và boss");
    const auto wild = data->map_spawns(38);
    const auto by_monster = data->spawns(2204);
    check(wild.size() == 1 && wild[0].map == 38 && wild[0].monster == 2204 && wild[0].level == 15 &&
          wild[0].areas.size() == 2 && by_monster.size() == 1 && by_monster[0].areas.size() == wild[0].areas.size(),
          "map_spawns(38) giống spawns(2204) ở map 38");
    check(data->map_spawns(6).empty() && data->map_spawns(1).empty(), "thôn không có quái");
    check(data->map_spawns(999).empty(), "map không có trong config: rỗng");

    const auto travel = data->services(NpcServiceKind::travel);
    for (const auto& s : travel)
        check(s.kind == NpcServiceKind::travel && s.item == 0 && s.to_map != s.map && data->map(s.to_map) != nullptr,
              "travel: đúng loại, mở bằng NPC, đích có trong MapConfig, khác map đặt NPC");

    // Xa Phu ở map 6: Tân Thủ Thôn (102) tới 1 và 5, không có 6 (bị lọc value.ID ~= scene); 10011 tới 1616.
    // Thành Thị 23 và Môn Phái 224 không có trong MapConfig nên bỏ. Hai vị trí cùng NPC, cùng map: một bộ dịch vụ.
    const auto six = at(travel, 3698, 6);
    const auto* one = to(six, 1);
    check(one && one->script == 13 && one->selections == std::vector<int>{102, 1} && one->arrive.x == 8242 &&
          one->arrive.y == 675 && one->price == 0 && one->currency.empty(), "map 6 -> 1: lựa chọn 102 rồi 1, miễn phí");
    const auto* five = to(six, 5);
    check(five && five->selections == std::vector<int>{102, 5} && five->arrive.x == 6141 && five->arrive.y == 2227,
          "map 6 -> 5");
    const auto* capital = to(six, 1616);
    check(capital && capital->selections == std::vector<int>{10011} && capital->arrive.x == 7545 && capital->arrive.y == 4454,
          "map 6 -> 1616: ChangeScene hằng số, một lựa chọn");
    check(six.size() == 3 && !to(six, 6) && !to(six, 23) && !to(six, 224), "map 6: đúng ba đích, không trùng");

    // Xa Phu ở map 1616: nhánh scene:GetID()==1616 chỉ có 100012 về map 5.
    const auto hc = at(travel, 3698, 1616);
    check(hc.size() == 1 && hc[0].to_map == 5 && hc[0].selections == std::vector<int>{100012} && hc[0].arrive.x == 6141,
          "map 1616: chỉ lựa chọn 100012");

    // Xa Phu ở map 1: có 6 và 5, không có 1.
    const auto vt = at(travel, 3698, 1);
    check(to(vt, 6) && to(vt, 6)->selections == std::vector<int>{102, 6} && to(vt, 6)->arrive.x == 5880 && !to(vt, 1),
          "map 1 -> 6");

    // Giá: MinusMoney trước ChangeScene; nhánh có CheckMoney bị bỏ.
    const auto paid = at(travel, 4100, 1);
    check(paid.size() == 1 && paid[0].to_map == 38 && paid[0].selections == std::vector<int>{1} && paid[0].price == 500 &&
          paid[0].currency == "silver" && paid[0].arrive.x == 970, "NPC thu phí: price 500 silver");
    // Đích tùy phái người chơi: không đoán.
    check(at(travel, 4000, 1).empty(), "nhánh theo GetFactionID không phải dịch vụ travel");

    // Đổi config: server sửa tọa độ trong ScriptGlobal.lua thì nạp lại thấy ngay.
    put(resources / "LuaScripts/ScriptGlobal.lua", script_global(8000));
    auto updated = gamedata::load_game_data(resources / "Config", error);
    const auto* moved = updated ? to(at(updated->services(NpcServiceKind::travel), 3698, 6), 1) : nullptr;
    check(moved && moved->arrive.x == 8000 && updated->source_sha() != data->source_sha(), "đổi ScriptGlobal.lua: nạp lại thấy tọa độ mới");

    you_long(resources);
    xoyo(resources);
    dojo(resources);
    mi_jing(resources);
    bai_hu_tang(resources);
    emperor_tomb(resources);
    firm(resources);

    family_fuben(resources);   // ghi đè ScriptIndex.xml: để cuối
    military_camp(resources);
    guild_war(resources);

    // Thiếu LuaScripts: không có travel, map_spawns vẫn có.
    fs::remove_all(resources / "LuaScripts");
    auto bare = gamedata::load_game_data(resources / "Config", error);
    check(bare && bare->services(NpcServiceKind::travel).empty() && bare->map_spawns(101).size() == 2,
          "thiếu LuaScripts: travel rỗng, map_spawns vẫn đọc");

    fs::remove_all(resources.parent_path());
    if (failures == 0) std::cout << "gamedata_travel=PASS\n";
    return failures == 0 ? 0 : 1;
}
