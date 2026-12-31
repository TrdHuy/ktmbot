// Bộ đọc bình tinh lực, hoạt lực và rương từ script vật phẩm (KiemTheMobile#331, AGENTS.md mục "Bình tinh lực, hoạt lực và rương"): ba dạng của
// server, và dạng khác thì không đọc. Mẫu Lua chép phần có nghĩa của Item/Common/{TinhKhiTan,TinhLucHoatLuc,BinhTinhHoatLuc,OpenChess}.lua.
#include "../item_use.hpp"
#include <iostream>
#include <string>

using namespace ktmbot::gamedata;
static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }
static std::string change(std::string s, const std::string& from, const std::string& to) {
    const auto at = s.find(from);
    if (at == std::string::npos) { ++failures; std::cerr << "FAIL: mẫu không có " << from << "\n"; return s; }
    return s.replace(at, from.size(), to);
}

static const std::string kDaily = R"(local TinhKhiTan = Scripts[200022]
local ADD_SHENGWANG = {500, 1000, 1500,5000}
local USED_LIMIT = 15
function TinhKhiTan:OnUse(scene, item, player, otherParams)
	local nLevel = item:GetItemLevel()
	if nLevel < 1 or nLevel > 4 then
		player:AddNotification("Vật phẩm không hợp lệ!")
		return
	end
	local totalUsedToday = Player.GetValueOfDailyRecore(player, item:GetItemID())
	if totalUsedToday == -1 then
		totalUsedToday = 0
	end
	if totalUsedToday >= USED_LIMIT then
		return
	end
	totalUsedToday = totalUsedToday + 1
	Player.SetValueOfDailyRecore(player, item:GetItemID(), totalUsedToday)
	Player.RemoveItem(player, item:GetID())
	local addPoint = ADD_SHENGWANG[nLevel]
	Player.AddCurGatherPoint(player, addPoint)
	player:AddNotification("đã dùng " .. totalUsedToday .. "/" .. USED_LIMIT .. " " ..item:GetName() .. ".");
end
)";
static const std::string kBoth = R"(local T = Scripts[200090]
local ADD_SHENGWANG = { 1000, 2000, 5000 }
function T:OnUse(scene, item, player, otherParams)
	local nLevel = item:GetItemLevel()
	Player.RemoveItem(player, item:GetID())
	local addPoint = ADD_SHENGWANG[nLevel]
	Player.AddCurGatherPoint(player, addPoint)
	Player.AddMakePoint(player, addPoint)
end
)";
static const std::string kParam = R"(local B = Scripts[200098]
function B:OnUse(scene, item, player, otherParams)
	local gatherPoint = item:GetExtParam(1)
	local makePoint = item:GetExtParam(2)
	if gatherPoint <= 0 and makePoint <= 0 then
		return
	end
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
static const std::string kBox = R"(local OpenChess = Scripts[200029]
function OpenChess:OnUse(scene, item, player, otherParams)
end
function OpenChess:OnSelection(scene, item, player, selectionID, otherParams)
    if (selectionID == 1) then
        local Genre = item:GetExtParam(1);
        local DetailType = item:GetExtParam(2);
        local ParticularType = item:GetExtParam(3);
        local Level = item:GetExtParam(4);
        local Series = item:GetExtParam(5);
        local Number = item:GetExtParam(6);
        if Series == 0 then
            Series = -1
        end
        if Genre ~= -1 then
            local ItemFind = Player.FindItemID(Genre, DetailType, ParticularType, Level)
            if ItemFind ~= -1 then
                if Player.AddItemLua(player, ItemFind, Number,Series,1) then
                    Player.RemoveItem(player, item:GetID())
                end
            end
        end
    end
end
)";

// Item/Common/LenhBaiThiDauMonPhai.lua và RandomBox.lua (KiemTheMobile#438).
static const std::string kToken = R"(local ADD_SHENGWANG = {30, 60, 100}
local USED_LIMIT	= 5 ;
local L = Scripts[200018]
function L:OnUse(scene, item, player, otherParams)
	local nLevel = item:GetItemLevel()
	if (nLevel < 1 or nLevel > 3) then
		return;
	end
	if player:GetFactionID()==0 then
		return;
	end
	local GetValue = Player.GetValueOfDailyRecore(player,item:GetItemID())
	if (GetValue >= USED_LIMIT) then -- một ngày
		return;
	end
	if(GetValue==-1) then
		GetValue = 0;
	end
	Player.SetValueOfDailyRecore(player,item:GetItemID(),GetValue+1)
	local CAMP = 300 + player:GetFactionID();
	local POINT = ADD_SHENGWANG[nLevel];
	Player.AddRetupeValue(player,CAMP,POINT)
	Player.RemoveItem(player,item:GetID())
	for key,value in pairs(Global_CAMP) do
		if CAMP == key then
			player:AddNotification("Hôm nay đã dùng "..(GetValue+1))
		end
	end
end
)";
// Item/Common/LenhBaiNghiaQuan.lua: hằng số bị gán lại, cộng trong vòng lặp tìm phe, đếm mà không chặn.
static const std::string kArmy = R"(local CAMP = 101;
local ValuePoin= 20;
local POINT= 1;
local L = Scripts[200048]
function L:OnUse(scene, item, player, otherParams)
	local nLevel = item:GetItemLevel()
	if (nLevel ~=1) then
		return;
	end
	local GetValue = Player.GetValueOfDailyRecore(player,item:GetItemID())
	if(GetValue==-1) then
		GetValue = 0;
	end
	Player.SetValueOfDailyRecore(player,item:GetItemID(),GetValue+1)
	if item:GetItemID() == 922 then
		POINT = ValuePoin*50;
	end
	POINT = ValuePoin;
	for key,value in pairs(Global_CAMP) do
		if CAMP == key then
			Player.AddRetupeValue(player,CAMP,POINT)
			Player.RemoveItem(player,item:GetID())
			player:AddNotification("Hôm nay đã dùng "..(GetValue+1))
		end
	end
end
)";
static const std::string kRandom = R"(local R = Scripts[200060]
function R:OnUse(scene, item, player, otherParams)
end
function R:OnSelection(scene, item, player, selectionID, otherParams)
    if selectionID == 1 then
        Player.OpenRandomBox(player, item:GetID())
        GUI.CloseDialog(player)
		return
	end
end
)";

int main() {
    auto e = lua::energy(kDaily);
    check(e && e->per_day == 15 && e->gather.of(1, {}) == 500 && e->gather.of(4, {}) == 5000 && e->make.of(1, {}) == 0, "bảng theo cấp kèm trần mỗi ngày");
    check(e && e->gather.of(5, {}) == 0 && e->gather.of(0, {}) == 0, "cấp ngoài bảng: 0");
    e = lua::energy(kBoth);
    check(e && e->per_day == 0 && e->gather.of(2, {}) == 2000 && e->make.of(2, {}) == 2000, "cộng cả hai loại, không trần");
    e = lua::energy(kParam);
    check(e && e->per_day == 0 && e->gather.of(1, {{1, 10}, {2, 0}}) == 10 && e->make.of(1, {{1, 10}, {2, 0}}) == 0, "điểm từ ListExtPram");
    check(e && e->make.of(1, {}) == 0, "món thiếu tham số: 0");
    // Dạng khác: không đoán.
    check(!lua::energy(change(kDaily, "totalUsedToday >= USED_LIMIT", "totalUsedToday >= Limit()")), "có đếm trong ngày mà không đọc được trần");
    check(!lua::energy(change(kDaily, "local addPoint = ADD_SHENGWANG[nLevel]", "local addPoint = ADD_SHENGWANG[nLevel] * 2")), "điểm là biểu thức khác");
    check(bool(lua::energy(change(kDaily, "local addPoint", "if player:GetLevel() > 50 then return end local addPoint"))), "điều kiện khác không đổi số điểm");
    check(!lua::energy(change(kBoth, "Player.AddMakePoint(player, addPoint)", "if math.random(2) == 1 then Player.AddMakePoint(player, addPoint) end")), "cộng trong điều kiện lạ");
    check(!lua::energy(change(kBoth, "Player.AddMakePoint(player, addPoint)", "for i = 1, 3 do Player.AddMakePoint(player, addPoint) end")), "cộng trong vòng lặp");
    check(!lua::energy(change(kBoth, "Player.RemoveItem(player, item:GetID())", "")), "không trừ vật phẩm");
    check(!lua::energy(change(kBoth, "local nLevel", "ADD_SHENGWANG = other local nLevel")), "hàm gán lại hằng cấp file");
    check(!lua::energy("local ADD_SHENGWANG = { 1 }\n" + kBoth), "hằng gán hai lần");
    check(!lua::energy(kBox) && !lua::energy("") && !lua::energy("function ("), "không phải bình, script hỏng");
    auto o = lua::opens(kBox);
    check(o && o->genre == 1 && o->detail == 2 && o->particular == 3 && o->level == 4 && o->count == 6, "rương: chỉ số tham số của món và số lượng");
    check(!lua::opens(change(kBox, "Player.FindItemID(Genre,", "Player.FindItemID(18,")), "loại món viết thẳng trong script");
    check(!lua::opens(change(kBox, "ItemFind, Number,Series", "ItemFind, 10,Series")), "số lượng viết thẳng trong script");
    check(!lua::opens(change(kBox, "Player.RemoveItem(player, item:GetID())", "")), "mở mà không mất rương");
    check(!lua::opens(kParam) && !lua::opens(kDaily), "bình không phải rương");
    const auto r = lua::repute(kToken);
    check(r && r->per_day == 5 && r->points.of(1, {}) == 30 && r->points.of(3, {}) == 100, "lệnh bài: điểm theo cấp, trần mỗi ngày");
    check(!lua::energy(kToken) && !lua::repute(kDaily) && !lua::repute(kRandom), "lệnh bài không phải bình, bình không phải lệnh bài");
    check(!lua::repute(change(kToken, "Player.RemoveItem(player,item:GetID())", "")), "lệnh bài không mất món");
    check(!lua::repute(change(kToken, "Player.AddRetupeValue(player,CAMP,POINT)", "Player.AddRetupeValue(player,CAMP,POINT) Player.AddRetupeValue(player,CAMP,POINT)")), "cộng danh vọng hai lần");
    check(!lua::repute(change(kToken, "Player.AddRetupeValue(player,CAMP,POINT)", "if CAMP > 1 then Player.AddRetupeValue(player,CAMP,POINT) end")), "danh vọng trong điều kiện lạ");
    check(!lua::repute(change(kToken, "(GetValue >= USED_LIMIT)", "(GetValue >= Limit())")), "lệnh bài có trần không đọc được");
    const auto army = lua::repute(kArmy);
    check(army && army->per_day == 0 && army->points.of(1, {}) == 20, "lệnh bài Nghĩa Quân: 20 điểm, không có trần");
    check(!lua::repute(change(kArmy, "	POINT = ValuePoin;\n", "")), "điểm chỉ gán trong điều kiện: không rõ");
    check(!lua::repute(change(kArmy, "if CAMP == key then", "if CAMP > key then")), "vòng lặp có thể cộng nhiều lần");
    check(!lua::repute(change(kArmy, "if(GetValue==-1) then", "if(GetValue > Limit()) then return end if(GetValue==-1) then")), "có trần không đọc được");
    check(!lua::repute(change(kArmy, "			Player.RemoveItem(player,item:GetID())\n", "")), "món không mất");
    const auto capped = lua::repute(change(change(kArmy, "local POINT= 1;", "local POINT= 1; local USED = 3"), "if(GetValue==-1) then", "if(GetValue >= USED) then return end if(GetValue==-1) then"));
    check(capped && capped->per_day == 3 && capped->points.of(1, {}) == 20, "cùng dạng, có trần");
    check(lua::opens_random(kRandom) && !lua::opens_random(kBox), "rương ngẫu nhiên");
    check(!lua::opens_random(change(kRandom, "item:GetID()", "123")), "mở món khác");
    if (!failures) std::cout << "gamedata-item-use-script=PASS\n";
    return failures ? 1 : 0;
}
