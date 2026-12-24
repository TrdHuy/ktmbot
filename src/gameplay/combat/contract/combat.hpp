#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <map>
    #include <memory>
    #include <vector>

    namespace ktmbot::gameplay::combat {
    struct Ports { Mover& mover; };
    [[nodiscard]] std::unique_ptr<Hunter> make_hunter(const PolicyValues& policy,
                                                      std::shared_ptr<const ktmbot::contracts::GameData> data,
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
    // là basic_attack() nếu GameData có. Thời gian hồi chiêu, nội lực không xét ở đây: Hunter thử kỹ năng kế tiếp khi
    // server từ chối hoặc đang hồi chiêu.
    [[nodiscard]] std::vector<int> attack_skills(const ktmbot::contracts::GameData& data, const CastContext& context);
    } // namespace ktmbot::gameplay::combat
