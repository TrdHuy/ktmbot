#pragma once

    #include "../../../../libs/capabilities/src/contract/ports.hpp"
    #include <memory>

    namespace ktmbot::gameplay::movement {
    // Khóa chính sách: move_wait_ms, max_waypoints, origin_tolerance, arrival_tolerance, recovery_max_repaths...
    [[nodiscard]] std::unique_ptr<Mover> make_mover(const PolicyValues& policy,
                                                    std::shared_ptr<const ktmbot::contracts::GameData> data);
    } // namespace ktmbot::gameplay::movement
