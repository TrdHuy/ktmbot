// KiemTheMobile#250: bot mất kết nối giữa lúc đi, người vận hành tắt rồi bật lại thì phải chơi tiếp được.
// Ghép vòng worker, Store SQLite và Mover thật; chỉ kết nối game và bộ não chọn đích là giả.
// Chạy tay trên bản chép DB: ktmbot-resume-after-disconnect-test <bản chép bots.sqlite> <bot> [<bot>...] bật các bot đó
// trên chính file đưa vào (kết nối vẫn là giả) và in thao tác còn treo sau khi chạy.
#include "../src/gameplay/contract/gameplay.hpp"
#include "../src/gameplay/movement/contract/movement.hpp"
#include "../src/gameplay/movement/tests/behavior_fixture.hpp"
#include "../src/gameplay/movement/tests/harness.hpp"
#include "../src/persistence/contract/persistence.hpp"
#include "../src/worker/contract/worker.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <sstream>
#include <thread>
#include <unistd.h>

namespace c = ktmbot::contracts;
namespace g = ktmbot::gameplay;
namespace s = ktmcore::serialization;
using I = std::int64_t;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

struct Spot { I map = 51, x = 8685, y = 2800; };

struct Connection final : c::GameConnection {
    c::ConnectionConfig config;
    c::ConnectionHooks hooks;
    c::ConnectionPhase current = c::ConnectionPhase::offline;
    c::ConnectionMetrics stats;
    ktmcore::session::Receiver rx;
    s::Schema catalog;
    std::optional<c::SessionEnd> finished;
    std::vector<int>& sent;
    bool& drop;                                // đặt true: server đóng kết nối ở lần poll kế tiếp
    Connection(c::ConnectionConfig cfg, Spot at, std::vector<int>& sent_, bool& drop_)
        : config(std::move(cfg)), sent(sent_), drop(drop_) {
        auto built = s::build_schema({{"sprite_move_data", "int int int int int text", {{6, {std::string{""}}}}},
                                      {"sprite_stop_move", "int int int long int int", {}}});
        if (!built) throw std::runtime_error("schema");
        catalog = *built;
        rx.context.active = true;
        rx.world.bind({{1, {I(config.expected_role)}}, {5, {I(21)}}, {12, {at.map}}, {13, {at.x}}, {14, {at.y}}, {15, {I(0)}},
                       {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}, {50, {I(12)}}, {51, {I(1)}}});
    }
    c::SessionIdentity identity() const override {
        return {config.bot_id, config.world_id, config.expected_role, config.lease_epoch, 1};
    }
    void set_hooks(c::ConnectionHooks h) override { hooks = std::move(h); }
    c::CoreStateView view() const override { return {identity(), &rx.world, 1, current != c::ConnectionPhase::online}; }
    void poll(std::uint64_t, const OnFrame&) override {
        if (finished) return;
        if (current == c::ConnectionPhase::offline) {
            if (hooks.on_role_loaded && !hooks.on_role_loaded(identity())) {
                end({c::SessionEndCause::bot_fault, "role load rejected", 0});
                return;
            }
            current = c::ConnectionPhase::online;
            if (hooks.on_online) hooks.on_online(identity());
        } else if (drop) {
            drop = false;
            end({c::SessionEndCause::server_closed, "tcp server EOF", 0});
        }
    }
    c::ConnectionPhase phase() const override { return current; }
    const c::ConnectionMetrics& metrics() const override { return stats; }
    bool transmit(const s::Frame& f) override { sent.push_back(f.command); return !finished; }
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

// Mỗi bot: số lần vào game, gói đã gửi, công tắc đóng kết nối và chỗ server đặt nhân vật khi vào game.
struct Track { int logins = 0; std::vector<int> sent; bool drop = false; Spot at; int arrived = 0; bool failed = false; bool store_busy = false;
               bool cast = false; };             // cast: lượt vào game đầu ra một đòn rồi chờ server trả lời

struct Pool final : c::ConnectionPool {
    std::map<std::string, Track>& tracks;
    std::function<bool()> step;                // mỗi vòng worker; true thì dừng worker
    bool stopped = false, timed_out = false;
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    explicit Pool(std::map<std::string, Track>& t) : tracks(t) {}
    std::unique_ptr<c::GameConnection> open(const c::ConnectionConfig& cfg) override {
        auto& t = tracks[cfg.bot_id];
        ++t.logins;
        return std::make_unique<Connection>(cfg, t.at, t.sent, t.drop);
    }
    std::size_t pending_auth() const override { return 0; }
    void wait(int) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (stopped) return;
        timed_out = std::chrono::steady_clock::now() - begin > std::chrono::seconds(20);
        if (step() || timed_out) { stopped = true; std::raise(SIGTERM); }
    }
};

// Bộ não giả đi qua lại giữa hai điểm bằng Mover thật; phán quyết ý định treo là của bộ não thật (make_brain).
struct Walker final : c::Brain {
    std::unique_ptr<g::Mover> mover;
    std::unique_ptr<c::Brain> real;
    Track& track;
    int leg = 0;
    std::optional<c::ProtocolRequest> casting;
    Walker(std::shared_ptr<const c::GameData> data, Track& t) : mover(g::movement::make_mover(data)), real(g::make_brain({}, data)),
          track(t) {
        mover->set_behavior_config(fixture::behavior());
    }
    c::IntentVerdict judge_intent(const c::OpenIntent& o, const c::GameIo& io) const override { return real->judge_intent(o, io); }
    c::TickResult tick(c::GameIo& io) override {
        if (track.store_busy) throw std::runtime_error("database is locked");
        if (track.cast && track.logins == 1) {
            if (casting) return c::TickResult::working;
            casting = c::ProtocolRequest{io.view.session, "b1.combat.cast", "main-1-1-1312-hunt-cast", io.now_ms + 60000, true};
            return io.start(*casting, "task=177;map=51;monster=2041;actor=101;hp=320;skill=8") ? c::TickResult::working : c::TickResult::failed;
        }
        if (!mover->status().busy) {
            const auto map = int(io.view.server_state->character.role.number(12));
            (void)mover->go({map, leg++ % 2 ? c::Point{8685, 2800} : c::Point{8704, 2596}, 0, "task=184 monster=2042"});
        }
        const auto r = mover->tick(io);
        if (r == c::TickResult::done) ++track.arrived;
        if (r == c::TickResult::failed) track.failed = true;
        return r == c::TickResult::failed ? r : c::TickResult::working;
    }
    void observe(const s::Frame& f, const ktmcore::session::WorldEvent& e, const c::GameIo& io) override { mover->observe(f, e, io); }
    void interrupted(const c::FinishIntent& f) override {
        if (track.store_busy) throw std::runtime_error("database is locked");
        mover->interrupted(f);
        // Như Hunter: phiên hết thì đóng đòn đang chờ là chưa rõ. Mất lease rồi thì Store không nhận, đòn vẫn "pending".
        if (casting) (void)f({*casting, c::RequestPhase::indeterminate, false, false}, casting->session, "hunt cast lost; no replay", false);
    }
    c::CapabilityStatus status() const override { return mover->status(); }
    std::string activity() const override { return "main_quest"; }
    bool scene_pulse_allowed() const override { return true; }
    bool role_loaded(const c::GameIo&) override { return true; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return false; }
    void socket_closed(const c::SessionIdentity&, std::uint64_t, const c::FinishIntent& f) override { mover->interrupted(f); }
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
    Pool pool{tracks};
    Traces traces;
    std::ostringstream log;
    std::shared_ptr<t::Data> data = std::make_shared<t::Data>();
    explicit Rig(const std::string& path) : store(ktmbot::persistence::open_store(path)) {
        for (int id : {1, 48, 51}) {
            auto& m = data->add_map(id);
            m.width = 9600; m.height = 3200; m.cols = 512; m.rows = 256; m.walkable.assign(512 * 256, 1);
        }
    }
    int run() {
        ktmbot::worker::WorkerPorts ports{*store, pool,
            [this](const c::BotRecord& b, const std::map<std::string, c::ConfigValue>&) -> std::unique_ptr<c::Brain> {
                return std::make_unique<Walker>(data, tracks[b.id]);
            }, traces, "wk-resume"};
        auto* out = std::cout.rdbuf(log.rdbuf());
        auto* err = std::cerr.rdbuf(log.rdbuf());
        const int code = ktmbot::worker::run(std::move(ports), "qa");
        std::cout.rdbuf(out); std::cerr.rdbuf(err);
        return code;
    }
    std::string status(const std::string& bot) { return store->bot(bot)->status; }
    bool logged(const std::string& part) const { return log.str().find(part) != std::string::npos; }
    std::size_t moves(const std::string& bot) { auto& v = tracks[bot].sent; return std::size_t(std::count(v.begin(), v.end(), 107)); }
};

std::string temporary() {
    char name[] = "/tmp/ktmbot-resume-XXXXXX";
    if (!mkdtemp(name)) throw std::runtime_error("mkdtemp");
    return std::string(name) + "/bots.sqlite";
}
void add_bot(c::Store& store, const std::string& id, I role) {
    store.register_bot({id, "qa", "default", id, "eco", "offline", "offline", 0});
    if (!store.update_role(id, role)) throw std::runtime_error("role");
    store.desired(id, "online");
}

// Hai bot cùng worker. b1 bị đóng kết nối giữa lúc đi, người vận hành tắt rồi bật; b2 đi liên tục, không bị ảnh hưởng.
void walk_interrupted_then_resumed() {
    Rig rig(temporary());
    add_bot(*rig.store, "b1", 7);
    add_bot(*rig.store, "b2", 8);
    int phase = 0, wait = 0, before = 0;
    std::size_t moves_before = 0;
    rig.pool.step = [&] {
        auto& b1 = rig.tracks["b1"];
        switch (phase) {
        case 0:                                // đang đi chặng đầu: server đóng kết nối
            if (rig.moves("b1") == 1 && ++wait > 20) { b1.drop = true; phase = 1; wait = 0; }
            break;
        case 1:                                // mất kết nối: không tự vào lại, bước đi còn treo
            if (rig.status("b1") != "disconnected" || ++wait < 200) break;
            CHECK(b1.logins == 1);
            CHECK(rig.store->unresolved_intents("b1").size() == 1);
            CHECK(!rig.logged("intent-reconciled="));
            b1.at = {51, 8690, 2750};           // chỗ server giữ nhân vật
            moves_before = rig.moves("b1"); before = rig.tracks["b2"].arrived;
            rig.store->desired("b1", "offline"); phase = 2;
            break;
        case 2:
            if (rig.logged("bot-stopped=b1")) { rig.store->desired("b1", "online"); phase = 3; }
            break;
        default:                               // vào lại, đi tới nơi; b2 vẫn tới nơi thêm trong lúc đó
            return b1.failed || (b1.arrived >= 2 && rig.tracks["b2"].arrived > before + 1);
        }
        return false;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    auto& b1 = rig.tracks["b1"];
    CHECK(!b1.failed);
    CHECK(b1.logins == 2);                     // chỉ vào lại sau khi người vận hành bật
    CHECK(b1.arrived >= 2);
    CHECK(rig.moves("b1") > moves_before);     // đường mới của bộ não, với ý định mới
    CHECK(rig.logged("intent-reconciled=CLOSED id=main-1-1-1-move kind=b1.move was=indeterminate result=rejected map=51 x=8690 y=2750 "
                     "ended-with-session=1 replay=0 bot=b1"));
    CHECK(!rig.logged("brain-failed="));
    CHECK(rig.tracks["b2"].logins == 1 && !rig.tracks["b2"].failed);
}

// Mất kết nối giữa từng loại thao tác, rồi bật lại. Server cho biết kết quả thì bot chơi tiếp; không chứng minh được thì
// ý định giữ nguyên, bot đó bị cách ly. Cả hai trường hợp không gửi lại gì, worker và bot còn lại chạy tiếp. Nhân vật ở
// map 51, túi rỗng, không tiền.
void every_kind_after_disconnect() {
    struct Kind { const char *id, *operation, *before; bool plays; };
    const Kind kinds[] = {
        {"main-1-1-9-hunt-cast", "b1.combat.cast", "task=1;monster=2", true},
        {"main-1-1-9-portal", "b1.move.portal", "map=1;destination=51", true},
        {"main-1-1-9-travel", "movement.travel", "map=1;to-map=51;price=0", true},
        {"main-1-1-8-travel", "movement.travel", "map=51;to-map=22;price=90", false},
        {"main-1-1-9-food", "b4.food.use", "item=128;db=5;count-before=1", true},
        {"main-1-1-8-food", "b4.food.use", "item=128;db=5;count-before=3", false},
        {"eco-1-1-9-buy-item", "economy.buy", "item=9;before-count=0;before-balance=0;quantity=1;cost=5;money-type=0", true},
        {"eco-1-1-8-buy-item", "economy.buy", "item=9;before-count=0;before-balance=5;quantity=1;cost=5;money-type=0", false},
        {"eco-1-1-9-sell", "economy.sell", "db=5;item=9;before-balance=10;money-type=0;gain=5", false},
        {"main-1-1-9-complete", "main.quest.complete", "task=3;db=4", false},
        {"eco-1-1-9-enhance", "economy.enhance", "db=5;item=9;forge=1;stones=1;money-type=0", false},
        {"eco-1-1-9-craft", "economy.craft", "recipe=1;item=9;have=0;want=1;materials=40*2", false},
        {"main-1-1-9-move", "economy.buy", "map=51", false},   // mã giống bước đi nhưng loại khác
    };
    for (const auto& k : kinds) {
        Rig rig(temporary());
        add_bot(*rig.store, "b1", 7);
        add_bot(*rig.store, "b2", 8);
        const auto lease = rig.store->acquire("b1", "wk-old", 30000, 100);
        const c::SessionIdentity old{"b1", "qa", 7, std::uint64_t(lease.epoch), 1};
        CHECK(rig.store->start_gameplay_intent({old, k.operation, k.id, 1, true}, lease, k.before));
        CHECK(rig.store->finish_gameplay_intent({{old, k.operation, k.id, 1, true}, c::RequestPhase::indeterminate}, old, lease,
                                                "session ended", false));
        rig.store->release("b1", lease);
        rig.pool.step = [&] {
            return (k.plays ? rig.tracks["b1"].arrived >= 1 : rig.status("b1") == "quarantined") && rig.tracks["b2"].arrived >= 1;
        };
        CHECK(rig.run() == 0);
        CHECK(!rig.pool.timed_out);
        CHECK(rig.logged(std::string("intent-reconciled=") + (k.plays ? "CLOSED" : "KEPT") + " id=" + k.id + " kind=" + k.operation));
        CHECK((rig.moves("b1") > 0) == k.plays);
        bool held = false;
        for (const auto& o : rig.store->open_intents("b1")) held = held || o.request.intent_id == k.id;
        CHECK(held == !k.plays);
        CHECK(!rig.tracks["b2"].failed && rig.tracks["b2"].logins == 1);
        if (failures) { std::cerr << "  ở loại " << k.operation << " (" << k.id << ")\n"; return; }
    }
}

// Ca 25/12 20:07 (KiemTheMobile#250): máy đứng, worker mất lease khi b1 đang chờ kết quả đòn đánh, rồi chính
// worker đó nhận lại bot bằng lease mới, không ai bấm Chạy. Đòn còn "pending" của lease cũ được đóng, bot chơi tiếp.
void pending_cast_after_lost_lease() {
    Rig rig(temporary());
    add_bot(*rig.store, "b1", 7);
    add_bot(*rig.store, "b2", 8);
    rig.tracks["b1"].cast = true;
    bool lost = false;
    rig.pool.step = [&] {
        if (!lost && !rig.store->unresolved_intents("b1").empty()) {
            lost = true;
            const auto held = rig.store->unresolved_intents("b1");
            CHECK(held.size() == 1 && held[0].second == "pending");
            c::Lease lease;
            lease.worker = "wk-resume"; lease.epoch = 1; lease.granted = true;
            rig.store->release("b1", lease);   // lease 1 hết hiệu lực; worker chưa biết
        }
        return lost && rig.tracks["b1"].arrived >= 1 && rig.tracks["b2"].arrived >= 1;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(rig.logged("worker-fenced=b1"));
    CHECK(rig.logged("intent-reconciled=CLOSED id=main-1-1-1312-hunt-cast kind=b1.combat.cast was=pending result=rejected map=51 "));
    CHECK(rig.tracks["b1"].logins == 2);
    CHECK(!rig.tracks["b1"].failed && rig.status("b1") != "quarantined");
    CHECK(rig.tracks["b2"].logins == 1 && !rig.tracks["b2"].failed);
}

// Kho lỗi đúng lúc phiên của b1 kết thúc: chỉ b1 mất kết nối, worker và b2 chạy tiếp.
void store_error_at_the_end_of_one_session() {
    Rig rig(temporary());
    add_bot(*rig.store, "b1", 7);
    add_bot(*rig.store, "b2", 8);
    int before = -1;
    rig.pool.step = [&] {
        if (rig.moves("b1") == 1) rig.tracks["b1"].store_busy = true;
        if (rig.status("b1") != "disconnected") return false;
        if (before < 0) before = rig.tracks["b2"].arrived;
        return rig.tracks["b2"].arrived > before + 1;
    };
    CHECK(rig.run() == 0);
    CHECK(!rig.pool.timed_out);
    CHECK(rig.tracks["b1"].logins == 1);
    CHECK(rig.tracks["b2"].logins == 1 && !rig.tracks["b2"].failed);
}

int on_copy(const std::string& path, const std::vector<std::string>& bots) {
    Rig rig(path);
    for (const auto& b : rig.store->bots()) if (b.desired == "online") rig.store->desired(b.id, "offline");
    for (const auto& id : bots) rig.store->desired(id, "online");
    rig.pool.step = [&] {
        for (const auto& id : bots) if (!rig.tracks[id].arrived && !rig.tracks[id].failed) return false;
        return true;
    };
    const int code = rig.run();
    std::istringstream lines(rig.log.str());
    for (std::string line; std::getline(lines, line);)
        if (line.starts_with("intent-reconciled=") || line.starts_with("brain-failed=")) std::cout << line << "\n";
    for (const auto& id : bots)
        std::cout << id << " arrived=" << rig.tracks[id].arrived << " failed=" << rig.tracks[id].failed
                  << " unresolved=" << rig.store->unresolved_intents(id).size() << "\n";
    return code || rig.pool.timed_out;
}
} // namespace

int main(int argc, char** argv) {
    setenv("KTM_BOT_PASSWORD", "not-a-secret", 1);
    if (argc > 2) return on_copy(argv[1], {argv + 2, argv + argc});
    walk_interrupted_then_resumed();
    every_kind_after_disconnect();
    pending_cast_after_lost_lease();
    store_error_at_the_end_of_one_session();
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "resume-after-disconnect PASS\n";
    return 0;
}
