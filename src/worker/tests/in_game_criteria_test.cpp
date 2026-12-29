// Tiêu chí xong của contract "luôn ở trong game" cho worker (owner chốt 24/12/2026).
//
// Bot ở trong game như client thật: đổi map (qua cổng, Xa Phu, hồi sinh, server tự chuyển) trên cùng kết nối; worker
// không bao giờ gọi reload/suspend và không mở kết nối mới. Mất kết nối thật thì bot ra ngoài game (status
// disconnected) và CHỜ người vận hành tắt rồi bật lại. Mỗi sự kiện vòng đời phiên ghi một dòng `bot-session=` có lý
// do và ai gây ra (src/worker/AGENTS.md, mục "Nhật ký vòng đời phiên").
//
// Kết nối giả theo contract đích: hook on_role_loaded → on_online → (on_map_change → on_region_entered)* → on_ended.
// Contract không còn reload()/suspend(); bản giả vẫn giữ hai hàm thường (không `override`) để ghi lại nếu có ai gọi tới.
#include "../contract/worker.hpp"
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace ktmbot;
namespace c = ktmbot::contracts;
namespace s = ktmcore::serialization;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

struct FakeStore : c::Store {
    std::vector<c::BotRecord> records;
    std::vector<std::string> statuses;
    void register_bot(const c::BotRecord& b) override { records.push_back(b); }
    std::optional<c::BotRecord> bot(const std::string& id) override {
        for (auto& b : records) if (b.id == id) return b;
        return std::nullopt;
    }
    std::vector<c::BotRecord> bots(const std::string&) override { return records; }
    void desired(const std::string& id, const std::string& v) override {
        for (auto& b : records) if (b.id == id) b.desired = v;
    }
    bool update_role(const std::string&, std::int64_t) override { return true; }
    void mark_status(const std::string&, const std::string& st) override { statuses.push_back(st); }
    c::Lease acquire(const std::string&, const std::string& worker, std::int64_t, std::int64_t) override {
        return {worker, 42, 0, true};
    }
    bool renew(const std::string&, const c::Lease&, std::int64_t) override { return true; }
    bool holds(const std::string&, const c::Lease& l) override { return l.epoch == 42; }
    void release(const std::string&, const c::Lease&) override {}
    void config_set(const std::string&, const std::string&, const std::string&, const std::string&,
                    const std::string&, bool) override {}
    void config_unset(const std::string&, const std::string&, const std::string&, const std::string&) override {}
    void config_rollback(std::int64_t) override {}
    std::map<std::string, c::ConfigValue> effective(const c::BotRecord&) override { return {}; }
    bool start_gameplay_intent(const c::ProtocolRequest&, const c::Lease&, const std::string&) override { return true; }
    bool finish_gameplay_intent(const c::ProtocolOutcome&, const c::SessionIdentity&, const c::Lease&,
                                const std::string&, bool) override { return true; }
    std::vector<ktmbot::contracts::OpenIntent> open_intents(const std::string&) override { return {}; }
    std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string&) override { return {}; }
    std::int64_t audit_count() override { return 0; }
    std::map<std::string, std::string> memory(const std::string&) override { return {}; }
    bool put_memory(const std::string&, const c::Lease&, const std::string&, const std::string&) override { return true; }
    void put_running_behavior(const c::RunningBehavior&) override {}
    std::optional<c::RunningBehavior> running_behavior(const std::string&) override { return std::nullopt; }
    void clear_running_behavior(const std::string&, const std::string&) override {}
    bool has(const std::string& st) const { return std::find(statuses.begin(), statuses.end(), st) != statuses.end(); }
};

// Một kịch bản cho kết nối giả, chạy theo số lần poll.
struct Script {
    std::optional<c::SessionEnd> fail_login;   // kết thúc trước khi vào game (đăng nhập lỗi)
    int map_change_at = -1;                    // poll thứ mấy server gửi 123 đổi map
    int map_to = 38, map_x = 100, map_y = 100;
    int second_change_at = -1;                 // lần đổi map thứ hai (server tự chuyển)
    int drop_at = -1;                          // poll thứ mấy mất kết nối thật
    c::SessionEnd drop{c::SessionEndCause::network, "socket closed by peer", 0};
};

struct FakeConnection : c::GameConnection {
    c::ConnectionConfig config;
    c::ConnectionHooks hooks;
    c::ConnectionPhase current = c::ConnectionPhase::offline;
    c::ConnectionMetrics stats;
    ktmcore::session::Receiver rx;
    s::Schema catalog;
    Script script;
    std::optional<c::SessionEnd> finished;
    int polls = 0, ended_calls = 0, closes = 0;
    std::vector<std::string> forbidden;        // mọi lần gọi reload/suspend
    int pending_enter = 0;                     // map đang chờ 124
    FakeConnection(c::ConnectionConfig cfg, Script sc) : config(std::move(cfg)), script(std::move(sc)) {
        rx.world.bind({{1, {s::Value{std::int64_t(7)}}}, {5, {s::Value{std::int64_t(12)}}}, {12, {s::Value{std::int64_t(6)}}},
                       {13, {s::Value{std::int64_t(120)}}}, {14, {s::Value{std::int64_t(100)}}},
                       {16, {s::Value{std::int64_t(100)}}}, {17, {s::Value{std::int64_t(100)}}}});
    }
    void set_hooks(c::ConnectionHooks h) override { hooks = std::move(h); }
    c::SessionIdentity identity() const override {
        return {config.bot_id, config.world_id, 7, config.lease_epoch,
                current == c::ConnectionPhase::online ? std::uint64_t(1) : std::uint64_t(0)};
    }
    c::SessionIdentity full() const { return {config.bot_id, config.world_id, 7, config.lease_epoch, 1}; }
    c::CoreStateView view() const override {
        return {full(), current == c::ConnectionPhase::ended ? nullptr : &rx.world, 1,
                current != c::ConnectionPhase::online};
    }
    void finish(c::SessionEnd e) {
        if (finished) return;
        ++ended_calls;
        if (hooks.on_ended) hooks.on_ended(full(), e);
        finished = std::move(e);
        current = c::ConnectionPhase::ended;
    }
    void poll(std::uint64_t, const OnFrame&) override {
        if (current == c::ConnectionPhase::ended) return;
        ++polls;
        if (current == c::ConnectionPhase::offline) {
            current = c::ConnectionPhase::connecting;
            if (script.fail_login) { finish(*script.fail_login); return; }
            if (hooks.on_role_loaded && !hooks.on_role_loaded(full())) {
                finish({c::SessionEndCause::bot_fault, "role load rejected", 0});
                return;
            }
            current = c::ConnectionPhase::online;
            if (hooks.on_online) hooks.on_online(full());
            return;
        }
        if (pending_enter) {               // tải map xong, 106/124 trên cùng socket
            current = c::ConnectionPhase::online;
            pending_enter = 0;
            if (hooks.on_region_entered) hooks.on_region_entered(full());
            return;
        }
        auto change = [&](int to, int x, int y) {
            auto& role = rx.world.character.role;
            role.set(12, to); role.set(13, x); role.set(14, y);
            if (hooks.on_map_change) hooks.on_map_change(full(), to);
            current = c::ConnectionPhase::connecting;
            pending_enter = to;
        };
        if (polls == script.map_change_at) { change(script.map_to, script.map_x, script.map_y); return; }
        if (polls == script.second_change_at) { change(1, 200, 300); return; }
        if (polls == script.drop_at) finish(script.drop);
    }
    c::ConnectionPhase phase() const override { return current; }
    const c::ConnectionMetrics& metrics() const override { return stats; }
    bool transmit(const s::Frame& f) override { if (hooks.on_sent) hooks.on_sent(f.command, f.body); return true; }
    std::size_t queued_bytes() const override { return 0; }
    bool tick_scene(std::uint64_t, std::uint64_t) override { return true; }
    void end(c::SessionEnd e) override { finish(std::move(e)); }
    std::optional<c::SessionEnd> ended() const override { return finished; }
    void close() override { ++closes; finish({c::SessionEndCause::operator_stop, "bot dừng", 0}); }
    // Không `override`: build được cả khi contract đã xóa hai hàm này. Gọi tới là vi phạm contract.
    void reload(std::string reason) { forbidden.push_back("reload:" + reason); }
    void suspend(std::string reason) { forbidden.push_back("suspend:" + reason); }
    ktmcore::session::Receiver& receiver() override { return rx; }
    const s::Schema& schema() const override { return catalog; }
};

struct ConnProxy : c::GameConnection {
    FakeConnection* t;
    explicit ConnProxy(FakeConnection* target) : t(target) {}
    void set_hooks(c::ConnectionHooks h) override { t->set_hooks(std::move(h)); }
    c::CoreStateView view() const override { return t->view(); }
    void poll(std::uint64_t now, const OnFrame& f) override { t->poll(now, f); }
    c::ConnectionPhase phase() const override { return t->phase(); }
    const c::ConnectionMetrics& metrics() const override { return t->metrics(); }
    c::SessionIdentity identity() const override { return t->identity(); }
    bool transmit(const s::Frame& f) override { return t->transmit(f); }
    std::size_t queued_bytes() const override { return t->queued_bytes(); }
    bool tick_scene(std::uint64_t a, std::uint64_t b) override { return t->tick_scene(a, b); }
    void end(c::SessionEnd e) override { t->end(std::move(e)); }
    std::optional<c::SessionEnd> ended() const override { return t->ended(); }
    void close() override { t->close(); }
    void reload(std::string r) { t->reload(std::move(r)); }
    void suspend(std::string r) { t->suspend(std::move(r)); }
    ktmcore::session::Receiver& receiver() override { return t->receiver(); }
    const s::Schema& schema() const override { return t->schema(); }
};

struct FakePool : c::ConnectionPool {
    std::vector<std::unique_ptr<FakeConnection>> owned;
    std::vector<Script> scripts;               // kịch bản của lần mở thứ i (thiếu thì kịch bản rỗng)
    std::function<bool()> stop_when;
    std::function<void()> each;
    int waits = 0;
    bool signalled = false, timed_out = false;
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    std::unique_ptr<c::GameConnection> open(const c::ConnectionConfig& cfg) override {
        const auto i = owned.size();
        owned.push_back(std::make_unique<FakeConnection>(cfg, i < scripts.size() ? scripts[i] : Script{}));
        return std::make_unique<ConnProxy>(owned.back().get());
    }
    std::size_t pending_auth() const override { return 0; }
    void wait(int) override {
        ++waits;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (each) each();
        if (signalled) return;
        const bool late = std::chrono::steady_clock::now() - begin > std::chrono::seconds(8);
        if (late || (stop_when && stop_when())) { timed_out = late; signalled = true; std::raise(SIGTERM); }
    }
    FakeConnection* at(std::size_t i) { return i < owned.size() ? owned[i].get() : nullptr; }
};

// Bộ não giả: chờ đúng lần đổi map đầu (cổng), lần sau là server tự chuyển.
struct FakeBrain : c::Brain {
    int ticks = 0, region_enters = 0, closed = 0, interrupts = 0;
    bool expecting = true;
    c::SessionIdentity session;
    c::TickResult tick(c::GameIo& io) override { ++ticks; session = io.budget.session; return c::TickResult::working; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override { ++interrupts; }
    c::CapabilityStatus status() const override { return {}; }
    std::string activity() const override { return "main_quest"; }
    bool scene_pulse_allowed() const override { return true; }
    bool role_loaded(const c::GameIo&) override { return true; }
    std::optional<c::RegionEntry> region_entry() const override {
        if (!expecting) return std::nullopt;
        return c::RegionEntry{session, 38, "portal"};
    }
    bool region_entered(const c::GameIo&) override {
        ++region_enters;
        const bool mine = expecting;
        expecting = false;
        return mine;
    }
    void socket_closed(const c::SessionIdentity&, std::uint64_t, const c::FinishIntent&) override { ++closed; }
};
struct BrainProxy : c::Brain {
    FakeBrain* t;
    explicit BrainProxy(FakeBrain* target) : t(target) {}
    c::TickResult tick(c::GameIo& io) override { return t->tick(io); }
    void observe(const s::Frame& f, const ktmcore::session::WorldEvent& e, const c::GameIo& io) override { t->observe(f, e, io); }
    void interrupted(const c::FinishIntent& f) override { t->interrupted(f); }
    c::CapabilityStatus status() const override { return t->status(); }
    std::string activity() const override { return t->activity(); }
    bool scene_pulse_allowed() const override { return t->scene_pulse_allowed(); }
    bool role_loaded(const c::GameIo& io) override { return t->role_loaded(io); }
    std::optional<c::RegionEntry> region_entry() const override { return t->region_entry(); }
    bool region_entered(const c::GameIo& io) override { return t->region_entered(io); }
    void socket_closed(const c::SessionIdentity& o, std::uint64_t n, const c::FinishIntent& f) override { t->socket_closed(o, n, f); }
};

struct FakeTracer : c::BotTracer {
    std::vector<std::string> lines;
    bool enabled() const override { return true; }
    void enable(bool) override {}
    void add(std::string_view kind, std::string_view text) override { lines.push_back(std::string(kind) + " " + std::string(text)); }
    void fault(std::string_view) override {}
    void flush() override {}
};
struct FakeTraces : c::TraceBook {
    std::map<std::string, FakeTracer> bots;
    c::BotTracer& bot(const std::string& id) override { return bots[id]; }
    void flush_all() override {}
};
struct FakeSink : worker::FrameSink {
    std::vector<std::string>* out;
    explicit FakeSink(std::vector<std::string>* o) : out(o) {}
    void frame(worker::FrameDirection, int, std::span<const std::uint8_t>) override {}
    void disconnected(const std::string& reason) override { out->push_back(reason); }
};
struct FakeTap : worker::FrameTap {
    std::vector<std::string> reasons;
    std::unique_ptr<worker::FrameSink> open(const std::string&) override { return std::make_unique<FakeSink>(&reasons); }
    void poll() override {}
};

struct Rig {
    FakeStore store;
    FakePool pool;
    FakeTraces traces;
    FakeTap tap;
    std::vector<std::unique_ptr<FakeBrain>> brains;
    std::string log;
    std::ostringstream out;                    // stdout của worker trong lúc run(); kịch bản đọc khi đang chạy
    Rig() { store.records.push_back({"b1", "w1", "", "ac01", "", "online", "offline", 7}); }
    int run() {
        worker::WorkerPorts ports{store, pool,
            [this](const c::BotRecord&, const std::map<std::string, c::ConfigValue>&) {
                brains.push_back(std::make_unique<FakeBrain>());
                return std::unique_ptr<c::Brain>(std::make_unique<BrainProxy>(brains.back().get()));
            },
            traces, "wk-test", &tap, nullptr};
        auto* old = std::cout.rdbuf(out.rdbuf());
        const int code = worker::run(std::move(ports), "w1");
        std::cout.rdbuf(old);
        log = out.str();
        return code;
    }
    bool logged(const std::string& part) const { return out.str().find(part) != std::string::npos; }
    // Dòng `bot-session=<kind>` đầu tiên chứa đủ mọi mảnh.
    bool line(const std::string& kind, std::initializer_list<std::string> parts) const {
        std::istringstream in(log);
        for (std::string l; std::getline(in, l);) {
            if (l.rfind("bot-session=" + kind + " ", 0) != 0) continue;
            if (std::all_of(parts.begin(), parts.end(), [&](const std::string& p) { return l.find(p) != std::string::npos; }))
                return true;
        }
        return false;
    }
    std::size_t count(const std::string& kind) const {
        std::size_t n = 0; std::istringstream in(log);
        for (std::string l; std::getline(in, l);) if (l.rfind("bot-session=" + kind + " ", 0) == 0) ++n;
        return n;
    }
    std::size_t forbidden() const {
        std::size_t n = 0; for (auto& c : pool.owned) n += c->forbidden.size(); return n;
    }
};

// Qua cổng rồi bị server tự chuyển map: cùng một kết nối, không reload/suspend, đủ dòng đổi map với cause.
void stays_in_game_across_map_changes() {
    Rig rig;
    Script sc; sc.map_change_at = 5; sc.second_change_at = 10;
    rig.pool.scripts = {sc};
    rig.pool.stop_when = [&] { return !rig.brains.empty() && rig.brains[0]->region_enters >= 2 && rig.brains[0]->ticks >= 3; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(rig.pool.owned.size() == 1);                       // không mở kết nối mới
    CHECK(rig.forbidden() == 0);                             // không reload, không suspend
    CHECK(rig.pool.at(0) && rig.pool.at(0)->ended_calls == 1);   // chỉ lần dừng cuối (người vận hành/worker thoát)
    CHECK(rig.line("login-start", {"bot=b1", "world=w1", "account=ac01", "cause=operator_start"}));
    CHECK(rig.line("login-ok", {"bot=b1", "role=7", "map=6", "x=120", "y=100", "level=12", "generation=1"}));
    CHECK(rig.line("map-change", {"bot=b1", "role=7", "from=6", "to=38", "x=100", "y=100", "cause=portal", "generation=1"}));
    CHECK(rig.line("map-change", {"bot=b1", "role=7", "from=38", "to=1", "x=200", "y=300", "cause=server", "generation=1"}));
    CHECK(rig.count("login-start") == 1 && rig.count("login-ok") == 1);
    CHECK(!rig.store.has("disconnected") && !rig.store.has("recovering"));
    CHECK(rig.log.find("pw-fake4321") == std::string::npos);     // không bao giờ ghi mật khẩu
    // Thôi chạy khi thoát: đăng xuất do người vận hành/worker, không phải mất kết nối.
    CHECK(rig.line("logout", {"bot=b1", "role=7", "cause=operator_stop"}));
    // Dòng trace cùng nội dung.
    auto& trace = rig.traces.bots["b1"].lines;
    CHECK(std::any_of(trace.begin(), trace.end(), [](const std::string& l) {
        return l.find("bot-session=map-change") != std::string::npos && l.find("cause=portal") != std::string::npos;
    }));
}

// Mất mạng: bot ra ngoài game, status disconnected, KHÔNG mở kết nối mới. Người vận hành tắt rồi bật thì vào lại.
void network_loss_waits_for_operator() {
    Rig rig;
    Script sc; sc.drop_at = 4;
    rig.pool.scripts = {sc};
    int phase = 0, waits_after_drop = 0;
    rig.pool.each = [&] {
        auto* first = rig.pool.at(0);
        if (phase == 0 && first && first->finished) { phase = 1; waits_after_drop = rig.pool.waits; }
        // Chờ đủ lâu (hơn backoff cũ 5,5 s không cần: ở đây chỉ cần nhiều vòng admit) rồi mới tắt.
        if (phase == 1 && rig.pool.waits > waits_after_drop + 300) {
            phase = 2; rig.store.desired("b1", "offline");
        }
        if (phase == 2 && rig.logged("bot-stopped=b1")) { phase = 3; rig.store.desired("b1", "online"); }
    };
    std::size_t opened_before_operator = 0;
    rig.pool.stop_when = [&] {
        if (phase == 1) opened_before_operator = rig.pool.owned.size();
        auto* second = rig.pool.at(1);
        return phase == 3 && second && second->current == c::ConnectionPhase::online && rig.brains.size() == 2 &&
               rig.brains[1]->ticks >= 2;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(opened_before_operator == 1);                      // mất mạng: không tự mở kết nối mới
    CHECK(rig.pool.owned.size() == 2);                       // chỉ vào lại sau khi người vận hành tắt rồi bật
    CHECK(rig.forbidden() == 0);
    CHECK(rig.store.has("disconnected"));
    CHECK(!rig.store.has("recovering"));
    CHECK(rig.line("logout", {"bot=b1", "role=7", "cause=network", "code=0", "reason=\"socket closed by peer\""}));
    CHECK(rig.count("login-start") == 2 && rig.count("login-ok") == 2);
    CHECK(!rig.tap.reasons.empty() && rig.tap.reasons[0] == "bot mất kết nối");
    CHECK(rig.brains.size() == 2 && rig.brains[0]->interrupts >= 1 && rig.brains[0]->closed == 1);
    // Kết nối đã ended thì lúc người vận hành tắt không có dòng đăng xuất thứ hai cho phiên đó.
    CHECK(rig.pool.at(0) && rig.pool.at(0)->ended_calls == 1);
}

// Đăng nhập lỗi: dòng login-failed có cause và mã; status disconnected; không thử lại.
void login_failure_is_logged_once() {
    Rig rig;
    Script sc; sc.fail_login = c::SessionEnd{c::SessionEndCause::login_rejected, "GameServer từ chối đăng nhập", 5};
    rig.pool.scripts = {sc};
    rig.pool.stop_when = [&] { return rig.pool.waits > 400; };
    CHECK(rig.run() == 0);
    CHECK(rig.pool.owned.size() == 1);
    CHECK(rig.forbidden() == 0);
    CHECK(rig.line("login-failed", {"bot=b1", "cause=login_rejected", "code=5", "reason=\"GameServer từ chối đăng nhập\""}));
    CHECK(rig.count("login-ok") == 0 && rig.count("logout") == 0 && rig.count("login-failed") == 1);
    CHECK(rig.store.has("disconnected"));
}

// Server đá ra kèm mã: cause server_closed, code giữ nguyên.
void server_kick_keeps_code() {
    Rig rig;
    Script sc; sc.drop_at = 4; sc.drop = {c::SessionEndCause::server_closed, "server đóng kết nối", 7};
    rig.pool.scripts = {sc};
    rig.pool.stop_when = [&] { return rig.pool.at(0) && rig.pool.at(0)->finished && rig.pool.waits > 200; };
    CHECK(rig.run() == 0);
    CHECK(rig.pool.owned.size() == 1 && rig.forbidden() == 0);
    CHECK(rig.line("logout", {"bot=b1", "cause=server_closed", "code=7", "map=6", "x=120", "y=100", "online-ms="}));
    CHECK(rig.store.has("disconnected"));
}

// Người vận hành tắt trên dashboard: logout cause=operator_stop, status offline, FrameSink "bot dừng".
void operator_stop_is_logged() {
    Rig rig;
    bool off = false;
    rig.pool.each = [&] {
        if (!off && !rig.brains.empty() && rig.brains[0]->ticks >= 3) { off = true; rig.store.desired("b1", "offline"); }
    };
    rig.pool.stop_when = [&] { return off && rig.logged("bot-stopped=b1"); };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(rig.line("logout", {"bot=b1", "role=7", "cause=operator_stop"}));
    CHECK(rig.store.statuses.back() == "offline" && !rig.store.has("disconnected"));
    CHECK(!rig.tap.reasons.empty() && rig.tap.reasons.back() == "bot dừng");
    CHECK(rig.forbidden() == 0 && rig.pool.owned.size() == 1);
}
} // namespace

int main() {
    const std::string password = std::string("pw") + "-" + "fake" + std::to_string(4321);
    setenv("KTM_BOT_PASSWORD", password.c_str(), 1);
    stays_in_game_across_map_changes();
    network_loss_waits_for_operator();
    login_failure_is_logged_once();
    server_kick_keeps_code();
    operator_stop_is_logged();
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "worker in-game criteria PASS\n";
    return 0;
}
