#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::quest {
    // B4: crafter cho nhiệm vụ chế đồ (TaskType 10); nullptr thì supported(crafting) vẫn true nhưng nhiệm vụ đó dừng
    // với lý do "chưa có Crafter".
    // Contract hái vật: gatherer cho nhiệm vụ thu thập (TaskType 7); nullptr thì supported(collect) vẫn true nhưng
    // nhiệm vụ đó dừng với lý do "chưa có Gatherer".
    struct Ports { Mover& mover; Hunter& hunter; Buyer& buyer; Builder& builder; ClickClock& clicks;
                   Crafter* crafter = nullptr; Gatherer* gatherer = nullptr;
                   Squad* squad = nullptr; };   // squad: Hải Tặc gom đội; nullptr thì chỉ chơi một mình
    [[nodiscard]] std::unique_ptr<Activity> make_main_quest(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                            Ports ports);
    // TaskType nào đã có handler. Test độ phủ dùng hàm này với toàn bộ chính tuyến trong GameData.
    [[nodiscard]] bool supported(ktmbot::contracts::QuestTarget target);
    // Contract B5: hoạt động Nghĩa Quân (id "army"), nhiệm vụ lặp TaskClass 2 (QuestKind::army). Danh sách nhiệm vụ, NPC
    // nhận/trả, khoảng cấp tra GameData::quests_of_kind lúc chạy; nhận, trả, hủy bằng hội thoại server mở ở NPC đó
    // (TaskDailyArmyManager.GetNpcDataQuest). Cùng Ports với chính tuyến; khóa hành vi activity_army, army_* đọc từ
    // set_behavior_config. Hành vi đầy đủ: AGENTS.md mục "Nghĩa Quân (contract B5)".
    [[nodiscard]] std::unique_ptr<Activity> make_army(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports);
    // Loại mục tiêu Nghĩa Quân có handler (kill_monster, monster_drop qua Hunter; crafting qua Crafter khi army_craft).
    // Loại khác là nhiệm vụ không làm được, xử lý theo army_unfit.
    [[nodiscard]] bool army_supported(ktmbot::contracts::QuestTarget target);
    // Contract Hải Tặc: hoạt động truy nã Hải Tặc (id "pirate"), nhiệm vụ TaskClass 4 (QuestKind::pirate). Nhiệm vụ, NPC,
    // map, quái tra GameData lúc chạy như Nghĩa Quân; nhận, trả, hủy bằng hội thoại của NPC nhận nhiệm vụ
    // (PirateTaskManager.GetNpcDataQuest). Săn qua Hunter với HuntGoal::special. Khóa activity_pirate, pirate_*. Hành vi đầy
    // đủ, luật khi thua: AGENTS.md mục "Hải Tặc (contract Hải Tặc)".
    [[nodiscard]] std::unique_ptr<Activity> make_pirate(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports);
    // Loại mục tiêu Hải Tặc có handler: chỉ kill_monster. Loại khác xử lý theo pirate_unfit.
    [[nodiscard]] bool pirate_supported(ktmbot::contracts::QuestTarget target);
    } // namespace ktmbot::gameplay::quest
