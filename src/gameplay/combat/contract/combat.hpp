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
    } // namespace ktmbot::gameplay::combat
