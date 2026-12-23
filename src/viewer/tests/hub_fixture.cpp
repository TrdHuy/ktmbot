// Chương trình dựng FeedHub thật cho test Python (hub_loopback_test.py).
// In "viewer-port=<n>" như worker, mở feed "bot-a" rồi nhận lệnh từng dòng từ stdin:
//   S <command> <text>   khung server_to_bot với body là text
//   B <command> <text>   khung bot_to_server
//   D <lý do>            disconnected
//   Q                    thoát
// Sau mỗi lệnh in "ok" để test biết lệnh đã vào hub.
#include "../contract/viewer.hpp"

#include <poll.h>
#include <unistd.h>

#include <iostream>
#include <string>
#include <vector>

using namespace ktmbot::viewer;

int main() {
    auto hub = make_feed_hub(FeedOptions{});
    auto feed = hub->open("bot-a");
    std::cout << "viewer-port=" << hub->port() << "\n" << std::flush;
    std::string pending;
    for (;;) {
        pollfd in{0, POLLIN, 0};
        if (::poll(&in, 1, 5) > 0) {
            char buf[4096];
            const auto n = ::read(0, buf, sizeof buf);
            if (n <= 0) return 0;
            pending.append(buf, static_cast<std::size_t>(n));
            for (auto nl = pending.find('\n'); nl != std::string::npos; nl = pending.find('\n')) {
                const auto line = pending.substr(0, nl);
                pending.erase(0, nl + 1);
                if (line == "Q") return 0;
                if (line.size() > 2 && line[0] == 'D') {
                    feed->disconnected(line.substr(2));
                } else if (line.size() > 2 && (line[0] == 'S' || line[0] == 'B')) {
                    const auto space = line.find(' ', 2);
                    const int command = std::stoi(line.substr(2, space - 2));
                    const auto body = space == std::string::npos ? std::string{} : line.substr(space + 1);
                    feed->frame(line[0] == 'S' ? Direction::server_to_bot : Direction::bot_to_server, command,
                                std::vector<std::uint8_t>(body.begin(), body.end()));
                }
                std::cout << "ok\n" << std::flush;
            }
        }
        hub->poll(5);
    }
}
