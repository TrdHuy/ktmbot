// Nhật ký hoạt động từng bot (contract nhat-ky-bot, src/observability/AGENTS.md mục "Nhật ký"). Mỗi bot một thư mục,
// mỗi ngày một hoặc vài file; dọn theo số ngày và dung lượng của config hành vi. Lỗi đĩa chỉ làm ngừng ghi, không
// làm dừng bot.
#include "contract/observability.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <iostream>
#include <map>
#include <optional>
#include <regex>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace ktmbot::observability {
namespace {
namespace fs = std::filesystem;
using contracts::JournalKind;

constexpr std::size_t kMaxText = 4096;
constexpr std::size_t kBufferBytes = 64 * 1024;
constexpr std::uint64_t kMinSegment = 64 * 1024;
constexpr std::size_t kMinSecret = 4;
constexpr auto kPruneEvery = std::chrono::minutes(1);

std::tm local_parts(std::time_t seconds) {
    std::tm parts{};
    localtime_r(&seconds, &parts);
    return parts;
}
std::string local_stamp() {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    const auto parts = local_parts(std::time_t(ms / 1000));
    char day[32], zone[8], out[48];
    std::strftime(day, sizeof day, "%Y-%m-%dT%H:%M:%S", &parts);
    std::strftime(zone, sizeof zone, "%z", &parts);
    std::snprintf(out, sizeof out, "%s.%03d%s", day, int(ms % 1000), zone);
    return out;
}
// Ngày địa phương "YYYY-MM-DD" của hôm nay lùi days_ago ngày (theo lịch, không theo 24 giờ, để đúng cả khi đổi giờ).
std::string local_day(int days_ago = 0) {
    auto parts = local_parts(std::time(nullptr));
    parts.tm_mday -= days_ago;
    parts.tm_hour = 12;
    parts.tm_isdst = -1;
    const auto t = std::mktime(&parts);
    const auto fixed = local_parts(t);
    char out[16];
    std::strftime(out, sizeof out, "%Y-%m-%d", &fixed);
    return out;
}
bool valid_id(const std::string& id) {
    return !id.empty() && id.size() <= 64 && id.front() != '.' &&
           std::all_of(id.begin(), id.end(), [](char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                      c == '.' || c == '-';
           });
}
bool valid_event(std::string_view e) {
    return !e.empty() && e.size() <= 64 && std::all_of(e.begin(), e.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    });
}
// Cắt ở biên ký tự UTF-8.
void cut_utf8(std::string& s, std::size_t limit) {
    if (s.size() <= limit) return;
    std::size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80) --end;
    s.resize(end);
}

struct Segment {
    std::string day;
    int part = 0;
    fs::path path;
};
const std::regex kName(R"(^(\d{4}-\d{2}-\d{2})\.(\d{1,9})\.log$)");
std::vector<Segment> segments(const fs::path& dir) {
    std::vector<Segment> out;
    std::error_code error;
    for (fs::directory_iterator it(dir, error), end; !error && it != end; it.increment(error)) {
        std::smatch m;
        const auto name = it->path().filename().string();
        if (!std::regex_match(name, m, kName) || !it->is_regular_file(error)) continue;
        out.push_back({m[1].str(), std::stoi(m[2].str()), it->path()});
    }
    std::sort(out.begin(), out.end(), [](const Segment& a, const Segment& b) {
        return a.day != b.day ? a.day < b.day : a.part < b.part;
    });
    return out;
}

class FileJournal final : public contracts::BotJournal {
public:
    FileJournal(fs::path base, std::string id) : base_(std::move(base)), id_(std::move(id)), dir_(base_ / id_) {}
    ~FileJournal() override { flush(); close(); }
    FileJournal(const FileJournal&) = delete;
    FileJournal& operator=(const FileJournal&) = delete;

    void record(JournalKind kind, std::string_view event, std::string_view text) override {
        if (!valid_id(id_)) { fail("mã bot không hợp lệ cho tên thư mục"); return; }
        std::string clean(text);
        for (char& c : clean) if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) c = ' ';
        clean = contracts::redact_journal_text(clean);
        for (const auto& secret : secrets_)
            for (auto at = clean.find(secret); at != std::string::npos; at = clean.find(secret, at + 3))
                clean.replace(at, secret.size(), "***");
        cut_utf8(clean, kMaxText);
        const auto today = local_day();
        if (!buffer_.empty() && buffer_day_ != today) write_out();
        if (buffer_.empty()) buffer_day_ = today;
        buffer_.append(local_stamp()).append(" ").append(contracts::journal_kind_name(kind)).append(" ")
            .append(valid_event(event) ? event : std::string_view("log")).append(" ").append(clean).push_back('\n');
        if (kind == JournalKind::error || buffer_.size() >= kBufferBytes) write_out();
    }
    void hide(std::string_view secret) override {
        if (secret.size() < kMinSecret) return;
        if (std::find(secrets_.begin(), secrets_.end(), secret) == secrets_.end()) secrets_.emplace_back(secret);
    }
    void limits(const contracts::JournalLimits& limits) override {
        limits_ = limits;
        failed_ = false;                                // thử mở lại sau khi thư mục hoặc đĩa đã sửa
        write_out();
        prune();
    }
    void flush() override {
        write_out();
        const auto now = std::chrono::steady_clock::now();
        if (limits_ && now - last_prune_ >= kPruneEvery) prune();
    }

private:
    std::uint64_t segment_limit() const {
        return limits_ ? std::max<std::uint64_t>(std::uint64_t(std::max<std::int64_t>(limits_->max_bytes, 0)) / 8, kMinSegment)
                       : std::uint64_t(-1);
    }
    void fail(const std::string& reason) {
        failed_ = true;
        buffer_.clear();
        close();
        if (fail_logged_) return;
        fail_logged_ = true;
        std::cout << "journal=FAIL bot=" << id_ << " reason=\"" << reason << "\"\n" << std::flush;
    }
    void close() {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
    }
    bool ensure_dir() {
        std::error_code error;
        const bool base_new = !fs::exists(base_, error);
        fs::create_directories(dir_, error);
        if (error || !fs::is_directory(dir_, error)) return false;
        if (base_new) (void)::chmod(base_.c_str(), 0700);
        return ::chmod(dir_.c_str(), 0700) == 0;
    }
    // Mở file đang ghi của ngày day: tiếp file cuối của ngày nếu còn chỗ, ngược lại số kế tiếp.
    bool open(const std::string& day, std::size_t incoming) {
        if (fd_ >= 0 && day_ == day && (size_ == 0 || size_ + incoming <= segment_limit())) return true;
        const bool same_day = fd_ >= 0 && day_ == day;
        close();
        if (!ensure_dir()) return false;
        int part = same_day ? part_ + 1 : 1;
        if (!same_day) {
            for (const auto& s : segments(dir_)) if (s.day == day) part = s.part;
        }
        for (;; ++part) {
            const auto path = dir_ / (day + "." + std::to_string(part) + ".log");
            fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
            struct stat info{};
            if (fd_ < 0 || ::fstat(fd_, &info) != 0 || !S_ISREG(info.st_mode)) { close(); return false; }
            size_ = std::uint64_t(info.st_size);
            if (size_ == 0 || size_ + incoming <= segment_limit()) break;
            close();
        }
        day_ = day;
        part_ = part;
        current_ = dir_ / (day + "." + std::to_string(part) + ".log");
        return true;
    }
    void write_out() {
        if (buffer_.empty() || failed_) { buffer_.clear(); return; }
        if (!open(buffer_day_, buffer_.size())) { fail(std::string("không mở được file trong ") + dir_.string() + ": " + std::strerror(errno)); return; }
        std::string_view rest = buffer_;
        while (!rest.empty()) {
            const auto written = ::write(fd_, rest.data(), rest.size());
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) { fail(std::string("ghi lỗi: ") + std::strerror(errno)); return; }
            rest.remove_prefix(std::size_t(written));
            size_ += std::uint64_t(written);
        }
        buffer_.clear();
        fail_logged_ = false;
    }
    // Xóa file quá hạn ngày, rồi file cũ nhất khi vượt dung lượng. Chỉ file đúng mẫu tên, không xóa file đang ghi.
    void prune() {
        last_prune_ = std::chrono::steady_clock::now();
        if (!limits_ || !valid_id(id_)) return;
        std::error_code error;
        if (!fs::is_directory(dir_, error)) return;
        const auto keep_from = local_day(int(std::max<std::int64_t>(limits_->keep_days, 1) - 1));
        auto files = segments(dir_);
        std::vector<std::pair<fs::path, std::uint64_t>> kept;
        for (const auto& s : files) {
            const bool current = fd_ >= 0 && s.path == current_;
            if (!current && s.day < keep_from) { fs::remove(s.path, error); continue; }
            kept.emplace_back(s.path, fs::file_size(s.path, error));
        }
        std::uint64_t total = 0;
        for (const auto& [path, size] : kept) total += size;
        const auto cap = std::uint64_t(std::max<std::int64_t>(limits_->max_bytes, 0));
        for (const auto& [path, size] : kept) {
            if (total <= cap) break;
            if (fd_ >= 0 && path == current_) continue;
            if (fs::remove(path, error)) total -= size;
        }
    }

    fs::path base_;
    std::string id_;
    fs::path dir_;
    std::vector<std::string> secrets_;
    std::optional<contracts::JournalLimits> limits_;
    std::string buffer_, buffer_day_;
    int fd_ = -1;
    std::string day_;
    int part_ = 0;
    std::uint64_t size_ = 0;
    fs::path current_;
    bool failed_ = false, fail_logged_ = false;
    std::chrono::steady_clock::time_point last_prune_{};
};

class FileJournalBook final : public contracts::JournalBook {
public:
    explicit FileJournalBook(fs::path dir) : dir_(std::move(dir)) {}
    contracts::BotJournal& bot(const std::string& bot_id) override {
        auto& entry = bots_[bot_id];
        if (!entry) entry = std::make_unique<FileJournal>(dir_, bot_id);
        return *entry;
    }
    void flush_all() override { for (auto& [id, journal] : bots_) journal->flush(); }

private:
    fs::path dir_;
    std::map<std::string, std::unique_ptr<FileJournal>> bots_;
};
} // namespace

std::unique_ptr<contracts::JournalBook> make_journal_book(const JournalOptions& options) {
    return std::make_unique<FileJournalBook>(options.dir);
}
} // namespace ktmbot::observability
