// TẠM (feat/b4-play): make_outfitter, make_crafter do PR cài đặt economy B4 làm song song. File này chỉ để nhánh
// survival/combat/loot/quest/brain build và link được trước khi PR đó vào. Khi ghép với PR economy: XÓA file này
// và bỏ nó khỏi add_library trong CMakeLists.txt (dòng đó sẽ xung đột, cố ý).
// Outfitter tạm không bao giờ xin lượt; Crafter tạm từ chối mọi việc với lý do "chưa có Crafter".
#include "contract/economy.hpp"

namespace ktmbot::gameplay::economy {
namespace {
class PendingOutfitter final : public Outfitter {
public:
    [[nodiscard]] bool wants_turn(const GameIo&) const override { return false; }
    void set_behavior(const contracts::Behavior&) override {}
    TickResult tick(GameIo&) override { return TickResult::idle; }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const GameIo&) override {}
    void interrupted(const contracts::FinishIntent&) override {}
    [[nodiscard]] CapabilityStatus status() const override { return {false, "chưa có Outfitter"}; }
};
class PendingCrafter final : public Crafter {
public:
    bool craft(const CraftGoal&) override { return false; }
    [[nodiscard]] int count_in_bag(int) const override { return 0; }
    TickResult tick(GameIo&) override { return TickResult::idle; }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const GameIo&) override {}
    void interrupted(const contracts::FinishIntent&) override {}
    [[nodiscard]] CapabilityStatus status() const override { return {false, "chưa có Crafter"}; }
};
} // namespace

std::unique_ptr<Outfitter> make_outfitter(const PolicyValues&, std::shared_ptr<const contracts::GameData>, OutfitterPorts) {
    return std::make_unique<PendingOutfitter>();
}
std::unique_ptr<Crafter> make_crafter(const PolicyValues&, std::shared_ptr<const contracts::GameData>, CrafterPorts) {
    return std::make_unique<PendingCrafter>();
}
} // namespace ktmbot::gameplay::economy
