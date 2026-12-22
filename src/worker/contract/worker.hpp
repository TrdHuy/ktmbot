#pragma once

    #include "../../contract/connection.hpp"
    #include "../../contract/game_data.hpp"
    #include "../../contract/game_io.hpp"
    #include "../../contract/store.hpp"
    #include "../../contract/trace.hpp"
    #include <functional>
    #include <map>
    #include <memory>
    #include <string>

    namespace ktmbot::worker {
    // Dựng bộ não cho một bot từ bản ghi và cấu hình hiệu lực của nó.
    using BrainFactory = std::function<std::unique_ptr<contracts::Brain>(
        const contracts::BotRecord& bot, const std::map<std::string, contracts::ConfigValue>& effective)>;

    struct WorkerPorts {
        contracts::Store& store;
        contracts::ConnectionPool& connections;
        BrainFactory brain;
        contracts::TraceBook& traces;
        std::string worker_id;
    };
    // Chạy tới khi nhận tín hiệu dừng. world rỗng = mọi world. Trả mã thoát.
    int run(WorkerPorts ports, const std::string& world);
    } // namespace ktmbot::worker
