// Rao tìm tổ đội (KiemTheMobile#467): hàm thuần của contract/shout.hpp. Không gửi gói, không đọc config, không nhớ gì.
#include "contract/shout.hpp"
#include <algorithm>
#include <charconv>
#include <string_view>

namespace ktmbot::gameplay::social {
namespace {
constexpr std::string_view kSeek = " tìm đội: ", kSeats = ", còn ", kSeatsEnd = " chỗ", kMany = ", càng đông càng tốt", kMeet = ". Hẹn ở ",
                           kTyped = "@GOTO_", kLinked = "<link=\"GoTo_", kEnd = " đi. Tới nơi mình mời vào đội.";
constexpr std::string_view kAsk = "Có bạn", kAskEnd = " xin vào mà đội đủ người rồi. Ai đổi đội được thì nhường một chỗ nhé, không ai nhường cũng không sao.",
                           kTold = " ơi, mình nhường chỗ rồi. Bạn bấm xin vào đội lần nữa nhé.";

std::size_t chars(std::string_view text) {
    return std::size_t(std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; }));
}
std::string levels(const Shout& s) {
    const bool open = s.max_level <= 0 || s.max_level >= 1000;
    if (open) return s.min_level <= 1 ? "mọi cấp" : "cấp " + std::to_string(s.min_level) + " trở lên";
    return "cấp " + std::to_string(s.min_level) + (s.max_level > s.min_level ? " tới " + std::to_string(s.max_level) : "");
}
std::string leaving(const Shout& s) {
    if (s.leave_minute < 0 || s.leave_minute >= 24 * 60) return "khoảng " + std::to_string(std::max(1, s.minutes_left)) + " phút nữa";
    const auto two = [](int n) { return (n < 10 ? "0" : "") + std::to_string(n); };
    return two(s.leave_minute / 60) + ":" + two(s.leave_minute % 60);
}
// Số không âm ở đầu text, cắt khỏi text.
std::optional<int> take_number(std::string_view& text) {
    int n = 0;
    const auto r = std::from_chars(text.data(), text.data() + text.size(), n);
    if (r.ec != std::errc{} || r.ptr == text.data() || n < 0) return {};
    text.remove_prefix(std::size_t(r.ptr - text.data()));
    return n;
}
// Cắt text tới hết part. false: không có part.
bool skip_past(std::string_view& text, std::string_view part) {
    const auto at = text.find(part);
    if (at == text.npos) return false;
    text.remove_prefix(at + part.size());
    return true;
}
bool plain(const std::string& name) { return !name.empty() && chars(name) <= 30 && name.find_first_of("#<>@") == name.npos; }
} // namespace

std::string shout_text(const Shout& s) {
    if (s.title.empty() || s.map <= 0 || s.title.find_first_of("#<>@") != s.title.npos) return {};
    auto out = s.title;
    out.append(kSeek).append(levels(s));
    if (s.seats < 0) out.append(kMany);
    else out.append(kSeats).append(std::to_string(s.seats)).append(kSeatsEnd);
    out.append(kMeet).append(kTyped).append(std::to_string(s.map) + "_" + std::to_string(s.at.x) + "_" + std::to_string(s.at.y));
    out.append(", ").append(leaving(s)).append(kEnd);
    return chars(out) <= kChatChars ? out : std::string{};
}

std::optional<HeardShout> shout_read(const std::string& text) {
    std::string_view rest = text;
    const auto seek = rest.find(kSeek);
    if (seek == rest.npos || seek == 0) return {};
    HeardShout out;
    out.title = rest.substr(0, seek);
    if (out.title.find_first_of("#<>@") != out.title.npos) return {};
    rest.remove_prefix(seek + kSeek.size());
    const auto meet = rest.find(kMeet);
    if (meet == rest.npos) return {};
    auto room = rest.substr(0, meet), place = rest.substr(meet + kMeet.size());
    if (room.ends_with(kMany)) out.seats = -1;
    else {
        const auto seats = skip_past(room, kSeats) ? take_number(room) : std::nullopt;
        if (!seats || room != kSeatsEnd) return {};
        out.seats = *seats;
    }
    if (place.starts_with(kTyped)) place.remove_prefix(kTyped.size());
    else if (!skip_past(place, kLinked)) return {};
    const auto map = take_number(place);
    if (!map || *map <= 0) return {};
    for (int i = 0; i < 2; ++i) {   // tọa độ: phải có đủ hai số
        if (!place.starts_with('_')) return {};
        place.remove_prefix(1);
        if (!take_number(place)) return {};
    }
    out.map = *map;
    return out;
}

std::uint64_t shout_turn(std::int64_t role) { return std::uint64_t(role < 0 ? -role : role) % std::uint64_t(kShoutTurns) * kShoutTurnMs; }

bool may_shout(const ShoutNow& n, std::uint64_t again_ms) {
    if (n.said >= kShoutMax || n.seats == 0 || n.heard || n.now + kShoutLastMs > n.until) return false;
    if (n.channel == ChatChannel::world && n.level < kWorldChatLevel) return false;
    return n.said == 0 ? n.now >= n.since + shout_turn(n.role) : n.now >= n.last + again_ms;
}

bool takes_seat(int size, int kept, std::uint64_t now, std::uint64_t until, std::uint64_t hold_ms) {
    const int left = kTeamSeats - size - 1;   // sau khi mình vào
    return left >= 0 && (left >= kept || now + hold_ms >= until);
}

bool waits_for_seat(std::int64_t me, const std::vector<std::int64_t>& waiting, int kept) {
    return std::count_if(waiting.begin(), waiting.end(), [&](std::int64_t id) { return id < me; }) < kept;
}

std::string seat_ask_text(const std::string& name) {
    std::string out(kAsk);
    if (plain(name)) out.append(" ").append(name);
    return out.append(kAskEnd);
}
bool seat_ask_read(const std::string& text) { return text.size() >= kAsk.size() + kAskEnd.size() && text.starts_with(kAsk) && text.ends_with(kAskEnd); }
std::string seat_told_text(const std::string& name) { return (plain(name) ? name : std::string("Bạn")) + std::string(kTold); }

std::uint64_t seat_turn(std::int64_t me, std::int64_t leader, const std::vector<std::int64_t>& members) {
    return std::uint64_t(1 + std::count_if(members.begin(), members.end(), [&](std::int64_t id) { return id != leader && id > me; })) * kSeatTurnMs;
}
} // namespace ktmbot::gameplay::social
