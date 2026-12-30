// Tiêu chí xong của contract kho bận (KiemTheMobile#275; src/worker/AGENTS.md, mục "Kho bận"): Store SQLite và vòng worker thật, kết nối và
// bộ não giả. "Bận" là một kết nối SQLite khác giữ khóa ghi suốt lời gọi, nên Store thật chờ hết busy_timeout rồi báo lỗi.
#include "../src/persistence/contract/persistence.hpp"
#include "../src/worker/contract/worker.hpp"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <sqlite3.h>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace c = ktmbot::contracts;
using I = std::int64_t;

namespace {
int failures = 0;
std::string scene;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << scene << " " << __LINE__ << ": " #cond "\n"; } } while (0)
constexpr int kTtl = 1000;                      // hạn lease nhỏ nhất worker nhận

// Mọi kết nối SQLite của tiến trình, theo thứ tự mở: để làm hỏng đúng một lần đọc của Store thật.
std::vector<sqlite3*> handles;
int remember(sqlite3* db, const char**, const sqlite3_api_routines*) { handles.push_back(db); return SQLITE_OK; }
int countdown(void* left) { return --*static_cast<int*>(left) == 0; }      // ngắt một lần, ở lệnh VDBE thứ `left`

struct Raw {                                    // kết nối khác, giữ khóa ghi hoặc sửa schema
    sqlite3* db = nullptr;
    explicit Raw(const std::string& path) {
        if (sqlite3_open(path.c_str(), &db) != SQLITE_OK) throw std::runtime_error("open");
        sqlite3_busy_timeout(db, 2000);
    }
    ~Raw() { sqlite3_close(db); }
    void exec(const char* sql) {
        if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK) throw std::runtime_error(std::string(sql) + ": " + sqlite3_errmsg(db));
    }
};

// Store thật, có thể bị khóa đúng ở một loại lời gọi (`site`) trong `times` lần.
struct LockedStore final : c::Store {
    std::unique_ptr<c::Store> real;
    Raw other;
    sqlite3* handle;                            // kết nối của Store thật
    std::string site;
    int times = 0, hits = 0;
    std::function<void()> on_hit, on_pass;      // lúc bị khóa; lời gọi cùng loại đầu tiên sau khi hết khóa
    LockedStore(std::unique_ptr<c::Store> r, sqlite3* h, const std::string& path) : real(std::move(r)), other(path), handle(h) {}
    void lock(std::string at, int n) { site = std::move(at); times = n; hits = 0; }
    template<class F> auto at(const std::string& name, F&& call) -> decltype(call()) {
        if (name != site) return call();
        if (hits == times) {
            site.clear();
            if (on_pass) on_pass();
            return call();
        }
        ++hits;
        if (on_hit) on_hit();
        struct Hold { Raw& o; explicit Hold(Raw& r) : o(r) { o.exec("BEGIN IMMEDIATE"); } ~Hold() { o.exec("ROLLBACK"); } } hold(other);
        return call();
    }
    // Lần đọc kế lỗi giữa chừng (SQLITE_INTERRUPT, không phải bận). Thử ngắt ở từng lệnh: Store trả danh sách thiếu mà
    // không báo lỗi thì đưa đúng danh sách đó cho worker; luôn báo lỗi thì ném lỗi cuối.
    std::vector<c::BotRecord> bots(const std::string& w) override {
        read("bots");
        const auto whole = real->bots(w);
        if (site != "read-error") return whole;
        site.clear();
        ++hits;
        std::exception_ptr error;
        for (int k = 1; k < 2000; ++k) {
            int left = k;
            sqlite3_progress_handler(handle, 1, countdown, &left);
            std::optional<std::vector<c::BotRecord>> got;
            try { got = real->bots(w); } catch (const std::exception&) { error = std::current_exception(); }
            sqlite3_progress_handler(handle, 0, nullptr, nullptr);
            if (got && got->size() < whole.size()) return *got;
            if (got && left > 0) break;
        }
        std::rethrow_exception(error);
    }
    void register_bot(const c::BotRecord& b) override { real->register_bot(b); }
    // Khóa ghi không chặn đọc (WAL), nên đọc gặp bận chỉ dựng được bằng cách ném thẳng.
    void read(const std::string& name) {
        if (name != site) return;
        if (hits == times) { site.clear(); return; }
        ++hits;
        throw c::StoreBusy("database is locked (giả)");
    }
    std::optional<c::BotRecord> bot(const std::string& id) override { read("bot"); return real->bot(id); }
    void desired(const std::string& id, const std::string& v) override { real->desired(id, v); }
    bool update_role(const std::string& id, I role) override { return at("update_role", [&] { return real->update_role(id, role); }); }
    void mark_status(const std::string& id, const std::string& s) override { at("mark_status " + s, [&] { real->mark_status(id, s); }); }
    c::Lease acquire(const std::string& id, const std::string& w, I ttl, I max) override { return at("acquire", [&] { return real->acquire(id, w, ttl, max); }); }
    bool renew(const std::string& id, const c::Lease& l, I ttl) override { return at("renew", [&] { return real->renew(id, l, ttl); }); }
    bool holds(const std::string& id, const c::Lease& l) override { read("holds"); return real->holds(id, l); }
    void release(const std::string& id, const c::Lease& l) override { at("release", [&] { real->release(id, l); }); }
    void config_set(const std::string& s, const std::string& j, const std::string& k, const std::string& v, const std::string& a, bool d) override { real->config_set(s, j, k, v, a, d); }
    void config_unset(const std::string& s, const std::string& j, const std::string& k, const std::string& a) override { real->config_unset(s, j, k, a); }
    void config_rollback(I r) override { real->config_rollback(r); }
    std::map<std::string, c::ConfigValue> effective(const c::BotRecord& b) override { read("effective"); return real->effective(b); }
    bool start_gameplay_intent(const c::ProtocolRequest& r, const c::Lease& l, const std::string& b) override { return at("start", [&] { return real->start_gameplay_intent(r, l, b); }); }
    bool finish_gameplay_intent(const c::ProtocolOutcome& o, const c::SessionIdentity& i, const c::Lease& l, const std::string& r, bool x) override {
        return at("finish", [&] { return real->finish_gameplay_intent(o, i, l, r, x); });
    }
    std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string& b) override { return real->unresolved_intents(b); }
    std::vector<c::OpenIntent> open_intents(const std::string& b) override { return real->open_intents(b); }
    // Trí nhớ qua lần khởi động lại (KiemTheMobile#363). site "memory-broken": đọc lỗi mà không phải kho bận.
    int puts = 0;
    std::map<std::string, std::string> memory(const std::string& b) override {
        read("memory");
        if (site == "memory-broken") { if (hits < times) { ++hits; throw std::runtime_error("disk I/O error (giả)"); } site.clear(); }
        return real->memory(b);
    }
    bool put_memory(const std::string& b, const c::Lease& l, const std::string& p, const std::string& t) override {
        ++puts;
        if (site == "put-broken") { if (hits < times) { ++hits; throw std::runtime_error("disk full (giả)"); } site.clear(); }
        return at("put_memory", [&] { return real->put_memory(b, l, p, t); });
    }
    I audit_count() override { return real->audit_count(); }
    I audit(const std::string& a, const std::string& s, const std::string& d) override { return real->audit(a, s, d); }
};

struct Track { int logins = 0, done = 0, sent = 0, touched = 0, seen = 0; bool broken = false, reply = false;
               std::map<std::string, std::string> memo; std::vector<std::map<std::string, std::string>> recalled; int ticks = 0; };   // touched: số lần session được chạy (nhịp tim, xung vị trí)

struct Connection final : c::GameConnection {
    c::ConnectionConfig config;
    c::ConnectionHooks hooks;
    c::ConnectionPhase current = c::ConnectionPhase::offline;
    c::ConnectionMetrics stats;
    ktmcore::session::Receiver rx;
    ktmcore::serialization::Schema catalog;
    std::optional<c::SessionEnd> finished;
    int waited = 0;
    Track& track;
    Connection(c::ConnectionConfig cfg, Track& t) : config(std::move(cfg)), track(t) {
        rx.context.active = true;
        rx.world.bind({{1, {I(config.expected_role)}}, {5, {I(21)}}, {12, {I(51)}}, {13, {I(8685)}}, {14, {I(2800)}}});
    }
    c::SessionIdentity identity() const override { return {config.bot_id, config.world_id, config.expected_role, config.lease_epoch, 1}; }
    void set_hooks(c::ConnectionHooks h) override { hooks = std::move(h); }
    c::CoreStateView view() const override { return {identity(), &rx.world, 1, current != c::ConnectionPhase::online}; }
    void poll(std::uint64_t, const OnFrame& on_frame) override {
        ++track.touched;
        if (current == c::ConnectionPhase::offline && ++waited <= 3) return;       // đăng nhập mất vài nhịp
        if (track.reply && !finished) on_frame({1, {}}, {});
        if (finished || current != c::ConnectionPhase::offline) return;
        if (!config.assign_role(config.expected_role)) { end({c::SessionEndCause::bot_fault, "BotStore rejected role assignment", 0}); return; }
        if (!hooks.on_role_loaded(identity())) { end({c::SessionEndCause::bot_fault, "role load rejected", 0}); return; }
        current = c::ConnectionPhase::online;
        hooks.on_online(identity());
    }
    c::ConnectionPhase phase() const override { return current; }
    const c::ConnectionMetrics& metrics() const override { return stats; }
    bool transmit(const ktmcore::serialization::Frame&) override { if (finished) return false; ++track.sent; return true; }
    std::size_t queued_bytes() const override { return 0; }
    bool tick_scene(std::uint64_t, std::uint64_t) override { ++track.touched; return !finished; }
    void end(c::SessionEnd e) override {
        if (finished) return;
        if (e.cause != c::SessionEndCause::operator_stop && e.cause != c::SessionEndCause::lease_lost && !config.owns_lease()) e.cause = config.stop_cause();
        finished = e;
        hooks.on_ended(identity(), e);
        current = c::ConnectionPhase::ended;
    }
    std::optional<c::SessionEnd> ended() const override { return finished; }
    void close() override { end({c::SessionEndCause::operator_stop, "bot dừng", 0}); }
    ktmcore::session::Receiver& receiver() override { return rx; }
    const ktmcore::serialization::Schema& schema() const override { return catalog; }
};

struct Pool final : c::ConnectionPool {
    std::map<std::string, Track>& tracks;
    std::function<bool()> step;                 // mỗi vòng worker; true thì dừng worker
    bool stopped = false, timed_out = false;
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    explicit Pool(std::map<std::string, Track>& t) : tracks(t) {}
    std::unique_ptr<c::GameConnection> open(const c::ConnectionConfig& cfg) override {
        ++tracks[cfg.bot_id].logins;
        return std::make_unique<Connection>(cfg, tracks[cfg.bot_id]);
    }
    std::size_t pending_auth() const override { return 0; }
    void wait(int) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (stopped) return;
        timed_out = std::chrono::steady_clock::now() - begin > std::chrono::seconds(20);
        if (step() || timed_out) { stopped = true; std::raise(SIGTERM); }
    }
};

// Bộ não giả: mở ý định và gửi gói ở một nhịp, đóng confirmed ở nhịp sau. Như module thật: bị từ chối thì báo failed.
struct Worker final : c::Brain {
    Track& track;
    std::optional<c::ProtocolRequest> pending;
    int number = 0, ticks = 0;
    explicit Worker(Track& t) : track(t) {}
    std::map<std::string, std::string> memory() const override { return track.memo; }
    void recall(const std::map<std::string, std::string>& saved, const c::GameIo& io) override {
        CHECK(ticks == 0 && io.view.server_state);             // online rồi, trước nhịp đầu
        track.recalled.push_back(saved);
        track.memo = saved;
    }
    c::TickResult tick(c::GameIo& io) override {
        ++ticks; ++track.ticks;
        if (track.broken) return c::TickResult::failed;
        if (pending) {
            if (!io.finish({*pending, c::RequestPhase::confirmed, true, true}, io.view.session, "server said so", false)) return c::TickResult::failed;
            pending.reset();
            ++track.done;
            return c::TickResult::working;
        }
        c::ProtocolRequest request{io.view.session, "b1.combat.cast", "main-" + std::to_string(io.view.session.lease_epoch) + "-1-" +
                                   std::to_string(++number) + "-hunt-cast", io.now_ms + 60000, true};
        if (!io.start(request, "hp=1")) return c::TickResult::failed;
        pending = request;
        const std::uint8_t body[] = {1};
        return io.send(45009, body) ? c::TickResult::working : c::TickResult::failed;
    }
    // Mở ý định ngay khi nhận gói (track.reply): kho bận thì start ném qua cả đường observe.
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo& io) override {
        if (pending) return;
        c::ProtocolRequest request{io.view.session, "b1.combat.cast", "seen-" + std::to_string(++number), io.now_ms + 60000, true};
        if (!io.start(request, "hp=1")) return;
        pending = request;
        ++track.seen;
    }
    void interrupted(const c::FinishIntent& f) override {
        if (pending) (void)f({*pending, c::RequestPhase::indeterminate, false, false}, pending->session, "session ended", false);
        pending.reset();
    }
    c::CapabilityStatus status() const override { return {false, "journal refused"}; }
    std::string activity() const override { return "main_quest"; }
    bool scene_pulse_allowed() const override { return true; }
    bool role_loaded(const c::GameIo&) override { return true; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return false; }
    void socket_closed(const c::SessionIdentity&, std::uint64_t, const c::FinishIntent& f) override { interrupted(f); }
};

struct Tracer final : c::BotTracer {
    bool enabled() const override { return false; }
    void enable(bool) override {}
    void add(std::string_view, std::string_view) override {}
    void fault(std::string_view) override {}
    void flush() override {}
};
struct Traces final : c::TraceBook {
    Tracer one;
    c::BotTracer& bot(const std::string&) override { return one; }
    void flush_all() override {}
};

std::string temporary() {
    char name[] = "/tmp/ktmbot-busy-XXXXXX";
    if (!mkdtemp(name)) throw std::runtime_error("mkdtemp");
    return std::string(name) + "/bots.sqlite";
}

// b1, b2 đang chạy; b3 đăng ký sẵn, chưa bật.
struct Rig {
    std::string path = temporary();
    std::unique_ptr<LockedStore> store;
    std::map<std::string, Track> tracks;
    Pool pool{tracks};
    Traces traces;
    std::ostringstream log;
    Rig() {
        handles.clear();
        auto real = ktmbot::persistence::open_store(path);
        sqlite3* handle = handles.at(0);
        store = std::make_unique<LockedStore>(std::move(real), handle, path);
        I role = 7;
        for (const char* id : {"b1", "b2", "b3"}) {
            store->register_bot({id, "qa", "default", id, "eco", "offline", "offline", 0});
            if (!store->update_role(id, role++)) throw std::runtime_error("role");
            (void)tracks[id];
        }
        store->desired("b1", "online");
        store->desired("b2", "online");
    }
    int run() {
        ktmbot::worker::WorkerPorts ports{*store, pool,
            [this](const c::BotRecord& b, const std::map<std::string, c::ConfigValue>&) -> std::unique_ptr<c::Brain> {
                return std::make_unique<Worker>(tracks[b.id]);
            }, traces, "wk-busy"};
        auto* out = std::cout.rdbuf(log.rdbuf());
        auto* err = std::cerr.rdbuf(log.rdbuf());
        const int code = ktmbot::worker::run(std::move(ports), "qa");
        std::cout.rdbuf(out); std::cerr.rdbuf(err);
        return code;
    }
    int played(const char* a, const char* b) { return std::min(tracks[a].done, tracks[b].done); }
    std::size_t logged(const std::string& part) const {
        std::size_t n = 0;
        const auto text = log.str();
        for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
        return n;
    }
    // Trước lúc worker thoát: chưa bot nào ra khỏi game hay bị cách ly.
    std::string trouble() const {
        const auto text = log.str();
        for (const char* bad : {"bot-session=logout", "bot-session=login-failed", "worker-fenced=", "brain-failed=", "worker-summary=FAIL"})
            if (const auto at = text.find(bad); at != std::string::npos) return text.substr(at, text.find('\n', at) - at);
        return "";
    }
};

// Khóa `site` trong `times` lần gọi khi b1, b2 đang chơi: không bot nào ra khỏi game, và sau đó cả hai chơi tiếp.
void playing(const std::string& site, int times, const std::function<void(Rig&)>& arrange = {}, const std::function<bool(Rig&)>& settled = {}) {
    scene = "[" + site + "]";
    Rig rig;
    int before = -1;
    std::string trouble;
    rig.pool.step = [&] {
        if (before < 0) {
            if (rig.played("b1", "b2") < 3) return false;
            before = 0;
            rig.store->lock(site, times);
            if (arrange) arrange(rig);
            return false;
        }
        trouble = rig.trouble();
        if (!trouble.empty()) return true;
        if (rig.store->hits < times) return false;
        if (!before) before = rig.played("b1", "b2");
        return rig.played("b1", "b2") > before + 20 && (!settled || settled(rig));
    };
    const int code = rig.run();
    if (trouble.empty()) trouble = code ? rig.trouble() : "";
    CHECK(rig.store->hits > 0);
    CHECK(code == 0);
    CHECK(trouble.empty());
    if (!trouble.empty()) std::cerr << "  " << trouble << "\n";
    if (const auto text = rig.log.str(); text.find("worker-summary=FAIL") != std::string::npos)
        std::cerr << "  " << text.substr(text.find("worker-summary=FAIL"));
    CHECK(!rig.pool.timed_out);
    CHECK(rig.tracks["b1"].logins == 1 && rig.tracks["b2"].logins == 1);
    // Ở đây kho chỉ bận đúng trong từng lời gọi bị khóa, nên mỗi lần có thể là một đợt; mỗi đợt một dòng đầu, một dòng cuối.
    const auto waits = rig.logged("store-busy=WAIT where=");
    CHECK(waits >= 1 && waits <= std::size_t(times) && rig.logged("store-busy=OK waited-ms=") == waits);
}

// Một tiến trình khác giữ khóa ghi liền 6 giây, dài hơn hạn lease: hết hạn thì chưa biết còn quyền nên không gửi gói nào và
// không chạy session (nhịp tim, xung vị trí); hết bận thì chơi tiếp đúng phiên cũ.
void long_busy() {
    scene = "[bận 6 giây]";
    using clock = std::chrono::steady_clock;
    Rig rig;
    clock::time_point locked{};
    int stage = 0, sent = 0, touched = 0, before = 0;
    const auto sum = [&](int Track::*f) { return rig.tracks["b1"].*f + rig.tracks["b2"].*f; };
    std::string trouble;
    rig.pool.step = [&] {
        trouble = rig.trouble();
        if (!trouble.empty()) return true;
        const auto held = clock::now() - locked;
        if (stage == 0 && rig.played("b1", "b2") >= 3) { rig.store->other.exec("BEGIN IMMEDIATE"); locked = clock::now(); stage = 1; }
        else if (stage == 1 && held > std::chrono::milliseconds(kTtl + 300)) { sent = sum(&Track::sent); touched = sum(&Track::touched); stage = 2; }
        else if (stage == 2 && held > std::chrono::seconds(6)) {
            CHECK(sum(&Track::sent) == sent && sum(&Track::touched) == touched);
            CHECK(rig.logged("store-busy=WAIT where=") == 1 && rig.logged("store-busy=OK") == 0);
            rig.store->other.exec("ROLLBACK");
            before = rig.played("b1", "b2");
            stage = 3;
        }
        return stage == 3 && rig.played("b1", "b2") > before + 20;
    };
    CHECK(rig.run() == 0);
    if (!trouble.empty()) std::cerr << "  " << trouble << "\n";
    CHECK(trouble.empty() && !rig.pool.timed_out && stage == 3);
    CHECK(rig.tracks["b1"].logins == 1 && rig.tracks["b2"].logins == 1);
    CHECK(rig.logged("store-busy=WAIT where=") == 1 && rig.logged("store-busy=OK waited-ms=") == 1);      // một đợt, hai bot
    CHECK(rig.logged("lease-kept=b1 ") == 1 && rig.logged("lease-kept=b2 ") == 1);
}

// Như trên, nhưng vừa hết bận thì worker khác nhận b1: worker cũ thoát b1 với lease_lost, không gửi thêm gói nào; b2 chơi tiếp.
void taken_over() {
    scene = "[worker khác nhận bot]";
    using clock = std::chrono::steady_clock;
    Rig rig;
    auto rival = ktmbot::persistence::open_store(rig.path);
    c::Lease theirs;
    clock::time_point locked{};
    int stage = 0, sent = 0, before = 0;
    rig.pool.step = [&] {
        if (stage == 0 && rig.played("b1", "b2") >= 3) { rig.store->other.exec("BEGIN IMMEDIATE"); locked = clock::now(); stage = 1; }
        else if (stage == 1 && clock::now() - locked > std::chrono::milliseconds(kTtl + 300)) {
            sent = rig.tracks["b1"].sent;
            rig.store->other.exec("ROLLBACK");
            theirs = rival->acquire("b1", "wk-rival", 60000, 100);
            before = rig.tracks["b2"].done;
            stage = 2;
        }
        return stage == 2 && rig.tracks["b2"].done > before + 100;
    };
    CHECK(rig.run() == 0);
    CHECK(theirs.granted && !rig.pool.timed_out && rig.tracks["b1"].sent == sent);
    CHECK(rig.tracks["b1"].logins == 1 && rig.tracks["b2"].logins == 1);
    CHECK(rig.logged("bot-session=logout bot=b1 role=7 cause=lease_lost") == 1 && rig.logged("bot-session=logout bot=b2 role=8 cause=operator_stop") == 1);
    CHECK(rival->holds("b1", theirs) && rival->bot("b1")->status == "online");      // worker cũ không trả lease, không ghi đè trạng thái
}

// Bộ não hỏng đúng lúc kho bận: bot đó đứng cách ly trong game, trạng thái và dòng audit vào kho khi hết bận.
void quarantine_busy() {
    scene = "[cách ly lúc bận]";
    Rig rig;
    int stage = 0, before = 0;
    rig.pool.step = [&] {
        if (stage == 0 && rig.played("b1", "b2") >= 3) { rig.store->lock("mark_status quarantined", 2); rig.tracks["b1"].broken = true; stage = 1; }
        else if (stage == 1 && rig.store->hits == 2 && rig.store->site.empty()) { before = rig.tracks["b2"].done; stage = 2; }
        return stage == 2 && rig.tracks["b2"].done > before + 20;
    };
    std::string status;
    std::size_t audits = 0;
    const auto inner = rig.pool.step;
    rig.pool.step = [&] {
        if (!inner()) return false;
        status = rig.store->bot("b1")->status;
        audits = rig.store->real->audits("quarantined", "b1", 10).size();
        CHECK(rig.logged("bot-session=logout") == 0 && rig.logged("worker-fenced=") == 0);
        return true;
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out);
    CHECK(status == "quarantined" && audits == 1 && rig.tracks["b1"].logins == 1);
}

// Dừng b3 lúc kho bận rồi bật lại ngay: chỉ nhận lại b3 sau khi lần dừng trước đã trả lease và ghi offline.
void restarted_while_closing() {
    scene = "[bật lại khi chưa dừng xong]";
    Rig rig;
    int stage = 0, early = 0;
    rig.store->desired("b3", "online");
    rig.pool.step = [&] {
        if (stage == 0) {
            if (rig.tracks["b3"].done < 3) return false;
            rig.store->lock("release", 15);
            rig.store->on_hit = [&] { if (rig.store->hits == 1) rig.store->desired("b3", "online"); if (rig.tracks["b3"].logins > 1) ++early; };
            rig.store->desired("b3", "offline");
            stage = 1;
        }
        return rig.tracks["b3"].logins == 2 && rig.store->hits == 15 && rig.store->bot("b3")->status == "online" && rig.played("b1", "b2") > 100;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out && early == 0 && rig.tracks["b3"].logins == 2 && rig.tracks["b1"].logins == 1);
}

// Kết quả giữ lại vì kho bận mà sau đó kho từ chối: bộ não đã được báo là lưu xong nên bot phải đứng cách ly, không chơi tiếp.
void refused_after_busy() {
    scene = "[kho từ chối sau khi bận]";
    Rig rig;
    int before = -1;
    rig.pool.step = [&] {
        if (before < 0 && rig.played("b1", "b2") >= 3) {
            rig.store->lock("finish", 1);
            rig.store->on_pass = [&] { rig.store->other.exec("UPDATE intents SET status='released' WHERE status='pending'"); };
            before = rig.played("b1", "b2");
        }
        return rig.logged("brain-failed=") > 0;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out && rig.logged("reason=kho từ chối kết quả thao tác") >= 1);     // b2 có thể cùng nhịp
}

// Worker thoát lúc kho bận: bận ngắn thì vẫn ghi xong offline và trả lease; bận mãi thì thoát trong hạn, lease tự hết hạn.
void exit_busy() {
    for (const int hold_ms : {500, 60000}) {
        scene = "[thoát lúc bận " + std::to_string(hold_ms) + " ms]";
        Rig rig;
        std::thread holder;
        std::atomic<bool> done{false};
        rig.pool.step = [&] {
            if (rig.played("b1", "b2") < 3) return false;
            rig.store->other.exec("BEGIN IMMEDIATE");
            holder = std::thread([&] {
                for (int ms = 0; ms < hold_ms && !done; ms += 10) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                rig.store->other.exec("ROLLBACK");
            });
            return true;
        };
        const auto begin = std::chrono::steady_clock::now();
        CHECK(rig.run() == 0);
        const auto took = std::chrono::steady_clock::now() - begin;
        done = true;
        holder.join();
        const bool brief = hold_ms == 500;
        CHECK(took < std::chrono::seconds(6) && rig.logged("worker-exit=INCOMPLETE") == (brief ? 0u : 2u));
        CHECK((rig.store->real->bot("b1")->status == "offline") == brief);
        if (!brief) std::this_thread::sleep_for(std::chrono::milliseconds(kTtl));
        CHECK(rig.store->real->acquire("b1", "wk-next", kTtl, 100).granted);
        for (const auto& [id, state] : rig.store->real->unresolved_intents("b1")) CHECK(!brief || state == "indeterminate");
    }
}

// Trí nhớ qua lần khởi động lại (KiemTheMobile#363, src/worker/AGENTS.md mục cùng tên).
using Parts = std::map<std::string, std::string>;
// Để lại trong kho trí nhớ của lần chạy trước.
void seed(Rig& rig, const std::string& bot, const std::string& part, const std::string& text) {
    const auto lease = rig.store->real->acquire(bot, "wk-old", 60000, 100);
    CHECK(rig.store->real->put_memory(bot, lease, part, text));
    rig.store->real->release(bot, lease);
}
// Đọc một lần trước nhịp đầu; ghi trong khoảng một giây khi đổi; không đổi thì không ghi; lúc dừng ghi lần cuối.
void remembering() {
    scene = "[trí nhớ]";
    Rig rig;
    seed(rig, "b1", "pirate", "1 cũ");
    int stage = 0, puts = 0, before = 0;
    std::chrono::steady_clock::time_point changed{};
    rig.pool.step = [&] {
        auto& memo = rig.tracks["b1"].memo;
        if (stage == 0 && rig.played("b1", "b2") >= 3) { CHECK(rig.store->puts == 0); memo["pirate"] = "2 mới"; memo["main_quest"] = "1"; changed = std::chrono::steady_clock::now(); stage = 1; }
        else if (stage == 1 && rig.store->real->memory("b1") == Parts{{"main_quest", "1"}, {"pirate", "2 mới"}}) {
            CHECK(std::chrono::steady_clock::now() - changed < std::chrono::milliseconds(2500));
            puts = rig.store->puts; changed = std::chrono::steady_clock::now(); stage = 2;
        } else if (stage == 2 && std::chrono::steady_clock::now() - changed > std::chrono::milliseconds(2500)) {
            CHECK(rig.store->puts == puts && puts == 2);             // hai phần đổi, hai lần ghi
            before = rig.played("b1", "b2"); memo.erase("main_quest"); stage = 3;
        } else if (stage == 3 && rig.played("b1", "b2") > before + 5 && !rig.store->real->memory("b1").contains("main_quest")) {
            memo["pirate"] = "3 lúc dừng"; return true;
        }
        return false;
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out && stage == 3);
    CHECK((rig.tracks["b1"].recalled == std::vector<Parts>{{{"pirate", "1 cũ"}}}));
    CHECK(rig.tracks["b2"].recalled == std::vector<Parts>{Parts{}});      // chưa nhớ gì: vẫn gọi, rỗng
    CHECK((rig.store->real->memory("b1") == Parts{{"pirate", "3 lúc dừng"}}));
    CHECK(rig.store->real->memory("b2").empty());
}
// Chưa đọc được thì chưa chơi, và không bao giờ ghi đè bản cũ. Đọc được rồi thì chơi như thường.
void memory_unreadable(const std::string& site) {
    scene = "[trí nhớ, " + site + "]";
    Rig rig;
    seed(rig, "b1", "pirate", "1 cũ");
    seed(rig, "b2", "pirate", "1 cũ");
    rig.store->lock(site, 30);
    rig.pool.step = [&] {
        if (rig.store->hits < 30) CHECK(rig.tracks["b1"].ticks == 0 && rig.tracks["b2"].ticks == 0 && rig.store->puts == 0);
        return rig.played("b1", "b2") >= 5;
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out && rig.store->hits == 30);
    for (const char* id : {"b1", "b2"}) {
        CHECK((rig.tracks[id].recalled == std::vector<Parts>{{{"pirate", "1 cũ"}}} && rig.tracks[id].logins == 1));
        CHECK((rig.store->real->memory(id) == Parts{{"pirate", "1 cũ"}}));
        CHECK(rig.logged("brain-memory=FAIL bot=" + std::string(id) + " ") == (site == "memory" ? 0u : 1u));   // bận: chỉ có dòng store-busy
    }
}
// Ghi không được: bot vẫn chơi, ghi lại sau, mỗi đợt một dòng nhật ký.
void memory_unwritable(const std::string& site) {
    scene = "[trí nhớ, " + site + "]";
    Rig rig;
    int stage = 0, before = 0;
    rig.pool.step = [&] {
        if (stage == 0 && rig.played("b1", "b2") >= 3) { rig.store->lock(site, 2); rig.tracks["b1"].memo["pirate"] = "1"; before = rig.played("b1", "b2"); stage = 1; }
        return stage == 1 && rig.store->hits == 2 && rig.store->real->memory("b1") == Parts{{"pirate", "1"}} && rig.played("b1", "b2") > before + 20;
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out && rig.tracks["b1"].logins == 1 && rig.logged("bot-session=login-failed") == 0);
    CHECK(rig.logged("brain-memory=FAIL bot=b1 ") == (site == "put_memory" ? 0u : 1u));
}
// Tắt bot rồi bật lại: phiên sau nhận đúng bản lúc dừng. Kho bận đúng lúc dừng thì không chờ, phiên sau nhận bản trước đó.
void memory_across_restart(bool locked) {
    scene = std::string("[trí nhớ, tắt rồi bật") + (locked ? ", kho bận]" : "]");
    Rig rig;
    int stage = 0;
    rig.store->desired("b3", "online");
    rig.pool.step = [&] {
        auto& b3 = rig.tracks["b3"];
        if (stage == 0 && b3.ticks > 3) { b3.memo["pirate"] = "1"; stage = 1; }
        else if (stage == 1 && rig.store->real->memory("b3") == Parts{{"pirate", "1"}}) {
            b3.memo["pirate"] = "2 lúc dừng";
            if (locked) rig.store->lock("put_memory", 1);
            rig.store->desired("b3", "offline");
            stage = 2;
        } else if (stage == 2 && rig.store->bot("b3")->status == "offline") { rig.store->desired("b3", "online"); stage = 3; }
        return stage == 3 && b3.recalled.size() == 2;
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out && rig.tracks["b3"].logins == 2);
    // Lần so mỗi giây có thể rơi đúng vào giữa hai việc trên và gặp khóa trước: khi đó lần dừng ghi được.
    const auto& got = rig.tracks["b3"].recalled.back();
    CHECK((got == Parts{{"pirate", "2 lúc dừng"}} || (locked && got == Parts{{"pirate", "1"}})));
    CHECK(!locked || rig.store->hits == 1);
}
// Bộ não đã bị cách ly thì không còn nhịp nào, nhưng điều nó vừa nhớ vẫn vào kho trong khoảng một giây, không đợi tới lúc dừng.
void memory_without_ticks() {
    scene = "[trí nhớ, cách ly]";
    Rig rig;
    int stage = 0;
    std::chrono::steady_clock::time_point changed{};
    rig.pool.step = [&] {
        auto& b1 = rig.tracks["b1"];
        if (stage == 0 && rig.played("b1", "b2") >= 3) { b1.broken = true; stage = 1; }
        else if (stage == 1 && rig.store->bot("b1")->status == "quarantined") { b1.memo["pirate"] = "1"; changed = std::chrono::steady_clock::now(); stage = 2; }
        return stage == 2 && (!rig.store->real->memory("b1").empty() || std::chrono::steady_clock::now() - changed > std::chrono::seconds(5));
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out);
    CHECK(stage == 2 && std::chrono::steady_clock::now() - changed < std::chrono::seconds(4));
}
// Worker khác đã nhận bot: worker cũ không ghi đè trí nhớ của worker mới, kể cả lúc dừng.
void memory_fenced() {
    scene = "[trí nhớ, mất lease]";
    Rig rig;
    auto rival = ktmbot::persistence::open_store(rig.path);
    c::Lease theirs;
    rig.pool.step = [&] {
        if (!theirs.granted && rig.tracks["b1"].ticks > 3 && rig.played("b1", "b2") >= 3) {
            rig.store->other.exec("UPDATE leases SET expires=1 WHERE bot_id='b1'");
            theirs = rival->acquire("b1", "wk-rival", 60000, 100);
            CHECK(rival->put_memory("b1", theirs, "pirate", "của worker mới"));
            rig.tracks["b1"].memo["pirate"] = "của worker cũ";
        }
        return theirs.granted && rig.logged("bot-session=logout bot=b1") > 0;
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out && theirs.granted);
    CHECK((rival->memory("b1") == Parts{{"pirate", "của worker mới"}}));
}

// Luật báo lỗi của Store: bận thì StoreBusy và chưa ghi gì; đọc lỗi thì ném lỗi khác, không trả kết quả thiếu.
void store_rules() {
    scene = "[Store]";
    const auto path = temporary();
    handles.clear();
    auto store = ktmbot::persistence::open_store(path);
    sqlite3* handle = handles.at(0);
    Raw other(path);
    store->register_bot({"b1", "qa", "default", "b1", "eco", "offline", "offline", 0});
    CHECK(store->update_role("b1", 7));
    store->desired("b1", "online");
    const auto lease = store->acquire("b1", "wk-a", 60000, 100);
    const c::SessionIdentity id{"b1", "qa", 7, std::uint64_t(lease.epoch), 1};
    const c::ProtocolRequest request{id, "b1.combat.cast", "x-1", 1, true}, next{id, "b1.combat.cast", "x-2", 1, true};
    CHECK(store->start_gameplay_intent(request, lease, "hp=1"));
    const auto audits = store->audit_count();
    const std::vector<std::pair<const char*, std::function<void()>>> writes{
        {"register_bot", [&] { store->register_bot({"b2", "qa", "default", "b2", "eco", "offline", "offline", 0}); }},
        {"desired", [&] { store->desired("b1", "offline"); }},
        {"update_role", [&] { (void)store->update_role("b1", 7); }},
        {"mark_status", [&] { store->mark_status("b1", "quarantined"); }},
        {"acquire", [&] { (void)store->acquire("b1", "wk-a", 60000, 100); }},
        {"renew", [&] { (void)store->renew("b1", lease, 60000); }},
        {"release", [&] { store->release("b1", lease); }},
        {"config_set", [&] { store->config_set("bot", "b1", "trace", "enabled", "operator", false); }},
        {"config_unset", [&] { store->config_unset("bot", "b1", "trace", "operator"); }},
        {"start_gameplay_intent", [&] { (void)store->start_gameplay_intent(next, lease, "hp=1"); }},
        {"finish_gameplay_intent", [&] { (void)store->finish_gameplay_intent({request, c::RequestPhase::confirmed, true, true}, id, lease, "ok", false); }},
        {"release_intent", [&] { (void)store->release_intent({"b1", "x-1", "qa", "note"}); }},
        {"audit", [&] { (void)store->audit("test", "b1", "x"); }},
        {"put_running_behavior", [&] { store->put_running_behavior({"b1", "wk-a", "sha", "{}", 1, 1, true, "[]"}); }},
        {"clear_running_behavior", [&] { store->clear_running_behavior("b1", "wk-a"); }}};
    other.exec("BEGIN IMMEDIATE");
    for (const auto& [name, call] : writes) {
        std::string got = "không ném";
        try { call(); } catch (const c::StoreBusy&) { got = "StoreBusy"; } catch (const std::exception& e) { got = e.what(); }
        if (got != "StoreBusy") { ++failures; std::cerr << "FAIL [Store] " << name << " khi kho bận: " << got << "\n"; }
    }
    CHECK(store->holds("b1", lease));                    // khóa ghi không chặn đọc
    other.exec("ROLLBACK");
    CHECK(store->audit_count() == audits && store->bot("b1")->status != "quarantined" && store->bot("b1")->desired == "online");
    CHECK(!store->bot("b2") && store->unresolved_intents("b1").size() == 1);
    CHECK(store->finish_gameplay_intent({request, c::RequestPhase::confirmed, true, true}, id, lease, "ok", false));   // gọi lại được
    CHECK(store->start_gameplay_intent(next, lease, "hp=1"));
    store->config_set("bot", "b1", "trace", "enabled", "operator", false);
    store->put_running_behavior({"b1", "wk-a", "sha", "{}", 1, 1, true, "[]"});

    // Ngắt từng lần đọc ở từng lệnh: hoặc ném lỗi khác StoreBusy, hoặc trả đúng kết quả đầy đủ.
    const auto record = *store->bot("b1");
    const std::vector<std::pair<const char*, std::function<bool()>>> reads{
        {"bot", [&] { return store->bot("b1").has_value(); }},
        {"bots", [&] { return store->bots("qa").size() == 1; }},
        {"holds", [&] { return store->holds("b1", lease); }},
        {"effective", [&] { const auto all = store->effective(record); const auto it = all.find("trace"); return it != all.end() && it->second.value == "enabled"; }},
        {"unresolved_intents", [&] { return store->unresolved_intents("b1").size() == 1; }},
        {"open_intents", [&] { return store->open_intents("b1").size() == 1; }},
        {"audits", [&] { return store->audits("acquire", "b1", 10).size() == 1; }},
        {"audit_row", [&] { return store->audit_row(1).has_value(); }},
        {"settings", [&] { return store->settings().size() == 1; }},
        {"running_behavior", [&] { return store->running_behavior("b1").has_value(); }}};
    for (const auto& [name, read] : reads) {
        CHECK(read());
        int silent = 0, busy = 0;
        for (int k = 1; k < 5000; ++k) {
            int left = k;
            sqlite3_progress_handler(handle, 1, countdown, &left);
            bool ok = true;
            try { ok = read(); } catch (const c::StoreBusy&) { ++busy; } catch (const std::exception&) {}
            sqlite3_progress_handler(handle, 0, nullptr, nullptr);
            if (!ok) ++silent;
            if (left > 0) break;
        }
        if (silent || busy) { ++failures; std::cerr << "FAIL [Store] " << name << " đọc lỗi: nuốt lỗi " << silent << " lần, báo nhầm bận " << busy << " lần\n"; }
    }
    // Đọc lỗi lúc mở ý định không được thành "bị từ chối" (bộ não sẽ coi là hỏng).
    CHECK(store->finish_gameplay_intent({next, c::RequestPhase::confirmed, true, true}, id, lease, "ok", false));
    int refused = 0;
    bool started = false;
    for (int k = 1; k < 5000 && !started; ++k) {
        int left = k;
        sqlite3_progress_handler(handle, 1, countdown, &left);
        bool threw = false;
        try { started = store->start_gameplay_intent({id, "b1.combat.cast", "x-3", 1, true}, lease, "hp=1"); if (!started) ++refused; }
        catch (const std::exception&) { threw = true; }
        sqlite3_progress_handler(handle, 0, nullptr, nullptr);
        // Ngắt ngay sau khi COMMIT đã ghi thì ý định đã có trong kho dù lời gọi ném lỗi: mở lại sẽ bị từ chối là đúng.
        if (threw) started = store->unresolved_intents("b1").size() == 1;
    }
    CHECK(started && refused == 0);
}
} // namespace

int main() {
    setenv("KTM_BOT_PASSWORD", "not-a-secret", 1);
    setenv("KTM_BOT_LEASE_TTL_MS", std::to_string(kTtl).c_str(), 1);
    sqlite3_auto_extension(reinterpret_cast<void (*)()>(remember));
    store_rules();
    playing("renew", 3);
    playing("mark_status online", 3);
    playing("start", 1);
    playing("finish", 1);
    const auto start_b3 = [](Rig& r) { r.store->desired("b3", "online"); };
    const auto b3_plays = [](Rig& r) { return r.tracks["b3"].done > 3 && r.tracks["b3"].logins == 1; };
    playing("acquire", 2, start_b3, b3_plays);
    // Ghi lại "starting" khi đang đăng nhập, không đợi tới lúc online.
    playing("mark_status starting", 1, start_b3, [&](Rig& r) { return b3_plays(r) && r.store->site.empty(); });
    playing("update_role", 1, start_b3, b3_plays);
    for (const char* read : {"bots", "bot", "effective", "holds"}) playing(read, 3);
    playing("start", 3, [](Rig& r) { r.tracks["b1"].reply = true; }, [](Rig& r) { return r.tracks["b1"].seen > 3; });
    long_busy();
    taken_over();
    restarted_while_closing();
    refused_after_busy();
    quarantine_busy();
    exit_busy();
    remembering();
    memory_unreadable("memory");
    memory_unreadable("memory-broken");
    memory_unwritable("put_memory");
    memory_unwritable("put-broken");
    memory_across_restart(false);
    memory_across_restart(true);
    memory_without_ticks();
    memory_fenced();
    // Máy đứng quá hạn lease rồi kho bận đúng lúc gia hạn lại: chưa xác nhận được quyền thì không gửi thao tác mới.
    int sent_at_lock = -1, sent_at_pass = -1;
    playing("renew", 3, [&](Rig& r) {
        std::this_thread::sleep_for(std::chrono::milliseconds(kTtl * 2));
        r.store->on_hit = [&] { if (sent_at_lock < 0) sent_at_lock = r.tracks["b1"].sent + r.tracks["b2"].sent; };
        r.store->on_pass = [&] { sent_at_pass = r.tracks["b1"].sent + r.tracks["b2"].sent; };
    });
    scene = "[quá hạn rồi bận]";
    CHECK(sent_at_lock >= 0 && sent_at_pass == sent_at_lock);
    // Dừng b3 đúng lúc kho bận: b3 vẫn được trả lease và ghi offline, b1 và b2 không bị ảnh hưởng.
    for (const char* site : {"release", "mark_status offline"}) {
        scene = std::string("[dừng bot, ") + site + "]";
        Rig rig;
        int stage = 0, before = 0;
        rig.store->desired("b3", "online");
        rig.pool.step = [&] {
            if (stage == 0) {
                if (rig.tracks["b3"].done < 3) return false;
                rig.store->lock(site, 1);
                rig.store->desired("b3", "offline");
                stage = 1;
                return false;
            }
            if (rig.store->hits == 0) return false;
            if (stage == 1) { before = rig.played("b1", "b2"); stage = 2; }
            return rig.played("b1", "b2") > before + 20 && rig.store->bot("b3")->status == "offline";
        };
        const int code = rig.run();
        CHECK(code == 0);
        CHECK(!rig.pool.timed_out);
        CHECK(rig.tracks["b1"].logins == 1 && rig.tracks["b2"].logins == 1 && rig.tracks["b3"].logins == 1);
        CHECK(rig.store->acquire("b3", "wk-next", kTtl, 100).granted);
    }
    // Đọc kho lỗi (không phải bận) không được hiểu là "không bot nào được bật": worker dừng và nói rõ lý do.
    {
        scene = "[đọc lỗi giữa chừng]";
        Rig rig;
        int turns = 0;
        rig.pool.step = [&] {
            if (rig.store->hits == 0 && rig.store->site.empty() && rig.played("b1", "b2") >= 3) rig.store->lock("read-error", 1);
            return rig.store->hits > 0 && ++turns > 100;
        };
        CHECK(rig.run() == 1);
        CHECK(!rig.pool.timed_out);
        CHECK(rig.logged("worker-summary=FAIL reason=") == 1);
        CHECK(rig.logged("bot-stopped=") == 0);
        CHECK(rig.tracks["b1"].logins == 1 && rig.tracks["b2"].logins == 1);
    }
    // Lỗi không phải tạm thời: worker dừng và nói rõ lý do.
    {
        scene = "[sai schema]";
        Rig rig;
        bool broken = false;
        rig.pool.step = [&] {
            if (!broken && rig.played("b1", "b2") >= 3) { broken = true; rig.store->other.exec("ALTER TABLE leases RENAME TO leases_gone"); }
            return false;
        };
        CHECK(rig.run() == 1);
        CHECK(!rig.pool.timed_out);
        CHECK(rig.logged("worker-summary=FAIL reason=") == 1 && rig.logged("no such table: leases") == 1);
    }
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "store-busy PASS\n";
    return 0;
}
