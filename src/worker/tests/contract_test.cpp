#include "../contract/worker.hpp"
#include <memory>
#include <span>
#include <type_traits>
#include <vector>
using namespace ktmbot;
static_assert(std::is_same_v<decltype(&worker::run), int(*)(worker::WorkerPorts, const std::string&)>);
static_assert(std::is_same_v<decltype(static_cast<int(*)(const std::vector<std::string>&, worker::FrameTap*, std::shared_ptr<const contracts::GameData>)>(&worker::run_daemon)),
                             int(*)(const std::vector<std::string>&, worker::FrameTap*, std::shared_ptr<const contracts::GameData>)>);
static_assert(std::is_abstract_v<worker::FrameSink> && std::is_abstract_v<worker::FrameTap>);
static_assert(static_cast<int>(worker::FrameDirection::server_to_bot) == 0 && static_cast<int>(worker::FrameDirection::bot_to_server) == 1);
static_assert(std::is_same_v<decltype(worker::WorkerPorts::frames), worker::FrameTap*>);
// Bên nhận giả: worker chỉ biết FrameTap/FrameSink, không biết ai nhận.
struct CountSink : worker::FrameSink {
    int* n;
    explicit CountSink(int* count) : n(count) {}
    void frame(worker::FrameDirection, int, std::span<const std::uint8_t>) override { ++*n; }
    void disconnected(const std::string&) override { ++*n; }
};
struct CountTap : worker::FrameTap {
    int frames = 0, polls = 0;
    std::unique_ptr<worker::FrameSink> open(const std::string& bot) override {
        return bot.empty() ? nullptr : std::make_unique<CountSink>(&frames);
    }
    void poll() override { ++polls; }
};
int main(){
    CountTap tap;
    worker::FrameTap& port = tap;
    if (port.open("") != nullptr) return 1;
    auto sink = port.open("bot1");
    const std::uint8_t body[2]{1, 2};
    sink->frame(worker::FrameDirection::server_to_bot, 104, body);
    sink->disconnected("bot dừng");
    port.poll();
    return tap.frames == 2 && tap.polls == 1 ? 0 : 2;
}
