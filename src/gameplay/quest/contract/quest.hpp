#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::quest {
    // B4: crafter cho nhiệm vụ chế đồ (TaskType 10); nullptr thì supported(crafting) vẫn true nhưng nhiệm vụ đó dừng
    // với lý do "chưa có Crafter".
    // Contract hái vật: gatherer cho nhiệm vụ thu thập (TaskType 7); nullptr thì supported(collect) vẫn true nhưng
    // nhiệm vụ đó dừng với lý do "chưa có Gatherer".
    struct Ports { Mover& mover; Hunter& hunter; Buyer& buyer; Builder& builder; ClickClock& clicks;
                   Crafter* crafter = nullptr; Gatherer* gatherer = nullptr; };
    [[nodiscard]] std::unique_ptr<Activity> make_main_quest(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                            Ports ports);
    // TaskType nào đã có handler. Test độ phủ dùng hàm này với toàn bộ chính tuyến trong GameData.
    [[nodiscard]] bool supported(ktmbot::contracts::QuestTarget target);
    } // namespace ktmbot::gameplay::quest
