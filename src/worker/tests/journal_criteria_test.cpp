// Tiêu chí xong của PR cài đặt nhật ký trong worker (contract nhat-ky-bot, src/worker/AGENTS.md mục "Nhật ký"). Chạy
// ở mọi lần build (PR cài đặt đã bỏ cờ KTMBOT_JOURNAL_CRITERIA). Store, ConnectionPool, Brain, TraceBook
// giả chép từ tests/run_test.cpp; JournalBook giả ghi lại mọi lần gọi theo thứ tự.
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
#include <stdexcept>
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
    bool throw_on_intent = false;
    bool start_gameplay_intent(const c::ProtocolRequest&, const c::Lease& l, const std::string&) override {
        if (throw_on_intent) throw std::runtime_error("disk full");
        ++intents; intent_epoch = l.epoch; return true;
    }
    bool finish_gameplay_intent(const c::ProtocolOutcome&, const c::SessionIdentity&, const c::Lease&,
                                const std::string&, bool) override { return true; }
    std::vector<ktmbot::contracts::OpenIntent> open_intents(const std::string&) override { return {}; }
    std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string&) override { return {}; }
    std::int64_t audit_count() override { return 0; }
    // Contract bản config đang chạy: ghi lại để ca behavior_running_reported kiểm.
    std::optional<c::RunningBehavior> running;
    std::vector<std::pair<std::string, std::string>> running_clears;
    std::map<std::string, std::string> memory(const std::string&) override { return {}; }
    bool put_memory(const std::string&, const c::Lease&, const std::string&, const std::string&) override { return true; }
    void put_running_behavior(const c::RunningBehavior& r) override { g_log.push_back("running-put"); running = r; }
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
    int throw_at = 0;                      // ném ở nhịp thứ n (0 = không)
    c::TickResult tick(c::GameIo& io) override {
        ++ticks;
        tick_trace = io.trace;
        g_log.push_back("tick");
        if (send_once && io.budget.worker_owns_lease) {
            send_once = false;
            c::ProtocolRequest req{io.budget.session, "test", "i1", io.now_ms + 1000, true};
            (void)io.start(req, "before");
            const std::uint8_t body[] = {9, 9};
            (void)io.send(55, body);
            c::ProtocolOutcome done{req, c::RequestPhase::confirmed, true, true};
            (void)io.finish(done, io.budget.session, "server=ok", false);
        }
        if (throw_at && ticks == throw_at) throw std::runtime_error("tick boom");
        if (std::size_t(ticks) <= script.size()) return script[std::size_t(ticks) - 1];
        return c::TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& f, const ktmcore::session::WorldEvent&, const c::GameIo&) override {
        g_log.push_back("observe:" + std::to_string(f.command));
    }
    void interrupted(const c::FinishIntent&) override { ++interrupts; g_log.push_back("interrupted"); }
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


// Mọi lần gọi sổ nhật ký, theo thứ tự: "hide:<chuỗi>", "limits:<ngày>:<byte>", "record:<loại>:<sự kiện>:<nội dung>".
std::vector<std::string> g_journal;
struct FakeJournal : c::BotJournal {
    void record(c::JournalKind kind, std::string_view event, std::string_view text) override {
        g_journal.push_back("record:" + std::string(c::journal_kind_name(kind)) + ":" + std::string(event) + ":" +
                            std::string(text));
    }
    void hide(std::string_view secret) override { g_journal.push_back("hide:" + std::string(secret)); }
    void limits(const c::JournalLimits& l) override {
        g_journal.push_back("limits:" + std::to_string(l.keep_days) + ":" + std::to_string(l.max_bytes));
    }
    void flush() override {}
};
struct FakeJournals : c::JournalBook {
    std::map<std::string, FakeJournal> bots;
    c::BotJournal& bot(const std::string& id) override { return bots[id]; }
    void flush_all() override {}
};
long first(const std::string& prefix) {
    for (std::size_t i = 0; i < g_journal.size(); ++i) if (g_journal[i].rfind(prefix, 0) == 0) return long(i);
    return -1;
}
std::size_t count(const std::string& prefix) {
    return std::size_t(std::count_if(g_journal.begin(), g_journal.end(), [&](const std::string& l) { return l.rfind(prefix, 0) == 0; }));
}
bool any_contains(const std::string& needle) {
    return std::any_of(g_journal.begin(), g_journal.end(), [&](const std::string& l) { return l.find(needle) != std::string::npos; });
}

struct Rig {
    FakeStore store;
    FakePool pool;
    FakeTraces traces;
    FakeTap tap;
    std::vector<std::unique_ptr<FakeBrain>> brains;
    FakeBrain* brain = nullptr;
    std::vector<c::TickResult> script;
    int throw_at = 0;
    FakeJournals journals;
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
                brain->throw_at = throw_at;
                return std::unique_ptr<c::Brain>(std::make_unique<BrainProxy>(brain));
            },
            traces, "wk-test", &tap, behavior, &journals};
        return worker::run(std::move(ports), "w1");
    }
    FakeConnection* conn() { return pool.opened.empty() ? nullptr : pool.opened.back(); }
};


namespace fs = std::filesystem;
struct BehaviorDir {
    fs::path dir;
    std::unique_ptr<c::BehaviorFiles> files;
    explicit BehaviorDir(const std::string& name)
        : dir(fs::temp_directory_path() / ("ktmbot-worker-" + name + "-" + std::to_string(::getpid()))) {
        fs::remove_all(dir);
        put("behavior.schema.json", R"({"x-version": 22, "type": "object", "additionalProperties": false,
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

const std::string kSchema = R"({"x-version": 22, "type": "object", "additionalProperties": false,
  "x-groups": [{"id": "a", "label": "A"}, {"id": "ky_thuat", "label": "Nâng cao"}],
  "properties": {"n": {"type": "integer", "x-group": "a", "x-kind": "behavior", "x-label": "Số", "description": "Số.",
                       "minimum": 0, "maximum": 50},
                 "journal_keep_days": {"type": "integer", "x-group": "ky_thuat", "x-kind": "technical", "x-label": "Giữ",
                                       "description": "Giữ.", "minimum": 1, "maximum": 365},
                 "journal_max_mb": {"type": "integer", "x-group": "ky_thuat", "x-kind": "technical", "x-label": "Dung lượng",
                                    "description": "Dung lượng.", "minimum": 1, "maximum": 4096}}})";
void journal_schema(BehaviorDir& files) {
    files.put("behavior.schema.json", kSchema);
    files.put("behavior.default.json", R"({"n": 2, "journal_keep_days": 3, "journal_max_mb": 5})");
    std::vector<c::BehaviorProblem> problems;
    files.files = c::open_behavior_files(files.dir.string(), problems);
    CHECK(files.files && problems.empty());
}

// Giới hạn từ config trước mọi dòng; mật khẩu bị che trước mọi dòng và không có trong text; có ý định và kết quả.
void intents_results_limits_and_secret(const std::string& password) {
    BehaviorDir files("journal-main");
    journal_schema(files);
    g_journal.clear();
    Rig rig;
    rig.behavior = files.files.get();
    rig.pool.stop_when = [&] { return rig.brain && rig.brain->ticks >= 3; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    const long hide = first("hide:" + password), limits = first("limits:3:5242880"),
               config = first("record:config:journal-limits:keep_days=3 max_mb=5 sha="), any = first("record:");
    CHECK(hide >= 0 && limits >= 0 && config >= 0);
    CHECK(limits < any);                                // limits() trước mọi record
    CHECK(config == any);                               // dòng đầu của bot là giới hạn nhật ký
    CHECK(hide < any);
    const long intent = first("record:intent:test:id=i1 admitted=1 allowed-ms=");
    const long result = first("record:result:test:id=i1 phase=confirmed evidence=server reconciled=0 saved=1 result=\"server=ok\"");
    CHECK(intent > config && result > intent);
    CHECK(any_contains("before=\"before\""));
    for (const auto& l : g_journal) CHECK(l.rfind("hide:", 0) == 0 || l.find(password) == std::string::npos);
    CHECK(count("record:intent:") == 1 && count("record:result:") == 1);
    // Phiên: worker ghi thẳng, mỗi sự kiện một dòng, sau dòng giới hạn.
    // Sau #107 nội dung trùng từng chữ với dòng bot-session= (có thêm account=).
    CHECK(count("record:session:bot-session:login-start bot=b1 world=w1 account=") == 1);
    CHECK(any_contains("bot-session:login-start bot=b1 world=w1 account=") && any_contains(" cause=operator_start"));
    CHECK(count("record:session:bot-session:login-ok bot=b1 ") == 1);
    CHECK(first("record:session:bot-session:login-start") > config &&
          first("record:session:bot-session:login-ok") > first("record:session:bot-session:login-start"));
    CHECK(count("record:session:bot-session:logout bot=b1 ") == 1);   // dừng sạch lúc SIGTERM
}

// Đổi config của bot: limits gọi lại với giá trị mới và có dòng config mới; config không đổi hai khóa thì không gọi.
void limits_follow_config() {
    BehaviorDir files("journal-reload");
    journal_schema(files);
    g_journal.clear();
    Rig rig;
    rig.behavior = files.files.get();
    int phase = 0;
    Clock::time_point changed_at;
    rig.pool.each = [&] {
        if (!rig.brain) return;
        if (phase == 0 && rig.brain->ticks >= 1) { phase = 1; files.put("bots/b1.json", R"({"n": 9})"); changed_at = Clock::now(); }
        else if (phase == 1 && rig.brain->config && rig.brain->config->integer("n") == 9) {
            phase = 2; files.put("bots/b1.json", R"({"n": 9, "journal_keep_days": 7})"); changed_at = Clock::now();
        }
    };
    rig.pool.stop_when = [&] { return phase == 2 && count("limits:7:") >= 1; };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(count("limits:3:5242880") == 1);              // n đổi: giới hạn giữ nguyên, không gọi lại
    CHECK(count("limits:7:5242880") == 1);
    CHECK(first("record:config:journal-limits:keep_days=7 max_mb=5 sha=") > first("limits:7:"));
}

// Không có config hành vi (test không chơi gameplay): không gọi limits, vẫn ghi ý định.
void no_behavior_no_limits() {
    g_journal.clear();
    Rig rig;
    rig.pool.stop_when = [&] { return rig.brain && rig.brain->ticks >= 2; };
    CHECK(rig.run() == 0);
    CHECK(count("limits:") == 0);
    CHECK(count("record:intent:test:") == 1);
}

// Ngoại lệ ở tick và Store ném khi ghi ý định: dòng error worker-error có nơi xảy ra và lý do.
void errors_are_recorded() {
    g_journal.clear();
    {
        Rig rig;
        rig.throw_at = 2;
        rig.pool.stop_when = [&] { return any_contains("tick boom"); };
        CHECK(rig.run() == 0);
        CHECK(!rig.pool.timed_out);
        CHECK(first("record:error:worker-error:where=tick reason=\"tick boom\"") >= 0);
    }
    g_journal.clear();
    {
        Rig rig;
        rig.store.throw_on_intent = true;
        rig.pool.stop_when = [&] { return any_contains("disk full"); };
        CHECK(rig.run() == 0);
        CHECK(!rig.pool.timed_out);
        CHECK(first("record:error:worker-error:where=store reason=\"disk full\"") >= 0);
    }
}
} // namespace

int main() {
    // Mật khẩu giả dựng lúc chạy, không phải bí mật.
    const std::string password = std::string("pw") + "-" + "fake" + std::to_string(5678);
    setenv("KTM_BOT_PASSWORD", password.c_str(), 1);
    setenv("KTM_BOT_OBSERVE_GAMEPLAY", "1", 1);
    intents_results_limits_and_secret(password);
    limits_follow_config();
    no_behavior_no_limits();
    errors_are_recorded();
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "worker journal criteria PASS\n";
    return 0;
}
