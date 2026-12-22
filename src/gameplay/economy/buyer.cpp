// make_buyer: logic mua hiện nằm trong src/worker/main_quest.hpp (worker giữ vòng đời tương tác NPC,
// nhật ký ý định và gửi gói), tách ra sẽ đổi hành vi. Nên factory trả Buyer báo rõ "chưa nối".
#include "contract/economy.hpp"

namespace ktmbot::gameplay::economy {
namespace {
class UnwiredBuyer final : public Buyer {
public:
    TickResult tick(GameIo&) override { return TickResult::failed; }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&, const GameIo&) override {}
    void interrupted(const contracts::FinishIntent&) override {}
    [[nodiscard]] CapabilityStatus status() const override { return {false, "chưa nối"}; }
    bool buy(const PurchaseGoal&) override { return false; }
    [[nodiscard]] int count_in_bag(int) const override { return 0; }
};
} // namespace

std::unique_ptr<Buyer> make_buyer(const PolicyValues&, std::shared_ptr<const ktmbot::contracts::GameData>, Ports) {
    return std::make_unique<UnwiredBuyer>();
}
} // namespace ktmbot::gameplay::economy
