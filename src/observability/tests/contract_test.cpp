#include "../contract/observability.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::is_abstract_v<contracts::TraceBook>);
// Contract nhat-ky-bot: module cung cấp sổ nhật ký theo bot, chỉ cần thư mục.
static_assert(std::is_abstract_v<contracts::JournalBook>);
static_assert(std::is_same_v<decltype(&observability::make_journal_book),
                             std::unique_ptr<contracts::JournalBook> (*)(const observability::JournalOptions&)>);
static_assert(std::is_same_v<decltype(observability::JournalOptions{}.dir), std::filesystem::path>);
int main(){ observability::TraceOptions o; return o.max_bytes_per_bot>0 ? 0 : 1; }
