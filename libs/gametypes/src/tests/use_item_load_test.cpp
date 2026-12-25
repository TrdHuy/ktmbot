// Tiêu chí xong của contract dùng vật phẩm tại chỗ (libs/gametypes/src/AGENTS.md, mục "Dùng vật phẩm tại chỗ"):
// :OnUse gọi thẳng Player.RemoveItem(player, item:GetID()) ở mức ngoài cùng là dịch vụ consume với selections rỗng.
// Ca chạy thật (KiemTheMobile#238): nhiệm vụ 236 dùng Trang Sách 1702, script Item/Common/TrangSach.lua (ScriptID 200075)
// chép nguyên văn từ config QA (ktmbot-qa/bundle/resources/LuaScripts). Chỉ build khi bật -DKTMBOT_USE_ITEM_CRITERIA=ON.
#include "../lua.hpp"
#include <iostream>
#include <string>
#include <vector>

using namespace ktmbot::gamedata;
using ktmbot::contracts::NpcServiceKind;

static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }

static const char* kTrangSach = R"__lua__(-- Mỗi khi Script được thực thi, ID tương ứng sẽ được lưu trong hệ thống, tại bảng 'Scripts'
-- Dạng đối tượng là dạng Class, được khởi tạo mặc định bởi hệ thống, và sau đó được lưu tại bảng
-- Khi sử dụng dạng Class, cần phải kế thừa Class được hệ thống sinh ra, và dòng lệnh bên dưới để làm điều đó
-- ID Script được khai báo ở file ScriptIndex.xml, thay thế giá trị '200005' bên dưới thành ID tương ứng
 local Money =1000;
 local MoneyType =1
local TrangSach = Scripts[200075]

-- ****************************************************** --
--	Hàm này được gọi khi người chơi ấn sử dụng vật phẩm, kiểm tra điều kiện có được dùng hay không
--		scene: Scene - Bản đồ hiện tại
--		item: Item - Vật phẩm tương ứng
--		player: Player - NPC tương ứng
--	Return: True nếu thỏa mãn điều kiện có thể sử dụng, False nếu không thỏa mãn
-- ****************************************************** --
function TrangSach:OnPreCheckCondition(scene, item, player, otherParams)

	-- ************************** --
	--player:AddNotification("Enter -> TrangSach:OnPreCheckCondition")--
	-- ************************** --
	return true
	-- ************************** --

end

-- ****************************************************** --
--	Hàm này được gọi để thực thi Logic khi người sử dụng vật phẩm, sau khi đã thỏa mãn hàm kiểm tra điều kiện
--		scene: Scene - Bản đồ hiện tại
--		item: Item - Vật phẩm tương ứng
--		player: Player - NPC tương ứng
-- ****************************************************** --
function TrangSach:OnUse(scene, item, player, otherParams)

	-- ************************** --
	-- ************************** --
	local nLevel = item:GetItemLevel()

	if (nLevel ~=1) then
		player:AddNotification("Vật phẩm không hợp lệ!")
		return;

	end

	if player:GetFactionID()==0 then
		player:AddNotification("Chưa nhập môn phái!")
		return;
	end
	-- số ngày n ăn được bao nhiêu 
	local GetValue = Player.GetValueOfDailyRecore(player,item:GetItemID())

	if(GetValue==-1) then
		GetValue = 0;
	end
	Player.SetValueOfDailyRecore(player,item:GetItemID(),GetValue+1)
	Player.RemoveItem(player,item:GetID())
	
    if(Player.AddMoney(player,Money,MoneyType)) then
		for key,value in pairs(Global_TypeMoneyName) do
			if key==MoneyType then
				player:AddNotification("Hôm nay đã dùng "..(GetValue+1).."==> "..item:GetName().." + "..Money..""..value.."");
			end
		end
    else
		player:AddNotification("Có lỗi khi sử dụng vật phẩm")
		GUI.CloseDialog(player)
	end
    GUI.CloseDialog(player)
	
	player:AddNotification("Hôm nay đã dùng "..(GetValue+1)..""..item:GetName().."");

	-- ************************** --

end

-- ****************************************************** --
--	Hàm này được gọi khi có sự kiện người chơi ấn vào một trong số các chức năng cung cấp bởi vật phẩm thông qua Item Dialog
--		scene: Scene - Bản đồ hiện tại
--		item: Item - Vật phẩm tương ứng
--		player: Player - NPC tương ứng
--		selectionID: number - ID chức năng
-- ****************************************************** --
function TrangSach:OnSelection(scene, item, player, selectionID, otherParams)

	-- ************************** --
	--player:AddNotification("Enter -> TrangSach:OnSelection, selectionID = " .. selectionID)--
	
	-- ************************** --
	
	item:FinishUsing(player)
	

end

-- ****************************************************** --
--	Hàm này được gọi khi có sự kiện người chơi chọn một trong các vật phẩm, và ấn nút Xác nhận cung cấp bởi vật phẩm thông qua Item Dialog
--		scene: Scene - Bản đồ hiện tại
--		item: Item - Vật phẩm tương ứng
--		player: Player - NPC tương ứng
--		itemID: number - ID vật phẩm được chọn
-- ****************************************************** --
function TrangSach:OnItemSelected(scene, item, player, itemID)

	-- ************************** --

	-- ************************** --

end)__lua__";

static std::vector<lua::Action> consumes(std::string_view source) {
    std::vector<lua::Action> out;
    for (auto& a : lua::analyze(source, "OnUse")) if (a.kind == NpcServiceKind::consume) out.push_back(a);
    return out;
}

int main() {
    const auto real = consumes(kTrangSach);
    check(real.size() == 1 && real[0].selections.empty() && real[0].min_level == 0,
          "TrangSach.lua: OnUse xóa thẳng vật phẩm đang dùng -> một consume, selections rỗng");
    check(lua::analyze(kTrangSach, "OnOpen").empty(), "mở bằng NPC (OnOpen) thì không có consume");

    // Qua self:F(item), có câu if ... return end đứng trước, điều kiện cấp.
    const auto helper = consumes(R"(local U = Scripts[1]
function U:OnUse(scene, item, player, otherParams)
	if player:GetLevel() < 30 then
		return
	end
	self:Eat(item, player)
end
function U:Eat(it, who)
	Player.RemoveItem(who, it:GetID())
end
)");
    check(helper.size() == 1 && helper[0].selections.empty() && helper[0].min_level == 30,
          "OnUse gọi self:F(item) có RemoveItem, giữ điều kiện cấp");

    // Phải bỏ: RemoveItem trong if, xóa vật phẩm khác, chỉ nằm trong hàm không ai gọi.
    check(consumes(R"(local U = Scripts[2]
function U:OnUse(scene, item, player, otherParams)
	if player:GetFactionID() == 3 then
		Player.RemoveItem(player, item:GetID())
	end
end
)").empty(), "RemoveItem trong điều kiện của OnUse: không chắc, bỏ");
    check(consumes(R"(local U = Scripts[3]
function U:OnUse(scene, item, player, otherParams)
	Player.RemoveItem(player, other:GetID())
end
)").empty(), "xóa vật phẩm khác: không phải dùng vật phẩm này");
    check(consumes(R"(local U = Scripts[4]
function U:OnUse(scene, item, player, otherParams)
	player:AddNotification("x")
end
function U:Dead(scene, item, player)
	Player.RemoveItem(player, item:GetID())
end
)").empty(), "hàm có RemoveItem mà không ai gọi: bỏ");

    // B4 không đổi: PhaoHoa.lua (nhiệm vụ 112) xóa ở nhánh lựa chọn 1 của OnSelection.
    const auto fire = consumes(R"(local OpenChess = Scripts[200030]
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
    end
end
)");
    check(fire.size() == 1 && fire[0].selections == std::vector<int>{1}, "PhaoHoa.lua vẫn là consume lựa chọn 1");

    if (failures == 0) std::cout << "gamedata-use-item=PASS\n";
    return failures == 0 ? 0 : 1;
}
