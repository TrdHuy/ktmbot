// Test vòng worker::run với Store, ConnectionPool, Brain, TraceBook, FrameTap giả.
// Mỗi kịch bản dừng worker bằng SIGTERM từ ConnectionPool::wait khi điều kiện của nó đạt.
#include "../contract/worker.hpp"
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace ktmbot;
namespace c = ktmbot::contracts;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

std::vector<std::string> g_log;   // thứ tự sự kiện của bộ não và bên nhận khung
bool has(const std::string& line) { return std::find(g_log.begin(), g_log.end(), line) != g_log.end(); }
long index_of(const std::string& line) {
    auto it = std::find(g_log.begin(), g_log.end(), line);
    return it == g_log.end() ? -1 : long(it - g_log.begin());
}

struct FakeStore : c::Store {
    std::vector<c::BotRecord> records;
    std::map<std::string, c::ConfigValue> config;
    bool lease_ok = true;
    int acquired = 0, released = 0, intents = 0;
    std::int64_t intent_epoch = 0;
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
    void mark_status(const std::string&, const std::string& s) override { statuses.push_back(s); }
    c::Lease acquire(const std::string&, const std::string& worker, std::int64_t, std::int64_t) override {
        ++acquired;
        return {worker, 42, 0, lease_ok};
    }
    bool renew(const std::string&, const c::Lease&, std::int64_t) override { return lease_ok; }
    bool holds(const std::string&, const c::Lease& l) override { return lease_ok && l.epoch == 42; }
    void release(const std::string&, const c::Lease&) override { ++released; }
    void config_set(const std::string&, const std::string&, const std::string&, const std::string&,
                    const std::string&, bool) override {}
    void config_unset(const std::string&, const std::string&, const std::string&, const std::string&) override {}
    void config_rollback(std::int64_t) override {}
    std::map<std::string, c::ConfigValue> effective(const c::BotRecord&) override { return config; }
    bool start_gameplay_intent(const c::ProtocolRequest&, const c::Lease& l, const std::string&) override {
        if (one_at_a_time && (records[0].desired != "online" || !open.empty())) return false;
        if (one_at_a_time) open = "pending";
        ++intents; intent_epoch = l.epoch; return true;
    }
    bool finish_gameplay_intent(const c::ProtocolOutcome& o, const c::SessionIdentity&, const c::Lease&,
                                const std::string&, bool) override {
        open = o.phase == c::RequestPhase::indeterminate ? "indeterminate" : "";
        return true;
    }
    std::vector<ktmbot::contracts::OpenIntent> open_intents(const std::string&) override { return {}; }
    // Như Store thật: mỗi bot một ý định chưa rõ kết quả, và chỉ khi bot còn được đặt online.
    bool one_at_a_time = false;
    std::string open;                      // trạng thái ý định đang mở; rỗng là không có
    std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string&) override {
        if (!one_at_a_time || open.empty()) return {};
        return {{"i", open}};
    }
    std::int64_t audit_count() override { return 0; }
    // Contract bản config đang chạy: ghi lại để ca behavior_running_reported kiểm.
    std::optional<c::RunningBehavior> running;
    std::vector<std::pair<std::string, std::string>> running_clears;
    int running_busy = 0;                  // số lần ghi bản đang chạy gặp kho bận (KiemTheMobile#275)
    std::map<std::string, std::string> memory(const std::string&) override { return {}; }
    bool put_memory(const std::string&, const c::Lease&, const std::string&, const std::string&) override { return true; }
    void put_running_behavior(const c::RunningBehavior& r) override {
        if (running_busy > 0) { --running_busy; throw c::StoreBusy("database is locked"); }
        g_log.push_back("running-put"); running = r;
    }
    std::optional<c::RunningBehavior> running_behavior(const std::string&) override { return running; }
    void clear_running_behavior(const std::string& bot, const std::string& worker) override {
        running_clears.emplace_back(bot, worker);
        if (running && running->bot == bot && running->worker == worker) running.reset();
    }
};

struct FakeConnection : c::GameConnection {
    c::ConnectionConfig config;
    c::ConnectionHooks hooks;
    c::ConnectionPhase current = c::ConnectionPhase::online;
    c::ConnectionMetrics stats;
    ktmcore::session::Receiver rx;
    ktmcore::serialization::Schema catalog;
    std::vector<int> pending_frames;
    std::vector<int> transmitted;
    int polls = 0, closes = 0, scenes = 0;
    bool drop_next_poll = false;           // giả lập mất mạng ở lần poll kế tiếp
    bool announced = false;
    std::optional<c::SessionEnd> finished;  // phiên đã kết thúc (contract luôn ở trong game: không vào lại)
    std::vector<c::SessionEnd> ends;        // mọi lần end() worker gọi
    std::uint64_t generation = 1;
    explicit FakeConnection(c::ConnectionConfig cfg) : config(std::move(cfg)) {}
    void set_hooks(c::ConnectionHooks h) override { hooks = std::move(h); }
    c::SessionIdentity identity() const override { return {config.bot_id, config.world_id, 7, config.lease_epoch, generation}; }
    c::CoreStateView view() const override { return {identity(), &rx.world, 1, false}; }
    void poll(std::uint64_t, const OnFrame& on_frame) override {
        if (finished) return;
        ++polls;
        if (!announced) {                      // vào game xong (106) ở lần poll đầu, như session thật
            announced = true;
            if (hooks.on_online) hooks.on_online(identity());
        }
        if (drop_next_poll) {
            drop_next_poll = false;
            end({c::SessionEndCause::network, "socket closed", 0});
            return;
        }
        if (heartbeat_once && hooks.on_sent) {
            heartbeat_once = false;
            const std::uint8_t hb[] = {0};
            hooks.on_sent(23, hb);
        }
        ktmcore::session::WorldEvent event;
        for (int cmd : pending_frames) on_frame(ktmcore::serialization::Frame{cmd, {1, 2}}, event);
        pending_frames.clear();
    }
    c::ConnectionPhase phase() const override { return current; }
    const c::ConnectionMetrics& metrics() const override { return stats; }
    bool transmit(const ktmcore::serialization::Frame& f) override {
        transmitted.push_back(f.command);
        if (hooks.on_sent) hooks.on_sent(f.command, f.body);
        return true;
    }
    bool heartbeat_once = true;          // session tự gửi một gói nhịp tim (không qua bộ não)
    std::size_t queued_bytes() const override { return 0; }
    bool tick_scene(std::uint64_t, std::uint64_t) override { ++scenes; return true; }
    void end(c::SessionEnd e) override {
        if (finished) return;
        ends.push_back(e);
        if (hooks.on_ended) hooks.on_ended(identity(), e);
        finished = std::move(e);
        current = c::ConnectionPhase::ended;
    }
    std::optional<c::SessionEnd> ended() const override { return finished; }
    void close() override {
        ++closes;
        if (!finished) {
            if (hooks.on_ended) hooks.on_ended(identity(), {c::SessionEndCause::operator_stop, "bot dừng", 0});
            finished = c::SessionEnd{c::SessionEndCause::operator_stop, "bot dừng", 0};
        }
        current = c::ConnectionPhase::ended;
    }
    ktmcore::session::Receiver& receiver() override { return rx; }
    const ktmcore::serialization::Schema& schema() const override { return catalog; }
};

// Worker hủy kết nối và bộ não khi dừng; bản giả nằm trong rig để test đọc lại sau run().
struct ConnProxy : c::GameConnection {
    FakeConnection* t;
    explicit ConnProxy(FakeConnection* target) : t(target) {}
    void set_hooks(c::ConnectionHooks h) override { t->set_hooks(std::move(h)); }
    c::CoreStateView view() const override { return t->view(); }
    void poll(std::uint64_t now, const OnFrame& f) override { t->poll(now, f); }
    c::ConnectionPhase phase() const override { return t->phase(); }
    const c::ConnectionMetrics& metrics() const override { return t->metrics(); }
    c::SessionIdentity identity() const override { return t->identity(); }
    bool transmit(const ktmcore::serialization::Frame& f) override { return t->transmit(f); }
    std::size_t queued_bytes() const override { return t->queued_bytes(); }
    bool tick_scene(std::uint64_t a, std::uint64_t b) override { return t->tick_scene(a, b); }
    void end(c::SessionEnd e) override { t->end(std::move(e)); }
    std::optional<c::SessionEnd> ended() const override { return t->ended(); }
    void close() override { t->close(); }
    ktmcore::session::Receiver& receiver() override { return t->receiver(); }
    const ktmcore::serialization::Schema& schema() const override { return t->schema(); }
};

struct FakePool : c::ConnectionPool {
    std::vector<std::unique_ptr<FakeConnection>> owned;
    std::vector<FakeConnection*> opened;
    std::vector<int> initial_frames;
    std::function<bool()> stop_when;
    std::function<void()> each;
    int waits = 0;
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    bool signalled = false, timed_out = false;
    std::unique_ptr<c::GameConnection> open(const c::ConnectionConfig& cfg) override {
        owned.push_back(std::make_unique<FakeConnection>(cfg));
        owned.back()->pending_frames = initial_frames;
        opened.push_back(owned.back().get());
        return std::make_unique<ConnProxy>(owned.back().get());
    }
    std::size_t pending_auth() const override { return 0; }
    void wait(int) override {
        ++waits;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (each) each();
        if (signalled) return;
        const bool late = std::chrono::steady_clock::now() - begin > std::chrono::seconds(8);
        if (late || (stop_when && stop_when())) {
            timed_out = late;
            signalled = true;
            std::raise(SIGTERM);
        }
    }
};

struct FakeBrain : c::Brain {
    std::vector<c::TickResult> script;     // kết quả lần lượt của tick; hết thì working
    int ticks = 0, interrupts = 0, configs = 0;
    std::shared_ptr<const c::BehaviorConfig> config;
    c::BotTracer* tick_trace = nullptr;
    bool send_once = true;
    c::TickResult tick(c::GameIo& io) override {
        ++ticks;
        tick_trace = io.trace;
        g_log.push_back("tick");
        if (finish_after) return chain(io);
        if (!steps.empty()) return timed_step(io);
        if (send_once && io.budget.worker_owns_lease) {
            send_once = false;
            c::ProtocolRequest req{io.budget.session, "test", "i1", io.now_ms + 1000, true};
            (void)io.start(req, "before");
            const std::uint8_t body[] = {9, 9};
            (void)io.send(55, body);
        }
        if (std::size_t(ticks) <= script.size()) return script[std::size_t(ticks) - 1];
        return c::TickResult::working;
    }
    // Bộ não thật lúc đang chơi: thao tác nối nhau không có khoảng nghỉ. finish_after nhịp thì server xác nhận, và
    // ngay trong nhịp đó mở thao tác kế. Nhật ký từ chối là lỗi (bị cách ly); interrupted đóng việc dở là indeterminate.
    int finish_after = 0, age = 0, started = 0;
    std::optional<c::ProtocolRequest> doing;
    c::TickResult chain(c::GameIo& io) {
        if (doing) {
            if (++age < finish_after) return c::TickResult::working;
            (void)io.finish({*doing, c::RequestPhase::confirmed, true, true}, io.budget.session, "server", false);
            doing.reset();
        }
        c::ProtocolRequest next{io.budget.session, "b1.move", "i" + std::to_string(started + 1), io.now_ms + 60000, true};
        if (!io.start(next, "before")) return c::TickResult::failed;
        doing = next; age = 0; ++started;
        return c::TickResult::working;
    }
    // Thao tác nối nhau, mỗi cái đóng sau khi gửi đúng wait_ms (đo độ trễ, KiemTheMobile#452). wait_ms < 0: không đóng.
    struct Step {
        std::string op;
        c::RequestPhase phase = c::RequestPhase::confirmed;
        int wait_ms = 0, deadline_ms = 60000;
        bool send = true, predicted = false, reconcile = false;
    };
    std::vector<Step> steps;
    std::size_t step = 0;
    std::chrono::steady_clock::time_point sent_at;
    c::TickResult timed_step(c::GameIo& io) {
        if (doing) {
            const auto& s = steps[step];
            if (s.wait_ms < 0 || std::chrono::steady_clock::now() - sent_at < std::chrono::milliseconds(s.wait_ms))
                return c::TickResult::working;
            c::ProtocolOutcome outcome{*doing, s.phase, !s.predicted, true};
            if (s.predicted) outcome.evidence = c::Evidence::client_prediction;
            (void)io.finish(outcome, io.budget.session, "receipt", false);
            // Như bộ não thật: hết giờ thì đóng lại ngay bằng trạng thái server.
            if (s.reconcile) (void)io.finish({*doing, c::RequestPhase::confirmed, true, true}, io.budget.session, "state", false);
            doing.reset();
            ++step;
        }
        if (step >= steps.size()) return c::TickResult::working;
        c::ProtocolRequest next{io.budget.session, steps[step].op, "t" + std::to_string(step),
                                io.now_ms + std::uint64_t(steps[step].deadline_ms), true};
        if (!io.start(next, "before")) return c::TickResult::failed;
        doing = next;
        sent_at = std::chrono::steady_clock::now();
        const std::uint8_t body[] = {1};
        if (steps[step].send) (void)io.send(55, body);
        return c::TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& f, const ktmcore::session::WorldEvent&, const c::GameIo&) override {
        g_log.push_back("observe:" + std::to_string(f.command));
    }
    void interrupted(const c::FinishIntent& finish) override {
        ++interrupts; g_log.push_back("interrupted");
        if (doing) (void)finish({*doing, c::RequestPhase::indeterminate}, doing->session, "session ended", false);
        doing.reset();
    }
    c::CapabilityStatus status() const override { return {}; }
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> cfg) override {
        ++configs; config = std::move(cfg); g_log.push_back("behavior-config");
    }
    // Như bộ não thật: công tắc activity_main_quest của bản config đang giữ (schema test không có khóa này thì bật).
    std::string activity() const override {
        const bool off = config && config->schema().find("activity_main_quest") && !config->flag("activity_main_quest");
        return off ? "" : "main_quest";
    }
    bool scene_pulse_allowed() const override { return true; }
    // Vòng đời phiên
    bool role_ok = true, region_ok = true;
    std::optional<c::RegionEntry> entry;
    int role_loads = 0, region_enters = 0;
    std::vector<c::SessionIdentity> closed;
    c::BotTracer* seen_trace = nullptr;
    bool role_loaded(const c::GameIo& io) override { ++role_loads; seen_trace = io.trace; return role_ok; }
    std::optional<c::RegionEntry> region_entry() const override { return entry; }
    bool region_entered(const c::GameIo& io) override { ++region_enters; seen_trace = io.trace; return region_ok; }
    void socket_closed(const c::SessionIdentity& old, std::uint64_t, const c::FinishIntent&) override {
        closed.push_back(old); g_log.push_back("socket_closed");
    }
};

struct BrainProxy : c::Brain {
    FakeBrain* t;
    explicit BrainProxy(FakeBrain* target) : t(target) {}
    c::TickResult tick(c::GameIo& io) override { return t->tick(io); }
    void observe(const ktmcore::serialization::Frame& f, const ktmcore::session::WorldEvent& e, const c::GameIo& io) override {
        t->observe(f, e, io);
    }
    void interrupted(const c::FinishIntent& f) override { t->interrupted(f); }
    c::CapabilityStatus status() const override { return t->status(); }
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> cfg) override { t->set_behavior_config(std::move(cfg)); }
    std::string activity() const override { return t->activity(); }
    bool scene_pulse_allowed() const override { return t->scene_pulse_allowed(); }
    bool role_loaded(const c::GameIo& io) override { return t->role_loaded(io); }
    std::optional<c::RegionEntry> region_entry() const override { return t->region_entry(); }
    bool region_entered(const c::GameIo& io) override { return t->region_entered(io); }
    void socket_closed(const c::SessionIdentity& o, std::uint64_t n, const c::FinishIntent& f) override {
        t->socket_closed(o, n, f);
    }
};

struct FakeTracer : c::BotTracer {
    bool on = false;
    int faults = 0;
    bool enabled() const override { return on; }
    void enable(bool v) override { on = v; }
    void add(std::string_view, std::string_view) override {}
    void fault(std::string_view) override { ++faults; }
    void flush() override {}
};
struct FakeTraces : c::TraceBook {
    std::map<std::string, FakeTracer> bots;
    c::BotTracer& bot(const std::string& id) override { return bots[id]; }
    void flush_all() override {}
};

struct FakeSink : worker::FrameSink {
    void frame(worker::FrameDirection d, int cmd, std::span<const std::uint8_t>) override {
        g_log.push_back(std::string(d == worker::FrameDirection::server_to_bot ? "sink:s2b:" : "sink:b2s:") +
                        std::to_string(cmd));
    }
    void disconnected(const std::string& reason) override { g_log.push_back("disc:" + reason); }
};
struct FakeTap : worker::FrameTap {
    int opens = 0, polls = 0;
    std::unique_ptr<worker::FrameSink> open(const std::string&) override { ++opens; return std::make_unique<FakeSink>(); }
    void poll() override { ++polls; }
};

struct Rig {
    FakeStore store;
    FakePool pool;
    FakeTraces traces;
    FakeTap tap;
    std::vector<std::unique_ptr<FakeBrain>> brains;
    FakeBrain* brain = nullptr;
    std::vector<c::TickResult> script;
    int finish_after = 0;
    std::vector<FakeBrain::Step> steps;
    int factory_calls = 0;
    c::BehaviorFiles* behavior = nullptr;   // nullptr = không có config hành vi (test không chơi gameplay)
    Rig() {
        g_log.clear();
        store.records.push_back({"b1", "w1", "", "ac01", "", "online", "offline", 7});
        store.config["trace"] = {"enabled", "bot:b1"};
    }
    int run() {
        worker::WorkerPorts ports{store, pool,
            [this](const c::BotRecord&, const std::map<std::string, c::ConfigValue>&) {
                ++factory_calls;
                brains.push_back(std::make_unique<FakeBrain>());
                brain = brains.back().get();
                brain->script = script;
                brain->finish_after = finish_after;
                brain->steps = steps;
                return std::unique_ptr<c::Brain>(std::make_unique<BrainProxy>(brain));
            },
            traces, "wk-test", &tap, behavior};
        return worker::run(std::move(ports), "w1");
    }
    FakeConnection* conn() { return pool.opened.empty() ? nullptr : pool.opened.back(); }
};

// Nhận lease rồi mở kết nối; online thì tick; khung server tới observe rồi FrameSink; tín hiệu dừng thì thoát sạch.
void lease_open_tick_frames_and_signal(const std::string& password) {
    Rig rig;
    rig.pool.initial_frames = {7, 8};
    bool owned_during_run = false;
    rig.pool.stop_when = [&] {
        // owns_lease trỏ vào vòng worker: chỉ gọi khi run() còn chạy.
        if (rig.conn() && rig.conn()->config.owns_lease) owned_during_run = rig.conn()->config.owns_lease();
        return rig.brain && rig.brain->ticks >= 3;
    };
    const int code = rig.run();
    CHECK(code == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(rig.store.acquired == 1);
    CHECK(rig.factory_calls == 1);
    CHECK(rig.pool.opened.size() == 1);
    auto* conn = rig.conn();
    if (!conn || !rig.brain) { ++failures; return; }
    CHECK(conn->config.bot_id == "b1" && conn->config.world_id == "w1" && conn->config.user == "ac01");
    CHECK(conn->config.password == password);
    CHECK(conn->config.lease_epoch == 42 && conn->config.expected_role == 7 && conn->config.gameplay);
    CHECK(conn->config.tracer == &rig.traces.bots["b1"]);
    CHECK(owned_during_run);
    CHECK(conn->hooks.on_ended && conn->hooks.on_online && conn->hooks.on_map_change && conn->hooks.on_role_loaded);
    CHECK(rig.traces.bots["b1"].on);                 // trace=enabled trong cấu hình hiệu lực
    CHECK(rig.brain->configs == 0);                  // không có BehaviorFiles: không dựng config từ bảng settings
    CHECK(rig.brain->ticks >= 3 && conn->scenes >= 3);
    CHECK(rig.tap.opens == 1 && rig.tap.polls >= 3);
    // Thứ tự: observe trước FrameSink cho từng khung, khung giữ đúng thứ tự.
    const long o7 = index_of("observe:7"), s7 = index_of("sink:s2b:7"), o8 = index_of("observe:8"), s8 = index_of("sink:s2b:8");
    CHECK(o7 >= 0 && o7 < s7 && s7 < o8 && o8 < s8);
    // Bộ não gửi: ghi ý định kèm lease trước, gói đi qua kết nối và tới FrameSink.
    CHECK(rig.store.intents == 1 && rig.store.intent_epoch == 42);
    CHECK(conn->transmitted == std::vector<int>{55});
    // on_sent: gói của bộ não và gói session tự gửi đều tới FrameSink, mỗi gói đúng một lần.
    CHECK(std::count(g_log.begin(), g_log.end(), "sink:b2s:55") == 1);
    CHECK(std::count(g_log.begin(), g_log.end(), "sink:b2s:23") == 1);
    // GameIo::trace là BotTracer của bot; catalog để session tự chọn.
    CHECK(rig.brain->tick_trace == &rig.traces.bots["b1"]);
    CHECK(conn->config.catalog == nullptr && conn->config.observe_gameplay);
    CHECK(conn->hooks.on_sent && conn->hooks.on_region_entered);
    // Dừng chủ động khi socket còn sống: socket_closed với identity của phiên đó.
    CHECK(rig.brain->closed.size() == 1 && rig.brain->closed[0].connection_generation == 1);
    CHECK(std::find(rig.store.statuses.begin(), rig.store.statuses.end(), "starting") != rig.store.statuses.end());
    CHECK(std::find(rig.store.statuses.begin(), rig.store.statuses.end(), "online") != rig.store.statuses.end());
    // Dừng sạch: đóng ý định, đóng kết nối, báo "bot dừng", trả lease, offline.
    CHECK(rig.brain->interrupts >= 1 && conn->closes == 1);
    CHECK(has("disc:bot dừng"));
    CHECK(rig.store.released == 1 && rig.store.statuses.back() == "offline");
}

// Mất lease: interrupted, đóng kết nối, FrameSink.disconnected("bot dừng"), không tick nữa.
void lease_lost() {
    Rig rig;
    int ticks_at_close = -1, waits_at_close = 0;
    rig.pool.each = [&] {
        if (rig.brain && rig.brain->ticks >= 1) rig.store.lease_ok = false;
        if (ticks_at_close < 0 && rig.conn() && rig.conn()->closes > 0) {
            ticks_at_close = rig.brain->ticks;
            waits_at_close = rig.pool.waits;
        }
    };
    rig.pool.stop_when = [&] { return ticks_at_close >= 0 && rig.pool.waits > waits_at_close + 20; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    if (!rig.brain || !rig.conn()) { ++failures; return; }
    CHECK(rig.brain->interrupts >= 1);
    CHECK(rig.conn()->closes == 1);
    CHECK(has("disc:bot dừng"));
    CHECK(rig.brain->ticks == ticks_at_close);       // bot đã bị bỏ, không tick sau khi đóng
    CHECK(rig.traces.bots["b1"].faults >= 1);         // "lease lost"
    CHECK(index_of("interrupted") < index_of("disc:bot dừng"));
}

// Mất mạng (contract luôn ở trong game): bộ não đóng việc dở, FrameSink "bot mất kết nối", status disconnected; worker
// không gọi lại kết nối, không dựng lại bộ não, bot không chơi tiếp tới khi người vận hành tắt rồi bật.
void network_drop_waits_for_operator() {
    Rig rig;
    int drop_at_ticks = -1, waits_at_drop = 0;
    rig.pool.each = [&] {
        auto* conn = rig.conn();
        if (!conn || !rig.brain) return;
        if (drop_at_ticks < 0 && rig.brain->ticks >= 2) {
            drop_at_ticks = rig.brain->ticks;
            waits_at_drop = rig.pool.waits;
            conn->drop_next_poll = true;
        }
    };
    rig.pool.stop_when = [&] { return drop_at_ticks >= 0 && rig.pool.waits > waits_at_drop + 200; };
    std::ostringstream out;
    auto* old = std::cout.rdbuf(out.rdbuf());
    const int code = rig.run();
    std::cout.rdbuf(old);
    CHECK(code == 0);
    CHECK(!rig.pool.timed_out);
    if (!rig.brain || !rig.conn()) { ++failures; return; }
    CHECK(rig.store.acquired == 1 && rig.pool.opened.size() == 1);   // không mở kết nối mới
    CHECK(rig.factory_calls == 1);                                    // không dựng lại bộ não
    CHECK(has("disc:bot mất kết nối"));
    CHECK(index_of("interrupted") >= 0 && index_of("interrupted") < index_of("disc:bot mất kết nối"));
    CHECK(rig.brain->closed.size() >= 1 && rig.brain->closed.front().connection_generation == 1);
    CHECK(rig.brain->role_loads == 0);                                // không nạp role lần nào nữa
    CHECK(rig.brain->ticks <= drop_at_ticks + 1);                     // không chơi tiếp khi đã ra ngoài game
    CHECK(std::find(rig.store.statuses.begin(), rig.store.statuses.end(), "disconnected") != rig.store.statuses.end());
    const auto log = out.str();
    CHECK(log.find("bot-session=logout bot=b1 role=7 cause=network code=0") != std::string::npos);
    CHECK(log.find("worker-bot=b1 role=7 ") != std::string::npos && log.find("worker-summary=PASS") != std::string::npos);
    CHECK(log.find("recoveries=") == std::string::npos && log.find("async-bot-retry") == std::string::npos);
}

// Đổi khóa trong bảng settings lúc chạy: không mở kết nối mới, không dựng hành vi từ settings cho bộ não.
void config_change() {
    Rig rig;
    bool changed = false;
    rig.pool.each = [&] {
        if (!changed && rig.brain && rig.brain->ticks >= 1) {
            changed = true;
            rig.store.config["food_min"] = {"7", "bot:b1"};
            rig.store.config["main_quest"] = {"enabled", "bot:b1"};
        }
    };
    rig.pool.stop_when = [&] { return changed && rig.brain && rig.brain->ticks >= 6; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    if (!rig.brain) { ++failures; return; }
    CHECK(rig.brain->configs == 0);
    CHECK(rig.pool.opened.size() == 1);
}

// Bot chuyển desired=offline: dừng, trả lease, đánh dấu offline.
void desired_offline() {
    Rig rig;
    rig.pool.each = [&] { if (rig.brain && rig.brain->ticks >= 2) rig.store.records[0].desired = "offline"; };
    rig.pool.stop_when = [&] { return rig.store.released == 1; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(has("disc:bot dừng"));
    CHECK(rig.conn() && rig.conn()->closes == 1);
    CHECK(rig.store.statuses.back() == "offline");
}

bool quarantined(const Rig& rig) {
    return std::find(rig.store.statuses.begin(), rig.store.statuses.end(), "quarantined") != rig.store.statuses.end();
}

// Dừng khi xong việc (KiemTheMobile#280): bot mở thao tác mới ngay khi thao tác cũ xong. Lệnh tới ở mọi thời điểm của
// một thao tác, kể cả đúng lúc nó vừa xong, đều không để lại thao tác treo và không làm bộ não hỏng.
void draining_finishes_the_action_in_hand() {
    for (int at = 1; at <= 11; ++at) {
        Rig rig;
        rig.store.one_at_a_time = true;
        rig.finish_after = 5;
        rig.pool.each = [&] { if (rig.brain && rig.brain->ticks >= at) rig.store.records[0].desired = "draining"; };
        int waits = 0;
        rig.pool.stop_when = [&] { return rig.store.released == 1 && ++waits > 5; };
        CHECK(rig.run() == 0);
        CHECK(!rig.pool.timed_out);
        CHECK(rig.store.open.empty());                            // không thao tác nào treo
        CHECK(rig.store.released == 1 && rig.store.statuses.back() == "offline");
        CHECK(rig.brain && rig.brain->started == (at - 1) / 5 + 1);   // xong việc đang làm, không mở việc mới
        CHECK(!quarantined(rig));
        CHECK(rig.conn() && rig.conn()->closes == 1);
        CHECK(rig.pool.opened.size() == 1 && rig.store.acquired == 1);  // không tự vào lại
    }
}

// Bot kẹt ở một thao tác không bao giờ xong: "draining" chờ, phiên vẫn chạy; "Dừng ngay" (offline) thì ra liền.
void stop_now_takes_out_a_stuck_bot() {
    Rig rig;
    rig.store.one_at_a_time = true;
    rig.finish_after = 1 << 30;
    int waits = 0, polls = 0;
    rig.pool.each = [&] {
        if (!rig.brain || rig.brain->ticks < 2) return;
        if (++waits == 1) { rig.store.records[0].desired = "draining"; polls = rig.conn()->polls; }
        if (waits == 300) {
            CHECK(rig.store.released == 0 && rig.conn()->closes == 0);   // còn chờ
            CHECK(rig.conn()->polls > polls + 200);                      // vẫn đọc gói, giữ nhịp tim
            rig.store.records[0].desired = "offline";
        }
    };
    rig.pool.stop_when = [&] { return rig.store.released == 1; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out && waits >= 300);
    CHECK(rig.store.open == "indeterminate" && rig.brain && rig.brain->started == 1);
}

// Đang chờ dừng mà người vận hành bấm Chạy: chơi tiếp trên cùng phiên.
void draining_can_be_cancelled() {
    Rig rig;
    rig.store.one_at_a_time = true;
    rig.finish_after = 400;
    int waits = 0;
    rig.pool.each = [&] {
        if (!rig.brain || rig.brain->ticks < 2) return;
        if (++waits == 1) rig.store.records[0].desired = "draining";
        if (waits == 250) rig.store.records[0].desired = "online";
    };
    rig.pool.stop_when = [&] { return rig.brain && rig.brain->started >= 2; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out && waits >= 250);
    CHECK(rig.pool.opened.size() == 1 && rig.store.acquired == 1);
}

// Bot đã ra ngoài game: không còn gì để chờ, dừng ngay dù thao tác cũ còn treo.
void draining_does_not_wait_for_a_dead_session() {
    Rig rig;
    rig.store.one_at_a_time = true;
    rig.finish_after = 1 << 30;
    rig.pool.each = [&] {
        if (!rig.conn() || !rig.brain || rig.brain->ticks < 2) return;
        if (!rig.conn()->finished) rig.conn()->drop_next_poll = true;
        else rig.store.records[0].desired = "draining";
    };
    rig.pool.stop_when = [&] { return rig.store.released == 1; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out && rig.store.open == "indeterminate");
}

// Vòng đời phiên: role_loaded; đổi map trong phiên (on_map_change ghi lý do theo region_entry, on_region_entered hỏi
// bộ não), không bao giờ kết thúc phiên vì đổi map.
void session_lifecycle() {
    Rig rig;
    int step = 0;
    bool role_true = false, role_false = false;
    rig.pool.each = [&] {
        auto* conn = rig.conn();
        if (!conn || !rig.brain || rig.brain->ticks < 1 || step > 0) return;
        step = 1;
        const auto id = conn->identity();
        auto& h = conn->hooks;
        role_true = h.on_role_loaded(id);
        rig.brain->role_ok = false;
        role_false = !h.on_role_loaded(id);
        rig.brain->role_ok = true;
        h.on_map_change(id, 5);                                    // bộ não không chờ: lý do server
        h.on_region_entered(id);
        rig.brain->entry = c::RegionEntry{id, 5, "portal"};
        h.on_map_change(id, 5);                                    // bộ não chờ đúng map: lý do portal
        h.on_region_entered(id);                                   // true: main-portal-region=PASS
        rig.brain->region_ok = false;
        rig.brain->entry.reset();
        h.on_map_change(id, 6);
        h.on_region_entered(id);                                   // false: server tự chuyển, vẫn giữ phiên
    };
    rig.pool.stop_when = [&] { return step == 1; };
    std::ostringstream out;
    auto* old = std::cout.rdbuf(out.rdbuf());
    const int code = rig.run();
    std::cout.rdbuf(old);
    CHECK(code == 0);
    CHECK(!rig.pool.timed_out);
    if (!rig.brain || !rig.conn()) { ++failures; return; }
    CHECK(role_true && role_false && rig.brain->role_loads == 2);
    CHECK(rig.brain->seen_trace == &rig.traces.bots["b1"]);
    CHECK(rig.brain->region_enters == 3);
    const auto log = out.str();
    CHECK(log.find("cause=server generation=1") != std::string::npos);
    CHECK(log.find("cause=portal generation=1") != std::string::npos);
    CHECK(std::count(log.begin(), log.end(), '\n') > 0 && log.find("main-portal-region=PASS role=7") != std::string::npos);
    // Phiên chỉ kết thúc một lần, lúc worker dừng (operator_stop), không phải vì đổi map.
    CHECK(rig.conn()->ends.empty() && rig.conn()->closes == 1);
}

// Thư mục config hành vi thật (open_behavior_files) với schema nhỏ một khóa; file ghi kiểu nguyên tử như manager.
namespace fs = std::filesystem;
struct BehaviorDir {
    fs::path dir;
    std::unique_ptr<c::BehaviorFiles> files;
    explicit BehaviorDir(const std::string& name)
        : dir(fs::temp_directory_path() / ("ktmbot-worker-" + name + "-" + std::to_string(::getpid()))) {
        fs::remove_all(dir);
        put("behavior.schema.json", R"({"x-version": 31, "type": "object", "additionalProperties": false,
  "x-groups": [{"id": "a", "label": "A"}],
  "properties": {"n": {"type": "integer", "x-group": "a", "x-kind": "behavior", "x-label": "Số", "description": "Số.",
                       "minimum": 0, "maximum": 50},
                 "activity_main_quest": {"type": "boolean", "x-group": "a", "x-kind": "behavior", "x-label": "Chính tuyến",
                                         "description": "Chính tuyến."}}})");
        put("behavior.default.json", R"({"n": 2, "activity_main_quest": false})");
        std::vector<c::BehaviorProblem> problems;
        files = c::open_behavior_files(dir.string(), problems);
        CHECK(files && problems.empty());
    }
    ~BehaviorDir() { fs::remove_all(dir); }
    void put(const std::string& rel, const std::string& text) {
        const auto path = dir / rel;
        fs::create_directories(path.parent_path());
        const auto tmp = path.string() + ".tmp";
        std::ofstream(tmp, std::ios::binary) << text;
        fs::rename(tmp, path);
    }
};
// Gom stdout của worker để kiểm dòng behavior-config=.
struct Capture {
    std::ostringstream text;
    std::streambuf* old = std::cout.rdbuf(text.rdbuf());
    ~Capture() { std::cout.rdbuf(old); }
    std::string str() const { return text.str(); }
    std::size_t count(const std::string& needle) const {
        std::size_t n = 0;
        const auto t = text.str();
        for (auto at = t.find(needle); at != std::string::npos; at = t.find(needle, at + 1)) ++n;
        return n;
    }
};
using Clock = std::chrono::steady_clock;
double seconds_since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

// Config sai: không xin lease, không dựng bộ não, bot config_invalid, log INVALID một lần cho tới khi file đổi;
// sửa file thì bot được nhận và bộ não có config trước nhịp đầu.
void behavior_invalid_blocks_lease() {
    BehaviorDir files("invalid");
    files.put("bots/b1.json", R"({"n": 99})");
    Rig rig;
    rig.behavior = files.files.get();
    const auto begin = Clock::now();
    bool fixed = false;
    int acquired_before_fix = -1, factory_before_fix = -1;
    std::size_t invalid_before_fix = 0;
    Capture out;
    rig.pool.each = [&] {
        if (!fixed && seconds_since(begin) > 1.3) {
            acquired_before_fix = rig.store.acquired;
            factory_before_fix = rig.factory_calls;
            invalid_before_fix = out.count("behavior-config=INVALID bot=b1");
            fixed = true;
            files.put("bots/b1.json", R"({"n": 7})");
        }
    };
    rig.pool.stop_when = [&] { return rig.brain && rig.brain->ticks >= 1; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(acquired_before_fix == 0 && factory_before_fix == 0);
    CHECK(invalid_before_fix == 1);                  // lặp lại mỗi 400 ms nhưng file không đổi: không báo lại
    CHECK(out.str().find("behavior-config=INVALID bot=b1 origin=bot:b1 key=n reason=n phải từ 0 đến 50") !=
          std::string::npos);
    CHECK(std::find(rig.store.statuses.begin(), rig.store.statuses.end(), "config_invalid") != rig.store.statuses.end());
    CHECK(rig.store.acquired == 1 && rig.factory_calls == 1);
    if (!rig.brain) { ++failures; return; }
    CHECK(rig.brain->configs == 1 && rig.brain->config && rig.brain->config->integer("n") == 7);
    CHECK(index_of("behavior-config") >= 0 && index_of("behavior-config") < index_of("tick"));
    CHECK(out.str().find("behavior-config=APPLIED bot=b1 sha=" + rig.brain->config->sha()) != std::string::npos);
}

// Đổi file lúc chạy: set_behavior_config trong ≤ 2 s, không mở kết nối mới; file sai giữ bản cũ và báo INVALID;
// sửa lại đúng bản đang chạy thì báo APPLIED, không gọi lại bộ não.
void behavior_reload() {
    BehaviorDir files("reload");
    Rig rig;
    rig.behavior = files.files.get();
    int phase = 0;
    Clock::time_point changed_at;
    double apply_seconds = -1;
    int configs_after_apply = 0;
    std::size_t invalid_seen = 0;
    Capture out;
    rig.pool.each = [&] {
        if (!rig.brain) return;
        if (phase == 0 && rig.brain->ticks >= 1) {
            phase = 1;
            changed_at = Clock::now();
            files.put("bots/b1.json", R"({"n": 5})");
        } else if (phase == 1 && rig.brain->config && rig.brain->config->integer("n") == 5) {
            apply_seconds = seconds_since(changed_at);
            configs_after_apply = rig.brain->configs;
            phase = 2;
            changed_at = Clock::now();
            files.put("bots/b1.json", R"({"n": "nhiều"})");
        } else if (phase == 2 && seconds_since(changed_at) > 2.2) {
            invalid_seen = out.count("behavior-config=INVALID bot=b1 origin=bot:b1 key=n");
            phase = 3;
            files.put("bots/b1.json", "{\n  \"n\": 5\n}\n");
        }
    };
    rig.pool.stop_when = [&] { return phase == 3 && out.count("behavior-config=APPLIED bot=b1") >= 3; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    if (!rig.brain) { ++failures; return; }
    CHECK(index_of("behavior-config") >= 0 && index_of("behavior-config") < index_of("tick"));
    CHECK(apply_seconds >= 0 && apply_seconds <= 2.0);
    CHECK(configs_after_apply == 2);
    CHECK(invalid_seen == 1);                          // file sai: báo một lần, giữ bản đang chạy
    CHECK(rig.brain->configs == 2 && rig.brain->config->integer("n") == 5);
    CHECK(rig.pool.opened.size() == 1 && rig.conn() && rig.conn()->ends.empty());   // không vào lại game
    CHECK(rig.store.acquired == 1);
}

// Contract bản config đang chạy (config/README.md, "Bản đang chạy"; ca 3b của PR #81): bản đầu ghi vào Store trước nhịp
// đầu; file sai thì giữ sha, values, applied_ms của bản đang chạy và đặt file_ok = false kèm lỗi; sửa lại đúng bản đó
// thì file_ok = true; dừng thì xóa đúng dòng của worker này.
void behavior_running_reported() {
    BehaviorDir files("running");
    Rig rig;
    rig.behavior = files.files.get();
    int phase = 0;
    std::optional<c::RunningBehavior> first, invalid, fixed;
    std::string first_sha, first_json;
    Capture out;
    rig.pool.each = [&] {
        if (!rig.brain || !rig.brain->config) return;
        if (phase == 0 && rig.brain->ticks >= 1) {
            first = rig.store.running;
            first_sha = rig.brain->config->sha();
            first_json = rig.brain->config->json();
            phase = 1;
            files.put("bots/b1.json", R"({"n": "nhiều"})");
        } else if (phase == 1 && out.count("behavior-config=INVALID bot=b1") >= 1) {
            invalid = rig.store.running;
            phase = 2;
            files.put("bots/b1.json", "{}\n");
        } else if (phase == 2 && out.count("behavior-config=APPLIED bot=b1") >= 2) {
            fixed = rig.store.running;
            phase = 3;
        }
    };
    rig.pool.stop_when = [&] { return phase == 3; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(index_of("running-put") >= 0 && index_of("running-put") < index_of("tick"));   // trước nhịp đầu
    CHECK(first && first->bot == "b1" && first->worker == "wk-test");
    CHECK(first && first->sha == first_sha && first->values == first_json && first->file_ok && first->problems == "[]");
    CHECK(first && first->applied_ms > 0 && first->checked_ms >= first->applied_ms);
    CHECK(invalid && first && invalid->sha == first->sha && invalid->values == first->values &&
          invalid->applied_ms == first->applied_ms);                                   // vẫn chạy bản cũ
    CHECK(invalid && !invalid->file_ok && invalid->problems.find("\"key\":\"n\"") != std::string::npos &&
          invalid->problems.find("\"origin\":\"bot:b1\"") != std::string::npos);
    CHECK(fixed && first && fixed->file_ok && fixed->problems == "[]" && fixed->sha == first->sha &&
          fixed->applied_ms == first->applied_ms);
    CHECK(rig.brain && rig.brain->configs == 1);                                       // không gọi lại bộ não
    CHECK(std::find(rig.store.running_clears.begin(), rig.store.running_clears.end(),
                    std::pair<std::string, std::string>{"b1", "wk-test"}) != rig.store.running_clears.end());
    CHECK(!rig.store.running);                                                         // dừng thì xóa
}

// Kho bận lúc ghi bản đang chạy (KiemTheMobile#275): bot vẫn chạy, dòng đó được ghi ở nhịp sau, không báo lỗi.
void behavior_running_written_after_busy() {
    BehaviorDir files("running-busy");
    Rig rig;
    rig.behavior = files.files.get();
    rig.store.running_busy = 2;
    std::optional<c::RunningBehavior> seen;
    Capture out;
    rig.pool.stop_when = [&] { seen = rig.store.running; return seen && rig.brain && rig.brain->ticks > 1; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out && seen && seen->bot == "b1");
    CHECK(out.count("behavior-running=FAIL") == 0 && rig.store.acquired == 1);
}

// hard_deny của world thắng file bot: đang chặn thì bot không làm chính tuyến dù file bot bật, gỡ thì làm lại;
// đặt lại lúc đang chạy thì dừng ngay, không vào lại game.
void world_hard_deny_stops_main_quest() {
    BehaviorDir files("harddeny");
    files.put("bots/b1.json", R"({"activity_main_quest": true})");
    Rig rig;
    rig.behavior = files.files.get();
    rig.store.config["hard_deny"] = {"pvp, main_quest", "world:w1"};
    int phase = 0;
    std::optional<c::RunningBehavior> denied, allowed;
    Capture out;
    rig.pool.each = [&] {
        if (!rig.brain || !rig.brain->config) return;
        if (phase == 0 && out.count("activity=none bot=b1") == 1) {
            CHECK(!rig.brain->config->flag("activity_main_quest"));
            CHECK(rig.brain->config->origin("activity_main_quest") == "world:w1");
            CHECK(out.count("activity=main_quest bot=b1") == 0);
            denied = rig.store.running;
            rig.store.config.erase("hard_deny");
            phase = 1;
        } else if (phase == 1 && out.count("activity=main_quest bot=b1") == 1) {
            CHECK(rig.brain->config->flag("activity_main_quest"));
            CHECK(rig.brain->config->origin("activity_main_quest") == "bot:b1");
            allowed = rig.store.running;
            rig.store.config["hard_deny"] = {"main_quest", "world:w1"};
            phase = 2;
        } else if (phase == 2 && out.count("activity=none bot=b1") == 2) {
            phase = 3;
        }
    };
    rig.pool.stop_when = [&] { return phase == 3; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(denied && denied->values.find(R"("activity_main_quest":{"value":false,"origin":"world:w1"})") !=
                        std::string::npos);
    CHECK(allowed && allowed->values.find(R"("activity_main_quest":{"value":true,"origin":"bot:b1"})") !=
                         std::string::npos);
    CHECK(denied && allowed && denied->sha == allowed->sha);
    CHECK(rig.pool.opened.size() == 1 && rig.conn() && rig.conn()->ends.empty());
}

// Thiếu mật khẩu thì không chạy.
void missing_password() {
    unsetenv("KTM_BOT_PASSWORD");
    Rig rig;
    CHECK(rig.run() == 1);
    CHECK(rig.store.acquired == 0);
}
} // namespace

// Gói 104 lúc bắt tay (session chuyển qua on_frame): chỉ tới FrameSink để kênh xem bắt đầu phiên, bộ não không
// observe (nó đã nhận role qua on_role_loaded). Các khung sau vẫn tới cả hai, đúng thứ tự.
void role_frame_reaches_sink_only() {
    Rig rig;
    rig.pool.initial_frames = {104, 7};
    rig.pool.stop_when = [&] { return rig.brain && rig.brain->ticks >= 3; };
    CHECK(rig.run() == 0);
    CHECK(index_of("observe:104") < 0);
    const long s104 = index_of("sink:s2b:104"), o7 = index_of("observe:7"), s7 = index_of("sink:s2b:7");
    CHECK(s104 >= 0 && s104 < o7 && o7 < s7);
    CHECK(std::count(g_log.begin(), g_log.end(), "sink:s2b:104") == 1);
}

// Đo độ trễ (KiemTheMobile#452): tắt thì không ghi; bật thì mỗi ý định một dòng, số khớp độ trễ đặt trước.
std::vector<std::string> latency_run(const std::filesystem::path& file, bool drop) {
    using Phase = c::RequestPhase;
    Rig rig;
    rig.steps = {{"op.ok", Phase::confirmed, 120}, {"op.no", Phase::rejected, 40}, {"b1.move", Phase::superseded, 20},
                 {"b1.move", Phase::confirmed, 30}, {"op.late", Phase::indeterminate, 80, 60}, {"op.unsent", Phase::rejected, 10},
                 {"op.open", Phase::confirmed, -1}};
    rig.steps[2].predicted = rig.steps[3].predicted = true;
    rig.steps[4].reconcile = true;
    rig.steps[5].send = false;
    std::optional<std::chrono::steady_clock::time_point> opened;
    bool dropped = false;
    rig.pool.each = [&] {
        if (!rig.brain || rig.brain->step < 6) return;
        if (!opened) opened = std::chrono::steady_clock::now();
        if (drop && !dropped && std::chrono::steady_clock::now() - *opened >= std::chrono::milliseconds(50))
            dropped = rig.conn()->drop_next_poll = true;
    };
    rig.pool.stop_when = [&] { return opened && (!drop || (dropped && !rig.conn()->drop_next_poll)); };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    std::vector<std::string> out;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) out.push_back(line);
    return out;
}
void latency_measured() {
    const auto file = std::filesystem::temp_directory_path() / ("ktmbot-run-latency-" + std::to_string(getpid()) + ".jsonl");
    std::filesystem::remove(file);
    unsetenv("KTM_BOT_LATENCY_FILE");
    CHECK(latency_run(file, true).empty() && !std::filesystem::exists(file));
    setenv("KTM_BOT_LATENCY_FILE", file.c_str(), 1);
    const auto lines = latency_run(file, true);
    struct Want { const char *op, *result; double ms; const char* extra; };
    const Want wants[] = {{"op.ok", "confirmed", 120, ""}, {"op.no", "rejected", 40, ""},
                          {"b1.move", "superseded", 20, ",\"evidence\":\"client-prediction\""},
                          {"b1.move", "confirmed", 30, ",\"evidence\":\"client-prediction\""}, {"op.late", "timeout", 80, ""},
                          {"op.unsent", "rejected", -1, ""}, {"op.open", "disconnect", 50, ",\"cause\":\"network\""},
                          {"session", "disconnect", -1, ",\"cause\":\"network\""}};
    CHECK(lines.size() == std::size(wants));
    for (std::size_t i = 0; i < std::min(lines.size(), std::size(wants)); ++i) {
        const auto& w = wants[i];
        const std::string head = std::string("\"bot\":\"b1\",\"op\":\"") + w.op + "\",\"result\":\"" + w.result + "\",\"latency_ms\":";
        const auto at = lines[i].find(head);
        const auto value = at == std::string::npos ? "" : lines[i].substr(at + head.size());
        // Không bao giờ nhỏ hơn độ trễ đặt trước; dư vì nhịp vòng worker, nới rộng cho máy CI bận.
        const double ms = w.ms < 0 || value.empty() ? 0 : std::strtod(value.c_str(), nullptr);
        const bool right = w.ms < 0 ? value.starts_with("null") : ms >= w.ms - 1 && ms < w.ms + 150;
        if (at == std::string::npos || !right || !lines[i].ends_with(std::string(w.extra) + "}")) {
            ++failures;
            std::cerr << "FAIL latency line " << i << ": " << lines[i] << "\n";
        }
        if (w.ms >= 0) std::cout << "latency " << w.op << " " << w.result << " set=" << w.ms << " measured=" << ms << "\n";
    }
    std::filesystem::remove(file);
    // Người vận hành tắt: sáu ý định đã có kết quả, ý định đang mở và phiên không bị tính là rớt mạng.
    const auto stopped = latency_run(file, false);
    CHECK(stopped.size() == 6);
    for (const auto& line : stopped) CHECK(line.find("disconnect") == std::string::npos);
    std::filesystem::remove(file);
    unsetenv("KTM_BOT_LATENCY_FILE");
}

int main() {
    // Mật khẩu giả dựng lúc chạy, không phải bí mật.
    const std::string password = std::string("pw") + "-" + "fake" + std::to_string(1234);
    setenv("KTM_BOT_PASSWORD", password.c_str(), 1);
    setenv("KTM_BOT_OBSERVE_GAMEPLAY", "1", 1);
    lease_open_tick_frames_and_signal(password);
    role_frame_reaches_sink_only();
    lease_lost();
    network_drop_waits_for_operator();
    config_change();
    desired_offline();
    draining_finishes_the_action_in_hand();
    stop_now_takes_out_a_stuck_bot();
    draining_can_be_cancelled();
    draining_does_not_wait_for_a_dead_session();
    session_lifecycle();
    behavior_invalid_blocks_lease();
    behavior_reload();
    behavior_running_reported();
    behavior_running_written_after_busy();
    world_hard_deny_stops_main_quest();
    latency_measured();
    missing_password();
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "worker run test PASS\n";
    return 0;
}
