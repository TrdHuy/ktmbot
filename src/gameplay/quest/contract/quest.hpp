#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <cstdint>
    #include <map>
    #include <memory>
    #include <optional>
    #include <set>
    #include <utility>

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

    // ----- KiemTheMobile#308: thua một lần thì phải mạnh hơn mới đánh lại (AGENTS.md mục "Thua thì mạnh lên rồi mới đánh lại") -----
    // Một luật cho cả chính tuyến và Hải Tặc. Tiêu chí xong: tests/stronger_criteria_test.cpp.

    // Sức của bot ở một lúc, theo số server báo.
    struct Condition {
        std::int64_t level = 0, hp_max = 0;
        std::map<std::int64_t, std::pair<std::int64_t, std::int64_t>> gear;   // ô mặc, kể cả ô ngựa -> (mã món, cấp cường hóa)
        double dps = 0;                  // sát thương mỗi giây lên quái, tối đa 5 phút giao tranh gần nhất; 0 là chưa đo được
        // Thứ còn thiếu mà bot tự lo được ngay.
        Lacks lacks;                     // Activity::set_lacks ở nhịp gần nhất
        bool points_left = false;        // còn điểm tiềm năng hoặc kỹ năng chưa cộng (Builder::points_pending)
    };
    struct Defeat {
        Condition at;                    // lúc thua gần nhất
        double strongest = 0;            // dps x hp_max lớn nhất trong các lần thua mục tiêu này; 0 là chưa đo được
        bool refill_used = false;        // đã đánh lại một lần nhờ bù đủ thứ thiếu; Hải Tặc luôn đặt true
    };
    enum class Rematch {
        again,                           // được đánh lại
        refill,                          // còn thiếu thứ bù được ngay: uống, mua, cộng điểm
        grow                             // phải mạnh lên: trang bị, cường hóa, cấp
    };
    // Xét theo thứ tự:
    //  1. Cấp, máu tối đa hoặc đồ đã khác lần thua, strongest > 0 và now.dps x now.hp_max >= strongest x (1 + stronger_percent/100)
    //     thì again.
    //  2. Chưa refill_used và lúc thua thiếu ít nhất một thứ: mọi thứ thiếu lúc đó nay đã đủ thì again, chưa thì refill.
    //  3. Còn lại là grow. Chờ lâu không bao giờ là lý do để đánh lại.
    [[nodiscard]] Rematch rematch(const Defeat& defeat, const Condition& now, int stronger_percent);

    // Quái để luyện cấp.
    struct TrainingGround { int map = 0, monster = 0, level = 0; };
    // Chọn trong GameData, không có danh sách viết tay: quái thường (MonsterSpawn::ordinary) có vùng xuất hiện, cấp từ
    // level - below tới level, ở map cho đánh (MapInfo::allow_attack), vào được ở cấp này, đi bằng cổng từ map from tới được, không thuộc
    // avoid_maps (map đã thua). Ưu tiên cấp quái cao nhất, rồi ít chặng cổng nhất, rồi mã map, mã quái nhỏ nhất. nullopt: không có.
    [[nodiscard]] std::optional<TrainingGround> training_ground(const ktmbot::contracts::GameData& data, int from, int level,
                                                                int below, const std::set<int>& avoid_maps);
    } // namespace ktmbot::gameplay::quest
