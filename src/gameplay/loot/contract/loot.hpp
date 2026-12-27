#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::loot {
    // B4: data thay file luật ground-loot (số chồng tối đa, trang bị hay không tra GameData::item()). nullptr thì
    // data là GameData đã nạp; nullptr thì Looter nghỉ (AGENTS.md của module).
    struct Ports { Mover& mover; std::shared_ptr<const ktmbot::contracts::GameData> data{}; };
    [[nodiscard]] std::unique_ptr<Looter> make_looter(Ports ports);
    // Contract hái vật: thu thập ở điểm thu thập (GameData::grow_points) qua Mover, cùng Ports với Looter (cần data;
    // nullptr thì gather() trả false). Hành vi đầy đủ: AGENTS.md mục "Hái vật (contract hái vật)".
    [[nodiscard]] std::unique_ptr<Gatherer> make_gatherer(Ports ports);
    } // namespace ktmbot::gameplay::loot
