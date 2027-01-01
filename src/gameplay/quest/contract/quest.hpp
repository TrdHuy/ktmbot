#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <cstdint>
    #include <functional>
    #include <memory>
    #include <string>
    #include <vector>

    namespace ktmbot::gameplay::quest {
    // B4: crafter cho nhiệm vụ chế đồ (TaskType 10); nullptr thì supported(crafting) vẫn true nhưng nhiệm vụ đó dừng
    // với lý do "chưa có Crafter".
    // Contract hái vật: gatherer cho nhiệm vụ thu thập (TaskType 7); nullptr thì supported(collect) vẫn true nhưng
    // nhiệm vụ đó dừng với lý do "chưa có Gatherer".
    struct Ports { Mover& mover; Hunter& hunter; Buyer& buyer; Builder& builder; ClickClock& clicks;
                   Crafter* crafter = nullptr; Gatherer* gatherer = nullptr;
                   Squad* squad = nullptr;   // Hải Tặc và chính tuyến gom đội, mỗi hoạt động một Squad riêng; nullptr thì chỉ chơi một mình
                   // KiemTheMobile#318: đi theo đội trưởng một nhịp, sang map khác cũng theo; bộ não nối với social::Follower::escort. idle: đã ở
                   // gần. Rỗng thì chính tuyến không gọi đội và không đi giúp.
                   std::function<contracts::TickResult(GameIo&)> escort;
                   // KiemTheMobile#388: tên hoạt động đang bật còn cho ra món này hôm nay (Activity::gives), rỗng là không có. Bộ não nối; chỉ Thương
                   // Hội dùng. Để trống thì coi như không hoạt động nào cho.
                   std::function<std::string(int item, const GameIo&)> source = {};
                   // KiemTheMobile#468: nhờ giúp qua chat; chỉ Thương Hội dùng. nullptr thì gặp việc quá sức là hủy như trước.
                   HelpDesk* desk = nullptr;
                   // KiemTheMobile#466: trận còn đi được để làm nhiệm vụ này (Activity::battles), rỗng là không. Bộ não nối; chỉ Thương Hội dùng. Để trống thì coi như không có.
                   std::function<std::string(const contracts::QuestDef&, const GameIo&)> battle = {}; };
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
    // Loại khác là nhiệm vụ không làm được, xử lý theo army_unfit (cancel_any, cancel, skip; AGENTS.md).
    [[nodiscard]] bool army_supported(ktmbot::contracts::QuestTarget target);
    // Contract Hải Tặc: hoạt động truy nã Hải Tặc (id "pirate"), nhiệm vụ TaskClass 4 (QuestKind::pirate). Nhiệm vụ, NPC,
    // map, quái tra GameData lúc chạy như Nghĩa Quân; nhận, trả, hủy bằng hội thoại của NPC nhận nhiệm vụ
    // (PirateTaskManager.GetNpcDataQuest). Săn qua Hunter với HuntGoal::special. Khóa activity_pirate, pirate_*. Hành vi đầy
    // đủ, luật khi thua: AGENTS.md mục "Hải Tặc (contract Hải Tặc)".
    [[nodiscard]] std::unique_ptr<Activity> make_pirate(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports);
    // Loại mục tiêu Hải Tặc có handler: chỉ kill_monster. Loại khác xử lý theo pirate_unfit.
    [[nodiscard]] bool pirate_supported(ktmbot::contracts::QuestTarget target);

    // Contract Thương Hội (KiemTheMobile#388): hoạt động id "firm", nhiệm vụ TaskClass 3 (QuestKind::firm). Nhiệm vụ, NPC, map, món tra GameData
    // lúc chạy như Nghĩa Quân; điều kiện, số lượt, mốc thưởng ở GameData::firm(), rỗng thì không bao giờ sẵn sàng. Khóa activity_firm. Hàm thuần ở
    // contract/firm.hpp. Hành vi đầy đủ: AGENTS.md mục "Thương Hội".
    [[nodiscard]] std::unique_ptr<Activity> make_firm(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports);

    // ----- Quái quá sức thì nâng sức mạnh rồi mới đánh (KiemTheMobile#298, AGENTS.md mục cùng tên) -----
    // Một luật cho chính tuyến và Nghĩa Quân; #308 dùng lại cho trường hợp bot chết. Tiêu chí xong: tests/too_strong_criteria_test.cpp.

    // Con quái một nhiệm vụ đang phải dừng. Hoạt động nhớ theo nhiệm vụ, qua cả lần khởi động lại (AGENTS.md, "Trí nhớ qua lần khởi động lại").
    struct GivenUp {
        TooStrong fight;                 // lần Hunter từ chối gần nhất
        std::vector<PowerMark> tried;    // mọi tình trạng sức mạnh đã bị từ chối, kể cả lần gần nhất
        bool lacking = false;            // lúc bị từ chối đang thiếu bình, thức ăn hoặc điểm chưa cộng; bot chết thì là lúc chết (#308)
        bool refilled = false;           // đã đánh lại một lần nhờ bù đủ
        bool measured = false;           // đã từng đo trên chính con đó (có lần why khác forecast, kể cả bot chết)
    };
    enum class Retry {
        upgrade,                         // còn thứ nâng được ngay: đang nâng, chưa đánh
        fight,                           // đánh lại, giao cho Hunter với HuntGoal::trial
        shelve                           // để con đó lại: làm hoạt động khác, hết thì train; mạnh lên rồi mới xét lại
    };
    // Tốc độ dự kiến với đúng con đó khi tốc độ chung nay là rate. Con đó đã đo được thì sửa theo nó: fight.rate > 0 thì nhân tỉ lệ
    // fight.rate / fight.usual; fight.rate <= 0 (quái hồi nhanh) thì trừ đúng phần chênh fight.usual - fight.rate. Chưa có
    // fight.usual, hoặc why = forecast, thì lấy thẳng rate. Hải Tặc cũng dùng hàm này cho trận đã thua (AGENTS.md, "Tính sức theo trận
    // đã thua", KiemTheMobile#363).
    [[nodiscard]] double expected_rate(const TooStrong& fight, double rate);
    // Xét theo thứ tự:
    //  1. !now.maxed: upgrade.
    //  2. !measured: fight. Không bao giờ để lại một con chỉ vì đoán.
    //  3. lacking, chưa refilled, và nay !now.lacking: fight.
    //  4. now.mark đã có trong tried: shelve. Chờ lâu không phải là lý do để đánh lại.
    //  5. now.rate <= 0 (mạnh lên mà chưa đo lại): shelve khi now.can_measure, vì việc khác sẽ đo; không thì fight để đo trên chính con đó.
    //  6. fight.hp / expected_rate <= fight.limit_ms: fight. Còn lại shelve.
    // Không xét chênh lệch cấp giữa bot và nhiệm vụ hay quái: cấp vượt xa bao nhiêu cũng quay lại đánh.
    [[nodiscard]] Retry retry(const GivenUp& given_up, const PowerState& now);
    // Sát thương mỗi giây còn thiếu để hạ trong limit_ms: hp / limit - rate, làm tròn lên, không âm.
    [[nodiscard]] std::int64_t short_dps(const TooStrong& fight);
    } // namespace ktmbot::gameplay::quest
