// Tiêu chí xong của contract giữ lease khi worker bị đứng (KiemTheMobile#261; src/worker/AGENTS.md mục cùng tên):
// Store SQLite và vòng worker thật, kết nối và bộ não giả. "Đứng" là luồng worker ngủ lâu hơn hạn lease.
#include "../src/persistence/contract/persistence.hpp"
#include "../src/worker/contract/worker.hpp"
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace c = ktmbot::contracts;
using I = std::int64_t;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)
constexpr int kTtl = 1000;                      // hạn lease nhỏ nhất worker nhận
void stall() { std::this_thread::sleep_for(std::chrono::milliseconds(kTtl * 2)); }   // như 10 s với hạn 5 s

std::string temporary() {
    char name[] = "/tmp/ktmbot-lease-XXXXXX";
    if (!mkdtemp(name)) throw std::runtime_error("mkdtemp");
    return std::string(name) + "/bots.sqlite";
}
void add_bot(c::Store& store, const std::string& id, I role) {
    store.register_bot({id, "qa", "default", id, "eco", "offline", "offline", 0});
    if (!store.update_role(id, role)) throw std::runtime_error("role");
    store.desired(id, "online");
}

// Chỗ worker bị đứng trong một vòng.
enum class At { wait, poll, before_start, before_send, before_finish, brain_fails, judging };

struct Track {
    int logins = 0;
    std::vector<int> sent;                      // gói thật sự ra khỏi kết nối
    int done = 0;                               // việc bộ não làm xong (ý định đóng confirmed)
    int refused = 0;                            // Store hoặc worker từ chối mở, gửi, đóng
    bool drop = false;                          // server đã đóng kết nối, session thấy ở lần poll kế
    bool stall = false;                         // đứng một lần ở chỗ `at`
    At at = At::wait;
    std::function<void()> during;               // chạy trong lúc đứng
    bool fail = false;                          // bộ não báo failed ở nhịp kế
    void hit(At here) {
        if (!stall || at != here) return;
        stall = false;
        ::stall();
        if (during) during();
    }
};

struct Connection final : c::GameConnection {
    c::ConnectionConfig config;
    c::ConnectionHooks hooks;
    c::ConnectionPhase current = c::ConnectionPhase::offline;
    c::ConnectionMetrics stats;
    ktmcore::session::Receiver rx;
    ktmcore::serialization::Schema catalog;
    std::optional<c::SessionEnd> finished;
    Track& track;
    Connection(c::ConnectionConfig cfg, Track& t) : config(std::move(cfg)), track(t) {
        rx.context.active = true;
        rx.world.bind({{1, {I(config.expected_role)}}, {5, {I(21)}}, {12, {I(51)}}, {13, {I(8685)}}, {14, {I(2800)}}});
    }
    c::SessionIdentity identity() const override {
        return {config.bot_id, config.world_id, config.expected_role, config.lease_epoch, 1};
    }
    void set_hooks(c::ConnectionHooks h) override { hooks = std::move(h); }
    c::CoreStateView view() const override { return {identity(), &rx.world, 1, current != c::ConnectionPhase::online}; }
    void poll(std::uint64_t, const OnFrame&) override {
        if (finished) return;
        track.hit(At::poll);
        if (current == c::ConnectionPhase::offline) {
            if (hooks.on_role_loaded && !hooks.on_role_loaded(identity())) {
                end({c::SessionEndCause::bot_fault, "role load rejected", 0});
                return;
            }
            current = c::ConnectionPhase::online;
            if (hooks.on_online) hooks.on_online(identity());
        } else if (track.drop && config.owns_lease()) {
            track.drop = false;
            end({c::SessionEndCause::server_closed, "tcp server EOF", 0});
        }
    }
    c::ConnectionPhase phase() const override { return current; }
    const c::ConnectionMetrics& metrics() const override { return stats; }
    bool transmit(const ktmcore::serialization::Frame& f) override {
        if (finished) return false;
        track.sent.push_back(f.command);
        return true;
    }
    std::size_t queued_bytes() const override { return 0; }
    bool tick_scene(std::uint64_t, std::uint64_t) override { return !finished; }
    // Như contract: không còn quyền thì nguyên nhân lấy từ stop_cause.
    void end(c::SessionEnd e) override {
        if (finished) return;
        if (e.cause != c::SessionEndCause::operator_stop && e.cause != c::SessionEndCause::lease_lost && !config.owns_lease())
            e.cause = config.stop_cause ? config.stop_cause() : c::SessionEndCause::operator_stop;
        finished = e;
        if (hooks.on_ended) hooks.on_ended(identity(), e);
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
        auto& t = tracks[cfg.bot_id];
        ++t.logins;
        return std::make_unique<Connection>(cfg, t);
    }
    std::size_t pending_auth() const override { return 0; }
    void wait(int) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        for (auto& [id, t] : tracks) t.hit(At::wait);
        if (stopped) return;
        timed_out = std::chrono::steady_clock::now() - begin > std::chrono::seconds(20);
        if (step() || timed_out) { stopped = true; std::raise(SIGTERM); }
    }
};

// Bộ não giả: mở ý định và gửi gói ở một nhịp, đóng confirmed ở nhịp sau, rồi làm việc kế.
struct Worker final : c::Brain {
    Track& track;
    std::optional<c::ProtocolRequest> pending;
    int number = 0;
    explicit Worker(Track& t) : track(t) {}
    c::TickResult tick(c::GameIo& io) override {
        if (track.fail) { track.hit(At::brain_fails); return c::TickResult::failed; }
        if (pending) {
            track.hit(At::before_finish);
            if (io.finish({*pending, c::RequestPhase::confirmed, true, true}, io.view.session, "server said so", false)) ++track.done;
            else ++track.refused;
            pending.reset();
            return c::TickResult::working;
        }
        c::ProtocolRequest request{io.view.session, "b1.combat.cast", "main-" + std::to_string(io.view.session.lease_epoch) + "-1-" +
                                   std::to_string(++number) + "-hunt-cast", io.now_ms + 60000, true};
        track.hit(At::before_start);
        if (!io.start(request, "hp=1")) { ++track.refused; return c::TickResult::working; }
        track.hit(At::before_send);
        const std::uint8_t body[] = {1};
        if (!io.send(45009, body)) ++track.refused;
        pending = request;
        return c::TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent& f) override {
        if (pending) (void)f({*pending, c::RequestPhase::indeterminate, false, false}, pending->session, "session ended", false);
        pending.reset();
    }
    c::CapabilityStatus status() const override { return {false, track.fail ? "brain lost its lease" : ""}; }
    c::IntentVerdict judge_intent(const c::OpenIntent&, const c::GameIo&) const override {
        track.hit(At::judging);
        return {c::RequestPhase::indeterminate, "reason=no-proof"};
    }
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

struct Rig {
    std::string path = temporary();
    std::unique_ptr<c::Store> store = ktmbot::persistence::open_store(path);
    std::map<std::string, Track> tracks;
    Pool pool{tracks};
    Traces traces;
    std::ostringstream log;
    Rig() { add_bot(*store, "b1", 7); add_bot(*store, "b2", 8); (void)tracks["b1"]; (void)tracks["b2"]; }
    int run() {
        ktmbot::worker::WorkerPorts ports{*store, pool,
            [this](const c::BotRecord& b, const std::map<std::string, c::ConfigValue>&) -> std::unique_ptr<c::Brain> {
                return std::make_unique<Worker>(tracks[b.id]);
            }, traces, "wk-stall"};
        auto* out = std::cout.rdbuf(log.rdbuf());
        auto* err = std::cerr.rdbuf(log.rdbuf());
        const int code = ktmbot::worker::run(std::move(ports), "qa");
        std::cout.rdbuf(out); std::cerr.rdbuf(err);
        return code;
    }
    std::size_t logged(const std::string& part) const {
        std::size_t n = 0;
        const auto text = log.str();
        for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
        return n;
    }
};

// Luật của Store: quyền gắn với (worker, epoch), không gắn với hạn.
void store_rules() {
    const auto path = temporary();
    auto a = ktmbot::persistence::open_store(path);
    auto b = ktmbot::persistence::open_store(path);      // tiến trình khác, cùng file
    add_bot(*a, "b1", 7);
    const auto mine = a->acquire("b1", "wk-a", kTtl, 100);
    CHECK(mine.granted && a->holds("b1", mine));
    stall();
    CHECK(!a->holds("b1", mine));                        // quá hạn: chưa được làm gì
    const c::SessionIdentity id{"b1", "qa", 7, std::uint64_t(mine.epoch), 1};
    CHECK(!a->start_gameplay_intent({id, "b1.combat.cast", "x-1", 1, true}, mine, "hp=1"));
    CHECK(a->renew("b1", mine, kTtl) && a->holds("b1", mine));   // chưa ai nhận: giữ lại đúng epoch cũ
    CHECK(a->start_gameplay_intent({id, "b1.combat.cast", "x-1", 1, true}, mine, "hp=1"));
    CHECK(!b->acquire("b1", "wk-b", kTtl, 100).granted);         // đang được giữ: worker khác không nhận được
    stall();
    const auto theirs = b->acquire("b1", "wk-b", kTtl, 100);
    CHECK(theirs.granted && theirs.epoch > mine.epoch);
    CHECK(!a->renew("b1", mine, kTtl) && !a->holds("b1", mine) && b->holds("b1", theirs));
    stall();
    CHECK(!a->renew("b1", mine, kTtl));                          // chủ mới cũng quá hạn: lease cũ vẫn không lấy lại được
    CHECK(b->renew("b1", theirs, kTtl));
    b->release("b1", theirs);
    CHECK(!b->renew("b1", theirs, kTtl) && !b->holds("b1", theirs));   // đã trả thì thôi
    const auto again = b->acquire("b1", "wk-b", kTtl, 100);
    CHECK(again.granted && again.epoch > theirs.epoch && !b->renew("b1", theirs, kTtl));   // cùng worker, epoch cũ
}

// Không có worker khác: bot ở nguyên trong game, cùng phiên, cùng epoch, làm tiếp việc đang làm; dù đứng ở chỗ nào.
void alone_keeps_the_session(At at) {
    Rig rig;
    int before = -1;
    rig.pool.step = [&] {
        auto& b1 = rig.tracks["b1"];
        if (before < 0) {
            if (b1.done < 3 || rig.tracks["b2"].done < 3) return false;
            before = b1.done; b1.at = at; b1.stall = true;
            return false;
        }
        return !b1.stall && b1.done > before + 5;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    for (const char* id : {"b1", "b2"}) {
        const std::string bot = id;
        CHECK(rig.tracks[bot].logins == 1);
        CHECK(rig.tracks[bot].refused == 0);
        CHECK(rig.logged("bot-session=logout bot=" + bot) == 1);     // chỉ lúc worker thoát ở cuối ca
        CHECK(rig.logged("lease-kept=" + bot + " epoch=1 stalled-ms=") == 1);
        CHECK(rig.store->unresolved_intents(bot).size() <= 1);           // chỉ ý định đang chờ lúc worker thoát ở cuối ca
    }
    CHECK(rig.logged("worker-fenced=") == 0 && rig.logged("cause=lease_lost") == 0);
    if (failures) std::cerr << "  chỗ đứng " << int(at) << "\n";
}

// Worker khác đã nhận b1 trong lúc đứng: worker cũ dừng b1, không gửi thêm gói nào, không đụng lease và trạng thái mới;
// b2 chưa ai nhận thì chơi tiếp.
void taken_over(At at) {
    Rig rig;
    auto other = ktmbot::persistence::open_store(rig.path);
    c::Lease theirs;
    std::size_t sent = 0;
    int before = -1;
    rig.pool.step = [&] {
        auto& b1 = rig.tracks["b1"];
        if (before < 0) {
            if (b1.done < 3) return false;
            before = rig.tracks["b2"].done; b1.at = at; b1.stall = true;
            b1.during = [&] {
                theirs = other->acquire("b1", "wk-other", 60000, 100);
                other->mark_status("b1", "online-elsewhere");
                sent = b1.sent.size();
            };
            return false;
        }
        return theirs.granted && rig.tracks["b2"].done > before + 40;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    auto& b1 = rig.tracks["b1"];
    CHECK(theirs.granted && theirs.epoch == 2);
    CHECK(b1.sent.size() == sent);
    CHECK(b1.logins == 1 && rig.tracks["b2"].logins == 1);
    CHECK(rig.logged("worker-fenced=b1") == 1 && rig.logged("worker-fenced=b2") == 0);
    CHECK(rig.logged("bot-session=logout bot=b1 role=7 cause=lease_lost") == 1);
    CHECK(rig.logged("bot-session=logout bot=b1") == 1);
    CHECK(other->holds("b1", theirs));
    CHECK(other->bot("b1")->status == "online-elsewhere");
    if (failures) std::cerr << "  chỗ đứng " << int(at) << "\n";
}

// Bộ não hỏng (failed), hoặc ý định treo của phiên trước không chứng minh được, đúng lúc worker khác vừa nhận b1: worker
// cũ dừng với lease_lost, không cách ly bot của worker mới (trạng thái, audit). `taken` false là ca đối chứng: chưa ai
// nhận thì vẫn cách ly như thường.
void brain_fails_when_taken(At at, bool taken) {
    Rig rig;
    auto other = ktmbot::persistence::open_store(rig.path);
    c::Lease theirs;
    auto& b1 = rig.tracks["b1"];
    b1.at = at;
    if (taken) b1.during = [&] {
        theirs = other->acquire("b1", "wk-other", 60000, 100);
        other->mark_status("b1", "online-elsewhere");
    };
    if (at == At::judging) {                    // phiên trước để lại một ý định treo
        const auto old = other->acquire("b1", "wk-old", kTtl, 100);
        const c::SessionIdentity id{"b1", "qa", 7, std::uint64_t(old.epoch), 1};
        CHECK(other->start_gameplay_intent({id, "b1.combat.cast", "main-1-1-1-hunt-cast", 1, true}, old, "hp=1"));
        other->release("b1", old);
        b1.stall = true;
    }
    int before = -1;
    std::string status;
    rig.pool.step = [&] {
        if (at == At::brain_fails && !b1.fail) {
            if (b1.done >= 3) b1.fail = b1.stall = true;
            return false;
        }
        if (b1.stall) return false;
        if (before < 0) before = rig.tracks["b2"].done;
        if (rig.tracks["b2"].done <= before + 40) return false;
        status = other->bot("b1")->status;      // trước khi worker thoát (lúc đó mới ghi offline)
        return true;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(b1.logins == 1 && rig.tracks["b2"].logins == 1);
    CHECK(status == (taken ? "online-elsewhere" : "quarantined"));
    CHECK(other->audits("quarantined", "b1", 10).size() == (taken ? 0u : 1u));
    CHECK(rig.logged("brain-failed=b1") == (taken ? 0u : 1u));
    CHECK(rig.logged("worker-fenced=b1") == (taken ? 1u : 0u));
    CHECK(rig.logged("bot-session=logout bot=b1 role=7 cause=lease_lost") == (taken ? 1u : 0u));
    if (taken) CHECK(theirs.granted && other->holds("b1", theirs) && other->bot("b1")->status == "online-elsewhere");
    if (failures) std::cerr << "  chỗ đứng " << int(at) << " bị nhận " << taken << "\n";
}

// Server đã đóng kết nối trong lúc đứng: báo mất kết nối đúng nguyên nhân, không tự đăng nhập lại.
void server_closed_meanwhile() {
    Rig rig;
    int before = -1;
    rig.pool.step = [&] {
        auto& b1 = rig.tracks["b1"];
        if (before < 0) {
            if (b1.done < 3) return false;
            before = rig.tracks["b2"].done; b1.stall = true; b1.during = [&b1] { b1.drop = true; };
            return false;
        }
        if (rig.tracks["b2"].done <= before + 40) return false;
        CHECK(rig.store->bot("b1")->status == "disconnected");
        return true;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(rig.tracks["b1"].logins == 1 && rig.tracks["b2"].logins == 1);
    CHECK(rig.logged("bot-session=logout bot=b1 role=7 cause=server_closed") == 1);
}

// Người vận hành tắt bot trong lúc đứng: đây mới là operator_stop.
void operator_stops_meanwhile() {
    Rig rig;
    int before = -1;
    rig.pool.step = [&] {
        auto& b1 = rig.tracks["b1"];
        if (before < 0) {
            if (b1.done < 3) return false;
            before = 0; b1.stall = true; b1.during = [&] { rig.store->desired("b1", "offline"); };
            return false;
        }
        return rig.logged("bot-stopped=b1") == 1;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(rig.logged("bot-session=logout bot=b1 role=7 cause=operator_stop") == 1);
    CHECK(rig.store->bot("b1")->status == "offline" && rig.store->unresolved_intents("b1").size() <= 1);
}
} // namespace

int main() {
    setenv("KTM_BOT_PASSWORD", "not-a-secret", 1);
    setenv("KTM_BOT_LEASE_TTL_MS", std::to_string(kTtl).c_str(), 1);
    store_rules();
    for (const At at : {At::wait, At::poll, At::before_start, At::before_send, At::before_finish}) alone_keeps_the_session(at);
    for (const At at : {At::wait, At::poll, At::before_start, At::before_send, At::before_finish}) taken_over(at);
    for (const At at : {At::brain_fails, At::judging}) for (const bool taken : {true, false}) brain_fails_when_taken(at, taken);
    server_closed_meanwhile();
    operator_stops_meanwhile();
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "lease-stall PASS\n";
    return 0;
}
