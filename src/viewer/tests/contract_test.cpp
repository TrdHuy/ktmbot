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
// #294: loại chiều lên không trùng loại chiều xuống; client cũ chỉ biết 0..3.
static_assert(kRecordControl == 4 && kInputHello == 16 && kInputTake == 17 && kInputPacket == 18 && kInputReturn == 19);

int main() {
    FeedOptions o;
    auto has = [&](int c){ return std::find(o.bot_commands.begin(), o.bot_commands.end(), c) != o.bot_commands.end(); };
    // Không bao giờ chép gói đăng nhập (20, 100, 101), chọn role (104, 105) hay nhịp tim (23).
    for (int c : {20, 23, 100, 101, 104, 105}) if (has(c)) return 1;
    if (!has(107) || !has(45009)) return 2;
    if (o.max_snapshot_bytes == 0 || o.max_viewer_backlog_bytes == 0 || o.max_viewers_per_bot == 0) return 3;
    // #237: khung trạng thái nhân vật giữ cho cả phiên. Không chứa gói đăng nhập, chọn role, nhịp tim
    // hay khung vào map; có đủ trang bị và túi, tiền, cấp, kỹ năng, chỉ số, danh vọng.
    auto state = [&](int c){ return std::find(o.state_commands.begin(), o.state_commands.end(), c) != o.state_commands.end(); };
    for (int c : {20, 23, 100, 101, 102, 103, 104, 105, 123, 162}) if (state(c)) return 4;
    for (int c : {130, 131, 174, 237, 428, 138, 170, 141, 45000, 50001, 50003, 50056, 50069, 50133})
        if (!state(c)) return 5;
    // #242: nhận, tiến độ/trả, hủy nhiệm vụ. #237: cấp cường hóa của món.
    for (int c : {125, 139, 156, 163}) if (!state(c)) return 6;
    // #294: hồi chiêu, buff, PK, ngựa có luật gộp riêng nên không nằm trong state_commands. Mặc định tắt điều khiển.
    for (int c : {151, 152, 45011, 45015, 45024, 50046})
        if (state(c) || std::find(o.control_state_commands.begin(), o.control_state_commands.end(), c) == o.control_state_commands.end())
            return 7;
    if (!o.control_key.empty()) return 8;
    return 0;
}
