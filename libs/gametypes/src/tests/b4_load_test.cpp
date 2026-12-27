// Tiêu chí xong của PR cài đặt bộ đọc (contract B4, architecture §9): vật phẩm, cửa hàng, giá trị trang bị, cường hóa,
// chế đồ, điểm hồi sinh, MapType và MapSetting đọc từ config và LuaScripts của server. Chỉ build khi bật
// -DKTMBOT_B4_CRITERIA=ON; PR cài đặt bỏ cờ này. Bộ config thu nhỏ dùng đúng tên file, thuộc tính và mẫu Lua của server
// thật (resources/{Config,LuaScripts}); mã vật phẩm, NPC chỉ là dữ liệu test, không phải danh sách duyệt tay.
// Ca đổi config: server đổi giá trong medicine.xml hoặc bỏ món khỏi ShopTab thì nạp lại thấy ngay, không sửa code.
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
using contracts::ShopOffer;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

static const char* kHeader = R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfItemData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
)";
static std::string items(const std::string& body) { return kHeader + body + "</ArrayOfItemData>\n"; }

// Vũ khí như BasicItem/meleeweapon.xml: 3727 tay (Category 11) yêu cầu cấp 10; 3800 chùy (Category 16) chỉ phái 11.
static const char* kWeapons = R"(  <ItemData ItemID="3727" Name="Thô Bố Triền Thủ" Kind="x" Category="11" Genre="1" Stack="1" DetailType="1" ParticularType="1" Level="1" SuiteID="0" BindType="2" Series="-1" ReqLevel="0" CDType="0" Price="1" ItemValue="1" MakeCost="-1" FightPower="0" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <ListBasicProp BasicPropType="weapondamagemin_v" BasicPropPA1Min="5" BasicPropPA1Max="5" BasicPropPA2Min="-1" BasicPropPA2Max="-1" BasicPropPA3Min="0" BasicPropPA3Max="0" Index="1" />
    <ListReqProp ReqPropType="5" ReqPropValue="10" Index="1" />
    <UnLockInterval>-1</UnLockInterval>
  </ItemData>
  <ItemData ItemID="3800" Name="Chùy" Kind="x" Category="16" Genre="1" Stack="1" DetailType="1" ParticularType="5" Level="7" SuiteID="0" BindType="0" Series="2" ReqLevel="0" CDType="0" Price="300" ItemValue="50" MakeCost="-1" FightPower="0" ScriptID="-1" DeductOnUse="false" BuffID="-1" IsArtifact="false">
    <ListReqProp ReqPropType="6" ReqPropValue="11" Index="1" />
    <ListReqProp ReqPropType="8" ReqPropValue="0" Index="2" />
    <UnLockInterval>-1</UnLockInterval>
  </ItemData>
)";

// Như Other/medicine.xml: 100 bình máu, 128 thức ăn (Time là số khung 18/giây).
static std::string medicine(int food_price) {
    return items(R"X(  <ItemData ItemID="100" Name="Kim Sáng Dược (tiểu)" Category="0" Genre="17" Stack="999" DetailType="1" ParticularType="1" Level="1" BindType="0" Series="0" ReqLevel="0" CDType="1" Price="20" ItemValue="0" MakeCost="-1" ScriptID="-1" DeductOnUse="true" BuffID="100021">
    <MedicineProp MagicName="lifepotion_v" Value="100" Time="90" Index="1" />
    <UnLockInterval>0</UnLockInterval>
  </ItemData>
  <ItemData ItemID="128" Name="Thịt xào măng" Category="0" Genre="17" Stack="999" DetailType="3" ParticularType="2" Level="1" BindType="0" Series="0" ReqLevel="0" CDType="5" Price=")X" +
                 std::to_string(food_price) + R"(" ItemValue="0" MakeCost="-1" ScriptID="-1" DeductOnUse="true" BuffID="100020">
    <MedicineProp MagicName="lifegrow_v" Value="15" Time="32400" Index="1" />
    <MedicineProp MagicName="managrow_v" Value="15" Time="32400" Index="2" />
    <UnLockInterval>0</UnLockInterval>
  </ItemData>
)");
}

// Như Other/scriptitem.xml: Huyền Tinh cấp 1 (genre 18, detail 1, particular 1), Pháo hoa có script.
static const char* kScriptItems = R"(  <ItemData ItemID="183" Name="Huyền Tinh Cấp 1" Category="0" Genre="18" Stack="100" DetailType="1" ParticularType="1" Level="1" BindType="0" Series="-1" ReqLevel="0" Price="100" ItemValue="100" ScriptID="-1" DeductOnUse="false" BuffID="-1" />
  <ItemData ItemID="296" Name="Pháo hoa" Category="0" Genre="18" Stack="100" DetailType="2" ParticularType="3" Level="1" BindType="0" Series="-1" ReqLevel="5" Price="1" ItemValue="0" ScriptID="200030" DeductOnUse="false" BuffID="-1" />
  <ItemData ItemID="511" Name="Đá bậc 2" Category="0" Genre="18" Stack="10" DetailType="7" ParticularType="4" Level="2" BindType="0" Series="-1" ReqLevel="0" Price="1" ItemValue="0" ScriptID="-1" DeductOnUse="false" BuffID="-1" />
  <ItemData ItemID="510" Name="Đá bậc 2, bản sau" Category="0" Genre="18" Stack="10" DetailType="7" ParticularType="4" Level="2" BindType="0" Series="-1" ReqLevel="0" Price="1" ItemValue="0" ScriptID="-1" DeductOnUse="false" BuffID="-1" />
  <ItemData ItemID="512" Name="Rương đá" Category="0" Genre="18" Stack="1" DetailType="8" ParticularType="1" Level="1" BindType="0" Series="-1" ReqLevel="0" Price="1" ItemValue="0" ScriptID="200029" DeductOnUse="false" BuffID="-1">
    <ListExtPram Pram="18" Index="1" />
    <ListExtPram Pram="7" Index="2" />
    <ListExtPram Pram="4" Index="3" />
    <ListExtPram Pram="2" Index="4" />
    <ListExtPram Pram="0" Index="5" />
    <ListExtPram Pram="10" Index="6" />
  </ItemData>
  <ItemData ItemID="513" Name="Bình hoạt lực" Category="0" Genre="18" Stack="20" DetailType="9" ParticularType="1" Level="1" BindType="0" Series="-1" ReqLevel="0" Price="1" ItemValue="0" ScriptID="200098" DeductOnUse="false" BuffID="-1">
    <ListExtPram Pram="0" Index="1" />
    <ListExtPram Pram="50" Index="2" />
  </ItemData>
)";

// Như Other/stuffitem.xml: nguyên liệu chế.
static const char* kStuff = R"(  <ItemData ItemID="2384" Name="Quặng đồng" Genre="22" Stack="100" DetailType="1" ParticularType="1" Level="1" Series="-1" ReqLevel="0" Price="2" ItemValue="0" ScriptID="-1" DeductOnUse="false" BuffID="-1" />
  <ItemData ItemID="2385" Name="Thỏi đồng nhẹ" Genre="22" Stack="100" DetailType="1" ParticularType="2" Level="1" Series="-1" ReqLevel="0" Price="4" ItemValue="0" ScriptID="-1" DeductOnUse="false" BuffID="-1" />
)";

// Như SetItem/greenequip.xml: thuộc tính xanh rồi ẩn, giữ đúng thứ tự.
static const char* kGreen = R"(  <ItemData ItemID="5000" Name="Mũ xanh" Category="0" Genre="4" Stack="1" DetailType="9" ParticularType="1" Level="3" BindType="0" Series="-1" ReqLevel="0" Price="10" ItemValue="200" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <GreenProp MagicName="lifemax_v" MagicLevel="3" IsActive="true" Index="1" />
    <HiddenProp MagicName="addphysicsdamage_p" MagicLevel="1" IsActive="false" Index="1" />
  </ItemData>
)";

static const char* kShopTab = R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfShopTab xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <ShopTab ShopName="Thực phẩm" ShopID="201" MoneyType="0" Discount="0" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>821</ShopItem>
    <ShopItem>822</ShopItem>
  </ShopTab>
  <ShopTab ShopName="Thực phẩm" ShopID="21" MoneyType="1" Discount="10" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>821</ShopItem>
    <ShopItem>823</ShopItem>
  </ShopTab>
  <ShopTab ShopName="Kỳ Trân Các" ShopID="30" MoneyType="2" Discount="0" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>824</ShopItem>
  </ShopTab>
  <ShopTab ShopName="Không NPC nào mở" ShopID="99" MoneyType="0" Discount="0" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>821</ShopItem>
  </ShopTab>
</ArrayOfShopTab>)";

static const char* kShopItem = R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfShopItem xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <ShopItem ID="821" ItemID="128" Series="0" Bind="0" ReputeDBID="-1" ReputeLevel="-1" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
  <ShopItem ID="822" ItemID="183" Series="0" Bind="1" ReputeDBID="-1" ReputeLevel="-1" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="0" LimitValue="20" />
  <ShopItem ID="823" ItemID="100" Series="0" Bind="0" ReputeDBID="3" ReputeLevel="2" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
  <ShopItem ID="824" ItemID="100" Series="0" Bind="0" ReputeDBID="-1" ReputeLevel="-1" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="5" LimitType="-1" LimitValue="-1" />
</ArrayOfShopItem>)";

static const char* kValues = R"(<?xml version="1.0" encoding="utf-8"?>
<ItemValueCaculation xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <Magic_Combine_Def>
    <MagicSourceDef MagicName="addphysicsdamage_p" Index="0" />
    <MagicSourceDef MagicName="lifemax_v" Index="1" />
    <MagicDescDef MagicName="addphysicsdamage_p" ListValue="100" />
    <MagicDescDef MagicName="lifemax_v" ListValue="100 400" />
  </Magic_Combine_Def>
  <List_Equip_Type_Rate EquipType="equip_meleeweapon" Value="400" />
  <List_Equip_Type_Rate EquipType="equip_helm" Value="100" />
  <List_Equip_Level Level="1" Value="5" />
  <List_Equip_Level Level="3" Value="20" />
  <List_Enhance_Value EnhanceTimes="1" Value="400" />
  <List_Enhance_Value EnhanceTimes="2" Value="1000" />
  <List_Equip_Random_Pos MAGIC_POS="1" Value="100" />
  <List_Equip_Random_Pos MAGIC_POS="2" Value="50" />
</ItemValueCaculation>)";

static const char* kMagicLevels = R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfMagicAttribLevel xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <MagicAttribLevel Name="Sinh lực" Suffix="x" IsDarkness="0" Level="3" MagicName="lifemax_v" MA1Min="1" MA1Max="2" MA2Min="-1" MA2Max="-1" MA3Min="0" MA3Max="0" ReqLevel="1" ItemValue="300" Series="-1" />
  <MagicAttribLevel Name="Phần trăm sát thương ngoại" Suffix="Phá Quân" IsDarkness="0" Level="1" MagicName="addphysicsdamage_p" MA1Min="5" MA1Max="10" MA2Min="-1" MA2Max="-1" MA3Min="0" MA3Max="0" ReqLevel="1" ItemValue="1000" Series="-1" />
</ArrayOfMagicAttribLevel>)";

static const char* kLifeSkill = R"(<?xml version="1.0" encoding="utf-8"?>
<LifeSkill xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <TotalSkill ID="1" Name="Khoáng" Gene="1" Belong="1" Icon="" Desc="" BGM="" MaxLevel="120" />
  <TotalSkill ID="6" Name="Vũ khí" Gene="0" Belong="6" Icon="" Desc="" BGM="" MaxLevel="120" />
  <TotalRecipeDesc KindId="1" Name="Nhiệm vụ" />
  <TotalRecipe ID="1291" Category="3" Kind="1" Storage="0" Name="Nhuyễn Đồng Kiếm" Icon="x" Belong="6" SkillLevel="1" Cost="0" ExpGain="0" MakeTime="54">
    <ListProduceOut Rate="100" Series="3" Bind="0" ItemTemplateID="3727" />
    <ListStuffRequest Number="1" Series="0" Bind="0" ItemTemplateID="2385" />
  </TotalRecipe>
  <TotalRecipe ID="1286" Category="6" Kind="1" Storage="0" Name="Thỏi đồng nhẹ" Icon="x" Belong="1" SkillLevel="1" Cost="5" ExpGain="100" MakeTime="27">
    <ListProduceOut Rate="70" Series="0" Bind="1" ItemTemplateID="2385" />
    <ListProduceOut Rate="30" Series="0" Bind="0" ItemTemplateID="2384" />
    <ListStuffRequest Number="2" Series="0" Bind="0" ItemTemplateID="2384" />
  </TotalRecipe>
  <TotalExp Level="1" Exp="0" />
  <TotalEventRecipe Id="1346" StartDate="20080909" EndDate="20080916" Desc="x" />
</LifeSkill>)";

// Như KT_Setting/NewbieVillages.xml thật: phần lớn dòng bị comment, chỉ còn map 6.
static const char* kVillages = R"(<?xml version="1.0" encoding="utf-8"?>
<NewbieVillage xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
	<!--Village ID="1" PosX="3230"  PosY="3410" />
	<Village ID="2" PosX="6970"  PosY="3130" /-->
	<Village ID="6" PosX="7800"  PosY="3400" />
	<!--Village ID="7" PosX="5370"  PosY="4010" /-->
</NewbieVillage>)";

// Kỹ năng phái như SkillData.xml thật: FactionID/SubID ghi 0, cần chùy (WeaponLimit 16).
static const char* kSkills = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" HorseLimit="false" Properties="normalattack" />
  <Skill ID="194" Name="Khai Thiên Thức" Type="1" FactionID="0" SubID="0" WeaponLimit="16" TargetType="enemy" IsBasicWeaponSkill="false" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" AttackRadius="80" RequireLevel="10" MaxSkillLevel="20" HorseLimit="false" Properties="normalattack" />
  <Skill ID="196" Name="Minh Giáo Chùy Pháp" Type="3" FactionID="0" SubID="0" WeaponLimit="0" TargetType="" IsBasicWeaponSkill="false" IsMelee="false" IsPhysical="false" IsDamageSkill="false" IsArua="false" AttackRadius="0" RequireLevel="20" MaxSkillLevel="10" HorseLimit="false" Properties="normalattack" />
  <Skill ID="61" Type="4" FactionID="0" SubID="0" WeaponLimit="0" TargetType="self" IsMelee="false" IsPhysical="false" IsDamageSkill="false" IsArua="true" AttackRadius="0" RequireLevel="40" MaxSkillLevel="20" HorseLimit="false" Properties="normalattack" />
</Config>)";

static const char* kSkillProps = R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
</Config>)";

static const char* kScriptIndex = R"(<?xml version="1.0" encoding="utf-8"?>
<ScriptIndex xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
	<Script ID="000024" Dir="NPC/Common/DaiLaoBach.lua" />
	<Script ID="41" Dir="NPC/AllCity/LuyenKhiDaiSu.lua" />
	<Script ID="42" Dir="NPC/AllCity/KyTranCac.lua" />
	<Script ID="200030" Dir="Item/Common/PhaoHoa.lua" />
	<Script ID="200029" Dir="Item/Common/OpenChess.lua" />
	<Script ID="200098" Dir="Item/Common/BinhTinhHoatLuc.lua" />
</ScriptIndex>)";

// Như NPC/Common/DaiLaoBach.lua: hai lựa chọn mở hai ShopTab.
static const char* kDaiLaoBach = R"(local DaiLaoBach = Scripts[000024]
function DaiLaoBach:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(31, "<color=yellow>[Bạc khóa]</color>Thực phẩm")
	dialog:AddSelection(32, "Thực phẩm")
	dialog:AddSelection(33, "Kết thúc đối thoại")
	dialog:Show(npc, player)
end
function DaiLaoBach:OnSelection(scene, npc, player, selectionID,otherParams)
	if selectionID == 31 then
		Player.OpenShop(npc, player, 201)
		GUI.CloseDialog(player)
	elseif  selectionID == 32 then
		Player.OpenShop(npc, player, 21)
		GUI.CloseDialog(player)
	elseif selectionID ==33  then
		GUI.CloseDialog(player)
	end
end
)";

// Như NPC/AllCity/LuyenKhiDaiSu.lua: OnOpen đặt NPC dã luyện (server cần cho 50047), lựa chọn 8 sửa đồ.
static const char* kLuyenKhi = R"(local LuyenKhiDaiSu = Scripts[000041]
function LuyenKhiDaiSu:OnOpen(scene, npc, player, otherParams)
	Player.SetLastEquipMasterNPC(player, npc)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Cường hóa vật phẩm")
	dialog:AddSelection(8, "Sửa trang bị")
	dialog:Show(npc, player)
end
function LuyenKhiDaiSu:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then
		GUI.OpenUI(player, "UIEnhance")
	elseif selectionID == 8 then
		Player.RepairAllItem(player)
	end
end
)";

static const char* kKyTranCac = R"(local KyTranCac = Scripts[000042]
function KyTranCac:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Kỳ Trân Các")
	dialog:Show(npc, player)
end
function KyTranCac:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then
		Player.OpenShop(npc, player, 30)
	end
end
)";

// Như Item/Common/PhaoHoa.lua: lựa chọn 1 dùng vật phẩm (RemoveItem), lựa chọn 2 chỉ đóng hội thoại.
static const char* kPhaoHoa = R"(local OpenChess = Scripts[200030]
function OpenChess:OnPreCheckCondition(scene, item, player, otherParams)
    return true
end
function OpenChess:OnUse(scene, item, player, otherParams)
    local dialog = GUI.CreateItemDialog()
    dialog:AddSelection(1, "Đốt pháo")
    dialog:AddSelection(2, "Ta suy nghĩ đã")
    dialog:Show(item, player)
end
function OpenChess:OnSelection(scene, item, player, selectionID, otherParams)
    if (selectionID == 1) then
        if player:UseSkill(307, 1, true) == true then
            Player.RemoveItem(player, item:GetID())
        end
        GUI.CloseDialog(player)
    else
        if selectionID == 2 then
            GUI.CloseDialog(player)
        end
    end
end
)";

// Như Item/Common/OpenChess.lua và BinhTinhHoatLuc.lua (KiemTheMobile#331), bỏ phần không đọc.
static const char* kChest = R"(local OpenChess = Scripts[200029]
function OpenChess:OnUse(scene, item, player, otherParams)
    local dialog = GUI.CreateItemDialog()
    dialog:AddSelection(1, "Ta đồng ý")
    dialog:Show(item, player)
end
function OpenChess:OnSelection(scene, item, player, selectionID, otherParams)
    if (selectionID == 1) then
        local Genre = item:GetExtParam(1);
        local DetailType = item:GetExtParam(2);
        local ParticularType = item:GetExtParam(3);
        local Level = item:GetExtParam(4);
        local Series = item:GetExtParam(5);
        local Number = item:GetExtParam(6);
        local ItemFind = Player.FindItemID(Genre, DetailType, ParticularType, Level)
        if ItemFind ~= -1 then
            if Player.AddItemLua(player, ItemFind, Number,Series,1) then
                Player.RemoveItem(player, item:GetID())
            end
        end
    end
end
)";
static const char* kBottle = R"(local Binh = Scripts[200098]
function Binh:OnUse(scene, item, player, otherParams)
	local gatherPoint = item:GetExtParam(1)
	local makePoint = item:GetExtParam(2)
	if not Player.RemoveItem(player, item:GetID()) then
		return
	end
	if gatherPoint > 0 then
		Player.AddCurGatherPoint(player, gatherPoint)
	end
	if makePoint > 0 then
		Player.AddMakePoint(player, makePoint)
	end
end
)";

static void build(const fs::path& resources, int food_price) {
    const fs::path root = resources / "Config";
    put(root / "Config/KT_Map/MapConfig.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps>
  <Map ID="6" MapCode="town" Name="Thị trấn" Width="80" Height="80" MapLevel="0" MapType="village" />
  <Map ID="38" MapCode="wild" Name="Dã ngoại" Width="80" Height="80" MapLevel="10" MapType="fight" />
</Maps></Config>)");
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks /></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", kSkills);
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", kSkillProps);
    put(root / "Config/KT_Item/BasicItem/meleeweapon.xml", items(kWeapons));
    put(root / "Config/KT_Item/SetItem/greenequip.xml", items(kGreen));
    put(root / "Config/KT_Item/Other/medicine.xml", medicine(food_price));
    put(root / "Config/KT_Item/Other/scriptitem.xml", items(kScriptItems));
    put(root / "Config/KT_Item/Other/stuffitem.xml", items(kStuff));
    // Chỉ có trong TotalItem: server Linux không nạp (VLTK/ không được biên dịch).
    put(root / "Config/KT_Item/TotalItem/potion.xml", items(R"X(  <ItemData ItemID="20770" Name="Kim Sáng Dược (VLTK)" Genre="17" Stack="100" DetailType="0" ParticularType="0" Level="1" Price="60" BuffID="100021" DeductOnUse="true" ScriptID="-1" />
)X"));
    put(root / "Config/KT_Item/ItemValueCaculation.xml", kValues);
    put(root / "Config/KT_Item/MagicAttribLevel.xml", kMagicLevels);
    put(root / "Config/KT_Item/LifeSkill.xml", kLifeSkill);
    put(root / "Config/KT_Shop/ShopTab.xml", kShopTab);
    put(root / "Config/KT_Shop/ShopItem.xml", kShopItem);
    put(root / "Config/KT_Setting/NewbieVillages.xml", kVillages);
    for (const char* code : {"town", "wild"}) {
        const fs::path m = root / "MapConfig" / code;
        put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
        put(m / "Obs.txt", std::string(16, '\1'));
        put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
        put(m / "Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
    }
    put(root / "MapConfig/town/MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<MapSetting><Base IsCopyScene="false" FreePK="false" AllowPK="false" SitHealHP="10" SitHealMP="10" />
<Skill AllowUseSkill="true" AllowUseOffensiveSkill="false" BanSkills="" />
<Item AllowUseItem="true" BanItems="129;296" />
<Revive AllowReviveAtPos="false" AllowUseReviveMedicine="false" /></MapSetting>)");
    put(root / "MapConfig/wild/MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<MapSetting><Base IsCopyScene="false" FreePK="false" AllowPK="true" SitHealHP="0" />
<Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills="" />
<Revive AllowReviveAtPos="true" AllowUseReviveMedicine="true" /></MapSetting>)");
    put(root / "MapConfig/town/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
  <NPC Code="6782" Name="Đại Lão Bạch" X="40" Y="40" ScriptID="24"/>
  <NPC Code="201" Name="Luyện Khí Đại Sư" X="60" Y="60" ScriptID="41" />
  <NPC Code="202" Name="Kỳ Trân Các" X="20" Y="20" ScriptID="42" />
</NPCs></Map>)");
    put(root / "MapConfig/wild/npcs.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><NPCs /></Map>)");

    const fs::path lua = resources / "LuaScripts";
    put(lua / "ScriptIndex.xml", kScriptIndex);
    put(lua / "ScriptGlobal.lua", "Global_NameMapItemPhaiID={}\n");
    put(lua / "NPC/Common/DaiLaoBach.lua", kDaiLaoBach);
    put(lua / "NPC/AllCity/LuyenKhiDaiSu.lua", kLuyenKhi);
    put(lua / "NPC/AllCity/KyTranCac.lua", kKyTranCac);
    put(lua / "Item/Common/PhaoHoa.lua", kPhaoHoa);
    put(lua / "Item/Common/OpenChess.lua", kChest);
    put(lua / "Item/Common/BinhTinhHoatLuc.lua", kBottle);
}

static const ShopOffer* find(const std::vector<ShopOffer>& all, int shop, int offer) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const ShopOffer& o) { return o.shop == shop && o.offer == offer; });
    return it == all.end() ? nullptr : &*it;
}

int main() {
    const fs::path resources = fs::temp_directory_path() / ("ktmbot-b4-" + std::to_string(std::rand()) + std::to_string(::getpid())) / "resources";
    build(resources, 1);
    std::string error;
    auto data = gamedata::load_game_data(resources / "Config", error);
    check(data != nullptr, "nạp config thu nhỏ có vật phẩm, cửa hàng, chế đồ");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(resources.parent_path()); return 1; }

    // Vật phẩm: đúng danh mục server Linux nạp, không đọc TotalItem.
    const auto* food = data->item(128);
    check(food && food->genre == 17 && food->buff == 100020 && food->consumed && food->script == 0 && food->price == 1 &&
          food->stack == 999 && food->req_level == 0, "thức ăn từ Other/medicine.xml");
    check(food && food->effects.size() == 2 && food->effects[0].magic == "lifegrow_v" && food->effects[0].value == 15 &&
          food->effects[0].duration_ms == 32400 * 1000 / 18 && food->effects[1].magic == "managrow_v", "MedicineProp: Time là khung 18/giây");
    const auto* mace = data->item(3800);
    check(mace && mace->genre == 1 && mace->detail == 1 && mace->category == 16 && mace->level == 7 && mace->series == 2 &&
          mace->value == 50 && mace->requirements.size() == 2 && mace->requirements[0].kind == 6 &&
          mace->requirements[0].value == 11 && mace->requirements[1].kind == 8 && !mace->artifact, "vũ khí: Category, ListReqProp");
    const auto* fist = data->item(3727);
    check(fist && fist->category == 11 && fist->series == -1 && fist->bind_type == 2, "Series -1 giữ nguyên");
    const auto* helm = data->item(5000);
    check(helm && helm->magic.size() == 2 && helm->magic[0].name == "lifemax_v" && helm->magic[0].level == 3 &&
          helm->magic[1].name == "addphysicsdamage_p", "GreenProp rồi HiddenProp, đúng thứ tự");
    const auto* firework = data->item(296);
    check(firework && firework->script == 200030 && firework->req_level == 5, "vật phẩm script");
    check(data->item(20770) == nullptr, "vật phẩm chỉ có trong TotalItem thì server Linux không nạp");
    const auto all = data->items();
    check(all.size() == 13 && std::is_sorted(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.id < b.id; }),
          "items() đủ và theo ItemID tăng dần");

    // MapType và MapSetting.
    const auto* town = data->map(6);
    const auto* wild = data->map(38);
    check(town && town->type == "village" && town->sit_heal_hp == 10 && !town->allow_pk && town->allow_use_item &&
          town->banned_items == std::vector<int>{129, 296} && !town->allow_revive_at_pos, "MapType, <Base>, <Item>, <Revive> của thành");
    check(wild && wild->type == "fight" && wild->allow_pk && wild->allow_use_item && wild->banned_items.empty() &&
          wild->allow_revive_at_pos, "thiếu thẻ <Item> thì cho dùng vật phẩm");

    // Cửa hàng: dịch vụ shop x ShopTab x ShopItem x vật phẩm.
    const auto foods = data->offers(128);
    const auto* bound = find(foods, 201, 821);
    const auto* silver = find(foods, 21, 821);
    check(foods.size() == 2, "món ở ShopTab không NPC nào mở (99) thì không tính");
    check(bound && bound->map == 6 && bound->npc == 6782 && bound->tab == 201 && bound->item == 128 && bound->price == 1 &&
          bound->currency == "bound_silver" && bound->selections == std::vector<int>{31} && !bound->restricted,
          "món bạc khóa: lựa chọn 31 mở ShopTab 201, giá là ItemDef.price");
    check(silver && silver->currency == "silver" && silver->discount == 10 && silver->selections == std::vector<int>{32},
          "món bạc thường có giảm giá");
    const auto potions = data->offers(100);
    const auto* repute = find(potions, 21, 823);
    const auto* coin = find(potions, 30, 824);
    check(repute && repute->restricted, "cần danh vọng thì restricted");
    check(coin && coin->currency == "coin" && coin->price == 5 && coin->npc == 202 && coin->selections == std::vector<int>{1},
          "shop đồng dùng GoodsPrice");
    const auto crystals = data->offers(183);
    check(crystals.size() == 1 && crystals[0].price == 100 && crystals[0].bind == 1 && crystals[0].limit_kind == 0 &&
          crystals[0].limit == 20, "Bind, LimitType, LimitValue");
    check(data->offers(3800).empty(), "không ai bán thì rỗng");

    // Dịch vụ B4 từ Lua.
    const auto masters = data->services(NpcServiceKind::enhance);
    check(masters.size() == 1 && masters[0].npc == 201 && masters[0].map == 6 && masters[0].selections.empty(),
          "Dã Luyện Đại Sư: SetLastEquipMasterNPC trong OnOpen");
    auto uses = data->services(NpcServiceKind::consume);
    const auto* chest = data->item(512);
    const auto* bottle = data->item(513);
    check(chest && chest->opens.item == 511 && chest->opens.count == 10, "rương: FindItemID lấy món đầu tiên theo thứ tự file, không theo mã");
    check(std::count_if(uses.begin(), uses.end(), [](const auto& u) { return u.item == 512 && u.selections == std::vector<int>{1}; }) == 1, "mở rương bằng lựa chọn 1");
    check(bottle && bottle->energy.gather == 0 && bottle->energy.make == 50 && bottle->energy.per_day == 0, "bình: điểm từ ListExtPram");
    check(data->item(296)->energy.make == 0 && data->item(296)->opens.item == 0, "script khác: không phải bình, không phải rương");
    std::erase_if(uses, [](const auto& u) { return u.item == 512 || u.item == 513; });
    check(uses.size() == 1 && uses[0].item == 296 && uses[0].script == 200030 && uses[0].selections == std::vector<int>{1} &&
          uses[0].npc == 0, "vật phẩm script: nhánh có Player.RemoveItem");
    check(data->services(NpcServiceKind::repair).size() == 1, "dịch vụ B3 vẫn còn");

    // Giá trị trang bị, cường hóa.
    const auto values = data->equip_values();
    check(values.type_rate.at(1) == 400 && values.type_rate.at(9) == 100 && values.level_rate.at(3) == 20 &&
          values.enhance_value.at(2) == 1000 && values.magic_position_rate.at(2) == 50, "ItemValueCaculation.xml, EquipType đổi ra DetailType");
    check(values.magic_value.at({"lifemax_v", 3}) == 300 && values.combine_source.at("lifemax_v") == 1 &&
          values.combine_target.at("lifemax_v") == std::vector<double>{100, 400}, "MagicAttribLevel.xml, Magic_Combine_Def");

    // Chế đồ.
    const auto skills = data->life_skills();
    check(skills.size() == 2 && skills[0].id == 1 && skills[0].gene == 1 && skills[1].gene == 0 && skills[1].max_level == 120, "TotalSkill");
    const auto recipes = data->recipes();
    check(recipes.size() == 2 && recipes[0].id == 1286 && recipes[1].id == 1291, "công thức theo ID tăng dần");
    if (recipes.size() == 2) {
        const auto& r = recipes[0];
        check(r.skill == 1 && r.skill_level == 1 && r.cost == 5 && r.exp == 100 && r.make_ms == 27 * 1000 / 18 &&
              r.materials.size() == 1 && r.materials[0].item == 2384 && r.materials[0].count == 2 && r.products.size() == 2 &&
              r.products[0].item == 2385 && r.products[0].rate == 70 && r.products[0].bind == 1, "TotalRecipe đủ trường");
    }

    // Hồi sinh: dòng bị comment không tính.
    const auto revives = data->revive_points();
    check(revives.size() == 1 && revives[0].map == 6 && revives[0].at.x == 7800 && revives[0].at.y == 3400, "NewbieVillages.xml");

    // Kỹ năng tấn công (đánh bằng kỹ năng phái).
    const auto* hit = data->skill(194);
    check(hit && hit->type == 1 && hit->target_enemy && hit->range == 80 && hit->melee && hit->weapon_limit == 16 &&
          !hit->horse_limit && hit->damage, "SkillDef thêm Type, TargetType, AttackRadius, WeaponLimit");
    const auto* passive = data->skill(196);
    check(passive && passive->type == 3 && !passive->target_enemy, "kỹ năng bị động");
    const auto* ring = data->skill(61);
    check(ring && ring->target_self && ring->aura && !ring->target_enemy && !ring->damage && !hit->target_self && !passive->target_self,
          "SkillDef::target_self theo TargetType");

    // Server đổi giá, bỏ món khỏi ShopTab: nạp lại thấy ngay, SHA đổi.
    build(resources, 7);
    put(resources / "Config/Config/KT_Shop/ShopTab.xml", std::string(kShopTab).replace(std::string(kShopTab).find("    <ShopItem>822</ShopItem>\n"), 29, ""));
    auto updated = gamedata::load_game_data(resources / "Config", error);
    const auto* repriced = updated ? find(updated->offers(128), 201, 821) : nullptr;
    check(repriced && repriced->price == 7, "đổi Price trong medicine.xml thì giá món đổi theo");
    check(updated && updated->offers(183).empty(), "bỏ món khỏi ShopTab thì không còn bán");
    check(updated && updated->source_sha() != data->source_sha(), "file cửa hàng, vật phẩm tính vào source_sha");

    // ItemID trùng giữa hai file là lỗi nạp như server (ToDictionary).
    put(resources / "Config/Config/KT_Item/Other/taskquest.xml", items(R"(  <ItemData ItemID="128" Name="Trùng" Genre="20" ScriptID="-1" />
)"));
    check(gamedata::load_game_data(resources / "Config", error) == nullptr && !error.empty(), "ItemID trùng là lỗi nạp");
    fs::remove(resources / "Config/Config/KT_Item/Other/taskquest.xml");

    // Thiếu cửa hàng, chế đồ, hồi sinh: vẫn nạp được, phần đó rỗng.
    fs::remove_all(resources / "Config/Config/KT_Shop");
    fs::remove(resources / "Config/Config/KT_Item/LifeSkill.xml");
    fs::remove(resources / "Config/Config/KT_Setting/NewbieVillages.xml");
    auto bare = gamedata::load_game_data(resources / "Config", error);
    check(bare && bare->offers(128).empty() && bare->recipes().empty() && bare->revive_points().empty() && bare->item(128),
          "thiếu file B4 không phải lỗi nạp");

    fs::remove_all(resources.parent_path());
    if (failures == 0) std::cout << "gamedata-b4=PASS\n";
    return failures == 0 ? 0 : 1;
}
