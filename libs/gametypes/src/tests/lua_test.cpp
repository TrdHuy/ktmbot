// Bộ đọc tĩnh Lua (lua.cpp): các mẫu có trong LuaScripts thật ngoài ca của gamedata_b3, và các mẫu phải bỏ.
#include "../lua.hpp"
#include <iostream>
#include <vector>

using namespace ktmbot::gamedata;
using ktmbot::contracts::NpcServiceKind;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }

// Như NPC/BietKinhPhu/ThuongGiaTieuDao.lua: chuỗi elseif, AddSelection gọi bằng '.', hội thoại con (11 -> 30).
// Như NPC/Common/ChuongMon.lua lựa chọn 6: mỗi phái một cửa hàng trong điều kiện -> không chắc, bỏ.
static const char* kShop = R"(--[[ chú thích dài: if selectionID == 99 then Player.OpenShop(npc, player, 999) end ]]
local Shop = Scripts[39]
function Shop:OnOpen(scene, npc, player, otherParams)
	local dialog = GUI.CreateNPCDialog()
	dialog.AddText("end if then") -- chuỗi có từ khóa không làm lệch khối
	dialog.AddSelection(1, "Mua")
	dialog.AddSelection(6, "Theo phái")
	dialog.AddSelection(11, "Cửa hàng khác")
	dialog.AddSelection(12, "Hai cửa hàng")
	dialog.Show(npc, player)
end
function Shop:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 1 then
		Player.OpenShop(npc, player, 128)
	elseif (selectionID == 11) then
		local dialog = GUI.CreateNPCDialog()
		dialog:AddSelection(30, [[Vũ khí "Kim"]])
		dialog:Show(npc, player)
	elseif selectionID ==30 then
		if player:GetLevel() < 20 then
			return
		end
		Player.OpenShop(npc, player, 156)
	elseif selectionID == 6 then
		if player:GetFactionID() == 1 then
			Player.OpenShop(npc, player, 25)
		end
	elseif selectionID == 12 then
		Player.OpenShop(npc, player, 40)
		Player.OpenShop(npc, player, 41)
	elseif selectionID == 77 then
		Player.RepairAllItem(player)
	end
end
)";

// Đổi phái: factionID là biến cục bộ, không phải tham số hay mẫu đã biết -> bỏ. Lựa chọn 2 cho vào phái cố định 3.
static const char* kJoin = R"(local Npc = Scripts[156]
function Npc:OnOpen(scene, npc, player)
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(1, "Đổi phái")
	dialog:AddSelection(2, "Vào Đường Môn")
	dialog:Show(npc, player)
end
function Npc:OnSelection(scene, npc, player, selectionID)
	if selectionID == 1 then
		for key, value in pairs(Global_FactionName) do
			dialog:AddSelection(100 + key, value)
		end
		return
	end
	if selectionID >= 100 then
		local factionID = selectionID - 100
		Npc:JoinFaction(scene, npc, player, factionID)
		return
	end
	if selectionID == 2 then
		self:Go(scene, npc, player, 3)
	end
end
function Npc:Go(scene, npc, player, f)
	self:JoinFaction(scene, npc, player, f)
end
function Npc:JoinFaction(scene, npc, player, factionID)
	local ret = player:JoinFaction(factionID)
end
)";

int main() {
    const auto shop = lua::analyze(kShop, "OnOpen");
    const auto find = [&](int id) {
        for (const auto& a : shop) if (a.kind == NpcServiceKind::shop && a.shop == id) return &a;
        return static_cast<const lua::Action*>(nullptr);
    };
    check(find(128) && find(128)->selections == std::vector<int>{1}, "elseif và AddSelection bằng dấu chấm");
    check(find(156) && find(156)->selections == std::vector<int>{11, 30} && find(156)->min_level == 20,
          "hội thoại con: lựa chọn 11 rồi 30, điều kiện cấp");
    // Contract do-danh-vong: OpenShop ngay trong nhánh "if player:GetFactionID() == N then" là cửa hàng của phái N.
    check(find(25) && find(25)->faction == 1 && find(25)->selections == std::vector<int>{6}, "cửa hàng trong nhánh phái: faction 1");
    check(find(128) && find(128)->faction == 0 && find(156) && find(156)->faction == 0, "cửa hàng không điều kiện phái: faction 0");
    check(!find(40) && !find(41), "một nhánh mở hai cửa hàng thì bỏ");
    check(!find(999), "code trong chú thích không tính");
    check(shop.size() == 3, "hai cửa hàng chắc chắn và một cửa hàng phái; nhánh 77 không có lựa chọn nào dẫn tới");
    check(lua::analyze(kShop, "OnUse").empty(), "không có OnUse thì không có dịch vụ vật phẩm");

    const auto join = lua::analyze(kJoin, "OnOpen");
    check(join.size() == 1 && join[0].kind == NpcServiceKind::join_faction && join[0].faction == 3 &&
          join[0].faction_from == lua::Action::FactionFrom::fixed && join[0].selections == std::vector<int>{2},
          "phái cố định qua hai tầng hàm; biến cục bộ selectionID - 100 thì bỏ");
    check(lua::analyze("function X:OnOpen() if true then end", "OnOpen").empty(), "script lệch khối thì rỗng");

    const auto table = lua::faction_by_map(lua::tables(R"(Global_NameMapItemPhaiID={
	[9] = { ID = 9, Name = "Thiếu Lâm", Pos = { 1, 2 }, FactionID = 1, secret1 = 3232 },
	[22] = {
		ID = 22, FactionID  =2 ,secret1 = 3234
	};
}
Global_NameMapItemThanhID = { [23] = { ID = 23, FactionID = 7 } })"));
    check(table.size() == 2 && table.at(9) == 1 && table.at(22) == 2, "bảng phái theo map, khoảng trắng tùy ý");
    check(lua::faction_by_map(lua::tables("Global_NameMapItemPhaiID = {}\nGlobal_NameMapItemPhaiID = { [1] = { FactionID = 1 } }")).empty(),
          "gán bảng nhiều lần thì không chắc, rỗng");
    check(lua::faction_by_map(lua::tables("Global_NameMapItemPhaiID = Make()")).empty(), "không phải hằng bảng thì rỗng");

    // B4: NPC dã luyện chỉ khi SetLastEquipMasterNPC chắc chắn chạy ở :OnOpen; vật phẩm script chỉ khi nhánh xóa đúng vật
    // phẩm đang dùng (item:GetID(), kể cả qua self:F(item)).
    const auto master = lua::analyze(R"(local M = Scripts[33]
function M:OnOpen(scene, npc, player, otherParams)
	if player:GetLevel() > 10 then Player.SetLastEquipMasterNPC(player, npc) end
	local dialog = GUI.CreateNPCDialog()
	dialog:AddSelection(8, "Sửa")
	dialog:Show(npc, player)
end
function M:OnSelection(scene, npc, player, selectionID, otherParams)
	if selectionID == 8 then Player.RepairAllItem(player) end
end
)", "OnOpen");
    check(master.size() == 1 && master[0].kind == NpcServiceKind::repair, "SetLastEquipMasterNPC trong điều kiện thì không phải dịch vụ dã luyện");
    const auto use = lua::analyze(R"(local U = Scripts[200001]
function U:OnUse(scene, item, player, otherParams)
	local dialog = GUI.CreateItemDialog()
	dialog:AddSelection(1, "Dùng")
	dialog:AddSelection(2, "Dùng món khác")
	dialog:AddSelection(3, "Thôi")
	dialog:Show(item, player)
end
function U:Use(it, who)
	Player.RemoveItem(who, it:GetID())
end
function U:OnSelection(scene, item, player, selectionID, otherParams)
	if selectionID == 1 then
		self:Use(item, player)
	elseif selectionID == 2 then
		Player.RemoveItem(player, other:GetID())
	end
end
)", "OnUse");
    check(use.size() == 1 && use[0].kind == NpcServiceKind::consume && use[0].selections == std::vector<int>{1},
          "consume qua self:F(item), không tính nhánh xóa vật phẩm khác");
    check(lua::analyze("local U = Scripts[1]\nfunction U:OnUse(scene, item, player)\nend\n", "OnUse").empty(), "không có OnSelection thì rỗng");

    if (failures == 0) std::cout << "gamedata-lua=PASS\n";
    return failures == 0 ? 0 : 1;
}
