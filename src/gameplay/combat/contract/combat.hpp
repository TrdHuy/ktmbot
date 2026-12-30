#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <cstdint>
    #include <map>
    #include <memory>
    #include <optional>
    #include <vector>

    namespace ktmbot::gameplay::combat {
    // rider (contract thú cưỡi): Hunter xuống ngựa qua đây trước chiêu horse_limit. nullptr: không bao giờ xuống ngựa.
    struct Ports { Mover& mover; Rider* rider = nullptr; };
    [[nodiscard]] std::unique_ptr<Hunter> make_hunter(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                      Ports ports);

    // ----- B4: đánh bằng kỹ năng phái đã học thay vì chỉ đòn thường (tiêu chí xong: tests/b4_criteria_test.cpp) -----

    // Trạng thái nhân vật server báo, đủ để biết server có cho dùng kỹ năng hay không (KTSkillManager.cs:283-360).
    struct CastContext {
        std::map<int, int> learned;        // kỹ năng -> cấp đã học (45000); cấp 0 là chưa học
        int faction = 0, route = 0;        // phái, nhánh (nhánh do Builder chọn, xem AGENTS build)
        int weapon_category = -1;          // Category (ItemDef) của vũ khí đang mặc; -1 khi không cầm vũ khí
        bool riding = false;
    };
    // Kỹ năng tấn công dùng được, mạnh nhất trước:
    //  - nằm trong FactionRoute::skills của (faction, route) trong GameData::factions() (không tra SkillDef::faction,
    //    vì SkillData.xml ghi 0 cho kỹ năng phái), learned cấp > 0, có SkillDef;
    //  - damage, target_enemy, type khác 3 và -1, không aura;
    //  - weapon_limit: 0 luôn được; 11 được khi không cầm vũ khí hoặc vũ khí Category 11; số khác chỉ khi
    //    weapon_category bằng đúng số đó; horse_limit thì không khi riding.
    // Thứ tự: require_level lớn trước, rồi cấp đã học lớn trước, rồi thứ tự trong route.skills. Cuối danh sách luôn
    // là basic_attack() nếu GameData có. Thời gian hồi chiêu, nội lực không xét ở đây: Hunter lọc nội lực bằng
    // cast_shortage trước khi gửi, và thử kỹ năng kế tiếp khi server từ chối hoặc đang hồi chiêu.
    [[nodiscard]] std::vector<int> attack_skills(const ktmbot::contracts::GameData& data, const CastContext& context);

    // ----- Contract nội lực: kiểm tài nguyên trước khi ra đòn (tiêu chí xong: tests/mana_criteria_test.cpp) -----

    // Sinh lực, nội lực, thể lực hiện tại server báo (thẻ 16, 18, 20 của nhân vật).
    struct Vitals { std::int64_t hp = 0, mp = 0, stamina = 0; };
    // Mã server sẽ trả nếu dùng kỹ năng skill ở cấp đã học level (cộng bonus) với vitals, đúng như KTSkillManager.cs:383-402:
    //  - cấp hiệu lực L = level + bonus khi level > 0 (SkillLevelRef.Level), chi phí = SkillDef::cost[L - 1];
    //  - cost_type 0 so hp, 1 so mp, 2 so stamina; giá trị nhỏ hơn chi phí thì trả 17 (Not_Enough_Life),
    //    3 (Not_Enough_Mana) hoặc 18 (Not_Enough_Stamina).
    // nullopt khi đủ, hoặc khi không có SkillDef, cost rỗng, cost_type khác 0..2, hay L ngoài 1..cost.size() (server
    // không có bảng chi phí cho cấp đó). Chỉ đọc GameData, không có ngưỡng nào của bot.
    [[nodiscard]] std::optional<int> cast_shortage(const ktmbot::contracts::GameData& data, int skill, int level, int bonus,
                                                   const Vitals& vitals);

    // ----- Tối đa bao lâu một con quái (KiemTheMobile#298, AGENTS.md mục cùng tên; tiêu chí xong: tests/kill_time_criteria_test.cpp) -----

    // Khóa hunt_max_kill_ms, hunt_probe_ms, hunt_kill_slack_percent.
    struct KillRule { std::uint64_t limit_ms = 0, probe_ms = 0; int slack_percent = 0; };
    // Một con đã hạ: máu nó mất từ kết quả đòn đầu tới lúc chết, và thời gian đánh nó. Hunter chỉ ghi trận có ít nhất 5 đòn trúng và dài
    // hơn 3 giây, vì trận ngắn hơn làm số đo phóng đại.
    struct KillSample { std::int64_t lost = 0; std::uint64_t ms = 0; };
    // Độ chính xác của thước đo, không phải hành vi, nên không thành khóa.
    inline constexpr std::size_t kKillSamplesMin = 3, kKillSamplesMax = 10;
    // Máu quái mất mỗi giây, đã trừ phần nó hồi: tổng máu chia tổng thời gian của tối đa kKillSamplesMax con cuối danh sách (cũ trước, mới
    // sau). Dưới kKillSamplesMin con, hoặc tổng không dương, thì nullopt: chưa có số đo.
    [[nodiscard]] std::optional<double> loss_rate(const std::vector<KillSample>& samples);
    // Thời gian hạ dự kiến: máu / tốc độ, làm tròn lên ms. nullopt khi chưa biết máu (hp <= 0) hoặc chưa có số đo.
    [[nodiscard]] std::optional<std::uint64_t> kill_need_ms(std::int64_t hp, std::optional<double> rate);
    // Xét trước khi đánh. true: được đánh. Chưa đoán được thì được đánh, vì phải đánh mới đo được; đoán bằng đúng limit_ms là được.
    // Không áp slack_percent ở đây.
    [[nodiscard]] bool may_start(std::optional<std::uint64_t> need_ms, const KillRule& rule);

    // Máu quái ở một lúc trong trận. fought_ms: thời gian đã đánh con này, cộng dồn, không giảm.
    struct KillPoint { std::uint64_t fought_ms = 0; std::int64_t hp = 0; };
    enum class KillVerdict { go, slow, healing, limit };
    struct KillOutlook {
        KillVerdict verdict = KillVerdict::go;
        double rate = 0;               // tốc độ mất máu ở điểm cuối, máu mỗi giây; <= 0 là không xuống
        std::uint64_t total_ms = 0;    // dự kiến cả trận: đã đánh + phần còn lại; 0 là chưa tính được hoặc không bao giờ hạ được
    };
    // Xét lại khi đang đánh, ở điểm cuối của points (theo thời gian, kể từ đòn đầu hoặc từ sau khoảng nghỉ gần nhất).
    // cap = limit_ms x (100 + slack_percent) / 100.
    //  1. Máu ở điểm cuối <= 0: go.
    //  2. fought_ms >= cap: limit.
    //  3. Ở mỗi điểm cách điểm đầu ít nhất probe_ms, tốc độ là máu mất chia thời gian, từ điểm cũ nhất trong 3 x probe_ms gần nhất. Điểm đó
    //     "xấu" khi tốc độ <= 0 hoặc fought_ms + máu / tốc độ > cap.
    //  4. Các điểm cuối cùng đều xấu, liền nhau, trải ít nhất probe_ms: healing khi tốc độ ở điểm cuối <= 0, còn lại slow.
    //  5. Còn lại go. Vì vậy sớm nhất là 2 x probe_ms mới dừng, và một nhịp đánh trượt không làm bot bỏ con quái.
    [[nodiscard]] KillOutlook watch_kill(const std::vector<KillPoint>& points, const KillRule& rule);

    // ----- Dùng hết chiêu đã học (AGENTS.md mục cùng tên; tiêu chí xong: tests/skill_use_criteria_test.cpp) -----

    // Chiêu tự tăng sức cho mình, dùng được lúc này. Điều kiện học, nhánh, vũ khí, ngựa như attack_skills, và:
    //  - target_self, không damage, type khác 3 và -1.
    // Vòng sáng (aura) đứng đầu và chỉ một cái, vì server chỉ giữ một: require_level lớn nhất, bằng nhau thì cấp đã học lớn
    // hơn, rồi thứ tự trong route.skills. Sau đó là các chiêu không phải vòng sáng theo thứ tự trong route.skills.
    [[nodiscard]] std::vector<int> support_skills(const ktmbot::contracts::GameData& data, const CastContext& context);

    // Số đòn đủ để tin số đo của một chiêu. Độ chính xác của thước đo, không phải hành vi, nên không thành khóa.
    inline constexpr std::size_t kSkillSamples = 10;
    // hunt_skill_order = measured. skills: chiêu phái theo thứ tự attack_skills, không có đòn thường. hits: máu mục tiêu mất ở từng
    // đòn server đã nhận, đòn hụt ghi 0. Chiêu chưa đủ kSkillSamples đòn đứng trước, giữ thứ tự cũ, để được đo. Sau đó là các chiêu
    // đã đo, trung bình lớn trước, bằng nhau giữ thứ tự cũ.
    [[nodiscard]] std::vector<int> order_by_damage(const std::vector<int>& skills,
                                                   const std::map<int, std::vector<std::int64_t>>& hits);

    inline constexpr std::size_t kSkillBarSlots = 10;   // gói 45002 phải có đúng 10 ô (KT_TCPHandler_Skill.cs:314)
    // Thanh kỹ năng nên có. current: các ô server báo, -1 là trống; thiếu ô thì coi là trống. Lần lượt đặt các chiêu của wanted chưa có
    // trên thanh vào ô trống đầu tiên. Không dời, không xóa ô đã có chiêu. Hết ô thì bỏ phần còn lại. Riêng ô 1: xem set_main_slot.
    [[nodiscard]] std::vector<int> fill_skill_bar(const std::vector<int>& current, const std::vector<int>& wanted);

    // Chiêu cho ô 1, ô to nhất trên màn hình (KiemTheMobile#414; tiêu chí xong: tests/main_slot_criteria_test.cpp). attacks: attack_skills
    // không có đòn thường, đã bỏ skill_off và đưa skill_priority lên đầu (trừ basic_only); không xếp theo số đo, để ô chính không nhảy giữa trận. cooldown_ms: thời gian hồi server báo cho từng chiêu đã học, thiếu thì coi là 0.
    // Chọn chiêu đầu tiên không có hồi chiêu, tức chiêu đánh liên tục được. Chiêu nào cũng phải hồi thì lấy chiêu hồi nhanh nhất, bằng nhau
    // lấy chiêu đứng trước. Không có chiêu nào thì 0.
    [[nodiscard]] int main_slot_skill(const std::vector<int>& attacks, const std::map<int, std::int64_t>& cooldown_ms);
    // Đặt skill vào ô 1 bằng cách đổi chỗ: chiêu đang ở ô 1 sang ô cũ của skill, hoặc ô trống đầu tiên nếu skill chưa có trên thanh. Không
    // còn ô trống, skill <= 0, hoặc ô 1 là chiêu ngoài attacks (người chơi tự đặt) thì giữ nguyên thanh. Các ô khác không đổi. Gọi trước pin_skill_bar, nên ô người quản lý chỉ
    // định luôn thắng.
    [[nodiscard]] std::vector<int> set_main_slot(const std::vector<int>& current, int skill, const std::vector<int>& attacks);

    // Chiêu chỉ đặt lên thanh cho người điều khiển bấm, bot không bao giờ tự ra (AGENTS.md mục "Chiêu chỉ để người chơi bấm"; tiêu chí
    // xong: tests/player_skills_criteria_test.cpp). Điều kiện học, nhánh, vũ khí, ngựa như attack_skills. Không damage, không aura, và:
    //  - khinh công, đứng trước: type 1, không target_enemy, không target_self;
    //  - khống chế: target_enemy, type khác 3 và -1.
    // Trong mỗi nhóm: require_level lớn trước, rồi cấp đã học lớn trước, rồi thứ tự trong route.skills.
    [[nodiscard]] std::vector<int> player_only_skills(const ktmbot::contracts::GameData& data, const CastContext& context);

    // ----- Bảng kỹ năng: người quản lý chỉ định chiêu (KiemTheMobile#340; tiêu chí xong: tests/skill_panel_criteria_test.cpp) -----

    // Bỏ các chiêu trong off, rồi đưa các chiêu trong priority lên đầu theo đúng thứ tự của priority; phần còn lại giữ thứ tự. Mã không có
    // trong skills thì bỏ qua. Dùng cho attack_skills sau khi đã xếp (không đưa đòn thường vào) và cho support_skills (priority rỗng).
    [[nodiscard]] std::vector<int> choose_skills(const std::vector<int>& skills, const std::vector<int>& priority,
                                                 const std::vector<int>& off);
    // Đặt các ô người quản lý chỉ định lên thanh đang có. pins: ô 1..kSkillBarSlots -> kỹ năng. Ô chỉ định luôn đè chiêu đang ở đó; chiêu
    // đó đang nằm ở ô không chỉ định khác thì ô kia thành trống. Chiêu chưa học (không có trong learned) thì bỏ qua ô đó. Ô khác giữ nguyên.
    [[nodiscard]] std::vector<int> pin_skill_bar(const std::vector<int>& current, const std::map<int, int>& pins,
                                                 const std::vector<int>& learned);
    } // namespace ktmbot::gameplay::combat
