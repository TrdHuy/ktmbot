// make_clan (contract B6, AGENTS.md mục "Gia tộc và bang hội"): lập, xin vào hoặc rời gia tộc, duyệt đơn (KiemTheMobile#395), tộc trưởng nhận lời chiêu mộ
// hoặc đưa gia tộc rời bang. Thân gói do ktmcore dựng (World::family, World::guild). Gói đọc (danh sách, mở bảng) không
// có tác dụng phụ nên không ghi nhật ký; gói đổi gia tộc, bang ghi ý định trước khi gửi.
#include "contract/social.hpp"
#include "journal.hpp"
#include <ktmcore/protocol/family.hpp>
#include <ktmcore/protocol/guild.hpp>
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <charconv>
#include <iostream>
#include <map>
#include <set>
#include <string_view>
#include <utility>

namespace ktmbot::gameplay::social {
namespace {
using Family = ktmcore::protocol::Family;
using GuildOp = ktmcore::protocol::GuildOp;

constexpr std::int64_t kFoundLevel = 30;                 // KT_TCPHandler_Family.cs, CMD_KT_FAMILY_CREATE: cấp thấp nhất để lập gia tộc
constexpr std::int64_t kNameTaken = -1;                  // cùng chỗ đó: tên đã có
constexpr std::uint64_t kFoundAgainMs = 3600000;         // server từ chối lập (tên sai, thiếu bạc): rất lâu mới thử lại
constexpr std::uint64_t kRosterMs = 300000;              // còn chờ người được phép thì bao lâu xem lại đơn một lần

// Số đứng đầu câu trả lời: server có thể thêm dấu nháy đơn hoặc các phần sau dấu hai chấm.
std::optional<std::int64_t> leading(const ktmcore::serialization::Bytes& body) {
    const std::string_view text(reinterpret_cast<const char*>(body.data()), body.size());
    std::int64_t out = 0;
    return std::from_chars(text.data(), text.data() + text.size(), out).ec == std::errc{} ? std::optional(out) : std::nullopt;
}

// Gói đọc đang chờ trả lời (không ghi nhật ký).
struct Read { int command = 0; std::uint64_t deadline = 0; };

class Clan final : public Capability {
public:
    explicit Clan(std::shared_ptr<const contracts::GameData> data) : data_(std::move(data)) {}

    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }

    TickResult tick(GameIo& io) override {
        if (!config_) { reason_ = "chưa nhận config hành vi (set_behavior_config)"; return TickResult::failed; }
        if (!io.view.server_state) return TickResult::idle;
        const auto& role = io.view.server_state->character.role;
        if (pending_) {
            if (!settle(io)) return TickResult::working;
        }
        if (read_) {
            if (!read_done(io) && io.now_ms < read_->deadline) return TickResult::working;
            read_.reset();
        }
        reason_.clear();
        if (role.number(16) <= 0 || !io.budget.can_dispatch(io.view)) return TickResult::idle;
        const auto& family_mode = config_->choice("family_mode");
        const auto& guild_mode = config_->choice("guild_mode");
        if (family_mode == "join" || family_mode == "found") { if (auto r = family_join(io)) return *r; }
        else if (family_mode == "leave") { if (auto r = family_leave(io)) return *r; }
        if (guild_mode == "accept") { if (auto r = guild_accept(io)) return *r; }
        else if (guild_mode == "leave") { if (auto r = guild_leave(io)) return *r; }
        return TickResult::idle;
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& event,
                 const GameIo& io) override {
        auto& world = io.receiver.world;
        if (frame.command == 50085) {
            // Danh sách gia tộc (FamilyInfo: 1 mã, 2 tên; KT_TCPHandler_Family.cs:185-272) qua World::family.
            if (auto view = world.family.snapshot(); view && view->mode == ktmcore::protocol::FamilyView::Mode::list) {
                families_.clear();
                for (const auto& row : view->choices) {
                    const ktmcore::state::Entity entity(row);
                    families_[entity.text(2)] = entity.number(1);
                }
                listed_ = true;
            }
        } else if (frame.command == 50083) {
            // Trả lời đơn xin vào: 0 đã nhận, -1 đã xin rồi, số âm khác bị từ chối (KT_TCPHandler_Family.cs:1055-1150).
            if (!pending_ || pending_->kind != "apply") return;
            if (const auto reply = leading(frame.body)) apply_reply_ = int(*reply);
            else std::cout << "family=APPLY-UNREADABLE bytes=" << frame.body.size() << "\n" << std::flush;
        } else if (frame.command == 50082) {
            if (pending_ && pending_->kind == "found") found_reply_ = leading(frame.body);
        } else if (frame.command == 50092) {
            read_roster(world);
        } else if (frame.command == 50090) {
            // "200:role:tên:...": đã vào (KT_TCPHandler_Family.cs:1118). ktmcore cập nhật bảng gia tộc trong World::family.
            if (pending_ && pending_->kind == "admit") admitted_ = leading(frame.body) == 200;
            read_roster(world);
        } else if (frame.command == 50101) {
            guild_opened_ = true;
        }
        if (event.invitation && event.invitation->op == GuildOp::recruit) invite_ = *event.invitation;
    }

    void interrupted(const contracts::FinishIntent& finish) override {
        if (pending_) detail::close_intent(finish, *pending_, contracts::RequestPhase::indeterminate, "clan receipt lost; no replay");
        pending_.reset();
        read_.reset();
        invite_.reset();
        apply_reply_.reset();
        found_reply_.reset();
        admitted_ = false;
        listed_ = guild_opened_ = roster_ = false;
        next_roster_ = 0;
    }
    [[nodiscard]] CapabilityStatus status() const override { return {pending_.has_value() || read_.has_value(), reason_}; }

private:
    [[nodiscard]] std::uint64_t retry_ms() const { return std::uint64_t(config_->integer("social_retry_ms")); }
    [[nodiscard]] std::uint64_t reply_ms() const { return std::uint64_t(config_->integer("reply_ms")); }
    [[nodiscard]] static const ktmcore::state::Entity& role(const GameIo& io) { return io.view.server_state->character.role; }
    [[nodiscard]] static ktmcore::protocol::GuildRole guild_role(const GameIo& io) {
        const auto& r = role(io);
        return {r.number(1), r.number(6), r.number(8), r.number(38), r.number(39), r.number(7)};
    }

    std::optional<TickResult> skip(const std::string& area, const std::string& why) {
        const auto line = area + "=SKIP reason=" + why;
        if (line != skipped_[area]) { std::cout << line << "\n" << std::flush; skipped_[area] = line; }
        reason_ = line;
        return std::nullopt;
    }
    TickResult read(GameIo& io, int command, const std::string& body) {
        const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(body.data()), body.size());
        if (!io.send || !io.send(command, bytes)) { reason_ = "gửi gói " + std::to_string(command) + " lỗi"; return TickResult::idle; }
        read_ = Read{command, io.now_ms + reply_ms()};
        return TickResult::working;
    }
    [[nodiscard]] bool read_done(const GameIo& io) const {
        if (read_->command == 50085) return listed_;
        if (read_->command == 50092) return io.view.server_state->family.opened();
        if (read_->command == 50101) return guild_opened_;
        return true;
    }
    TickResult write(GameIo& io, int command, const std::string& body, std::string kind, std::int64_t target) {
        const bool apply = kind == "apply";
        auto intent = detail::send_intent(io, "b6.clan", sequence_, reply_ms(), command, body, std::move(kind), target,
                                          "command=" + std::to_string(command) + ";target=" + std::to_string(target));
        if (!intent) {
            // Nhật ký từ chối: chờ social_retry_ms như lần gửi không có kết quả, không thử lại mỗi nhịp.
            (apply ? next_apply_ : next_write_) = io.now_ms + retry_ms();
            reason_ = "không ghi được ý định gia tộc, bang";
            return TickResult::idle;
        }
        pending_ = std::move(*intent);
        return TickResult::working;
    }
    // Đóng ý định đang chờ theo trạng thái server. true: đã đóng, nhịp này làm tiếp được.
    bool settle(GameIo& io) {
        const auto& r = role(io);
        const auto& kind = pending_->kind;
        std::optional<contracts::RequestPhase> phase;
        std::string receipt;
        if (kind == "apply" && apply_reply_) {
            const bool accepted = *apply_reply_ == 0 || *apply_reply_ == -1;
            phase = accepted ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected;
            receipt = "reply=" + std::to_string(*apply_reply_);
            if (accepted) std::cout << "family=APPLY id=" << pending_->target << " reply=" << *apply_reply_ << "\n" << std::flush;
            else std::cout << "family=SKIP reason=rejected reply=" << *apply_reply_ << "\n" << std::flush;
            apply_reply_.reset();
            next_apply_ = io.now_ms + retry_ms();
        } else if (kind == "found" && (found_reply_ || r.number(8) > 0)) {
            const auto reply = r.number(8) > 0 ? 0 : *found_reply_;
            found_reply_.reset();
            phase = reply == 0 ? contracts::RequestPhase::confirmed : contracts::RequestPhase::rejected;
            receipt = "reply=" + std::to_string(reply);
            listed_ = false;                             // mã gia tộc vừa lập, hoặc vừa bị bot khác lập trước, ở danh sách mới
            next_list_ = io.now_ms;
            if (reply == 0) std::cout << "family=CREATE name=" << founding_ << "\n" << std::flush;
            else if (reply != kNameTaken) {
                next_found_ = io.now_ms + kFoundAgainMs;
                std::cout << "family=SKIP reason=create-refused reply=" << reply << "\n" << std::flush;
            }
        } else if (kind == "admit" && std::exchange(admitted_, false)) {
            phase = contracts::RequestPhase::confirmed;
            receipt = "status=200";
            std::cout << "family=ADMIT role=" << pending_->target << "\n" << std::flush;
        } else if (kind == "family_quit" && r.number(8) == 0) {
            phase = contracts::RequestPhase::confirmed;
            receipt = "family=0";
            std::cout << "family=LEFT id=" << pending_->target << "\n" << std::flush;
        } else if (kind == "guild_answer" && r.number(6) == pending_->target) {
            phase = contracts::RequestPhase::confirmed;
            receipt = "guild=" + std::to_string(r.number(6));
            std::cout << "guild=JOINED id=" << pending_->target << "\n" << std::flush;
        } else if (kind == "guild_quit" && r.number(6) == 0) {
            phase = contracts::RequestPhase::confirmed;
            receipt = "guild=0";
            std::cout << "guild=LEFT id=" << pending_->target << "\n" << std::flush;
        } else if (io.now_ms >= pending_->request.deadline_monotonic_ms) {
            // Hết reply_ms mà server không trả lời, không đổi gia tộc/bang: đóng rejected (journal.hpp), bot làm tiếp.
            phase = contracts::RequestPhase::rejected;
            receipt = "no server change after reply_ms";
            if (kind == "apply") next_apply_ = io.now_ms + retry_ms();
            else if (kind == "found") next_found_ = io.now_ms + kFoundAgainMs;
            else if (kind == "admit") applicants_.erase(pending_->target);   // đơn đã hủy, gia tộc đầy: lần xem sau sẽ biết
            else next_write_ = io.now_ms + retry_ms();
            std::cout << "clan=TIMEOUT kind=" << kind << " target=" << pending_->target << "\n" << std::flush;
        }
        if (!phase) return false;
        detail::close_intent(io.finish, *pending_, *phase, receipt);
        pending_.reset();
        return true;
    }

    std::optional<TickResult> family_join(GameIo& io) {
        const auto& names = config_->list("family_name");
        if (names.empty()) { reason_ = "family_mode join cần family_name"; return std::nullopt; }
        const auto& r = role(io);
        if (!listed_) {
            if (io.now_ms < next_list_) return std::nullopt;
            // World::family giữ danh sách đầu tiên tới khi đổi map: xóa để nhận danh sách mới, kể cả khi vừa lập xong gia tộc
            // (KiemTheMobile#487). Bảng gia tộc thì admit, family_leave tự mở lại.
            io.receiver.world.family.clear();
            return read(io, 50085, Family::list_packet(r.number(1)));
        }
        const auto found = families_.find(names.front());
        if (found == families_.end()) {
            if (config_->choice("family_mode") == "found" && r.number(8) <= 0 && io.view.joined_faction() > 0 && r.number(5) >= kFoundLevel && io.now_ms >= next_found_) {
                const auto body = Family::create(r.number(1), names.front(), true);
                if (!body) return std::nullopt;
                founding_ = names.front();
                return write(io, 50082, *body, "found", 0);
            }
            listed_ = false;
            next_list_ = io.now_ms + retry_ms();
            return skip("family", "not-found name=" + names.front());
        }
        const auto id = found->second;
        if (r.number(8) == id) {
            if (joined_logged_ != id) { std::cout << "family=JOINED id=" << id << "\n" << std::flush; joined_logged_ = id; }
            return admit(io, id);
        }
        if (r.number(8) > 0) return skip("family", "other-family");
        if (io.now_ms < next_apply_) return std::nullopt;
        const auto join = io.view.server_state->family.join(r.number(1), r.number(8), id);
        // Đổi map thì World::family mất danh sách: xin lại, không coi là gia tộc không nhận người (KiemTheMobile#487).
        if (join.error == ktmcore::protocol::FamilyJoin::Error::missing) { listed_ = false; return std::nullopt; }
        if (!join.body) {
            next_apply_ = io.now_ms + retry_ms();
            return skip("family", join.error == ktmcore::protocol::FamilyJoin::Error::full ? "full" : "not-joinable");
        }
        return write(io, 50083, *join.body, "apply", id);
    }

    void read_roster(const ktmcore::session::World& world) {
        const auto view = world.family.opened() ? const_cast<Family&>(world.family).snapshot() : std::nullopt;
        if (!view || view->mode != ktmcore::protocol::FamilyView::Mode::roster) return;
        roster_ = true;
        members_.clear();
        applicants_.clear();
        for (const auto& row : view->members) members_.insert(ktmcore::state::Entity(row).text(2));
        for (const auto& row : view->applicants) {
            const ktmcore::state::Entity asking(row);
            applicants_[asking.number(2)] = asking.text(3);
        }
    }
    // Tộc trưởng, tộc phó đồng ý đơn của người có tên trong family_member. Không từ chối ai (KiemTheMobile#395).
    std::optional<TickResult> admit(GameIo& io, std::int64_t family) {
        const auto& allowed = config_->list("family_member");
        const auto& r = role(io);
        if ((r.number(39) != 1 && r.number(39) != 2) || io.now_ms < next_write_) return std::nullopt;
        if (std::all_of(allowed.begin(), allowed.end(), [&](const auto& name) { return members_.contains(name) || name == r.text(2); })) return std::nullopt;
        if (roster_ && io.view.server_state->family.opened())
            for (const auto& [who, name] : applicants_) {
                // Đơn của chính mình (gửi trước khi biết gia tộc đã lập, KiemTheMobile#487): server không bao giờ nhận.
                if (who == r.number(1) || std::find(allowed.begin(), allowed.end(), name) == allowed.end()) continue;
                const auto body = io.view.server_state->family.manage({r.number(1), family, r.number(39)}, ktmcore::protocol::FamilyOp::admit, who, 0, true);
                if (body) return write(io, 50090, *body, "admit", who);
            }
        if (io.now_ms < next_roster_) return std::nullopt;
        const auto body = Family::open(family);
        if (!body) return std::nullopt;
        next_roster_ = io.now_ms + kRosterMs;
        roster_ = false;
        io.receiver.world.family.clear();                // World::family giữ bảng đầu tiên: xóa để nhận bảng mới
        return read(io, 50092, *body);
    }

    std::optional<TickResult> family_leave(GameIo& io) {
        const auto& r = role(io);
        const auto family = r.number(8);
        if (family <= 0) return std::nullopt;
        if (r.number(39) == 1) return skip("family", "master");
        if (io.now_ms < next_write_) return std::nullopt;
        const auto& world = *io.view.server_state;
        if (!world.family.opened()) {
            const auto body = Family::open(family);
            if (!body) return std::nullopt;
            return read(io, 50092, *body);
        }
        const auto body = world.family.manage({r.number(1), family, r.number(39)}, ktmcore::protocol::FamilyOp::quit, 0, 0, true);
        if (!body) return skip("family", "not-leavable");
        return write(io, 50091, *body, "family_quit", family);
    }

    std::optional<TickResult> guild_accept(GameIo& io) {
        const auto& names = config_->list("guild_name");
        if (names.empty()) { reason_ = "guild_mode accept cần guild_name"; return std::nullopt; }
        const auto& r = role(io);
        if (r.number(6) > 0) { invite_.reset(); return std::nullopt; }
        if (r.number(39) != 1) { invite_.reset(); return skip("guild", "not-family-master"); }
        if (!invite_) return std::nullopt;
        const auto invite = *invite_;
        invite_.reset();
        if (std::find(names.begin(), names.end(), invite.title) == names.end())
            return skip("guild", "other-guild name=" + invite.title);
        const auto answer = ktmcore::protocol::Guild::answer(guild_role(io), invite, true);
        if (!answer.body || answer.op != GuildOp::accept_recruit) return std::nullopt;
        return write(io, 50119, *answer.body, "guild_answer", invite.group);
    }

    std::optional<TickResult> guild_leave(GameIo& io) {
        const auto& r = role(io);
        const auto guild = r.number(6);
        if (guild <= 0) return std::nullopt;
        if (r.number(39) != 1) return skip("guild", "not-family-master");
        if (r.number(38) == 1) return skip("guild", "guild-master");
        if (io.now_ms < next_write_) return std::nullopt;
        auto& world = io.receiver.world;
        if (!guild_opened_) {
            const auto open = world.guild.request(guild_role(io), {GuildOp::open});
            if (!open.body) return std::nullopt;
            return read(io, 50101, *open.body);
        }
        const auto quit = world.guild.request(guild_role(io), {GuildOp::quit, 0, 0, true});
        if (!quit.body || quit.op != GuildOp::quit) { guild_opened_ = false; return skip("guild", "not-leavable"); }
        return write(io, 50121, *quit.body, "guild_quit", guild);
    }

    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<detail::Intent> pending_;
    std::optional<Read> read_;
    std::optional<ktmcore::protocol::InvitationData> invite_;
    std::optional<int> apply_reply_;
    std::map<std::string, std::int64_t> families_;
    std::optional<std::int64_t> found_reply_;            // trả lời lập gia tộc
    std::string founding_;
    std::set<std::string> members_;                      // bảng gia tộc gần nhất: tên thành viên, người xin vào (role -> tên)
    std::map<std::int64_t, std::string> applicants_;
    bool roster_ = false, admitted_ = false;
    std::uint64_t next_found_ = 0, next_roster_ = 0;
    std::map<std::string, std::string> skipped_;
    bool listed_ = false, guild_opened_ = false;
    std::int64_t joined_logged_ = 0;
    std::uint64_t next_list_ = 0, next_apply_ = 0, next_write_ = 0, sequence_ = 0;
    std::string reason_;
};
} // namespace

std::unique_ptr<Capability> make_clan(std::shared_ptr<const ktmbot::contracts::GameData> data) {
    return std::make_unique<Clan>(std::move(data));
}
} // namespace ktmbot::gameplay::social
