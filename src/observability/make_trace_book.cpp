#include "trace.hpp"

namespace ktmbot::observability {
namespace {
// Bọc TraceBook cũ để đưa ra contracts::TraceBook; worker chưa chuyển vẫn dùng TraceBook trực tiếp.
class Book final : public contracts::TraceBook {
    observability::TraceBook inner_;
public:
    explicit Book(BotTraceOptions options) : inner_(std::move(options)) {}
    contracts::BotTracer& bot(const std::string& bot_id) override { return *inner_.bot(bot_id); }
    void flush_all() override { inner_.flush(); }
};
// Số dòng giữ trong bộ nhớ cho mỗi bot; contract chưa có tùy chọn này, dùng mặc định của worker.
constexpr std::size_t kLinesInMemory = 500;
} // namespace

std::unique_ptr<contracts::TraceBook> make_trace_book(const TraceOptions& options) {
    return std::make_unique<Book>(BotTraceOptions{options.dir, kLinesInMemory, options.max_bytes_per_bot});
}
} // namespace ktmbot::observability
