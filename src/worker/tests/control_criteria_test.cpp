// Tiêu chí xong của contract người điều khiển bot (KiemTheMobile#294) cho worker: src/worker/AGENTS.md, mục cùng tên.
// Kết nối, bộ não, kho và người xem là giả theo contract; vòng run() là thật.
#include "../contract/worker.hpp"
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace ktmbot;
namespace c = ktmbot::contracts;
namespace s = ktmcore::serialization;
using Kind = c::ControlRequest::Kind;
using Code = c::ControlCode;
using State = c::ControlState;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

struct Store : c::Store {
    c::BotRecord record{"b1", "w1", "", "ac01", "", "online", "offline", 7};
    std::vector<std::string> statuses;
    std::optional<std::string> open;           // thao tác chưa có kết quả
    void register_bot(const c::BotRecord&) override {}
    std::optional<c::BotRecord> bot(const std::string&) override { return record; }
    std::vector<c::BotRecord> bots(const std::string&) override { return {record}; }
    void desired(const std::string&, const std::string& v) override { record.desired = v; }
    bool update_role(const std::string&, std::int64_t) override { return true; }
    void mark_status(const std::string&, const std::string& st) override { statuses.push_back(st); }
    c::Lease acquire(const std::string&, const std::string& worker, std::int64_t, std::int64_t) override { return {worker, 42, 0, true}; }
    bool renew(const std::string&, const c::Lease&, std::int64_t) override { return true; }
    bool holds(const std::string&, const c::Lease& l) override { return l.epoch == 42; }
    void release(const std::string&, const c::Lease&) override {}
    void config_set(const std::string&, const std::string&, const std::string&, const std::string&, const std::string&, bool) override {}
    void config_unset(const std::string&, const std::string&, const std::string&, const std::string&) override {}
    void config_rollback(std::int64_t) override {}
    std::map<std::string, c::ConfigValue> effective(const c::BotRecord&) override { return {}; }
    bool start_gameplay_intent(const c::ProtocolRequest& r, const c::Lease&, const std::string&) override { open = r.intent_id; return true; }
    bool finish_gameplay_intent(const c::ProtocolOutcome&, const c::SessionIdentity&, const c::Lease&, const std::string&, bool) override {
        open.reset();
        return true;
    }
    std::vector<c::OpenIntent> open_intents(const std::string&) override { return {}; }
    std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string&) override {
        if (!open) return {};
        return {{*open, "pending"}};
    }
    std::int64_t audit_count() override { return 0; }
    std::map<std::string, std::string> memory(const std::string&) override { return {}; }
    bool put_memory(const std::string&, const c::Lease&, const std::string&, const std::string&) override { return true; }
    void put_running_behavior(const c::RunningBehavior&) override {}
    void clear_running_behavior(const std::string&, const std::string&) override {}
};

struct Connection : c::GameConnection {
    c::ConnectionConfig config;
    c::ConnectionHooks hooks;
    c::ConnectionPhase current = c::ConnectionPhase::offline;
    c::ConnectionMetrics stats;
    ktmcore::session::Receiver rx;
    s::Schema catalog;
    std::optional<c::SessionEnd> finished;
    std::vector<int> relayed;                  // command người điều khiển đã gửi được
    int settles = 0, settle_after = 3, pulses = 0, answers = 0;
    bool transfer = false;                     // server đã gửi 162 mà chưa ai trả lời
    bool drop = false, feed = false;           // feed: mỗi poll một gói server
    explicit Connection(c::ConnectionConfig cfg) : config(std::move(cfg)) {
        rx.world.bind({{1, {s::Value{std::int64_t(7)}}}, {12, {s::Value{std::int64_t(38)}}}, {13, {s::Value{std::int64_t(4254)}}},
                       {14, {s::Value{std::int64_t(4307)}}}, {16, {s::Value{std::int64_t(100)}}}});
    }
    c::SessionIdentity identity() const override { return {config.bot_id, config.world_id, 7, config.lease_epoch, 1}; }
    void set_hooks(c::ConnectionHooks h) override { hooks = std::move(h); }
    c::CoreStateView view() const override { return {identity(), &rx.world, 1, current != c::ConnectionPhase::online}; }
    void poll(std::uint64_t, const OnFrame& on_frame) override {
        if (finished) return;
        if (current == c::ConnectionPhase::offline) {
            current = c::ConnectionPhase::connecting;
            if (hooks.on_role_loaded && !hooks.on_role_loaded(identity())) return end({});
            current = c::ConnectionPhase::online;
            if (hooks.on_online) hooks.on_online(identity());
            return;
        }
        if (drop) return end({c::SessionEndCause::server_closed, "server đóng kết nối", 0});
        if (feed) on_frame({600, {1}}, {});
    }
    c::ConnectionPhase phase() const override { return current; }
    const c::ConnectionMetrics& metrics() const override { return stats; }
    bool transmit(const s::Frame&) override { return true; }
    std::size_t queued_bytes() const override { return 0; }
    bool tick_scene(std::uint64_t, std::uint64_t) override { ++pulses; return true; }
    c::ControlCode relay(std::span<const std::uint8_t> p) override {
        if (p.size() < 2) return Code::malformed;
        const int command = p[0] | (p[1] << 8);
        if (c::control_packet_rule(command) == c::PacketRule::forbidden) return Code::forbidden;
        relayed.push_back(command);
        return Code::none;
    }
    bool transfer_waiting() const override { return transfer; }
    bool settle_control(std::uint64_t, std::uint64_t) override {
        if (std::exchange(transfer, false)) { ++answers; return false; }
        return ++settles >= settle_after;
    }
    void end(c::SessionEnd e) override {
        if (finished) return;
        if (hooks.on_ended) hooks.on_ended(identity(), e);
        finished = std::move(e);
        current = c::ConnectionPhase::ended;
    }
    std::optional<c::SessionEnd> ended() const override { return finished; }
    void close() override { end({c::SessionEndCause::operator_stop, "bot dừng", 0}); }
    ktmcore::session::Receiver& receiver() override { return rx; }
    const s::Schema& schema() const override { return catalog; }
};

struct Pool : c::ConnectionPool {
    std::vector<Connection*> opened;
    std::function<bool()> step;                // mỗi vòng worker; true thì dừng worker
    bool stopped = false, timed_out = false;
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    std::unique_ptr<c::GameConnection> open(const c::ConnectionConfig& cfg) override {
        auto one = std::make_unique<Connection>(cfg);
        opened.push_back(one.get());
        return one;
    }
    std::size_t pending_auth() const override { return 0; }
    void wait(int) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (stopped) return;
        timed_out = std::chrono::steady_clock::now() - begin > std::chrono::seconds(8);
        if (step() || timed_out) { stopped = true; std::raise(SIGTERM); }
    }
};

// Bộ não giả: mở một thao tác rồi giữ tới khi hold = false. calls ghi thứ tự các lần worker gọi.
struct BrainState { bool hold = true, wants = true, busy_seen = false, fail = false; int ticks = 0, observed = 0, starts = 0; std::vector<std::string> calls; };
struct Brain : c::Brain {
    BrainState& b;
    std::optional<c::ProtocolRequest> pending;
    explicit Brain(BrainState& state) : b(state) {}
    c::TickResult tick(c::GameIo& io) override {
        ++b.ticks;
        if (b.calls.empty() || b.calls.back() != "tick") b.calls.push_back("tick");
        if (b.fail) return c::TickResult::failed;
        if (pending) {
            if (b.hold) return c::TickResult::working;
            CHECK(io.finish({*pending, c::RequestPhase::confirmed, true, true}, io.view.session, "server ok", false));
            pending.reset();
            return c::TickResult::working;
        }
        if (!b.wants) return c::TickResult::idle;
        c::ProtocolRequest r{io.view.session, "economy.buy", "i" + std::to_string(b.starts + 1), io.now_ms + 60000, true};
        try {
            if (io.start(r, "")) { ++b.starts; pending = r; }
        } catch (const c::StoreBusy&) { b.busy_seen = true; throw; }
        return c::TickResult::working;
    }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override { ++b.observed; }
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {bool(pending), ""}; }
    std::string activity() const override { return "main_quest"; }
    bool scene_pulse_allowed() const override { return false; }
    bool role_loaded(const c::GameIo&) override { return true; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return false; }
    void yield_control(bool on) override { b.calls.push_back(on ? "yield" : "unyield"); }
    void control_returned(const c::GameIo& io) override {
        CHECK(io.view.server_state != nullptr);
        b.calls.push_back("returned");
    }
    void socket_closed(const c::SessionIdentity&, std::uint64_t, const c::FinishIntent&) override {}
};

struct Tap : worker::FrameTap {
    struct Sink : worker::FrameSink {
        Tap& t;
        explicit Sink(Tap& tap) : t(tap) {}
        void frame(worker::FrameDirection, int, std::span<const std::uint8_t>) override {}
        void disconnected(const std::string&) override {}
        std::vector<c::ControlRequest> take_control_requests() override { return std::exchange(t.requests, {}); }
        void control_notice(const c::ControlNotice& n) override { t.notices.push_back(n); }
    };
    std::vector<c::ControlRequest> requests;
    std::vector<c::ControlNotice> notices;
    std::unique_ptr<worker::FrameSink> open(const std::string&) override { return std::make_unique<Sink>(*this); }
    void poll() override {}
};
struct Traces : c::TraceBook {
    struct One : c::BotTracer {
        bool enabled() const override { return false; }
        void enable(bool) override {}
        void add(std::string_view, std::string_view) override {}
        void fault(std::string_view) override {}
        void flush() override {}
    } one;
    c::BotTracer& bot(const std::string&) override { return one; }
    void flush_all() override {}
};

struct Limits { int yield = 3000, grace = 3000, idle = 3000; };
struct Rig {
    Store store;
    Pool pool;
    Tap tap;
    Traces traces;
    BrainState brain;
    std::filesystem::path dir;
    std::unique_ptr<c::BehaviorFiles> files;
    std::ostringstream out;
    int at = 0;                                // bước của kịch bản
    explicit Rig(Limits l = {}, bool enabled = true) {
        char name[] = "/tmp/ktmbot-control-XXXXXX";
        if (!mkdtemp(name)) std::abort();
        dir = name;
        std::string properties;
        const std::vector<const char*> keys = enabled ? std::vector<const char*>{"control_yield_ms", "control_link_grace_ms", "control_idle_ms", "reply_ms"}
                                                      : std::vector<const char*>{"reply_ms"};
        for (const char* key : keys)
            properties += std::string(properties.empty() ? "" : ",") + "\"" + key + R"(": {"type": "integer", "x-group": "a",
              "x-kind": "behavior", "x-label": "L", "description": "D", "minimum": 1, "maximum": 3600000})";
        std::ofstream(dir / "behavior.schema.json") << R"({"x-version": )" << c::kBehaviorSchemaVersion
            << R"(, "type": "object", "additionalProperties": false, "x-groups": [{"id": "a", "label": "A"}], "properties": {)" << properties << "}}";
        if (!enabled) std::ofstream(dir / "behavior.default.json") << "{\"reply_ms\": 1000}";
        else std::ofstream(dir / "behavior.default.json") << "{\"control_yield_ms\": " << l.yield << ", \"control_link_grace_ms\": " << l.grace
            << ", \"control_idle_ms\": " << l.idle << ", \"reply_ms\": 1000}";
        std::vector<c::BehaviorProblem> problems;
        files = c::open_behavior_files(dir.string(), problems);
        CHECK(files && problems.empty());
    }
    ~Rig() { std::filesystem::remove_all(dir); }
    void run() {
        worker::WorkerPorts ports{store, pool, [this](const c::BotRecord&, const std::map<std::string, c::ConfigValue>&) {
            return std::unique_ptr<c::Brain>(std::make_unique<Brain>(brain)); }, traces, "wk-test", &tap, files.get()};
        auto* old = std::cout.rdbuf(out.rdbuf());
        CHECK(worker::run(std::move(ports), "w1") == 0);
        std::cout.rdbuf(old);
        CHECK(!pool.timed_out);
        CHECK(pool.opened.size() == 1);        // không bao giờ đăng nhập lại
    }
    Connection& conn() { return *pool.opened.at(0); }
    void ask(Kind kind, const std::string& key, int command = 0) {
        c::ControlRequest r{kind, key, "10.0.0.5", {}};
        if (kind == Kind::packet) r.packet = {std::uint8_t(command), std::uint8_t(command >> 8), 1};
        tap.requests.push_back(std::move(r));
    }
    // Thông báo trạng thái mới nhất, bỏ qua các dòng báo gói bị bỏ.
    const c::ControlNotice* last() const {
        for (auto it = tap.notices.rbegin(); it != tap.notices.rend(); ++it) if (!it->packet) return &*it;
        return nullptr;
    }
    bool is(State state, Code code = Code::none) const { const auto* n = last(); return n && n->state == state && n->code == code; }
    bool saw(State state, Code code) const {
        return std::any_of(tap.notices.begin(), tap.notices.end(), [&](const auto& n) { return !n.packet && n.state == state && n.code == code; });
    }
    bool logged(const std::string& part) const { return out.str().find(part) != std::string::npos; }
    // Bot đang giữa một thao tác thì xin điều khiển; thao tác xong thì được giao. true khi key "A" đang điều khiển.
    bool take() {
        if (at == 0 && brain.starts == 1) { ask(Kind::take, "A"); at = 1; }
        if (at == 1 && is(State::yielding)) { brain.hold = false; at = 2; }
        return at == 2 && is(State::human);
    }
};

// Xong thao tác dở mới giao; người lái thì bộ não đứng nhưng vẫn quan sát; trả lại thì dọn, lập lại kế hoạch rồi mới tick.
void hand_over_and_back() {
    Rig r;
    int ticks = 0, seen = 0, phase = 0;
    r.pool.step = [&] {
        if (r.at < 2 && r.is(State::human)) CHECK(false);      // chưa xong thao tác mà đã giao
        // Thao tác xong rồi mà còn gói 162 chờ trả lời: vẫn chưa giao, và bộ não không mở được việc mới.
        if (r.at == 1) r.conn().transfer = !r.brain.busy_seen;
        if (r.at == 2 && r.conn().transfer) { CHECK(!r.is(State::human)); r.conn().transfer = !r.brain.busy_seen; }
        if (phase == 0 && r.take()) {
            CHECK(!r.store.open);
            CHECK(r.last()->holder == "A" && r.last()->linked && r.last()->by == "10.0.0.5");
            CHECK(r.last()->map == 38 && r.last()->x == 4254 && r.last()->y == 4307);
            CHECK(r.last()->yield_ms == 3000 && r.last()->link_grace_ms == 3000 && r.last()->idle_ms == 3000);
            ticks = r.brain.ticks; seen = r.brain.observed; r.conn().feed = true;
            r.ask(Kind::packet, "A", 45009); r.ask(Kind::packet, "A", 128); r.ask(Kind::packet, "A", 1141); r.ask(Kind::packet, "B", 107);
            phase = 1;
        } else if (phase == 1 && r.brain.observed > seen + 20) {
            CHECK(r.brain.ticks == ticks);
            CHECK((r.conn().relayed == std::vector<int>{45009, 128}));     // đúng thứ tự; 1141 bị chặn; key lạ không gửi được
            CHECK(std::any_of(r.tap.notices.begin(), r.tap.notices.end(), [](const auto& n) {
                return n.packet && n.command == 1141 && n.code == Code::forbidden && n.key == "A"; }));
            r.ask(Kind::give_back, "A"); r.ask(Kind::packet, "A", 107);    // gói sau khi trả thì bỏ
            phase = 2;
        }
        return phase == 2 && r.is(State::bot, Code::released) && r.brain.ticks > ticks + 3;
    };
    r.run();
    CHECK(r.brain.busy_seen);                  // đang nhường: start ném StoreBusy như lúc chờ dừng
    CHECK(r.saw(State::returning, Code::released) && r.conn().settles >= 3);
    CHECK(r.conn().relayed.size() == 2);
    const std::vector<std::string> tail{"yield", "tick", "unyield", "returned", "tick"};
    CHECK(r.brain.calls.size() >= tail.size() && std::equal(tail.rbegin(), tail.rend(), r.brain.calls.rbegin()));
    CHECK(r.logged("bot-control=yielding bot=b1 by=10.0.0.5") && r.logged("bot-control=human bot=b1 by=10.0.0.5"));
    CHECK(r.logged("bot-control=bot bot=b1 by=10.0.0.5 code=released") && r.logged("packets=2"));
    CHECK(std::count(r.store.statuses.begin(), r.store.statuses.end(), "disconnected") == 0);
}

// Hết giờ chờ mà thao tác chưa xong: từ chối, bot chơi tiếp thao tác đó.
void refuses_when_bot_cannot_rest() {
    Rig r({.yield = 200});
    int ticks = 0;
    r.pool.step = [&] {
        if (r.at == 0 && r.brain.starts == 1) { r.ask(Kind::take, "A"); r.at = 1; }
        if (r.at == 1 && r.is(State::bot, Code::busy)) { ticks = r.brain.ticks; CHECK(bool(r.store.open)); r.at = 2; r.brain.hold = false; }
        return r.at == 2 && r.brain.ticks > ticks + 5 && r.brain.starts >= 2;    // làm xong rồi mở được việc mới
    };
    r.run();
    CHECK(!r.saw(State::human, Code::none));
    CHECK(std::count(r.brain.calls.begin(), r.brain.calls.end(), "unyield") == 1);
    CHECK(std::count(r.brain.calls.begin(), r.brain.calls.end(), "returned") == 0);
    CHECK(r.logged("bot-control=refused bot=b1 by=10.0.0.5 code=busy waiting=economy.buy"));
}

// Một người một lúc; mất kết nối thì giữ chỗ, đúng key thì nối lại, quá hạn thì trả cho bot.
void one_driver_and_reconnect() {
    Rig r({.grace = 300});
    int phase = 0, pulses = 0, quiet = 0, settles = 0;
    r.pool.step = [&] {
        if (phase == 0 && r.take()) { r.ask(Kind::take, "B"); phase = 1; }
        else if (phase == 1 && std::any_of(r.tap.notices.begin(), r.tap.notices.end(), [](const auto& n) { return n.key == "B" && n.code == Code::taken; })) {
            r.ask(Kind::lost, "A"); phase = 2;
        } else if (phase == 2 && r.is(State::human) && !r.last()->linked && r.conn().pulses > 0) {
            // Server chuyển map lúc không có client: session trả lời thay ngay.
            if (!r.conn().answers) { r.conn().transfer = true; return false; }
            r.ask(Kind::take, "A"); phase = 3;
        }
        else if (phase == 3 && r.is(State::human) && r.last()->linked) {
            // Client còn tải map: worker vẫn gửi vị trí thay tới gói đầu tiên của người.
            if (!pulses) pulses = r.conn().pulses;
            if (r.conn().pulses > pulses + 5) { r.ask(Kind::packet, "A", 107); phase = 4; }
        }
        else if (phase == 4 && !r.conn().relayed.empty()) { pulses = r.conn().pulses; quiet = 0; phase = 5; }
        else if (phase == 5 && ++quiet > 10) { CHECK(r.conn().pulses == pulses); settles = r.conn().settles; r.ask(Kind::lost, "A"); phase = 6; }
        return phase == 6 && r.is(State::bot, Code::link_lost);
    };
    r.run();
    CHECK(r.saw(State::returning, Code::link_lost) && r.conn().settles > settles);     // worker tự dọn, không cần client
    CHECK(r.logged("bot-control=link-lost bot=b1") && r.logged("bot-control=link-back bot=b1"));
}

// Gói client tự gửi không giữ quyền mãi.
void idle_driver_is_released() {
    Rig r({.idle = 400});
    const auto begin = std::chrono::steady_clock::now();
    r.pool.step = [&] {
        if (r.at == 3 || r.take()) { r.at = 3; if (r.is(State::human)) r.ask(Kind::packet, "A", 112); }
        return r.is(State::bot, Code::idle);
    };
    r.run();
    CHECK(std::chrono::steady_clock::now() - begin >= std::chrono::milliseconds(400));
    CHECK(!r.conn().relayed.empty());
    CHECK(r.saw(State::returning, Code::idle) && r.conn().settles >= 3);                // worker tự dọn, không cần client
    CHECK(r.brain.calls.size() >= 2 && std::count(r.brain.calls.begin(), r.brain.calls.end(), "returned") == 1);
}

// Người vận hành cho dừng, và server đóng phiên, giữa lúc người điều khiển.
void operator_and_server_win() {
    for (const bool server : {false, true}) {
        Rig r;
        bool asked = false;
        r.pool.step = [&] {
            if (!asked && r.take()) { asked = true; if (server) r.conn().drop = true; else r.store.desired("b1", "draining"); }
            return asked && (server ? r.is(State::bot, Code::session_ended) : r.logged("bot-stopped=b1"));
        };
        r.run();
        CHECK(r.is(State::bot, server ? Code::session_ended : Code::stopped));
        CHECK(!r.saw(State::returning, Code::stopped) && !r.saw(State::returning, Code::session_ended));
        CHECK(std::count(r.brain.calls.begin(), r.brain.calls.end(), "returned") == 0);
    }
}

// Client đang nối mà không trả lời gói 162: quá 5 giây thì session trả lời thay, lượt điều khiển vẫn tiếp tục.
void unanswered_transfer() {
    Rig r({.idle = 60000});
    std::chrono::steady_clock::time_point asked;
    r.pool.step = [&] {
        if (r.at < 3) { if (r.take()) { r.conn().transfer = true; asked = std::chrono::steady_clock::now(); r.at = 3; } return false; }
        return r.conn().answers == 1;
    };
    r.run();
    CHECK(std::chrono::steady_clock::now() - asked >= std::chrono::milliseconds(5000));
    CHECK(r.saw(State::bot, Code::stopped) && !r.saw(State::returning, Code::none));   // chỉ hết lượt vì test dừng worker
}

// Từ chối: đúng mã, chỉ báo người xin, bot không bị đụng tới.
void refusals() {
    const auto private_code = [](const Rig& r, Code code) {
        return std::any_of(r.tap.notices.begin(), r.tap.notices.end(), [&](const auto& n) { return n.key == "A" && !n.packet && n.code == code && n.state == State::bot && n.holder.empty(); });
    };
    {   // Bot bị cách ly còn thao tác treo.
        Rig r;
        r.pool.step = [&] {
            if (r.at == 0 && r.brain.starts == 1) { r.brain.fail = true; r.at = 1; }
            else if (r.at == 1 && std::count(r.store.statuses.begin(), r.store.statuses.end(), "quarantined")) { r.ask(Kind::take, "A"); r.at = 2; }
            return r.at == 2 && private_code(r, Code::quarantined);
        };
        r.run();
        CHECK(!r.saw(State::yielding, Code::none));
    }
    {   // Cách ly mà không còn thao tác treo: nhận ngay, trả lại thì vẫn cách ly và đứng yên.
        Rig r;
        int ticks = 0;
        r.brain.wants = false; r.brain.fail = true;
        r.pool.step = [&] {
            if (r.at == 0 && std::count(r.store.statuses.begin(), r.store.statuses.end(), "quarantined")) { ticks = r.brain.ticks; r.ask(Kind::take, "A"); r.at = 1; }
            else if (r.at == 1 && r.is(State::human)) { r.ask(Kind::give_back, "A"); r.at = 2; }
            return r.at == 2 && r.is(State::bot, Code::released);
        };
        r.run();
        CHECK(r.brain.ticks == ticks && std::count(r.brain.calls.begin(), r.brain.calls.end(), "returned") == 0);
    }
    {   // Schema không có khóa của tính năng.
        Rig r({}, false);
        r.pool.step = [&] {
            if (r.at == 0 && r.brain.starts == 1) { r.ask(Kind::take, "A"); r.at = 1; }
            return private_code(r, Code::disabled);
        };
        r.run();
    }
    {   // Người vận hành xin dừng lúc đang chờ bot nghỉ, và xin điều khiển lúc bot đang chờ dừng.
        Rig r;
        r.pool.step = [&] {
            if (r.at == 0 && r.brain.starts == 1) { r.ask(Kind::take, "A"); r.at = 1; }
            else if (r.at == 1 && r.is(State::yielding)) { r.store.desired("b1", "draining"); r.at = 2; }
            else if (r.at == 2 && r.is(State::bot, Code::stopping)) { r.tap.notices.clear(); r.ask(Kind::take, "A"); r.at = 3; }
            else if (r.at == 3 && private_code(r, Code::stopping)) { r.brain.hold = false; r.at = 4; }
            return r.at == 4 && r.logged("bot-stopped=b1");
        };
        r.run();
        CHECK(!r.saw(State::human, Code::none));
    }
    {   // Đổi ý lúc đang chờ: bot chơi tiếp, không tính là một lượt.
        Rig r;
        int ticks = 0;
        r.pool.step = [&] {
            if (r.at == 0 && r.brain.starts == 1) { r.ask(Kind::take, "A"); r.at = 1; }
            else if (r.at == 1 && r.is(State::yielding)) { r.ask(Kind::give_back, "A"); r.at = 2; }
            else if (r.at == 2 && r.is(State::bot, Code::released)) { ticks = r.brain.ticks; r.brain.hold = false; r.at = 3; }
            return r.at == 3 && r.brain.starts >= 2 && r.brain.ticks > ticks;
        };
        r.run();
        CHECK(std::count(r.brain.calls.begin(), r.brain.calls.end(), "returned") == 0 && r.conn().settles == 0);
    }
}
} // namespace

int main() {
    const auto password = "p" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());   // dựng lúc chạy
    setenv("KTM_BOT_PASSWORD", password.c_str(), 1);
    setenv("KTM_BOT_OBSERVE_GAMEPLAY", "1", 1);
    hand_over_and_back();
    refuses_when_bot_cannot_rest();
    one_driver_and_reconnect();
    idle_driver_is_released();
    operator_and_server_win();
    unanswered_transfer();
    refusals();
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "worker-control-criteria=PASS\n";
    return 0;
}
