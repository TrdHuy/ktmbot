#pragma once
// Đo độ trễ thao tác cho benchmark (KiemTheMobile#452). Chỉ dựng khi có KTM_BOT_LATENCY_FILE (AGENTS.md, "Đo độ trễ").
// Vòng worker chỉ nối chữ vào bộ nhớ; một luồng riêng ghi đĩa, nên đĩa chậm hay hỏng không giữ vòng chạy của bot.
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <utility>

namespace ktmbot::worker {

class LatencyLog {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::size_t max_pending = 4u << 20;   // đĩa không kịp thì bỏ dòng mới, không giữ thêm bộ nhớ

    // Giữ file hiện tại và một file cũ "<path>.1"; hai file cộng lại không quá max_bytes.
    LatencyLog(std::string path, std::uint64_t max_bytes) : path_(std::move(path)), half_(max_bytes / 2) {
        open();
        writer_ = std::thread([this] { work(); });
    }
    LatencyLog(const LatencyLog&) = delete;
    LatencyLog& operator=(const LatencyLog&) = delete;
    ~LatencyLog() { close(); }

    // Ghi hết phần còn lại rồi thôi; gọi lại không sao.
    void close() {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_one();
        if (writer_.joinable()) writer_.join();
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
    }

    // bot, op, cause là mã do bot tự đặt (chữ, số, dấu chấm, gạch). sent trống: chưa gửi gói nào nên không có độ trễ.
    // extra: phần JSON thêm, bắt đầu bằng dấu phẩy.
    void add(std::string_view bot, std::string_view op, std::string_view result, std::optional<Clock::time_point> sent,
             std::string_view extra = {}) {
        char number[32] = "null";
        if (sent)
            std::snprintf(number, sizeof number, "%.3f", std::chrono::duration<double, std::milli>(Clock::now() - *sent).count());
        const auto wall = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        std::string line;
        line.reserve(160);
        line.append("{\"ts_ms\":").append(std::to_string(wall)).append(",\"bot\":\"").append(bot).append("\",\"op\":\"")
            .append(op).append("\",\"result\":\"").append(result).append("\",\"latency_ms\":").append(number).append(extra).append("}\n");
        std::lock_guard lock(mutex_);
        if (pending_.size() + line.size() > max_pending) { ++dropped_; return; }
        pending_ += line;
        ++lines_;
    }

    // Số dòng đã nhận, và số dòng mất vì bộ nhớ chờ đầy hoặc vì ghi đĩa lỗi.
    [[nodiscard]] std::pair<std::uint64_t, std::uint64_t> counts() {
        std::lock_guard lock(mutex_);
        return {lines_, dropped_};
    }

private:
    void open() {
        fd_ = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
        struct stat info{};
        size_ = fd_ >= 0 && ::fstat(fd_, &info) == 0 ? std::uint64_t(info.st_size) : 0;
    }
    bool write_all(std::string_view rest) {
        if (size_ && size_ + rest.size() > half_) {
            if (fd_ >= 0) ::close(fd_);
            fd_ = -1;
            if (::rename(path_.c_str(), (path_ + ".1").c_str()) != 0) return false;
        }
        if (fd_ < 0) open();
        while (!rest.empty()) {
            const auto n = ::write(fd_, rest.data(), rest.size());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            rest.remove_prefix(std::size_t(n));
            size_ += std::uint64_t(n);
        }
        return true;
    }
    void work() {
        std::string batch;
        std::unique_lock lock(mutex_);
        for (;;) {
            wake_.wait_for(lock, std::chrono::milliseconds(200), [this] { return stopping_; });
            const bool last = stopping_;
            batch.clear();
            batch.swap(pending_);
            lock.unlock();
            std::uint64_t lost = 0;
            // Từng khúc trọn dòng, mỗi khúc không quá nửa trần, để xoay file đúng cỡ.
            for (std::string_view rest = batch; !rest.empty();) {
                auto cut = rest.size();
                if (cut > half_) {
                    const auto at = rest.rfind('\n', std::size_t(half_) - 1);
                    cut = (at == std::string_view::npos ? rest.find('\n') : at) + 1;
                }
                const auto part = rest.substr(0, cut);
                if (!write_all(part)) for (char c : part) lost += c == '\n';
                rest.remove_prefix(cut);
            }
            lock.lock();
            dropped_ += lost;
            if (last && pending_.empty()) return;
        }
    }

    const std::string path_;
    const std::uint64_t half_;
    int fd_ = -1;                       // chỉ luồng ghi dùng, trừ lúc dựng và sau khi luồng đã dừng
    std::uint64_t size_ = 0;
    std::mutex mutex_;                  // giữ pending_, lines_, dropped_, stopping_; không bao giờ giữ lúc ghi đĩa
    std::condition_variable wake_;
    std::string pending_;
    std::uint64_t lines_ = 0, dropped_ = 0;
    bool stopping_ = false;
    std::thread writer_;
};

} // namespace ktmbot::worker
