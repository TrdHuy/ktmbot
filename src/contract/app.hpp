#pragma once
// Những gì src/ cung cấp cho các chương trình (ktmbot-worker, ktmbot-manager) ở app/.
// Gốc src/ dựng các module con và nối chúng; chương trình chỉ gọi hai hàm này.
#include <string>
#include <vector>

namespace ktmbot::contracts {

// ktmbot-worker <botstore.sqlite> [world]. Trả mã thoát của tiến trình.
int run_worker(const std::vector<std::string>& args);
// ktmbot-manager <botstore.sqlite> <port>. Token admin đọc từ biến môi trường, không ghi ra log.
int run_manager(const std::vector<std::string>& args);

} // namespace ktmbot::contracts
