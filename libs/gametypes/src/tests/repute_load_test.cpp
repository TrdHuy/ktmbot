// Tiêu chí xong của contract do-danh-vong cho bộ đọc (architecture §9): món cần danh vọng (ShopItem ReputeDBID,
// ReputeLevel) và cửa hàng chỉ mở cho một phái (NPC Quân Nhu, LuaScripts/NPC/Common/QuanQuanNhu.lua: lựa chọn 1, chuỗi
// if/elseif player:GetFactionID() == N mở ShopTab 37–48). Dữ liệu chép từ config server thật (ktmbot-qa/bundle/resources,
// đối chiếu ngày 25/12/2026), rút gọn còn hai phái. Chỉ build khi bật -DKTMBOT_REPUTE_CRITERIA=ON; PR cài đặt bỏ cờ.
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
using namespace ktmbot::contracts;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static void put(const fs::path& p, const std::string& text) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << text; }

// KT_Item/Crafting/pendant.xml: Ngọc Thiền Bội 12440 (bội danh vọng cấp 4, Price 1500), Long Ngư Bội 12441;
// Trang Bị Nghĩa Quân 11961 (ShopTab 216, không NPC nào mở); 3141 Hộ Thân Phù (cửa hàng thường).
static const char* kItems = R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfItemData xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <ItemData ItemID="12440" Name="Ngọc Thiền Bội" Kind="x" QualityPrefix="3" Category="1" Genre="2" Stack="1" DetailType="11" ParticularType="543" Level="4" SuiteID="0" BindType="1" Series="1" ReqLevel="0" CDType="0" Price="1500" ItemValue="1" MakeCost="-1" FightPower="0" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <ListReqProp ReqPropType="5" ReqPropValue="34" Index="1" />
    <ListReqProp ReqPropType="8" ReqPropValue="0" Index="2" />
  </ItemData>
  <ItemData ItemID="12441" Name="Long Ngư Bội" Kind="x" QualityPrefix="3" Category="1" Genre="2" Stack="1" DetailType="11" ParticularType="544" Level="5" SuiteID="0" BindType="1" Series="1" ReqLevel="0" CDType="0" Price="3000" ItemValue="1" MakeCost="-1" FightPower="0" ScriptID="-1" DeductOnUse="false" BuffID="-1">
    <ListReqProp ReqPropType="5" ReqPropValue="44" Index="1" />
  </ItemData>
  <ItemData ItemID="11961" Name="Nghĩa Quân" Kind="x" Category="1" Genre="2" Stack="1" DetailType="11" ParticularType="1" Level="4" BindType="1" Series="0" ReqLevel="0" Price="1500" ItemValue="1" ScriptID="-1" DeductOnUse="false" BuffID="-1" />
  <ItemData ItemID="3141" Name="Hộ Thân Phù" Kind="x" Category="1" Genre="1" Stack="1" DetailType="6" ParticularType="1" Level="1" BindType="2" Series="-1" ReqLevel="0" Price="1" ItemValue="1" ScriptID="-1" DeductOnUse="false" BuffID="-1" />
</ArrayOfItemData>
)";

// KT_Shop/ShopTab.xml: 37 Thiếu Lâm, 46 Cái Bang (MoneyType 1), 216 Trang Bị Nghĩa Quân - Kim, 1 cửa hàng thường.
static const char* kShopTab = R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfShopTab xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <ShopTab ShopName="Thiếu Lâm-Nhiệm vụ môn phái" ShopID="37" MoneyType="1" Discount="0" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>1180</ShopItem>
  </ShopTab>
  <ShopTab ShopName="Cái Bang-Nhiệm vụ môn phái" ShopID="46" MoneyType="1" Discount="0" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>1294</ShopItem>
    <ShopItem>1295</ShopItem>
    <ShopItem>9001</ShopItem>
  </ShopTab>
  <ShopTab ShopName="Trang Bị Nghĩa Quân - Kim" ShopID="216" MoneyType="1" Discount="0" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>5234</ShopItem>
  </ShopTab>
  <ShopTab ShopName="Phòng Cụ" ShopID="1" MoneyType="1" Discount="0" TimeSaleStart="" TimeSaleEnd="">
    <ShopItem>9002</ShopItem>
  </ShopTab>
</ArrayOfShopTab>)";

// KT_Shop/ShopItem.xml: 1294, 1295, 5234 như file thật; 1180 (shop 37) cùng ItemID 12440 với ReputeLevel 3 để phân biệt
// phái; 9001 cần Honor (điều kiện bot chưa mô hình hóa); 9002 món thường.
static std::string shop_items(int level) {
    return std::string(R"(<?xml version="1.0" encoding="utf-8"?>
<ArrayOfShopItem xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
  <ShopItem ID="1180" ItemID="12440" Series="1" Bind="1" ReputeDBID="101" ReputeLevel="3" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
  <ShopItem ID="1294" ItemID="12440" Series="1" Bind="1" ReputeDBID="101" ReputeLevel=")") + std::to_string(level) + R"(" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
  <ShopItem ID="1295" ItemID="12441" Series="1" Bind="1" ReputeDBID="101" ReputeLevel="3" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
  <ShopItem ID="5234" ItemID="11961" Series="0" Bind="0" ReputeDBID="101" ReputeLevel="2" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
  <ShopItem ID="9001" ItemID="12441" Series="1" Bind="1" ReputeDBID="-1" ReputeLevel="-1" OfficialLevel="-1" Honor="5" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
  <ShopItem ID="9002" ItemID="3141" Series="0" Bind="0" ReputeDBID="-1" ReputeLevel="-1" OfficialLevel="-1" Honor="-1" Expiry="-1" TongFund="-1" GoodsIndex="-1" GoodsPrice="-1" LimitType="-1" LimitValue="-1" />
</ArrayOfShopItem>)";
}

static const char* kScriptIndex = R"(<?xml version="1.0" encoding="utf-8"?>
<ScriptIndex xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xmlns:xsd="http://www.w3.org/2001/XMLSchema">
	<Script ID="17" Dir="NPC/Common/QuanQuanNhu.lua" />
	<Script ID="18" Dir="NPC/Common/PhongCu.lua" />
</ScriptIndex>)";

// Như NPC/Common/QuanQuanNhu.lua thật (rút gọn còn phái 1 và 7).
static const char* kQuanQuanNhu = R"(local QuanQuanNhu = Scripts[000017]
function QuanQuanNhu:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddText("Điểm danh vọng nghĩa quân khi đạt đến trình độ nhất định, được mua trang bị nghĩa quân chỗ ta.")
	dialog:AddSelection(1, "Mua trang bị nhiệm vụ nghĩa quân")
	dialog:AddSelection(2, "Vào Bí Cảnh")
	dialog:AddSelection(50, "Kết thúc đối thoại")
	dialog:Show(npc, player)
end
function QuanQuanNhu:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then 
		if player:GetFactionID() == 0 then
			local dialog = GUI.CreateNPCDialog()
			dialog:AddText("Ngươi hãy ra nhập môn phái rồi quanh lại gặp ta")
			dialog:AddSelection(50, "Để ta suy nghĩ.")
			dialog:Show(npc, player)
		else
			if player:GetFactionID() == 1 then
				Player.OpenShop(npc, player, 37)
				GUI.CloseDialog(player)
			elseif player:GetFactionID() == 7 then
				Player.OpenShop(npc, player, 46)
				GUI.CloseDialog(player)
			end
		end
	end
	if selectionID == 50 then
		GUI.CloseDialog(player)
	end
end
)";

// Cửa hàng thường: một lời gọi chắc chắn (không điều kiện), như trước.
static const char* kPhongCu = R"(local PhongCu = Scripts[000018]
function PhongCu:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(19, "Mua trang bị")
	dialog:Show(npc, player)
end
function PhongCu:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 19 then
		Player.OpenShop(npc, player, 1)
	end
end
)";

static void build(const fs::path& resources, int level) {
    const fs::path root = resources / "Config";
    put(root / "Config/KT_Map/MapConfig.xml", R"(<?xml version="1.0" encoding="utf-8"?>
<Config><Maps><Map ID="6" MapCode="town" Name="Thị trấn" Width="80" Height="80" MapLevel="0" MapType="village" /></Maps></Config>)");
    put(root / "Config/KT_Task/SystemTasks.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Tasks /></Config>)");
    put(root / "Config/KT_Monster/Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config><Monsters /></Config>)");
    put(root / "Config/KT_Skill/SkillData.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill ID="1" Type="5" FactionID="0" SubID="0" WeaponLimit="11" TargetType="enemy" IsBasicWeaponSkill="true" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsArua="false" IsSkillNoTarget="false" IsUseRage="false" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" MaxSkillLevel="1" SkillCostType="1" BulletCount="1" IgnoreDistance="false" AttackRadius="140" RequireLevel="0" Properties="normalattack" />
</Config>)");
    put(root / "Config/KT_Skill/SkillPropertiesLua.xml", R"(<?xml version="1.0" encoding="utf-8"?><Config>
  <Skill Name="normalattack"><Symbol Name="physicsenhance_p"><SkillLevelValue Level="1" Value="0" /></Symbol></Skill>
</Config>)");
    put(root / "Config/KT_Item/Crafting/pendant.xml", kItems);
    put(root / "Config/KT_Shop/ShopTab.xml", kShopTab);
    put(root / "Config/KT_Shop/ShopItem.xml", shop_items(level));
    const fs::path m = root / "MapConfig/town";
    put(m / "Obs.xml", R"(<Obs OriginGridSizeXNum="4" OriginGridSizeYNum="4" MapWidth="80" MapHeight="80" />)");
    put(m / "Obs.txt", std::string(16, '\1'));
    put(m / "teleports.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Teleports /></Map>)");
    put(m / "Monsters.xml", R"(<?xml version="1.0" encoding="utf-8"?><Map><Monsters /></Map>)");
    put(m / "MapSetting.xml", R"(<?xml version="1.0" encoding="utf-8"?><MapSetting><Base IsCopyScene="false" FreePK="false" AllowPK="false" />
<Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills="" /></MapSetting>)");
    put(m / "npcs.xml", R"X(<?xml version="1.0" encoding="utf-8"?><Map><NPCs>
  <NPC Code="2711" Name="Quan Quân Nhu (nghĩa quân)" X="60" Y="30" ScriptID="17" />
  <NPC Code="6778" Name="Thẩm Hà Diệp" X="20" Y="20" ScriptID="18" />
</NPCs></Map>)X");
    const fs::path lua = resources / "LuaScripts";
    put(lua / "ScriptIndex.xml", kScriptIndex);
    put(lua / "ScriptGlobal.lua", "Global_NameMapItemPhaiID={}\n");
    put(lua / "NPC/Common/QuanQuanNhu.lua", kQuanQuanNhu);
    put(lua / "NPC/Common/PhongCu.lua", kPhongCu);
}

static const ShopOffer* find(const std::vector<ShopOffer>& all, int shop, int offer) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const ShopOffer& o) { return o.shop == shop && o.offer == offer; });
    return it == all.end() ? nullptr : &*it;
}

int main() {
    const fs::path resources = fs::temp_directory_path() / ("ktmbot-repute-" + std::to_string(std::rand()) + std::to_string(::getpid())) / "resources";
    build(resources, 2);
    std::string error;
    auto data = gamedata::load_game_data(resources / "Config", error);
    check(data != nullptr, "nạp config thu nhỏ");
    if (!data) { std::cerr << error << "\n"; fs::remove_all(resources.parent_path()); return 1; }

    // Dịch vụ: mỗi nhánh GetFactionID() == N có OpenShop là một dịch vụ shop với faction N, lựa chọn 1.
    const auto shops = data->services(NpcServiceKind::shop);
    auto service = [&](int shop) {
        const auto it = std::find_if(shops.begin(), shops.end(), [&](const NpcService& s) { return s.npc == 2711 && s.shop == shop; });
        return it == shops.end() ? nullptr : &*it;
    };
    check(service(37) && service(37)->faction == 1 && service(37)->selections == std::vector<int>{1} && service(37)->map == 6,
          "Quân Nhu: ShopTab 37 cho phái 1, lựa chọn 1");
    check(service(46) && service(46)->faction == 7 && service(46)->selections == std::vector<int>{1}, "Quân Nhu: ShopTab 46 cho phái 7");
    check(std::count_if(shops.begin(), shops.end(), [](const NpcService& s) { return s.npc == 2711; }) == 2,
          "nhánh GetFactionID() == 0 không mở cửa hàng nên không có dịch vụ");
    const auto plain = std::find_if(shops.begin(), shops.end(), [](const NpcService& s) { return s.npc == 6778; });
    check(plain != shops.end() && plain->shop == 1 && plain->faction == 0, "cửa hàng thường: faction 0 như trước");

    // Món bán.
    const auto pendants = data->offers(12440);
    const auto* cai = find(pendants, 46, 1294);
    check(cai && cai->repute == 101 && cai->repute_level == 2 && cai->faction == 7 && !cai->other_limits && cai->restricted &&
          cai->price == 1500 && cai->currency == "silver" && cai->bind == 1 && cai->npc == 2711 && cai->map == 6,
          "1294: cần danh vọng 101 cấp 2, chỉ phái 7, giá ItemDef.Price, bạc thường, restricted");
    const auto* lam = find(pendants, 37, 1180);
    check(lam && lam->faction == 1 && lam->repute_level == 3, "cùng vật phẩm ở cửa hàng phái 1 là món khác");
    check(data->offers(11961).empty(), "ShopTab 216 không NPC nào mở: không có món bán");
    const auto* honor = find(data->offers(12441), 46, 9001);
    check(honor && honor->other_limits && honor->restricted && honor->repute == -1, "Honor: other_limits");
    const auto* fair = find(data->offers(12441), 46, 1295);
    check(fair && !fair->other_limits && fair->repute == 101 && fair->repute_level == 3, "1295: chỉ cần danh vọng");
    const auto* amulet = find(data->offers(3141), 1, 9002);
    check(amulet && !amulet->restricted && !amulet->other_limits && amulet->repute == -1 && amulet->repute_level == -1 &&
          amulet->faction == 0, "món thường không đổi");

    // Server đổi ReputeLevel thì nạp lại thấy ngay.
    build(resources, 4);
    auto updated = gamedata::load_game_data(resources / "Config", error);
    const auto* raised = updated ? find(updated->offers(12440), 46, 1294) : nullptr;
    check(raised && raised->repute_level == 4, "đổi ReputeLevel thì nạp lại thấy ngay");

    fs::remove_all(resources.parent_path());
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "gamedata_repute PASS\n";
    return 0;
}
