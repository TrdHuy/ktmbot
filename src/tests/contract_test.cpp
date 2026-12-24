// Test contract của gốc src/: mọi header dùng chung biên dịch độc lập và giữ đúng các giá trị đã chốt.
#include "../contract/app.hpp"
#include "../../libs/gametypes/src/contract/game_data.hpp"
#include "../../libs/gametypes/src/contract/game_io.hpp"
#include "../../libs/gametypes/src/contract/connection.hpp"
#include "../../libs/gametypes/src/contract/store.hpp"
#include "../../libs/gametypes/src/contract/trace.hpp"
#include <optional>
#include <type_traits>
using namespace ktmbot::contracts;

static_assert(std::is_abstract_v<Capability>);
static_assert(std::is_base_of_v<Capability, Brain>);
static_assert(std::is_abstract_v<GameConnection>);
static_assert(std::is_abstract_v<GameData>);
static_assert(std::is_abstract_v<Store>);
static_assert(std::is_abstract_v<TraceBook>);
static_assert(std::is_same_v<decltype(&run_worker), int(*)(const std::vector<std::string>&)>);

// Bộ não giả: một nhịp không bận thì trả idle và không gửi gói nào.
struct IdleBrain final : Brain {
    TickResult tick(GameIo&) override { return TickResult::idle; }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const GameIo&) override {}
    void interrupted(const FinishIntent&) override {}
    CapabilityStatus status() const override { return {}; }
    void set_behavior(const Behavior&) override {}
    void set_activities(const std::vector<std::string>&) override {}
    std::string activity() const override { return {}; }
    bool scene_pulse_allowed() const override { return true; }
    bool role_loaded(const GameIo&) override { return true; }
    std::optional<RegionEntry> region_entry() const override { return std::nullopt; }
    bool region_entered(const GameIo&) override { return false; }
    void socket_closed(const SessionIdentity&, std::uint64_t, const FinishIntent&) override {}
};

int main() {
    IdleBrain brain;
    if (brain.status().busy) return 1;
    ConnectionConfig c;
    if (c.region_enter_delay_ms != 1000 || !c.password.empty()) return 2;
    if (static_cast<int>(QuestTarget::collect) != 7) return 3;
    return 0;
}
