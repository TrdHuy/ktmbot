#pragma once

    #include "../../../libs/gametypes/src/contract/trace.hpp"
    #include <cstddef>
    #include <filesystem>
    #include <memory>

    namespace ktmbot::observability {
    struct TraceOptions {
        std::filesystem::path dir;
        std::size_t max_bytes_per_bot = 8u << 20;
    };
    [[nodiscard]] std::unique_ptr<contracts::TraceBook> make_trace_book(const TraceOptions& options);
    } // namespace ktmbot::observability
