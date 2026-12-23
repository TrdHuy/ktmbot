// File lắp ráp của gốc src/ cho ktmbot-worker (architecture §8 quy tắc 8).
// Đây là nơi duy nhất thấy cả worker/contract, viewer/contract và libs/gamedata: dựng kênh xem rồi
// cắm vào port bên nhận khung của worker, nạp dữ liệu game rồi đưa vào worker. Worker không biết
// viewer hay gamedata, viewer không biết worker.
#include "contract/app.hpp"
#include "../libs/gamedata/src/contract/gamedata.hpp"
#include "viewer/contract/viewer.hpp"
#include "worker/contract/worker.hpp"
#include <chrono>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace ktmbot {
namespace {

viewer::Direction to_viewer(worker::FrameDirection direction) {
    return direction == worker::FrameDirection::bot_to_server ? viewer::Direction::bot_to_server
                                                               : viewer::Direction::server_to_bot;
}

// Adapter: một bot của worker -> BotFeed của viewer.
class FeedSink final : public worker::FrameSink {
public:
    explicit FeedSink(std::unique_ptr<viewer::BotFeed> feed) : feed_(std::move(feed)) {}
    void frame(worker::FrameDirection direction, int command, std::span<const std::uint8_t> body) override {
        feed_->frame(to_viewer(direction), command, body);
    }
    void disconnected(const std::string& reason) override { feed_->disconnected(reason); }

private:
    std::unique_ptr<viewer::BotFeed> feed_;
};

// Adapter: FrameTap của worker -> FeedHub của viewer.
class HubTap final : public worker::FrameTap {
public:
    explicit HubTap(std::unique_ptr<viewer::FeedHub> hub) : hub_(std::move(hub)) {}
    std::unique_ptr<worker::FrameSink> open(const std::string& bot_id) override {
        auto feed = hub_->open(bot_id);
        return feed ? std::make_unique<FeedSink>(std::move(feed)) : nullptr;
    }
    void poll() override { hub_->poll(0); }
    std::uint16_t port() const { return hub_->port(); }

private:
    std::unique_ptr<viewer::FeedHub> hub_;
};

// Một hub cho mỗi worker, chỉ nghe loopback. KTM_BOT_VIEWER=0 để tắt; lỗi mở hub thì bot vẫn chạy.
std::unique_ptr<HubTap> make_viewer_tap() {
    const char* toggle = std::getenv("KTM_BOT_VIEWER");
    if (toggle && std::string(toggle) == "0") return nullptr;
    try {
        auto tap = std::make_unique<HubTap>(viewer::make_feed_hub(viewer::FeedOptions{}));
        std::cout << "viewer-port=" << tap->port() << "\n" << std::flush;
        return tap;
    } catch (const std::exception& e) {
        std::cerr << "viewer=OFF reason=" << e.what() << "\n";
        return nullptr;
    }
}

// Nạp dữ liệu game từ thư mục resources/Config của server (KTM_BOT_GAME_CONFIG). Không đặt biến thì
// worker chạy không có dữ liệu game (luồng chính tuyến sẽ từ chối chạy). Đặt mà nạp lỗi thì ném lỗi.
// Không in đường dẫn: chỉ số map, SHA và thời gian.
std::shared_ptr<const contracts::GameData> load_game_data() {
    const char* root = std::getenv("KTM_BOT_GAME_CONFIG");
    if (!root || !*root) {
        std::cout << "game-data=OFF reason=KTM_BOT_GAME_CONFIG chưa đặt\n" << std::flush;
        return nullptr;
    }
    const auto begin = std::chrono::steady_clock::now();
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    if (!data) throw std::runtime_error("nạp dữ liệu game thất bại: " + error);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    // Contract không liệt kê map, nên đếm bằng cách dò theo mã (MapConfig.xml dùng mã nhỏ).
    int maps = 0;
    for (int id = 0; id <= 100'000; ++id) maps += data->map(id) != nullptr;
    std::cout << "game-data=PASS maps=" << maps << " sha=" << data->source_sha() << " ms=" << ms << "\n" << std::flush;
    return data;
}

}  // namespace

// args giữ nguyên argv của chương trình (args[0] là tên chương trình).
int contracts::run_worker(const std::vector<std::string>& args) {
    std::shared_ptr<const contracts::GameData> data;
    try {
        data = load_game_data();
    } catch (const std::exception& e) {
        std::cerr << "worker-summary=FAIL reason=" << e.what() << "\n";
        return 1;
    }
    auto tap = make_viewer_tap();
    return worker::run_daemon(args, tap.get(), std::move(data));
}

}  // namespace ktmbot
