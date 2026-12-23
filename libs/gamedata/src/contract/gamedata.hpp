#pragma once

    #include "../../../gametypes/src/contract/game_data.hpp"
    #include <filesystem>
    #include <memory>
    #include <string>

    namespace ktmbot::gamedata {
    // config_root là thư mục resources/Config của server (chứa Config/KT_Map/MapConfig.xml, Config/KT_Task,
    // Config/KT_Monster, Config/KT_Skill, MapConfig/<mã map>/...). Nạp mọi map, NPC, cổng, quái, nhiệm vụ có trong
    // config, không lọc theo danh sách nào. source_sha() là SHA-256 của mọi file đã đọc.
    // Trả nullptr và ghi lý do vào error khi thiếu file bắt buộc, XML hỏng hoặc dữ liệu vượt giới hạn.
    [[nodiscard]] std::shared_ptr<const contracts::GameData> load_game_data(const std::filesystem::path& config_root, std::string& error);
    } // namespace ktmbot::gamedata
