#pragma once

    #include "../../../../libs/capabilities/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::combat {
    struct Ports { Mover& mover; };
    [[nodiscard]] std::unique_ptr<Hunter> make_hunter(const PolicyValues& policy,
                                                      std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                      Ports ports);
    } // namespace ktmbot::gameplay::combat
