// ktmbot-manager <sqlite-state-path> <loopback-port>
// ktmbot-manager behavior-migrate <sqlite-state-path> <behavior-dir> [<knowledge-dir> <world>]
// Chương trình: mở kho bằng persistence, mở thư mục config hành vi (KTM_BOT_BEHAVIOR_DIR, không đặt thì
// <sqlite-state-path>.behavior) rồi giao cho manager phục vụ HTTP hoặc chạy lệnh chuyển đổi một lần.
// Token admin đọc từ KTM_ADMIN_TOKEN, không ghi ra log.
#include "../libs/gametypes/src/contract/behavior_config.hpp"
#include "../src/manager/contract/manager.hpp"
#include "../src/persistence/contract/persistence.hpp"
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace ktmbot;

namespace {
// Schema hoặc default sai thì dừng: không có giá trị dự phòng trong code.
std::unique_ptr<contracts::BehaviorFiles> open_behavior(const std::string& dir) {
    std::vector<contracts::BehaviorProblem> problems;
    auto files = contracts::open_behavior_files(dir, problems);
    if (!files) {
        for (const auto& p : problems)
            std::cerr << "behavior-config=INVALID origin=" << p.origin << " key=" << p.key << " reason=" << p.reason << "\n";
        throw std::runtime_error("behavior-config " + (problems.empty() ? "không mở được " + dir : problems.front().reason));
    }
    return files;
}
std::string read_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("không đọc được " + path);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc >= 2 && std::string(argv[1]) == "behavior-migrate") {
            if (argc != 4 && argc != 6)
                throw std::runtime_error("usage: ktmbot-manager behavior-migrate <botstore> <dir> [<knowledge_dir> <world>]");
            const std::string dir = argv[3];
            const auto table = read_text(dir + "/behavior.migrate.json");
            auto behavior = open_behavior(dir);
            auto store = persistence::open_store(argv[2]);
            return manager::behavior_migrate(*store, *behavior, table, argc == 6 ? argv[4] : "", argc == 6 ? argv[5] : "",
                                             std::cout);
        }
        if (argc != 3) throw std::runtime_error("usage: ktmbot-manager <sqlite-state-path> <loopback-port>");
        const char* secret = std::getenv("KTM_ADMIN_TOKEN");
        if (!(secret && std::strlen(secret) >= 16)) throw std::runtime_error("KTM_ADMIN_TOKEN env (min 16 chars) is mandatory");
        const int port = std::stoi(argv[2]);
        if (!(port >= 1024 && port <= 65535)) throw std::runtime_error("invalid manager port");
        const char* env_dir = std::getenv("KTM_BOT_BEHAVIOR_DIR");
        auto behavior = open_behavior(env_dir && *env_dir ? env_dir : std::string(argv[1]) + ".behavior");
        auto store = persistence::open_store(argv[1]);
        return manager::serve(*store, *behavior, port, secret);
    } catch (const std::exception& e) {
        std::cerr << "manager-error=" << e.what() << "\n";
        return 1;
    }
}
