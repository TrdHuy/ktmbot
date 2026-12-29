// ScopedBrain (src/worker_app.cpp) bọc bộ não thật của mọi bot. Hàm nào của Brain không được chuyển tiếp thì worker nhận thân
// mặc định của contract mà không có lỗi biên dịch: #250 từng mất tác dụng vì thiếu judge_intent. Test gọi từng hàm qua lớp bọc,
// kiểm bộ não bên trong nhận đúng tham số và log lúc đó mang mã bot.
#include "../src/worker_app.cpp"
#include <iostream>
#include <map>

namespace {
namespace c = ktmbot::contracts;
using P = c::RequestPhase;
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { ++failures; std::cerr << "FAIL " << __LINE__ << ": " #cond "\n"; } } while (0)

struct Inner final : c::Brain {
    std::map<std::string, int>& calls;
    explicit Inner(std::map<std::string, int>& seen) : calls(seen) {}
    void seen(const char* name) const {
        ++calls[name];
        CHECK(ktmbot::current_bot.id && *ktmbot::current_bot.id == "bot1");
    }
    c::TickResult tick(c::GameIo& io) override { seen("tick"); CHECK(io.now_ms == 7); return c::TickResult::done; }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override { seen("observe"); }
    void interrupted(const c::FinishIntent&) override { seen("interrupted"); }
    c::CapabilityStatus status() const override { seen("status"); return {true, "lý do"}; }
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>) override { seen("set_behavior_config"); }
    std::string activity() const override { seen("activity"); return "main_quest"; }
    bool scene_pulse_allowed() const override { seen("scene_pulse_allowed"); return true; }
    bool role_loaded(const c::GameIo&) override { seen("role_loaded"); return true; }
    std::optional<c::RegionEntry> region_entry() const override { seen("region_entry"); return c::RegionEntry{{}, 38, "portal"}; }
    bool region_entered(const c::GameIo&) override { seen("region_entered"); return true; }
    c::IntentVerdict judge_intent(const c::OpenIntent& intent, const c::GameIo& io) const override {
        seen("judge_intent");
        CHECK(io.now_ms == 7);
        return {P::rejected, "id=" + intent.request.intent_id};
    }
    void socket_closed(const c::SessionIdentity& old, std::uint64_t now, const c::FinishIntent&) override {
        seen("socket_closed");
        CHECK(old.bot_id == "bot1" && now == 9);
    }
    std::map<std::string, std::string> memory() const override { seen("memory"); return {{"pirate", "1"}}; }
    void recall(const std::map<std::string, std::string>& saved, const c::GameIo& io) override {
        seen("recall");
        CHECK(io.now_ms == 7 && saved.at("pirate") == "1");
    }
    void yield_control(bool on) override { seen("yield_control"); CHECK(on); }
    void control_returned(const c::GameIo& io) override { seen("control_returned"); CHECK(io.now_ms == 7); }
};
}  // namespace

int main() {
    std::map<std::string, int> calls;
    ktmbot::ScopedBrain wrapped("bot1", nullptr, nullptr, std::make_unique<Inner>(calls));
    c::Brain& brain = wrapped;   // worker chỉ thấy kiểu này

    c::CoreStateView view;
    c::WorkerBudget budget;
    ktmcore::session::Receiver receiver;
    ktmcore::serialization::Schema schema;
    c::StartIntent start;
    c::FinishIntent finish;
    c::Send send;
    c::GameIo io{view, budget, receiver, schema, 7, start, finish, send};

    CHECK(brain.tick(io) == c::TickResult::done);
    brain.observe({}, {}, io);
    brain.interrupted(finish);
    CHECK(brain.status().reason == "lý do");
    brain.set_behavior_config(nullptr);
    CHECK(brain.activity() == "main_quest");
    CHECK(brain.scene_pulse_allowed());
    CHECK(brain.role_loaded(io));
    const auto entry = brain.region_entry();
    CHECK(entry && entry->destination_map == 38);
    CHECK(brain.region_entered(io));
    c::OpenIntent open;
    open.request.intent_id = "main-7-1-2237-hunt-cast";
    const auto verdict = brain.judge_intent(open, io);
    CHECK(verdict.phase == P::rejected && verdict.evidence == "id=main-7-1-2237-hunt-cast");
#ifdef KTMBOT_MEMORY_CRITERIA   // contract trí nhớ qua lần khởi động lại (KiemTheMobile#363)
    CHECK(brain.memory().size() == 1);
    brain.recall({{"pirate", "1"}}, io);
    CHECK(calls["memory"] == 1 && calls["recall"] == 1);
#endif
    c::SessionIdentity old;
    old.bot_id = "bot1";
    brain.socket_closed(old, 9, finish);

    for (const char* name : {"tick", "observe", "interrupted", "status", "set_behavior_config", "activity", "scene_pulse_allowed",
                             "role_loaded", "region_entry", "region_entered", "judge_intent", "socket_closed"})
        if (calls[name] != 1) { ++failures; std::cerr << "FAIL: " << name << " tới bộ não " << calls[name] << " lần\n"; }
    brain.yield_control(true);
    brain.control_returned(io);
    for (const char* name : {"yield_control", "control_returned"})
        if (calls[name] != 1) { ++failures; std::cerr << "FAIL: " << name << " tới bộ não " << calls[name] << " lần\n"; }
    CHECK(!ktmbot::current_bot.id);   // ra khỏi lời gọi thì bỏ mã bot
    if (failures) return 1;
    std::cout << "scoped_brain=PASS calls=" << calls.size() << "\n";
    return 0;
}
