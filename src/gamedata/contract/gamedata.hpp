#pragma once

    #include "../../contract/game_data.hpp"
    #include <filesystem>
    #include <memory>
    #include <string>

    namespace ktmbot::gamedata {
    // Trả nullptr và ghi lý do vào error khi thiếu file, sai SHA hoặc dữ liệu vượt giới hạn.
    [[nodiscard]] std::shared_ptr<const contracts::GameData> load_game_data(const std::filesystem::path& dir, std::string& error);
    } // namespace ktmbot::gamedata
