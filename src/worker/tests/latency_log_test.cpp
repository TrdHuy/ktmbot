// LatencyLog (KiemTheMobile#452): ghi đủ dòng, giữ trần cỡ, không giữ vòng gọi khi đĩa đứng, và chi phí mỗi dòng.
#include "../latency.hpp"
#include <algorithm>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using ktmbot::worker::LatencyLog;
namespace fs = std::filesystem;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

std::vector<std::string> lines_of(const fs::path& path) {
    std::vector<std::string> out;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) out.push_back(line);
    return out;
}
std::size_t whole(const std::vector<std::string>& lines) {
    return std::size_t(std::count_if(lines.begin(), lines.end(), [](const std::string& l) {
        return l.starts_with("{\"ts_ms\":") && l.ends_with("}"); }));
}
} // namespace

int main() {
    std::signal(SIGPIPE, SIG_IGN);
    const auto dir = fs::temp_directory_path() / ("ktmbot-latency-" + std::to_string(getpid()));
    fs::create_directories(dir);

    {   // Trần cỡ: chỉ có file hiện tại và một file cũ, mỗi file không quá nửa trần, không dòng nào bị cắt đôi.
        const auto path = dir / "small.jsonl";
        constexpr std::uint64_t limit = 8192;
        LatencyLog log(path.string(), limit);
        for (int i = 0; i < 1000; ++i) log.add("b1", "economy.buy", "confirmed", LatencyLog::Clock::now());
        log.close();
        CHECK(log.counts() == std::pair(std::uint64_t{1000}, std::uint64_t{0}));
        const fs::path older = path.string() + ".1";
        CHECK(fs::file_size(path) <= limit / 2 && fs::file_size(older) <= limit / 2);
        const auto now = lines_of(path), old = lines_of(older);
        CHECK(!now.empty() && !old.empty() && whole(now) == now.size() && whole(old) == old.size());
    }
    {   // Không mở được file: không ném, không dừng, đếm là mất.
        LatencyLog log((dir / "khong-co" / "x.jsonl").string(), 1 << 20);
        log.add("b1", "op", "confirmed", {});
        log.close();
        CHECK(log.counts().second == 1);
    }
    {   // Đĩa đứng hẳn: ống dẫn không ai đọc chặn luồng ghi; vòng gọi vẫn chạy và bộ nhớ chờ có trần.
        const auto path = dir / "pipe";
        CHECK(::mkfifo(path.c_str(), 0600) == 0);
        const int reader = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
        CHECK(reader >= 0);
        LatencyLog log(path.string(), 1u << 30);
        double slowest = 0;
        const auto stop = LatencyLog::Clock::now() + std::chrono::milliseconds(600);
        std::uint64_t calls = 0;
        while (LatencyLog::Clock::now() < stop || log.counts().second == 0) {
            const auto from = LatencyLog::Clock::now();
            log.add("b1", "economy.buy", "confirmed", from);
            slowest = std::max(slowest, std::chrono::duration<double, std::milli>(LatencyLog::Clock::now() - from).count());
            ++calls;
        }
        CHECK(log.counts().second > 0);
        CHECK(slowest < 100);
        std::cout << "stalled-disk calls=" << calls << " slowest-add-ms=" << slowest << "\n";
        ::close(reader);                // luồng ghi nhận EPIPE và thoát được
    }
    {   // Chi phí khi bật: thời gian vòng worker bỏ ra cho mỗi dòng.
        constexpr int n = 20000;
        LatencyLog log((dir / "cost.jsonl").string(), 64u << 20);
        const auto from = LatencyLog::Clock::now();
        for (int i = 0; i < n; ++i) log.add("bot-0001", "b1.combat.cast", "confirmed", from);
        const double us = std::chrono::duration<double, std::micro>(LatencyLog::Clock::now() - from).count() / n;
        log.close();
        CHECK(log.counts() == std::pair(std::uint64_t{n}, std::uint64_t{0}));
        CHECK(whole(lines_of(dir / "cost.jsonl")) == n);
        CHECK(us < 200);
        std::cout << "cost add-us=" << us << "\n";
    }
    fs::remove_all(dir);
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "latency log test PASS\n";
    return 0;
}
