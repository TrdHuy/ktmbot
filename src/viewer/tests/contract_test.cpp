// Test contract kênh xem: kiểu, mặc định đã chốt, và một FeedHub giả theo đúng giao diện.
#include "../contract/viewer.hpp"
#include <algorithm>
#include <type_traits>
using namespace ktmbot::viewer;

static_assert(std::is_abstract_v<BotFeed>);
static_assert(std::is_abstract_v<FeedHub>);
static_assert(std::is_same_v<decltype(&make_feed_hub),
    std::unique_ptr<FeedHub>(*)(const FeedOptions&, const std::string&, std::uint16_t)>);
static_assert(kRecordServer == 0 && kRecordBot == 1 && kRecordLive == 2 && kRecordEnd == 3);

int main() {
    FeedOptions o;
    auto has = [&](int c){ return std::find(o.bot_commands.begin(), o.bot_commands.end(), c) != o.bot_commands.end(); };
    // Không bao giờ chép gói đăng nhập (20, 100, 101), chọn role (104, 105) hay nhịp tim (23).
    for (int c : {20, 23, 100, 101, 104, 105}) if (has(c)) return 1;
    if (!has(107) || !has(45009)) return 2;
    if (o.max_snapshot_bytes == 0 || o.max_viewer_backlog_bytes == 0 || o.max_viewers_per_bot == 0) return 3;
    return 0;
}
