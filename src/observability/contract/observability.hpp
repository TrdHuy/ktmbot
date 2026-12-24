#pragma once

    #include "../../../libs/gametypes/src/contract/journal.hpp"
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

    // Nhật ký hoạt động từng bot (contract nhat-ky-bot, libs/gametypes/src/contract/journal.hpp). Cách xếp file, dọn
    // theo ngày và dung lượng, quyền file: src/observability/AGENTS.md, "Nhật ký".
    struct JournalOptions {
        std::filesystem::path dir;   // worker: KTM_BOT_JOURNAL_DIR, không đặt thì <botstore.sqlite>.journal
    };
    // PR cài đặt viết hàm này (make_journal_book.cpp). PR contract chỉ khai báo.
    [[nodiscard]] std::unique_ptr<contracts::JournalBook> make_journal_book(const JournalOptions& options);
    } // namespace ktmbot::observability
