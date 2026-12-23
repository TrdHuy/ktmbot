#pragma once

    #include "../../../libs/gametypes/src/contract/ports.hpp"
    #include "../../../libs/gametypes/src/contract/store.hpp"
    #include <map>
    #include <memory>
    #include <string>

    namespace ktmbot::gameplay {
    struct BrainConfig {
        contracts::BotRecord bot;
        std::map<std::string, contracts::ConfigValue> effective;   // cấu hình hiệu lực world/group/bot/profile
        PolicyValues policy;                                       // chính sách đã duyệt của bundle
    };
    [[nodiscard]] std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,
                                                               std::shared_ptr<const contracts::GameData> data);
    } // namespace ktmbot::gameplay
