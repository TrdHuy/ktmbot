// make_party: adapter mỏng bọc PartySession (logic tổ đội giữ nguyên) thành Capability.
// Khóa chính sách: party.mode (lead|join), party.partner (tên nhân vật bạn đồng đội),
// party.resources_dir (thư mục chứa party.txt, chat.txt, party-leave.txt tùy chọn).
#include "contract/social.hpp"
#include "party_session.hpp"

namespace ktmbot::gameplay::social {
namespace {
class PartyCapability final : public Capability {
public:
    PartyCapability(worker::PartyConfig cfg, std::string error) : cfg_(std::move(cfg)), error_(std::move(error)) {}

    TickResult tick(GameIo& io) override {
        if (!error_.empty() || session_.failed()) return TickResult::failed;
        ensure_bound();
        session_.tick(cfg_, io.view, io.budget, io.schema, io.now_ms, io.start, io.finish, io.send);
        if (session_.failed()) return TickResult::failed;
        return session_.done() ? TickResult::done : TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent&,
                 const GameIo& io) override {
        if (!error_.empty()) return;
        ensure_bound();
        session_.observe(cfg_, frame, io.receiver.world, io.schema);
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (!error_.empty()) return;
        session_.interrupted(finish);
        bound_ = false;   // lần kết nối sau phải bind lại như worker vẫn làm
    }
    [[nodiscard]] CapabilityStatus status() const override {
        if (!error_.empty()) return {false, error_};
        if (session_.failed()) return {false, "tổ đội thất bại"};
        if (session_.done()) return {false, "tổ đội xong"};
        return {false, ""};
    }

private:
    void ensure_bound() {
        if (!bound_) { session_.bind(cfg_); bound_ = true; }
    }
    worker::PartyConfig cfg_;
    std::string error_;
    worker::PartySession session_;
    bool bound_ = false;
};

std::string find(const PolicyValues& policy, const char* key) {
    auto it = policy.find(key);
    return it == policy.end() ? std::string{} : it->second;
}
} // namespace

std::unique_ptr<Capability> make_party(const PolicyValues& policy, std::shared_ptr<const ktmbot::contracts::GameData>) {
    worker::PartyConfig cfg;
    cfg.mode = find(policy, "party.mode");
    cfg.partner = find(policy, "party.partner");
    const auto dir = find(policy, "party.resources_dir");
    if ((cfg.mode != "lead" && cfg.mode != "join") || cfg.partner.empty() || dir.empty())
        return std::make_unique<PartyCapability>(std::move(cfg), "thiếu cấu hình tổ đội (party.mode, party.partner, party.resources_dir)");
    try {
        cfg.resources = worker::PartyResources::load(dir);
    } catch (const std::exception& e) {
        return std::make_unique<PartyCapability>(std::move(cfg), std::string("cấu hình tổ đội không hợp lệ: ") + e.what());
    }
    return std::make_unique<PartyCapability>(std::move(cfg), std::string{});
}
} // namespace ktmbot::gameplay::social
