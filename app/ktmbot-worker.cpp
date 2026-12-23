// ktmbot-worker <botstore.sqlite> [world]
// Chương trình: chỉ gọi run_worker của gốc src/ (architecture §8).
#include "../src/contract/app.hpp"
#include <string>
#include <vector>

int main(int argc, char** argv) {
    return ktmbot::contracts::run_worker(std::vector<std::string>(argv, argv + argc));
}
