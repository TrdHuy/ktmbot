#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::social {
    [[nodiscard]] std::unique_ptr<Capability> make_party(const PolicyValues& policy,
                                                         std::shared_ptr<const ktmbot::contracts::GameData> data);
    } // namespace ktmbot::gameplay::social
