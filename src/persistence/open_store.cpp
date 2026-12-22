#include "store.hpp"

namespace ktmbot::persistence {
std::unique_ptr<contracts::Store> open_store(const std::string& path) {
    return std::make_unique<Store>(path);
}
} // namespace ktmbot::persistence
