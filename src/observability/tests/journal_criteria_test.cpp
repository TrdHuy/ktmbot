// Tiêu chí xong của PR cài đặt nhật ký trong module observability (contract nhat-ky-bot, src/observability/AGENTS.md
// mục "Nhật ký"). Chỉ build khi bật -DKTMBOT_JOURNAL_CRITERIA=ON; PR cài đặt bỏ cờ cho test này. Chỉ dùng contract:
// make_journal_book, BotJournal, JournalLimits.
#include "../contract/observability.hpp"
#include <chrono>
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace ktmbot;
namespace c = ktmbot::contracts;
namespace fs = std::filesystem;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

std::string day(int days_ago) {
    const auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now() - std::chrono::hours(24 * days_ago));
    std::tm parts{};
    localtime_r(&t, &parts);
    char out[16];
    std::strftime(out, sizeof out, "%Y-%m-%d", &parts);
    return out;
}
std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}
std::vector<std::string> lines_of(const fs::path& folder) {
    std::vector<fs::path> files;
    if (fs::exists(folder))
        for (const auto& e : fs::directory_iterator(folder)) if (e.path().extension() == ".log") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::vector<std::string> out;
    for (const auto& f : files) {
        std::istringstream in(read(f));
        for (std::string l; std::getline(in, l);) out.push_back(l);
    }
    return out;
}
void put(const fs::path& p, std::size_t bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << std::string(bytes ? bytes - 1 : 0, 'x') << (bytes ? "\n" : "");
}
struct Dir {
    fs::path path;
    explicit Dir(const std::string& name)
        : path(fs::temp_directory_path() / ("ktmbot-journal-" + name + "-" + std::to_string(::getpid()))) { fs::remove_all(path); }
    ~Dir() { fs::remove_all(path); }
};
struct Capture {
    std::ostringstream text;
    std::streambuf* old = std::cout.rdbuf(text.rdbuf());
    ~Capture() { std::cout.rdbuf(old); }
};

// Định dạng dòng, loại, sự kiện lạ, ký tự điều khiển, cắt 4096 byte, che theo tên trường và theo hide().
void format_and_secrets() {
    Dir dir("format");
    auto book = observability::make_journal_book({dir.path});
    if (!book) { ++failures; return; }
    auto& j = book->bot("b1");
    const std::string secret = std::string("pw-") + "fake" + std::to_string(4321);
    j.hide(secret);
    j.hide("ab");                                   // quá ngắn: bỏ qua, không che chữ "ab" ở mọi nơi
    j.record(c::JournalKind::session, "bot-session", "login-ok bot=b1 map=6 x=10 y=20");
    j.record(c::JournalKind::decision, "Bad Event", "đi\tđường\nmới about");
    j.record(c::JournalKind::intent, "b1.move", "id=i1 password=xyz before=\"pass " + secret + "\"");
    j.record(c::JournalKind::result, "b1.move", "id=i1 phase=confirmed sdk_token=QQ");
    j.record(c::JournalKind::config, "journal-limits", std::string(5000, 'z'));
    j.flush();
    const auto lines = lines_of(dir.path / "b1");
    CHECK(lines.size() == 5);
    if (lines.size() != 5) return;
    const std::regex stamp(R"(^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}[+-]\d{4} )");
    for (const auto& l : lines) CHECK(std::regex_search(l, stamp));
    const auto body = [&](std::size_t i) { return lines[i].substr(lines[i].find(' ') + 1); };
    CHECK(body(0) == "session bot-session login-ok bot=b1 map=6 x=10 y=20");
    CHECK(body(1) == "decision log đi đường mới about");
    CHECK(body(2) == "intent b1.move id=i1 password=*** before=\"pass ***\"");
    CHECK(body(3) == "result b1.move id=i1 phase=confirmed sdk_token=***");
    CHECK(body(4).size() <= std::string("config journal-limits ").size() + 4096);
    for (const auto& l : lines) CHECK(l.find(secret) == std::string::npos && l.find("xyz") == std::string::npos);
    // Một file theo ngày hôm nay, đánh số từ 1; quyền thư mục 0700, file 0600.
    const auto file = dir.path / "b1" / (day(0) + ".1.log");
    CHECK(fs::exists(file));
    struct stat info{};
    CHECK(::stat((dir.path / "b1").c_str(), &info) == 0 && (info.st_mode & 0777) == 0700);
    CHECK(::stat(file.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
}

// Dòng error xuống đĩa ngay; loại khác chờ flush(). Chưa có limits() vẫn ghi, không dọn.
void error_lines_reach_disk_first() {
    Dir dir("flush");
    auto book = observability::make_journal_book({dir.path});
    if (!book) { ++failures; return; }
    put(dir.path / "b1" / "2000-01-01.1.log", 10);
    auto& j = book->bot("b1");
    j.record(c::JournalKind::decision, "main-hunt", "HIT actor=5");
    j.record(c::JournalKind::error, "worker-error", "where=tick reason=\"boom\"");
    const auto before_flush = lines_of(dir.path / "b1");
    bool error_seen = false;
    for (const auto& l : before_flush) error_seen = error_seen || l.find(" error worker-error ") != std::string::npos;
    CHECK(error_seen);
    book->flush_all();
    bool hit_seen = false;
    for (const auto& l : lines_of(dir.path / "b1")) hit_seen = hit_seen || l.find(" decision main-hunt HIT") != std::string::npos;
    CHECK(hit_seen);
    CHECK(fs::exists(dir.path / "b1" / "2000-01-01.1.log"));   // chưa có limits: không dọn
}

// Dọn theo ngày (giữ keep_days ngày gần nhất, tính cả hôm nay) rồi theo dung lượng (xóa cũ nhất trước); không xóa
// file lạ, không xóa file đang ghi, không đụng bot khác.
void retention() {
    Dir dir("retention");
    const auto b1 = dir.path / "b1";
    put(b1 / (day(9) + ".1.log"), 100);
    put(b1 / (day(2) + ".1.log"), 100);
    put(b1 / "notes.txt", 100);
    put(b1 / (day(9) + ".1.log.bak"), 100);
    put(dir.path / "b2" / (day(9) + ".1.log"), 100);
    auto book = observability::make_journal_book({dir.path});
    if (!book) { ++failures; return; }
    auto& j = book->bot("b1");
    j.record(c::JournalKind::session, "bot-session", "login-start bot=b1");
    j.flush();
    j.limits({3, 64ll << 20});
    CHECK(!fs::exists(b1 / (day(9) + ".1.log")));
    CHECK(fs::exists(b1 / (day(2) + ".1.log")));
    CHECK(fs::exists(b1 / "notes.txt") && fs::exists(b1 / (day(9) + ".1.log.bak")));
    CHECK(fs::exists(dir.path / "b2" / (day(9) + ".1.log")));
    // Dung lượng: ba file cũ 300 KiB mỗi file trong hạn ngày, trần 700 KiB: xóa cũ nhất tới khi không vượt.
    put(b1 / (day(2) + ".1.log"), 300 << 10);
    put(b1 / (day(2) + ".2.log"), 300 << 10);
    put(b1 / (day(1) + ".1.log"), 300 << 10);
    j.limits({30, 700ll << 10});
    CHECK(!fs::exists(b1 / (day(2) + ".1.log")));
    CHECK(fs::exists(b1 / (day(2) + ".2.log")) && fs::exists(b1 / (day(1) + ".1.log")));
    j.limits({30, 1});
    CHECK(fs::exists(b1 / (day(0) + ".1.log")));               // file đang ghi không bị xóa
    CHECK(!fs::exists(b1 / (day(1) + ".1.log")));
    j.record(c::JournalKind::session, "bot-session", "logout bot=b1");
    j.flush();
    CHECK(read(b1 / (day(0) + ".1.log")).find("logout bot=b1") != std::string::npos);
}

// File đạt max_bytes / 8 (ít nhất 64 KiB) thì mở file kế tiếp cùng ngày.
void segments() {
    Dir dir("segments");
    auto book = observability::make_journal_book({dir.path});
    if (!book) { ++failures; return; }
    auto& j = book->bot("b1");
    j.limits({30, 1ll << 20});                                  // file tối đa 128 KiB
    const std::string chunk(1000, 'a');
    for (int i = 0; i < 400; ++i) { j.record(c::JournalKind::decision, "main-hunt", chunk); if (i % 50 == 0) j.flush(); }
    j.flush();
    CHECK(fs::exists(dir.path / "b1" / (day(0) + ".2.log")));
    std::uintmax_t total = 0;
    for (const auto& e : fs::directory_iterator(dir.path / "b1")) total += fs::file_size(e.path());
    CHECK(total <= (1u << 20) + (1u << 20) / 8 + 8192);
}

// Lỗi đĩa không ném ra ngoài, báo journal=FAIL một lần; id bot sai mẫu không ghi file nào.
void failures_do_not_stop_the_bot() {
    Dir dir("broken");
    fs::create_directories(dir.path);
    std::ofstream(dir.path / "file") << "x";
    Capture out;
    try {
        auto book = observability::make_journal_book({dir.path / "file" / "under"});
        if (!book) { ++failures; return; }
        auto& j = book->bot("b1");
        for (int i = 0; i < 3; ++i) j.record(c::JournalKind::error, "worker-error", "where=tick");
        j.flush();
        j.limits({3, 1 << 20});
        auto good = observability::make_journal_book({dir.path / "ok"});
        if (!good) { ++failures; return; }
        auto& bad = good->bot("../evil");
        bad.record(c::JournalKind::error, "worker-error", "where=tick");
        bad.flush();
    } catch (...) {
        ++failures;
        std::cerr << "FAIL: ném lỗi ra ngoài\n";
    }
    const auto text = out.text.str();
    std::size_t n = 0;
    for (auto at = text.find("journal=FAIL bot=b1 "); at != std::string::npos; at = text.find("journal=FAIL bot=b1 ", at + 1)) ++n;
    CHECK(n == 1);
    CHECK(!fs::exists(dir.path / "evil"));
    CHECK(!fs::exists(dir.path / "ok") || fs::is_empty(dir.path / "ok"));
}
} // namespace

int main() {
    format_and_secrets();
    error_lines_reach_disk_first();
    retention();
    segments();
    failures_do_not_stop_the_bot();
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "journal criteria PASS\n";
    return 0;
}
