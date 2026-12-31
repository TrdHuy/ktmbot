// make_gifts: nhận quà miễn phí trong bảng Phúc Lợi (contract KiemTheMobile#386, AGENTS.md mục "Nhận quà hằng ngày"). Đọc trang và chọn mốc
// nhận được là của ktmcore (session::Rewards); ở đây chỉ quyết định lúc nào hỏi, lúc nào nhận, và luôn đóng ý định đã mở.
#include "contract/gifts.hpp"
#include <ktmcore/session/rewards.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <iostream>

namespace ktmbot::gameplay::activities {
namespace {
using Phase = contracts::RequestPhase;
constexpr std::uint64_t kNever = UINT64_MAX;
// Hạn mở mốc kế tính lại sau mỗi lần hỏi trang, lệch dưới mức này là do làm tròn giây: không ghi lại log.
constexpr std::uint64_t kDueJitterMs = 5000;

std::vector<std::string_view> split(std::string_view text, char by) {
    std::vector<std::string_view> out;
    for (;;) {
        const auto at = text.find(by);
        out.push_back(text.substr(0, at));
        if (at == text.npos) return out;
        text.remove_prefix(at + 1);
    }
}
std::optional<int> integer(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return {};
    return value;
}
// Hai trang quay thưởng: một gói nhận không nêu mốc, món vào túi trễ kGiftDeliveryMs.
constexpr bool rolled(GiftPage page) { return page == GiftPage::online || page == GiftPage::login; }
constexpr const char* name(GiftPage page) {
    return page == GiftPage::online ? "online" : page == GiftPage::login ? "login" : page == GiftPage::total ? "total" : "level";
}

enum class Stop { none, refused, silent };   // thôi trang tới gói sang ngày
struct Prize { int id = 0; std::string goods; };
struct Sheet {
    GiftPage page;
    bool ask = true;                 // phải hỏi trang trước khi làm gì khác; bật lại giữa lúc chờ nghĩa là lời đáp sắp tới đã cũ
    bool open = true;
    Stop stop = Stop::none;
    std::uint64_t due = kNever;      // online: lúc mốc kế mở
    std::vector<Prize> ready;        // mốc nhận được ngay
    std::int64_t need = kGiftFreeSlots;
    int claimed = 0, total = 0;
    std::string logged;              // dòng gift=STATE gần nhất, không kể next_ms
    std::uint64_t logged_due = kNever, logged_at = 0;
    std::int64_t logged_room = 0, logged_need = 0;   // số ô ở dòng đó, chỉ dùng khi wait=bag
};
struct Claim { contracts::ProtocolRequest request; std::size_t sheet = 0; Prize prize; std::int64_t map = 0, hp = 0; };

class Gifts final : public Capability {
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::array<Sheet, 4> sheets_{Sheet{GiftPage::online}, Sheet{GiftPage::login}, Sheet{GiftPage::total}, Sheet{GiftPage::level}};
    ktmcore::session::Rewards core_;
    std::optional<std::size_t> asking_;      // trang đang chờ trả lời; chỉ đọc nên không giữ bot
    std::uint64_t ask_deadline_ = 0;
    std::optional<Claim> claim_;             // ý định gift.claim đang mở
    std::uint64_t next_ = 0, delivered_ = 0; // lúc sớm nhất cho gói kế; lúc món vừa nhận đã vào túi
    std::uint64_t sequence_ = 0;
    std::int64_t level_ = 0;

    [[nodiscard]] std::uint64_t ms(std::string_view key) const { return std::uint64_t(config_->integer(key)); }
    // Như KTGlobal.IsHaveSpace: ô có đồ là món ở túi (GoodsData 7 Site bằng 0), không đang mặc (3 Using âm), còn số lượng (9 GCount).
    static std::int64_t free_slots(const ktmcore::session::World& world) {
        std::int64_t used = 0;
        for (const auto& row : world.goods.storage.rows(0)) {
            const auto number = [&](int key, std::int64_t missing) {
                for (const auto& [tag, value] : row)
                    if (tag == key) if (const auto* n = std::get_if<std::int64_t>(&value.data)) return *n;
                return missing;
            };
            used += number(7, 0) == 0 && number(3, -1) < 0 && number(9, 0) > 0;
        }
        return world.character.role.number(25) - used;
    }
    static bool send(GameIo& io, int command, const std::string& body) {
        return io.send(command, std::span(reinterpret_cast<const std::uint8_t*>(body.data()), body.size()));
    }
    // Nhật ký chỉ đóng được rejected khi ghi là đã đối chiếu (Store::finish_gameplay_intent). Ở đây đúng như vậy: server nhớ mốc đã nhận và
    // bot luôn hỏi lại trang trước lần nhận sau, nên không bao giờ nhận trùng dù lời đáp tới muộn.
    void close(const contracts::FinishIntent& finish, Phase phase, const std::string& receipt) {
        const bool known = phase != Phase::indeterminate;
        const auto done = *std::exchange(claim_, std::nullopt);
        if (finish) (void)finish({done.request, phase, known, known}, done.request.session, receipt, false);
    }
    static void give_up(Sheet& sheet, Stop why) {
        sheet.ready.clear();
        if (!sheet.ask) sheet.stop = why;
    }
    // Đang chờ lời đáp. Hết hạn thì thôi trang; chết, đổi map, bị đánh thì nhả ngay cho sống sót rồi hỏi lại trang sau.
    void wait(const GameIo& io) {
        const auto& role = io.receiver.world.character.role;
        const char* cut = role.number(16) <= 0 ? "dead" : role.number(12) != claim_->map ? "map-change" : role.number(16) < claim_->hp ? "hurt" : nullptr;
        auto& sheet = sheets_[claim_->sheet];
        if (cut) {
            sheet.ask = true;
            sheet.ready.clear();
            next_ = io.now_ms + ms("reply_ms");
            if (rolled(sheet.page)) delivered_ = io.now_ms + kGiftDeliveryMs;
            close(io.finish, Phase::rejected, std::string("gift reply not awaited;reason=") + cut + ";page-reread=1");
        } else if (io.now_ms >= claim_->request.deadline_monotonic_ms) {
            give_up(sheet, Stop::silent);
            close(io.finish, Phase::rejected, "gift reply timed out;page-reread=1");
        }
    }
    void ask(GameIo& io, std::size_t index) {
        auto& sheet = sheets_[index];
        next_ = io.now_ms + ms("decision_ms");
        const auto request = core_.open(int(sheet.page), io.receiver.world.character.role.number(1));
        if (!request || !send(io, request->first, request->second)) return;
        sheet.ask = false;
        sheet.due = kNever;
        sheet.ready.clear();
        asking_ = index;
        ask_deadline_ = io.now_ms + ms("reply_ms");
    }
    void claim(GameIo& io, std::size_t index) {
        auto& sheet = sheets_[index];
        const auto& role = io.receiver.world.character.role;
        const auto prize = sheet.ready.front();
        const auto& s = io.view.session;
        contracts::ProtocolRequest request{s, "gift.claim",
            "gift-claim-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" + std::to_string(++sequence_),
            io.now_ms + ms("reply_ms"), true};
        if (!io.start(request, "page=" + std::to_string(int(sheet.page)) + ";id=" + std::to_string(prize.id))) {
            next_ = io.now_ms + ms("reply_ms");   // nhật ký chưa nhận: không gửi, không hỏi dồn
            return;
        }
        next_ = io.now_ms + ms("decision_ms");
        claim_ = Claim{std::move(request), index, prize, role.number(12), role.number(16)};
        const auto me = std::to_string(role.number(1));
        if (send(io, int(sheet.page) + 1, rolled(sheet.page) ? me : me + ":" + std::to_string(prize.id))) return;
        sheet.ask = true;
        next_ = io.now_ms + ms("reply_ms");
        close(io.finish, Phase::rejected, "gift claim not sent");
    }
    // gift=STATE của các trang đã có trả lời, chỉ khi có đổi; riêng số ô thì cách nhau ít nhất kGiftBagLogMs.
    void report(std::uint64_t now, std::int64_t room) {
        for (auto& s : sheets_) {
            if (s.stop == Stop::none && (s.ask || (asking_ && &s == &sheets_[*asking_]))) continue;
            const char* wait = s.stop == Stop::silent ? "silent" : s.stop == Stop::refused ? "refused" : !s.open ? "closed"
                : !s.ready.empty() ? (room < s.need ? "bag" : "none") : s.claimed < s.total ? "time" : "none";
            const auto line = "gift=STATE page=" + std::string(name(s.page)) + " claimed=" + std::to_string(s.claimed) + " total=" +
                              std::to_string(s.total) + " wait=" + wait;
            const bool bag = std::string_view(wait) == "bag";
            const auto drift = std::max(s.due, s.logged_due) - std::min(s.due, s.logged_due);
            const bool slots = bag && (room != s.logged_room || s.need != s.logged_need) && now >= s.logged_at + kGiftBagLogMs;
            if (line == s.logged && drift < kDueJitterMs && !slots) continue;
            s.logged = line;
            s.logged_due = s.due;
            s.logged_at = now;
            s.logged_room = room;
            s.logged_need = s.need;
            std::cout << line << " next_ms=" << (s.due == kNever || s.due <= now ? 0 : s.due - now);
            if (bag) std::cout << " free=" << room << " need=" << s.need;
            std::cout << "\n" << std::flush;
        }
    }
    void read_page(const ktmcore::serialization::Frame& frame, const GameIo& io) {
        auto& s = sheets_[*std::exchange(asking_, std::nullopt)];
        const auto update = core_.receive(frame.command, frame.body, io.schema, int(io.receiver.world.character.role.number(5)), std::int64_t(io.now_ms));
        if (!update.publish) return give_up(s, Stop::silent);
        const ktmcore::state::Entity page(core_.metadata);
        s.open = s.page == GiftPage::level;   // trang thăng cấp không có trường mở
        for (const auto& [tag, value] : page.fields)
            if (tag == (s.page == GiftPage::online ? 2 : 3)) if (const auto* open = std::get_if<bool>(&value.data)) s.open = *open;
        s.claimed = 0;
        s.total = int(core_.rows().size());
        s.ready.clear();
        std::vector<OnlineStep> steps;
        for (const auto& row : core_.rows()) {
            s.claimed += row.state == 2;
            if (s.open && row.state == 1) s.ready.push_back({int(row.prize.id), row.prize.goods});
            steps.push_back({int(row.prize.id), int(row.prize.threshold)});
        }
        if (s.page != GiftPage::online || !s.open) return;
        if (const auto left = next_online_ms(int(page.number(4)), int(page.number(5)), steps); left && *left) s.due = io.now_ms + *left;
    }
    void read_reply(std::string_view body, const GameIo& io) {
        auto& s = sheets_[claim_->sheet];
        const auto reply = read_gift_reply(s.page, body);
        if (reply == GiftReply::malformed) return;
        const auto receipt = "gift reply=" + std::string(body.substr(0, 200));
        if (reply == GiftReply::given) {
            log_got(s.page, claim_->prize, body);
            s.ask = true;
            s.ready.clear();
            s.need = kGiftFreeSlots;
            if (rolled(s.page)) delivered_ = io.now_ms + kGiftDeliveryMs;
            return close(io.finish, Phase::confirmed, receipt);
        }
        // Server đếm khác bot: chờ có thêm ô so với lúc này. Từ chối khác: thôi trang.
        if (reply == GiftReply::bag_short) s.need = std::max<std::int64_t>(kGiftFreeSlots, free_slots(io.receiver.world) + 1);
        else give_up(s, Stop::refused);
        close(io.finish, Phase::rejected, receipt);
    }
    // Nhiều món thì item, count nối bằng "|", cùng thứ tự.
    static void log_got(GiftPage page, const Prize& prize, std::string_view body) {
        std::string items, counts;
        for (const auto good : split(rolled(page) ? split(body, ':')[4] : std::string_view(prize.goods), '|')) {
            const auto pair = split(good, ',');
            if (pair.size() < 2 || !integer(pair[0]) || !integer(pair[1])) continue;
            if (!items.empty()) { items += '|'; counts += '|'; }
            items += pair[0];
            counts += pair[1];
        }
        const auto id = rolled(page) ? *integer(split(body, ':')[2]) : prize.id;   // trang quay: mốc là do server chọn
        std::cout << "gift=GOT page=" << name(page) << " id=" << id << " item=" << (items.empty() ? "0" : items) << " count="
                  << (counts.empty() ? "0" : counts) << "\n" << std::flush;
    }

public:
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }

    TickResult tick(GameIo& io) override {
        if (!config_) return TickResult::idle;
        if (claim_) {
            wait(io);
            return claim_ ? TickResult::working : TickResult::idle;
        }
        const auto now = io.now_ms;
        if (asking_ && now >= ask_deadline_) give_up(sheets_[*std::exchange(asking_, std::nullopt)], Stop::silent);
        const auto& world = io.receiver.world;
        if (!config_->flag("gift_claim") || world.character.role.number(16) <= 0) return TickResult::idle;
        const auto level = world.character.role.number(5);
        if (level_ > 0 && level > level_) sheets_.back().ask = true;
        level_ = level;
        const bool waiting = std::ranges::any_of(sheets_, [](const auto& s) { return !s.ready.empty(); });
        const auto room = waiting ? free_slots(world) : 0;   // chỉ đếm túi khi có quà đang chờ
        report(now, room);
        if (asking_ || now < next_ || !io.start || !io.finish || !io.send || !io.budget.can_dispatch(io.view)) return TickResult::idle;
        for (std::size_t i = 0; i < sheets_.size(); ++i) {
            const auto& s = sheets_[i];
            if (s.stop != Stop::none || (!s.ask && now < s.due)) continue;
            ask(io, i);
            return asking_ ? TickResult::working : TickResult::idle;
        }
        if (now < delivered_) return TickResult::idle;
        for (std::size_t i = 0; i < sheets_.size(); ++i) {
            const auto& s = sheets_[i];
            if (s.stop != Stop::none || s.ready.empty() || room < s.need) continue;
            claim(io, i);
            return claim_ ? TickResult::working : TickResult::idle;
        }
        return TickResult::idle;
    }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent&, const GameIo& io) override {
        if (frame.command == 833) {   // server đã sang ngày
            for (auto& s : sheets_) {
                s.ask = true;
                s.stop = Stop::none;
                s.due = kNever;
                s.ready.clear();
            }
        } else if (asking_ && frame.command == int(sheets_[*asking_].page)) {
            read_page(frame, io);
        } else if (claim_ && frame.command == int(sheets_[claim_->sheet].page) + 1) {
            read_reply({reinterpret_cast<const char*>(frame.body.data()), frame.body.size()}, io);
        }
    }
    void interrupted(const contracts::FinishIntent& finish) override {
        if (claim_) close(finish, Phase::indeterminate, "gift reply lost; no replay");
        asking_.reset();
        for (auto& s : sheets_) s = Sheet{s.page};
    }
    [[nodiscard]] CapabilityStatus status() const override {
        return {claim_.has_value(), claim_ ? "Đang nhận quà hằng ngày" : ""};
    }
};
} // namespace

GiftReply read_gift_reply(GiftPage page, std::string_view body) {
    const auto fields = split(body, ':');
    const std::size_t size = rolled(page) ? 5 : page == GiftPage::total ? 3 : 2, code = rolled(page) ? 1 : page == GiftPage::total ? 2 : 0,
                      step = rolled(page) ? 2 : 1;
    if (fields.size() != size) return GiftReply::malformed;
    const auto value = integer(fields[code]);
    if (!value || !integer(fields[step])) return GiftReply::malformed;
    if (*value == 1) return GiftReply::given;
    const bool bag = (page == GiftPage::login && *value == -1) || (page == GiftPage::total && *value == -3) || (page == GiftPage::level && *value == 5);
    return bag ? GiftReply::bag_short : GiftReply::refused;
}

std::optional<std::uint64_t> next_online_ms(int online_seconds, int claimed_step, const std::vector<OnlineStep>& steps) {
    std::optional<std::uint64_t> best;
    for (const auto& s : steps) {
        if (s.step <= claimed_step) continue;
        const auto left = std::max<std::int64_t>(0, std::int64_t(s.seconds) + 1 - online_seconds);
        best = std::min(best.value_or(kNever), std::uint64_t(left) * 1000);
    }
    return best;
}

std::unique_ptr<Capability> make_gifts(std::shared_ptr<const contracts::GameData>) { return std::make_unique<Gifts>(); }
} // namespace ktmbot::gameplay::activities
