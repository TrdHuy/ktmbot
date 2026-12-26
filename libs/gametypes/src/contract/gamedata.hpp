#pragma once

    #include "game_data.hpp"
    #include <filesystem>
    #include <memory>
    #include <string>

    namespace ktmbot::gamedata {
    // config_root là thư mục resources/Config của server (chứa Config/KT_Map/MapConfig.xml, Config/KT_Task,
    // Config/KT_Monster, Config/KT_Skill, MapConfig/<mã map>/...). Nạp mọi map, NPC, cổng, quái, nhiệm vụ có trong
    // config, không lọc theo danh sách nào. source_sha() là SHA-256 của mọi file đã đọc.
    // Phái, nhánh, kỹ năng đọc từ Config/KT_Faction/{Faction,FactionAttributes}.xml và Config/KT_Skill/SkillData.xml.
    // Dịch vụ NPC/vật phẩm đọc từ thư mục LuaScripts cạnh config_root (config_root/../LuaScripts: ScriptIndex.xml,
    // ScriptGlobal.lua và các file Lua được trỏ tới); các file này cũng tính vào source_sha(). Thiếu thư mục
    // LuaScripts thì services() rỗng, không phải lỗi.
    // B4: vật phẩm từ Config/KT_Item/{BasicItem,Crafting,SetItem,Other} đúng danh sách ItemManager.ItemSetup của server
    // Linux; cửa hàng từ Config/KT_Shop/{ShopTab,ShopItem}.xml ghép với dịch vụ shop; giá trị trang bị từ
    // Config/KT_Item/{ItemValueCaculation,MagicAttribLevel}.xml; chế đồ từ Config/KT_Item/LifeSkill.xml; điểm hồi sinh
    // từ Config/KT_Setting/NewbieVillages.xml; MapType từ MapConfig.xml; <Item>, <Revive> của MapSetting.xml. Thiếu
    // các file này thì phần tương ứng rỗng, không phải lỗi; ItemID trùng giữa các file là lỗi nạp (server dựng từ
    // điển bằng ToDictionary, ItemManager.cs:780).
    // Trả nullptr và ghi lý do vào error khi thiếu file bắt buộc, XML hỏng hoặc dữ liệu vượt giới hạn.
    [[nodiscard]] std::shared_ptr<const contracts::GameData> load_game_data(const std::filesystem::path& config_root, std::string& error);
    } // namespace ktmbot::gamedata
