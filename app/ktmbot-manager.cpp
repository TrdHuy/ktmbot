// ktmbot-manager <sqlite-state-path> <loopback-port>
// Chương trình: mở kho bằng persistence rồi giao cho manager phục vụ HTTP.
// Token admin đọc từ KTM_ADMIN_TOKEN, không ghi ra log.
#include "../src/manager/contract/manager.hpp"
#include "../src/persistence/contract/persistence.hpp"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace ktmbot;

int main(int argc, char** argv) {
    try {
        if (argc != 3) throw std::runtime_error("usage: ktmbot-manager <sqlite-state-path> <loopback-port>");
        const char* secret = std::getenv("KTM_ADMIN_TOKEN");
        if (!(secret && std::strlen(secret) >= 16)) throw std::runtime_error("KTM_ADMIN_TOKEN env (min 16 chars) is mandatory");
        const int port = std::stoi(argv[2]);
        if (!(port >= 1024 && port <= 65535)) throw std::runtime_error("invalid manager port");
        auto store = persistence::open_store(argv[1]);
        return manager::serve(*store, port, secret);
    } catch (const std::exception& e) {
        std::cerr << "manager-error=" << e.what() << "\n";
        return 1;
    }
}
