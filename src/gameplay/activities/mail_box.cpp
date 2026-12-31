// Nhận thư có quà (KiemTheMobile#454). Danh sách, nội dung thư là của ktmcore (protocol::Mailbox); ở đây chỉ quyết định lúc nào hỏi, thư nào
// nhận được, và luôn đóng ý định đã mở.
#include "mail_box.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <iostream>
#include <span>

namespace ktmbot::gameplay::activities {
namespace {
using Phase = contracts::RequestPhase;
constexpr int kList = 365, kRead = 366, kClaim = 367;
constexpr std::uint64_t kBagLogMs = 60000;   // như kGiftBagLogMs

const ktmcore::serialization::Value* field(const ktmcore::serialization::Object& row, int tag) {
    for (const auto& [key, value] : row) if (key == tag) return &value;
    return nullptr;
}
std::int64_t number(const ktmcore::serialization::Object& row, int tag, std::int64_t missing = 0) {
    const auto* value = field(row, tag);
    const auto* n = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
    return n ? *n : missing;
}
} // namespace

std::int64_t free_slots(const ktmcore::session::World& world) {
    std::int64_t used = 0;
    for (const auto& row : world.goods.storage.rows(0)) used += number(row, 7) == 0 && number(row, 3, -1) < 0 && number(row, 9) > 0;
    return world.character.role.number(25) - used;
}

MailReply read_mail_reply(std::int64_t role, std::int64_t mail, std::string_view body) {
    std::array<std::int64_t, 3> n{};
    for (std::size_t i = 0; i < n.size(); ++i) {
        const auto at = body.find(':');
        if ((at == body.npos) != (i == n.size() - 1)) return MailReply::malformed;
        const auto part = body.substr(0, at);
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), n[i]);
        if (error != std::errc{} || end != part.data() + part.size()) return MailReply::malformed;
        if (at != body.npos) body.remove_prefix(at + 1);
    }
    if (n[1] != role || n[2] != mail || (n[0] != 1 && n[0] >= 0)) return MailReply::malformed;
    return n[0] == 1 ? MailReply::given : n[0] == -125 ? MailReply::bag_short : MailReply::refused;
}

int mail_slots(const std::vector<MailItem>& items, const std::function<int(int)>& stack) {
    int slots = 0;
    for (const auto& i : items) {
        const int size = std::max(stack ? stack(i.item) : 1, 1), count = std::max(i.count, 1);
        slots += (count - 1) / size + 1;
    }
    return slots;
}

void MailBox::close(const contracts::FinishIntent& finish, Phase phase, const std::string& receipt) {
    // Như gift.claim: server nhớ thư đã nhận và bot hỏi lại danh sách trước lần nhận sau, nên rejected là đã đối chiếu.
    const bool known = phase != Phase::indeterminate;
    const auto done = *std::exchange(claim_, std::nullopt);
    if (finish) (void)finish({done.request, phase, known, known}, done.request.session, receipt, false);
}
void MailBox::drop(std::int64_t mail, const char* why) {
    dropped_[mail] = why;
    if (const auto it = letters_.find(mail); it != letters_.end()) it->second.dropped = why;
}
void MailBox::wait(const GameIo& io) {
    const auto& role = io.receiver.world.character.role;
    const char* cut = role.number(16) <= 0 ? "dead" : role.number(12) != claim_->map ? "map-change" : role.number(16) < claim_->hp ? "hurt" : nullptr;
    if (cut) {
        ask_ = true;
        next_ = io.now_ms + ms("reply_ms");
        close(io.finish, Phase::rejected, std::string("mail reply not awaited;reason=") + cut + ";list-reread=1");
    } else if (io.now_ms >= claim_->request.deadline_monotonic_ms) {
        drop(claim_->mail, "silent");
        ask_ = true;
        close(io.finish, Phase::rejected, "mail reply timed out;list-reread=1");
    }
}
bool MailBox::request(GameIo& io, int command, std::int64_t mail) {
    using Action = ktmcore::protocol::MailAction;
    next_ = io.now_ms + std::max(kMailGapMs, ms("decision_ms"));
    const auto action = command == kList ? Action::list : command == kRead ? Action::read : Action::claim;
    const auto body = io.receiver.world.mail.request(action, io.receiver.world.character.role.number(1), mail);
    return body && io.send(command, std::span(reinterpret_cast<const std::uint8_t*>(body->data()), body->size()));
}
void MailBox::claim(GameIo& io, std::int64_t mail) {
    const auto& role = io.receiver.world.character.role;
    const auto& s = io.view.session;
    contracts::ProtocolRequest intent{s, "mail.claim",
        "mail-claim-" + std::to_string(s.lease_epoch) + "-" + std::to_string(s.connection_generation) + "-" + std::to_string(++sequence_),
        io.now_ms + ms("reply_ms"), true};
    if (!io.start(intent, "mail=" + std::to_string(mail))) { next_ = io.now_ms + ms("reply_ms"); return; }
    claim_ = Claim{std::move(intent), mail, role.number(12), role.number(16)};
    if (request(io, kClaim, mail)) return;
    ask_ = true;
    next_ = io.now_ms + ms("reply_ms");
    close(io.finish, Phase::rejected, "mail claim not sent");
}
void MailBox::read_list(const GameIo& io) {
    reading_.reset();
    const auto box = io.receiver.world.mail.snapshot();
    if (!box) return;
    std::map<std::int64_t, Letter> now;
    for (const auto& row : box->letters) {
        const auto id = number(row, 1);
        if (id <= 0 || number(row, 10) != 1) continue;
        auto& letter = now[id];
        if (const auto old = letters_.find(id); old != letters_.end()) letter = old->second;
        if (const auto why = dropped_.find(id); why != dropped_.end()) letter.dropped = why->second;
    }
    letters_ = std::move(now);
}
void MailBox::read_letter(const GameIo& io) {
    const auto box = io.receiver.world.mail.snapshot();
    if (!box || box->selected != *reading_) return;   // thư khác hoặc gói hỏng: chờ tiếp tới hạn
    const auto id = *std::exchange(reading_, std::nullopt);
    const auto it = letters_.find(id);
    const auto row = std::ranges::find_if(box->letters, [&](const auto& r) { return number(r, 1) == id; });
    if (it == letters_.end() || row == box->letters.end()) return;
    auto& letter = it->second;
    std::vector<MailItem> items;
    letter.items.clear();
    const auto* goods = field(*row, 15);
    if (const auto* list = goods ? std::get_if<ktmcore::serialization::List>(&goods->data) : nullptr)
        for (const auto& value : *list)
            if (const auto* good = std::get_if<ktmcore::serialization::Object>(&value.data)) {
                items.push_back({int(number(*good, 2)), int(number(*good, 9, 1))});
                letter.items += (letter.items.empty() ? "" : ",") + std::to_string(items.back().item) + "*" + std::to_string(items.back().count);
            }
    letter.token = number(*row, 13);
    letter.money = number(*row, 14);
    letter.need = mail_slots(items, [&](int id_) { const auto* d = data_->item(id_); return d ? d->stack : 1; });
}
void MailBox::read_reply(std::string_view body, const GameIo& io) {
    const auto mail = claim_->mail;
    const auto reply = read_mail_reply(io.receiver.world.character.role.number(1), mail, body);
    if (reply == MailReply::malformed) return;
    const auto receipt = "mail reply=" + std::string(body.substr(0, 200));
    if (reply == MailReply::given) {
        if (const auto it = letters_.find(mail); it != letters_.end()) {
            const auto& l = it->second;
            std::cout << "mail=GOT id=" << mail << " items=" << (l.items.empty() ? "0" : l.items) << " token=" << l.token << " money=" << l.money << "\n" << std::flush;
            letters_.erase(it);
        }
        return close(io.finish, Phase::confirmed, receipt);
    }
    if (reply == MailReply::bag_short) {   // server đếm khác bot: chờ có thêm ô so với lúc này
        if (const auto it = letters_.find(mail); it != letters_.end()) it->second.need = std::max(it->second.need, free_slots(io.receiver.world) + 1);
    } else drop(mail, "refused");
    close(io.finish, Phase::rejected, receipt);
}
// mail=STATE khi có đổi; riêng số ô thì cách nhau ít nhất kBagLogMs.
void MailBox::report(std::uint64_t now, std::int64_t room) {
    const char* wait = "none";
    std::int64_t need = 0;
    for (const auto& [id, l] : letters_) {
        if (l.dropped) { if (!need) wait = l.dropped; continue; }
        if (l.need < 0 || l.need <= room) return;   // còn việc làm ngay, chưa phải lúc báo
        need = need ? std::min(need, l.need) : l.need;
        wait = "bag";
    }
    const auto line = "mail=STATE left=" + std::to_string(letters_.size()) + " wait=" + wait;
    const auto bag = need ? " free=" + std::to_string(room) + " need=" + std::to_string(need) : std::string{};
    if (line == logged_ && (bag == logged_bag_ || now < logged_at_ + kBagLogMs)) return;
    logged_ = line; logged_bag_ = bag; logged_at_ = now;
    std::cout << line << bag << "\n" << std::flush;
}

TickResult MailBox::tick(GameIo& io) {
    if (!config_ || !data_) return TickResult::idle;
    if (claim_) { wait(io); return claim_ ? TickResult::working : TickResult::idle; }
    const auto now = io.now_ms;
    if (reading_ && now >= deadline_)
        if (const auto mail = *std::exchange(reading_, std::nullopt)) drop(mail, "silent");
    if (!config_->flag("mail_claim") || io.receiver.world.character.role.number(16) <= 0) return TickResult::idle;
    if (reading_ || now < next_ || !io.start || !io.finish || !io.send || !io.budget.can_dispatch(io.view)) return TickResult::idle;
    if (ask_ || now >= recheck_) {
        if (!request(io, kList, 0)) return TickResult::idle;
        ask_ = false;
        recheck_ = now + kMailRecheckMs;
        reading_ = 0;
        deadline_ = now + ms("reply_ms");
        return TickResult::working;
    }
    if (letters_.empty()) { if (!logged_.empty()) report(now, 0); return TickResult::idle; }
    const auto room = free_slots(io.receiver.world);
    report(now, room);
    for (auto& [mail, letter] : letters_) {
        if (letter.dropped) continue;
        if (letter.need < 0) {
            if (!request(io, kRead, mail)) return TickResult::idle;
            reading_ = mail;
            deadline_ = now + ms("reply_ms");
            return TickResult::working;
        }
        if (letter.need > room) continue;
        claim(io, mail);
        return claim_ ? TickResult::working : TickResult::idle;
    }
    return TickResult::idle;
}
void MailBox::observe(const ktmcore::serialization::Frame& frame, const GameIo& io) {
    if (!data_) return;
    if (frame.command == 833) ask_ = true;   // sang ngày: server gửi quà của ngày mới
    else if (frame.command == kList && reading_ == 0) read_list(io);
    else if (frame.command == kRead && reading_ && *reading_) read_letter(io);
    else if (frame.command == kClaim && claim_) read_reply({reinterpret_cast<const char*>(frame.body.data()), frame.body.size()}, io);
}
void MailBox::interrupted(const contracts::FinishIntent& finish) {
    if (claim_) close(finish, Phase::indeterminate, "mail reply lost; no replay");
    reading_.reset();
    letters_.clear();
    dropped_.clear();
    ask_ = true;
}
} // namespace ktmbot::gameplay::activities
