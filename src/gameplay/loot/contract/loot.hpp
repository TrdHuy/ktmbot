#pragma once

    #include "../../../../libs/capabilities/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::loot {
    struct Ports { Mover& mover; };
    [[nodiscard]] std::unique_ptr<Looter> make_looter(const PolicyValues& policy, Ports ports);
    } // namespace ktmbot::gameplay::loot
