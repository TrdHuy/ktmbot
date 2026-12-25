// Tiêu chí xong của contract thao tác treo cho worker (KiemTheMobile#250; src/worker/AGENTS.md, "Contract thao tác treo").
// Worker và Store SQLite thật; kết nối và bộ não là giả, phán quyết của bộ não do test đặt. Chỉ build khi bật
// -DKTMBOT_RECONCILE_CRITERIA=ON; PR cài đặt bỏ cờ.
#include "../src/persistence/contract/persistence.hpp"
#include "../src/worker/contract/worker.hpp"
#include <ktmcore/serialization/framing.hpp>
#include <algorithm>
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
namespace s = ktmcore::serialization;
using I = std::int64_t;
using P = c::RequestPhase;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

struct Track { int logins = 0, ticks = 0, judged = 0, sent = 0; std::vector<std::string> before; };

struct Connection final : c::GameConnection {
    c::ConnectionConfig config;
    c::ConnectionHooks hooks;
    c::ConnectionPhase current = c::ConnectionPhase::offline;
    c::ConnectionMetrics stats;
    ktmcore::session::Receiver rx;
    s::Schema catalog;
    std::optional<c::SessionEnd> finished;
    Track& track;
    Connection(c::ConnectionConfig cfg, Track& t) : config(std::move(cfg)), track(t) {
        rx.world.bind({{1, {I(config.expected_role)}}, {5, {I(21)}}, {12, {I(6)}}, {13, {I(120)}}, {14, {I(100)}}, {16, {I(100)}}, {17, {I(100)}}});
    }
    c::SessionIdentity identity() const override { return {config.bot_id, config.world_id, config.expected_role, config.lease_epoch, 1}; }
    void set_hooks(c::ConnectionHooks h) override { hooks = std::move(h); }
    c::CoreStateView view() const override { return {identity(), &rx.world, 1, current != c::ConnectionPhase::online}; }
    void poll(std::uint64_t, const OnFrame&) override {
        if (finished || current != c::ConnectionPhase::offline) return;
        if (hooks.on_role_loaded && !hooks.on_role_loaded(identity())) { end({c::SessionEndCause::bot_fault, "role load rejected", 0}); return; }
        current = c::ConnectionPhase::online;
        if (hooks.on_online) hooks.on_online(identity());
    }
    c::ConnectionPhase phase() const override { return current; }
    const c::ConnectionMetrics& metrics() const override { return stats; }
    bool transmit(const s::Frame&) override { ++track.sent; return true; }
    std::size_t queued_bytes() const override { return 0; }
    bool tick_scene(std::uint64_t, std::uint64_t) override { return true; }
    void end(c::SessionEnd e) override {
        if (finished) return;
        finished = e;
        if (hooks.on_ended) hooks.on_ended(identity(), e);
        current = c::ConnectionPhase::ended;
    }
    std::optional<c::SessionEnd> ended() const override { return finished; }
    void close() override { end({c::SessionEndCause::operator_stop, "bot dừng", 0}); }
    ktmcore::session::Receiver& receiver() override { return rx; }
    const s::Schema& schema() const override { return catalog; }
};

struct Pool final : c::ConnectionPool {
    std::map<std::string, Track>& tracks;
    std::function<bool()> step;
    bool stopped = false, timed_out = false;
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    explicit Pool(std::map<std::string, Track>& t) : tracks(t) {}
    std::unique_ptr<c::GameConnection> open(const c::ConnectionConfig& cfg) override {
        ++tracks[cfg.bot_id].logins;
        return std::make_unique<Connection>(cfg, tracks[cfg.bot_id]);
    }
    std::size_t pending_auth() const override { return 0; }
    void wait(int) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        if (stopped) return;
        timed_out = std::chrono::steady_clock::now() - begin > std::chrono::seconds(12);
        if (step() || timed_out) { stopped = true; std::raise(SIGTERM); }
    }
};

struct FakeBrain final : c::Brain {
    Track& track;
    c::IntentVerdict verdict;
    FakeBrain(Track& t, c::IntentVerdict v) : track(t), verdict(std::move(v)) {}
    c::IntentVerdict judge_intent(const c::OpenIntent& intent, const c::GameIo& io) const override {
        CHECK(track.ticks == 0);                                     // trước nhịp đầu
        CHECK(io.view.server_state && io.view.server_state->character.role.number(12) == 6);
        ++track.judged;
        track.before.push_back(intent.before_state);
        return verdict;
    }
    c::TickResult tick(c::GameIo&) override { ++track.ticks; return c::TickResult::working; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {}; }
    std::string activity() const override { return ""; }
    bool scene_pulse_allowed() const override { return false; }
    bool role_loaded(const c::GameIo&) override { return true; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return false; }
    void socket_closed(const c::SessionIdentity&, std::uint64_t, const c::FinishIntent&) override {}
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
    std::unique_ptr<c::Store> store;
    std::map<std::string, Track> tracks;
    std::map<std::string, c::IntentVerdict> verdicts;
    Pool pool{tracks};
    Traces traces;
    std::ostringstream log;
    Rig() {
        char name[] = "/tmp/ktmbot-reconcile-XXXXXX";
        if (!mkdtemp(name)) throw std::runtime_error("mkdtemp");
        store = ktmbot::persistence::open_store(std::string(name) + "/bots.sqlite");
        for (const auto& [id, role] : {std::pair<const char*, I>{"b1", 7}, {"b2", 8}}) {
            store->register_bot({id, "qa", "default", id, "eco", "offline", "offline", 0});
            CHECK(store->update_role(id, role));
            store->desired(id, "online");
        }
    }
    // Lần chạy trước của b1 để lại một ý định treo.
    void leave(const std::string& operation, const std::string& id, const std::string& before, bool settled = true) {
        const auto lease = store->acquire("b1", "wk-old", 60000, 100);
        const c::ProtocolRequest r{{"b1", "qa", 7, std::uint64_t(lease.epoch), 4}, operation, id, 1, true};
        CHECK(store->start_gameplay_intent(r, lease, before));
        if (settled) CHECK(store->finish_gameplay_intent({r, P::indeterminate}, r.session, lease, "session ended", false));
        store->release("b1", lease);
    }
    int run() {
        ktmbot::worker::WorkerPorts ports{*store, pool,
            [this](const c::BotRecord& b, const std::map<std::string, c::ConfigValue>&) -> std::unique_ptr<c::Brain> {
                return std::make_unique<FakeBrain>(tracks[b.id], verdicts[b.id]);
            }, traces, "wk-new"};
        auto* out = std::cout.rdbuf(log.rdbuf());
        auto* err = std::cerr.rdbuf(log.rdbuf());
        const int code = ktmbot::worker::run(std::move(ports), "qa");
        std::cout.rdbuf(out); std::cerr.rdbuf(err);
        return code;
    }
    bool logged(const std::string& part) const { return log.str().find(part) != std::string::npos; }
};

// Chứng minh được: đóng đúng kết quả, không gửi gì, rồi chơi.
void proven(P phase, const char* result, bool settled) {
    Rig rig;
    rig.leave("economy.buy", "eco-1-4-9-buy-item", "item=128;before-count=0", settled);
    rig.verdicts["b1"] = {phase, "item=128;count=2;balance=990"};
    rig.pool.step = [&] { return rig.tracks["b1"].ticks > 3 && rig.tracks["b2"].ticks > 3; };
    CHECK(rig.run() == 0 && !rig.pool.timed_out);
    auto& b1 = rig.tracks["b1"];
    CHECK(b1.judged == 1 && b1.before == std::vector<std::string>{"item=128;before-count=0"});
    CHECK(b1.logins == 1 && b1.sent == 0);
    CHECK(rig.store->open_intents("b1").empty());
    CHECK(rig.logged("intent-reconciled=CLOSED id=eco-1-4-9-buy-item kind=economy.buy was=" + std::string(settled ? "indeterminate" : "pending") +
                     " result=" + result + " map=6 x=120 y=100 item=128;count=2;balance=990 replay=0 bot=b1"));
    CHECK(rig.tracks["b2"].judged == 0);
    CHECK(rig.store->audits("quarantined", "b1", 10).empty());
}

// Không chứng minh được: giữ nguyên, bot đứng yên và cách ly có lý do; b2 chơi bình thường. Người vận hành dừng, gỡ, bật
// lại thì chơi tiếp, và lý do cách ly vẫn còn.
void unproven_then_released() {
    Rig rig;
    rig.leave("economy.craft", "eco-1-4-9-craft", "recipe=1");
    rig.verdicts["b1"] = {P::indeterminate, "reason=materials-gone;have=0"};
    int phase = 0, b2 = 0, ticks_before_release = -1;
    rig.pool.step = [&] {
        auto& b1 = rig.tracks["b1"];
        switch (phase) {
        case 0:
            if (rig.store->bot("b1")->status != "quarantined" || rig.tracks["b2"].ticks < 3) return false;
            b2 = rig.tracks["b2"].ticks;
            phase = 1;
            return false;
        case 1:
            if (rig.tracks["b2"].ticks < b2 + 20) return false;       // b2 vẫn chạy trong lúc b1 đứng yên
            ticks_before_release = b1.ticks;
            CHECK(b1.logins == 1 && b1.judged == 1);
            CHECK(rig.store->open_intents("b1").size() == 1);
            CHECK(rig.store->release_intent({"b1", "eco-1-4-9-craft", "huy@127.0.0.1", "đã kiểm túi"}) == c::ReleaseOutcome::running);
            rig.store->desired("b1", "offline");
            phase = 2;
            return false;
        case 2:
            if (!rig.logged("bot-stopped=b1")) return false;
            CHECK(rig.store->release_intent({"b1", "eco-1-4-9-craft", "huy@127.0.0.1", "đã kiểm túi"}) == c::ReleaseOutcome::released);
            rig.store->desired("b1", "online");
            phase = 3;
            return false;
        default:
            return b1.ticks > 3;
        }
    };
    CHECK(rig.run() == 0 && !rig.pool.timed_out);
    CHECK(ticks_before_release == 0);                                 // còn treo thì bộ não không được chạy
    CHECK(rig.tracks["b1"].logins == 2 && rig.tracks["b1"].sent == 0);
    CHECK(rig.tracks["b2"].logins == 1);
    CHECK(rig.logged("intent-reconciled=KEPT id=eco-1-4-9-craft kind=economy.craft was=indeterminate result=unproven map=6 x=120 y=100 "
                     "reason=materials-gone;have=0 replay=0 bot=b1"));
    const auto rows = rig.store->audits("quarantined", "b1", 10);
    CHECK(rows.size() == 1);
    CHECK(!rows.empty() && rows[0].detail.find("economy.craft") != std::string::npos &&
          rows[0].detail.find(R"("worker":"wk-new")") != std::string::npos &&
          rows[0].detail.find(R"("intents":["eco-1-4-9-craft"])") != std::string::npos);
    CHECK(rig.store->audits("intent_released", "b1", 10).size() == 1);
}
} // namespace

int main() {
    setenv("KTM_BOT_PASSWORD", "not-a-secret", 1);
    proven(P::confirmed, "confirmed", true);
    proven(P::rejected, "rejected", true);
    proven(P::confirmed, "confirmed", false);
    unproven_then_released();
    if (failures) { std::cerr << "reconcile-criteria=FAIL " << failures << "\n"; return 1; }
    std::cout << "reconcile-criteria=PASS\n";
    return 0;
}
