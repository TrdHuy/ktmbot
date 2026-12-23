#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::quest {
    struct Ports { Mover& mover; Hunter& hunter; Buyer& buyer; Builder& builder; ClickClock& clicks; };
    [[nodiscard]] std::unique_ptr<Activity> make_main_quest(const PolicyValues& policy,
                                                            std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                            Ports ports);
    // TaskType nào đã có handler. Test độ phủ dùng hàm này với toàn bộ chính tuyến trong GameData.
    [[nodiscard]] bool supported(ktmbot::contracts::QuestTarget target);
    } // namespace ktmbot::gameplay::quest
