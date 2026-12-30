// Kho bận qua đúng lắp ráp thật của ktmbot-worker (src/worker_app.cpp; KiemTheMobile#275): run_worker mở Store SQLite, sổ trace,
// nhật ký, pool kết nối như khi chạy thật. Cổng game đóng nên bot chỉ đăng nhập lỗi; đường bộ não khi đã vào game nằm ở
// store_busy_criteria_test.cpp, còn ở đây kiểm lớp bọc bộ não để StoreBusy đi qua nguyên vẹn.
#include "../src/worker_app.cpp"
#include <chrono>
#include <csignal>
#include <iostream>
#include <sqlite3.h>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace {
namespace c = ktmbot::contracts;
using clock_type = std::chrono::steady_clock;
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

struct Busy final : c::Brain {
    c::TickResult tick(c::GameIo& io) override { (void)io.start({}, "x"); return c::TickResult::idle; }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo& io) override { (void)io.start({}, "x"); }
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {}; }
    std::string activity() const override { return {}; }
    bool scene_pulse_allowed() const override { return true; }
    bool role_loaded(const c::GameIo&) override { return true; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return true; }
    void socket_closed(const c::SessionIdentity&, std::uint64_t, const c::FinishIntent&) override {}
};

void brain_wrapper() {
    ktmbot::ScopedBrain wrapped("b1", nullptr, nullptr, std::make_unique<Busy>());
    c::Brain& brain = wrapped;
    c::CoreStateView view;
    c::WorkerBudget budget;
    ktmcore::session::Receiver receiver;
    ktmcore::serialization::Schema schema;
    c::StartIntent start = [](const c::ProtocolRequest&, const std::string&) -> bool { throw c::StoreBusy("database is locked"); };
    c::FinishIntent finish;
    c::Send send;
    c::GameIo io{view, budget, receiver, schema, 7, start, finish, send};
    int busy = 0;
    try { (void)brain.tick(io); } catch (const c::StoreBusy&) { ++busy; }
    try { brain.observe({}, {}, io); } catch (const c::StoreBusy&) { ++busy; }
    CHECK(busy == 2 && !ktmbot::current_bot.id);
}

std::size_t count(const std::string& text, const std::string& part) {
    std::size_t n = 0;
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
    return n;
}
template<class F> bool until(F&& ready) {
    for (const auto end = clock_type::now() + std::chrono::seconds(20); clock_type::now() < end;) {
        // Test dùng chung kho với worker đang chạy: đụng lúc worker ghi thì kho cũng báo bận cho test, làm lại như worker.
        try { if (ready()) return true; } catch (const c::StoreBusy&) {}
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

void real_worker() {
    char name[] = "/tmp/ktmbot-app-busy-XXXXXX";
    if (!mkdtemp(name)) throw std::runtime_error("mkdtemp");
    const std::string path = std::string(name) + "/bots.sqlite";
    setenv("KTM_BOT_PASSWORD", "not-a-secret", 1);
    setenv("KTM_BOT_LEASE_TTL_MS", "1000", 1);
    setenv("KTM_BOT_SDK_PORT", "1", 1);
    setenv("KTM_BOT_GS_PORT", "1", 1);
    setenv("KTM_BOT_VIEWER", "0", 1);
    setenv("KTM_BOT_BEHAVIOR_DIR", KTMBOT_CONFIG_DIR, 1);
    unsetenv("KTM_BOT_GAME_CONFIG");
    auto store = ktmbot::persistence::open_store(path);
    store->register_bot({"b1", "qa", "default", "b1", "eco", "offline", "offline", 0});
    CHECK(store->update_role("b1", 7));
    store->desired("b1", "online");
    sqlite3* other = nullptr;
    CHECK(sqlite3_open(path.c_str(), &other) == SQLITE_OK);
    sqlite3_busy_timeout(other, 2000);
    const auto held = [&](const c::Lease& l) { return store->holds("b1", l); };
    c::Lease lease{"", 1, 0, true};             // worker_id do run_worker đặt: đọc từ kho
    bool logged_out = false, kept = false, offline = false;
    std::thread driver([&] {
        logged_out = until([&] { return store->bot("b1")->status == "disconnected"; });
        sqlite3_stmt* row = nullptr;
        sqlite3_prepare_v2(other, "SELECT worker,epoch FROM leases WHERE bot_id='b1'", -1, &row, nullptr);
        if (sqlite3_step(row) == SQLITE_ROW) { lease.worker = reinterpret_cast<const char*>(sqlite3_column_text(row, 0)); lease.epoch = sqlite3_column_int64(row, 1); }
        sqlite3_finalize(row);
        sqlite3_exec(other, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));      // quá hạn lease
        sqlite3_exec(other, "ROLLBACK", nullptr, nullptr, nullptr);
        kept = until([&] { return held(lease); });                          // cùng worker, cùng epoch
        CHECK(until([&] { store->desired("b1", "offline"); return true; }));
        offline = until([&] { return store->bot("b1")->status == "offline" && !held(lease); });
        std::raise(SIGTERM);
    });
    std::ostringstream log;
    auto* out = std::cout.rdbuf(log.rdbuf());
    auto* err = std::cerr.rdbuf(log.rdbuf());
    const int code = c::run_worker({"ktmbot-worker", path, "qa"});
    std::cout.rdbuf(out);
    std::cerr.rdbuf(err);
    if (code) std::signal(SIGTERM, SIG_IGN);    // worker đã thoát sớm: tín hiệu của driver không được tắt test
    driver.join();
    sqlite3_close(other);
    const auto text = log.str();
    CHECK(code == 0 && logged_out && kept && offline);
    CHECK(count(text, "store-busy=WAIT where=") == 1 && count(text, "store-busy=OK waited-ms=") == 1);
    CHECK(count(text, "bot-session=login-start") == 1 && count(text, "worker-fenced=") == 0);
    if (failures) std::cerr << text;
}
}  // namespace

int main() {
    brain_wrapper();
    real_worker();
    if (failures) return 1;
    std::cout << "worker_app_busy=PASS\n";
    return 0;
}
