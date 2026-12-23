#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::survival {
    // Sống sót cần đi (về thành, tới Tửu Lầu) và mua (thức ăn), nhận qua tham số.
    struct Ports { Mover& mover; Buyer& buyer; ClickClock& clicks; };
    [[nodiscard]] std::unique_ptr<Survival> make_survival(const PolicyValues& policy,
                                                          std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                          Ports ports);
    } // namespace ktmbot::gameplay::survival
