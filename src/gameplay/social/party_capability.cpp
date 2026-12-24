// make_party: adapter mỏng bọc PartySession (logic tổ đội giữ nguyên) thành Capability.
// party_mode (off|lead|join), party_partner (tên nhân vật bạn đồng đội) đọc từ config hành vi; thư mục luật tổ đội QA
// (party.txt, chat.txt, party-leave.txt tùy chọn) nhận qua Ports::rules_dir. AGENTS.md của module.
#include "contract/social.hpp"
#include "party_session.hpp"

namespace ktmbot::gameplay::social {
namespace {
class PartyCapability final : public Capability {
public:
    explicit PartyCapability(std::string rules_dir) : rules_dir_(std::move(rules_dir)) {}

    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    TickResult tick(GameIo& io) override {
        if (!error_.empty() || session_.failed()) return TickResult::failed;
        if (!bound_) {
            if (!config_) { error_ = "chưa nhận config hành vi (set_behavior_config)"; return TickResult::failed; }
            if (config_->choice("party_mode") == "off") return TickResult::idle;
            if (!start()) return TickResult::failed;
        }
        session_.tick(cfg_, io.view, io.budget, io.schema, io.now_ms, io.start, io.finish, io.send);
        if (session_.failed()) return TickResult::failed;
        return session_.done() ? TickResult::done : TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent&,
                 const GameIo& io) override {
        if (!bound_) return;   // chưa lập đội (off, chưa có config hoặc lỗi): không có gì để theo dõi
        session_.observe(cfg_, frame, io.receiver.world, io.schema);
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (!bound_) return;
        session_.interrupted(finish);
        bound_ = false;   // lần kết nối sau bind lại, đọc lại party_mode, party_partner
    }
    [[nodiscard]] CapabilityStatus status() const override {
        if (!error_.empty()) return {false, error_};
        if (session_.failed()) return {false, "tổ đội thất bại"};
        if (session_.done()) return {false, "tổ đội xong"};
        return {false, ""};
    }

private:
    // Lập phiên tổ đội theo config hiện tại: party_mode, party_partner và luật trong rules_dir (nạp một lần).
    bool start() {
        const auto& partner = config_->list("party_partner");
        if (partner.empty()) { error_ = "party_mode " + config_->choice("party_mode") + " cần party_partner"; return false; }
        if (!cfg_.resources) {
            if (rules_dir_.empty()) { error_ = "thiếu thư mục luật tổ đội (social::Ports::rules_dir)"; return false; }
            try {
                cfg_.resources = worker::PartyResources::load(rules_dir_);
            } catch (const std::exception& e) {
                error_ = std::string("luật tổ đội không hợp lệ: ") + e.what();
                return false;
            }
        }
        // PartySession giữ đối tác của lần bind đầu: config đổi giữa hai phiên thì lập phiên tổ đội mới.
        if (cfg_.mode != config_->choice("party_mode") || cfg_.partner != partner.front()) session_ = worker::PartySession{};
        cfg_.mode = config_->choice("party_mode");
        cfg_.partner = partner.front();
        session_.bind(cfg_);
        bound_ = true;
        return true;
    }
    std::string rules_dir_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    worker::PartyConfig cfg_;
    std::string error_;
    worker::PartySession session_;
    bool bound_ = false;
};
} // namespace

std::unique_ptr<Capability> make_party(std::shared_ptr<const ktmbot::contracts::GameData>, Ports ports) {
    return std::make_unique<PartyCapability>(std::move(ports.rules_dir));
}
} // namespace ktmbot::gameplay::social
