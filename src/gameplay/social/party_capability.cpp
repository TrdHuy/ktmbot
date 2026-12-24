// make_party: Ports::rules_dir khác rỗng thì adapter mỏng bọc PartySession (lane QA, logic giữ nguyên); rỗng thì tổ
// đội thật (contract B6, LiveParty bên dưới). party_mode (off|lead|join), party_partner (tên nhân vật bạn đồng đội)
// đọc từ config hành vi; thư mục luật tổ đội QA (party.txt, chat.txt, party-leave.txt tùy chọn). AGENTS.md của module.
#include "contract/social.hpp"
#include "journal.hpp"
#include "party_session.hpp"
#include <algorithm>
#include <map>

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

// Tổ đội thật (AGENTS.md mục "Tổ đội thật"): quyền đội của map từ GameData::map(id)->team (MapSetting.xml), trạng
// thái đội từ World::team của ktmcore, không chat, không bao giờ tự rời đội.
class LiveParty final : public Capability {
public:
    explicit LiveParty(std::shared_ptr<const contracts::GameData> data) : data_(std::move(data)) {}

    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }
    TickResult tick(GameIo& io) override {
        if (!config_) { reason_ = "chưa nhận config hành vi (set_behavior_config)"; return TickResult::failed; }
        if (!io.view.server_state) return idle("");
        const auto& world = *io.view.server_state;
        const auto& team = world.team;
        const auto me = io.view.session.role_id;
        if (pending_) {
            if (settled(team, me)) {
                const auto receipt = "team=" + std::to_string(team.id()) + ";leader=" + std::to_string(team.leader()) +
                                     ";members=" + std::to_string(team.members().size());
                detail::close_intent(io.finish, *pending_, contracts::RequestPhase::confirmed, receipt);
                std::cout << "party=CONFIRMED kind=" << pending_->kind << " team=" << team.id()
                          << " members=" << team.members().size() << "\n" << std::flush;
                pending_.reset();
            } else if (io.now_ms >= pending_->request.deadline_monotonic_ms) {
                // Hết reply_ms mà bảng đội của server không đổi: đóng rejected (journal.hpp), bot làm tiếp.
                detail::close_intent(io.finish, *pending_, contracts::RequestPhase::rejected,
                                     "no team change after reply_ms");
                std::cout << "party=TIMEOUT kind=" << pending_->kind << " target=" << pending_->target << "\n" << std::flush;
                retry_[pending_->kind + ":" + std::to_string(pending_->target)] = io.now_ms + retry_ms();
                pending_.reset();
            } else return TickResult::working;
        }
        const auto& mode = config_->choice("party_mode");
        if (mode == "off") return idle("");
        const auto& partner = config_->list("party_partner");
        if (partner.empty()) return idle("party_mode " + mode + " cần party_partner");
        if (!data_) return idle("không có GameData: không thao tác đội");
        const auto& role = world.character.role;
        const int map_id = int(role.number(12));
        const auto* map = data_->map(map_id);
        if (!map) return idle("map " + std::to_string(map_id) + " không có trong GameData");
        if (role.number(16) <= 0 || !io.budget.can_dispatch(io.view)) return idle("");
        if (mode == "lead") {
            if (team.id() < 0) {
                if (!map->team.create) return skip("map " + std::to_string(map_id) + " không cho lập đội");
                if (!due("create:0", io.now_ms)) return idle("");
                return send(io, 50017, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::create, 0, -1),
                            "create", 0, "CREATE");
            }
            if (team.leader() != me) return idle("đang ở đội của người khác");
            if (!map->team.invite) return skip("map " + std::to_string(map_id) + " không cho mời vào đội");
            if (team.members().size() >= max_team_size) return idle("");
            for (const auto& name : partner) {
                if (in_team(team, name)) continue;
                const auto peer = visible(world, name, map_id);
                if (peer <= 0 || !due("invite:" + std::to_string(peer), io.now_ms)) continue;
                return send(io, 50016, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::invite, peer, team.id()),
                            "invite", peer, "INVITE");
            }
            return idle("");
        }
        // join: chỉ nhận lời mời của người trong party_partner, đúng serial lời mời mới nhất (core_adapter encode_party).
        if (team.id() >= 0 || !invite_) return idle("");
        if (std::find(partner.begin(), partner.end(), invite_->name) == partner.end()) { invite_.reset(); return idle(""); }
        if (!map->team.join) return skip("map " + std::to_string(map_id) + " không cho vào đội");
        if (team.serial() != invite_->serial) { invite_.reset(); return idle(""); }
        const auto invite = *invite_;
        invite_.reset();
        return send(io, 50018, ktmcore::protocol::team_request(ktmcore::protocol::TeamOp::accept, invite.sender, invite.team),
                    "accept", invite.sender, "ACCEPT");
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent&, const GameIo& io) override {
        if (frame.command != 50016) return;
        // Lời mời mới nhất trong World::team (ktmcore ghi serial cho từng lời mời).
        if (auto update = io.receiver.world.team.snapshot(); update && update->invitation)
            invite_ = *update->invitation;
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (pending_) detail::close_intent(finish, *pending_, contracts::RequestPhase::indeterminate, "party receipt lost; no replay");
        pending_.reset();
        invite_.reset();
    }
    [[nodiscard]] CapabilityStatus status() const override { return {pending_.has_value(), reason_}; }

private:
    // KTTeamManager.MaxTeamSize (GameServer Logic/Manager/Player/Features/KTTeamManager.cs:17): luật server, không có
    // trong config.
    static constexpr std::size_t max_team_size = 6;
    [[nodiscard]] std::uint64_t retry_ms() const { return std::uint64_t(config_->integer("social_retry_ms")); }
    TickResult idle(std::string why) { reason_ = std::move(why); return TickResult::idle; }
    TickResult skip(std::string why) {
        if (why != reason_) std::cout << "party=SKIP reason=" << why << "\n" << std::flush;
        return idle(std::move(why));
    }
    [[nodiscard]] bool due(const std::string& key, std::uint64_t now) const {
        const auto it = retry_.find(key);
        return it == retry_.end() || now >= it->second;
    }
    [[nodiscard]] bool settled(const ktmcore::protocol::Team& team, std::int64_t me) const {
        if (pending_->kind == "create") return team.id() >= 0 && team.leader() == me;
        if (pending_->kind == "invite") return team.id() >= 0 && team.members().contains(pending_->target);
        return team.id() >= 0 && team.members().contains(me);
    }
    static bool in_team(const ktmcore::protocol::Team& team, const std::string& name) {
        return std::any_of(team.members().rows.begin(), team.members().rows.end(),
                           [&](const auto& p) { return p.name == name; });
    }
    // Người chơi tên name đang thấy cùng map (như người chơi bấm vào nhân vật để mời).
    static std::int64_t visible(const ktmcore::session::World& world, const std::string& name, int map) {
        for (const auto* records : {&world.character.peers, &world.character.bots})
            for (const auto& [id, peer] : *records)
                if (peer && peer->text(2) == name && (peer->number(12) == map || peer->number(12) == 0)) return id;
        return 0;
    }
    TickResult send(GameIo& io, int command, const std::string& body, const std::string& kind, std::int64_t target,
                    const char* tag) {
        const auto timeout = std::uint64_t(config_->integer("reply_ms"));
        auto intent = detail::send_intent(io, "b6.party", sequence_, timeout, command, body, kind, target,
                                          "team=" + std::to_string(io.view.server_state->team.id()) + ";target=" +
                                              std::to_string(target));
        if (!intent) {
            // Nhật ký từ chối (còn ý định dở của con khác...): chờ social_retry_ms, không thử lại mỗi nhịp.
            retry_[kind + ":" + std::to_string(target)] = io.now_ms + retry_ms();
            return idle("không ghi được ý định tổ đội");
        }
        std::cout << "party=" << tag << " role=" << io.view.session.role_id << " target=" << target
                  << " team=" << io.view.server_state->team.id() << "\n" << std::flush;
        pending_ = std::move(*intent);
        reason_.clear();
        if (kind == "create") retry_["create:0"] = io.now_ms + retry_ms();
        return TickResult::working;
    }
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<detail::Intent> pending_;
    std::optional<ktmcore::protocol::Invitation> invite_;
    std::map<std::string, std::uint64_t> retry_;
    std::uint64_t sequence_ = 0;
    std::string reason_;
};
} // namespace

std::unique_ptr<Capability> make_party(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports) {
    if (ports.rules_dir.empty()) return std::make_unique<LiveParty>(std::move(data));
    return std::make_unique<PartyCapability>(std::move(ports.rules_dir));
}
} // namespace ktmbot::gameplay::social
