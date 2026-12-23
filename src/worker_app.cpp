// File lắp ráp của gốc src/ cho ktmbot-worker (architecture §8 quy tắc 8).
// Đây là nơi duy nhất thấy cả worker/contract và viewer/contract: dựng kênh xem rồi cắm vào
// port bên nhận khung của worker. Worker không biết viewer, viewer không biết worker.
#include "contract/app.hpp"
#include "viewer/contract/viewer.hpp"
#include "worker/contract/worker.hpp"
#include <cstdlib>
#include <exception>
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

}  // namespace

// args giữ nguyên argv của chương trình (args[0] là tên chương trình).
int contracts::run_worker(const std::vector<std::string>& args) {
    auto tap = make_viewer_tap();
    return worker::run_daemon(args, tap.get());
}

}  // namespace ktmbot
