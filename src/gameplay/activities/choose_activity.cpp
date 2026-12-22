// Chọn đúng một hoạt động bot làm ở nhịp này. Hàm thuần: cha đưa vào danh sách đã sẵn sàng
// và cho biết hoạt động đang chạy có đang nằm giữa hai hành động đã xác nhận hay không.
#include "contract/activities.hpp"
#include <algorithm>

namespace ktmbot::gameplay::activities {
// ranked: các hoạt động đang bật, xếp từ ưu tiên cao xuống thấp. ready: được bắt đầu hoặc tiếp tục
// ở lúc này (điều kiện server và lịch), nên sự kiện đã đóng sẽ tự rơi khỏi danh sách.
std::string choose_activity(const std::vector<std::string>& ranked, const std::string& current, bool safe_to_switch,
                            const std::function<bool(const std::string&)>& ready) {
    if (!current.empty() && !safe_to_switch) return current;
    auto it = std::find_if(ranked.begin(), ranked.end(), ready);
    return it == ranked.end() ? std::string{} : *it;
}
} // namespace ktmbot::gameplay::activities
