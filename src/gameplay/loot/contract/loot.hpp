#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::loot {
    // B4: data thay file luật ground-loot (số chồng tối đa, trang bị hay không tra GameData::item()). nullptr thì
    // Looter giữ cách cũ để brain.cpp hiện tại vẫn build; PR cài đặt brain đưa data vào.
    struct Ports { Mover& mover; std::shared_ptr<const ktmbot::contracts::GameData> data{}; };
    [[nodiscard]] std::unique_ptr<Looter> make_looter(const PolicyValues& policy, Ports ports);
    } // namespace ktmbot::gameplay::loot
