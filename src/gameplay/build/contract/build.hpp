#pragma once

    #include "../../../../libs/capabilities/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::build {
    struct Ports { Mover& mover; };
    [[nodiscard]] std::unique_ptr<Builder> make_builder(const PolicyValues& policy,
                                                        std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                        Ports ports);
    } // namespace ktmbot::gameplay::build
