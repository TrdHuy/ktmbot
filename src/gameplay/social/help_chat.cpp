// Nhờ giúp, đi giúp qua chat (KiemTheMobile#468, AGENTS.md mục cùng tên): hàm thuần của contract/help_chat.hpp và HelpDesk.
// HelpDesk chỉ gửi gói 159 và nghe gói 159. Việc gì đáng nhờ do Thương Hội quyết, có đi giúp hay không do hoạt động "help" quyết.
#include "contract/help_chat.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <iostream>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::social {
namespace {
// ----- Chữ tiếng Việt -----
// Mỗi hàng một nguyên âm: không dấu, huyền, sắc, hỏi, ngã, nặng.
constexpr std::u32string_view kVowels[] = {U"aàáảãạ", U"ăằắẳẵặ", U"âầấẩẫậ", U"eèéẻẽẹ", U"êềếểễệ", U"iìíỉĩị",
                                           U"oòóỏõọ", U"ôồốổỗộ", U"ơờớởỡợ", U"uùúủũụ", U"ưừứửữự", U"yỳýỷỹỵ"};
constexpr std::string_view kPlain = "aaaeeiooouuy";

std::optional<std::pair<std::size_t, std::size_t>> vowel(char32_t c) {   // hàng, dấu thanh
    for (std::size_t row = 0; row < std::size(kVowels); ++row)
        if (const auto tone = kVowels[row].find(c); tone != std::u32string_view::npos) return std::pair{row, tone};
    return {};
}
char32_t lower(char32_t c) {
    if ((c >= U'A' && c <= U'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 0x20;
    if (c == 0x102 || c == 0x110 || c == 0x128 || c == 0x168 || c == 0x1A0 || c == 0x1AF) return c + 1;
    if (c >= 0x1EA0 && c <= 0x1EF9) return c | 1;
    return c;
}
// Dấu rời đứng sau chữ: ghép vào chữ đó. false: không phải dấu rời.
bool attach(std::u32string& out, char32_t mark) {
    static constexpr char32_t tones[] = {0x300, 0x301, 0x309, 0x303, 0x323};
    const auto tone = std::find(std::begin(tones), std::end(tones), mark) - std::begin(tones);
    const bool shape = mark == 0x302 || mark == 0x306 || mark == 0x31B;
    if (tone == std::ssize(tones) && !shape) return false;
    const auto at = out.empty() ? std::nullopt : vowel(out.back());
    if (!at) return true;
    auto [row, old] = *at;
    if (!shape) { out.back() = kVowels[row][std::size_t(tone) + 1]; return true; }
    const char base = kPlain[row];
    if (mark == 0x302) row = base == 'a' ? 2 : base == 'e' ? 4 : base == 'o' ? 7 : row;
    else if (mark == 0x306) row = base == 'a' ? 1 : row;
    else row = base == 'o' ? 8 : base == 'u' ? 10 : row;
    out.back() = kVowels[row][old];
    return true;
}
// Chữ thường, dựng sẵn; byte hỏng thành dấu cách.
std::u32string normal(std::string_view text) {
    std::u32string out;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t size = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 0;
        char32_t c = size == 1 ? lead : size == 2 ? lead & 0x1F : size == 3 ? lead & 0x0F : lead & 0x07;
        bool ok = size > 0 && i + size <= text.size();
        for (std::size_t k = 1; ok && k < size; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            ok = (next & 0xC0) == 0x80;
            c = (c << 6) | (next & 0x3F);
        }
        i += ok ? size : 1;
        if (!ok) { out += U' '; continue; }
        if (!attach(out, c)) out += lower(c);
    }
    return out;
}
std::string letters(std::string_view text, bool plain) {
    std::string out;
    bool gap = false;
    for (const char32_t c : normal(text)) {
        const auto v = vowel(c);
        const bool ascii = (c >= U'a' && c <= U'z') || (c >= U'0' && c <= U'9');
        if (!ascii && !v && c != U'đ') { gap = true; continue; }
        if (std::exchange(gap, false) && !out.empty()) out += ' ';
        if (ascii) out += char(c);
        else if (plain) out += v ? kPlain[v->first] : 'd';
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
        else { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    }
    return out;
}

// ----- Câu chat -----
constexpr std::string_view kTyped = "@GOTO_", kLinked = "<link=\"GoTo_", kLinkEnd = "</link>";
constexpr std::string_view kComing = " ơi, mình tới giúp đây.", kWhere = " ơi, mình giúp được. Bạn bấm gửi vị trí vào kênh này nhé.";

// "map_x_y" ở đầu text, cắt khỏi text.
std::optional<HelpPlace> take_place(std::string_view& text) {
    std::array<int, 3> n{};
    auto rest = text;
    for (std::size_t i = 0; i < n.size(); ++i) {
        if (i && !rest.starts_with('_')) return {};
        if (i) rest.remove_prefix(1);
        const auto r = std::from_chars(rest.data(), rest.data() + rest.size(), n[i]);
        if (r.ec != std::errc{} || n[i] < 0) return {};
        rest.remove_prefix(std::size_t(r.ptr - rest.data()));
    }
    if (n[0] <= 0) return {};
    text = rest;
    return HelpPlace{n[0], {n[1], n[2]}};
}
// Phần chữ người gõ: bỏ thẻ, bỏ vị trí.
std::string typed(std::string_view text) {
    std::string out;
    while (!text.empty()) {
        if (text.starts_with(kTyped)) {
            auto rest = text.substr(kTyped.size());
            if (take_place(rest)) { out += ' '; text = rest; continue; }
        }
        if (text.front() == '<') {
            if (const auto end = text.starts_with("<link") ? text.find(kLinkEnd) : text.npos; end != text.npos) { out += ' '; text.remove_prefix(end + kLinkEnd.size()); continue; }
            if (const auto end = text.find('>'); end != text.npos) { text.remove_prefix(end + 1); continue; }
        }
        out += text.front();
        text.remove_prefix(1);
    }
    return out;
}
bool has(const std::string& text, std::string_view words) { return (" " + text + " ").find(" " + std::string(words) + " ") != std::string::npos; }
bool opens(const std::string& text, std::string_view words) { return (text + " ").starts_with(std::string(words) + " "); }
template<std::size_t N> bool any(const std::string& text, const char* const (&words)[N]) {
    return std::any_of(std::begin(words), std::end(words), [&](const char* w) { return has(text, w); });
}
template<std::size_t N> bool any_first(const std::string& text, const char* const (&words)[N]) {
    return std::any_of(std::begin(words), std::end(words), [&](const char* w) { return opens(text, w); });
}
std::vector<std::string_view> split(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const auto end = std::min(text.find(' '), text.size());
        out.push_back(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}
std::optional<int> number(std::string_view word) {
    int n = 0;
    const auto r = std::from_chars(word.data(), word.data() + word.size(), n);
    return r.ec == std::errc{} && r.ptr == word.data() + word.size() && !word.empty() ? std::optional(n) : std::nullopt;
}
std::string grouped(std::int64_t n) {   // 800.000
    auto out = std::to_string(n);
    for (auto i = std::ssize(out) - 3; i > 0; i -= 3) out.insert(std::size_t(i), ".");
    return out;
}
std::string two(int n) { return (n < 10 ? "0" : "") + std::to_string(n); }
} // namespace

std::string fold_text(const std::string& text) { return letters(text, true); }
std::string word_text(const std::string& text) { return letters(text, false); }

std::optional<HelpPlace> place_read(const std::string& text) {
    for (std::string_view rest = text; !rest.empty(); rest.remove_prefix(1)) {
        auto tail = rest;
        if (tail.starts_with(kTyped)) tail.remove_prefix(kTyped.size());
        else if (tail.starts_with(kLinked)) tail.remove_prefix(kLinked.size());
        else continue;
        if (const auto place = take_place(tail)) return place;
    }
    return {};
}

std::string help_ask_text(const HelpAsk& ask, int leave_minute) {
    if (ask.target.empty() || ask.at.map <= 0 || ask.people < 1) return {};
    auto out = "Nhờ giúp: hạ " + ask.target;
    if (ask.level > 0) out += " cấp " + std::to_string(ask.level);
    if (ask.hp > 0) out += ", " + grouped(ask.hp) + " máu";
    out += ", cần thêm " + std::to_string(ask.people) + " người. Mình ở " + std::string(kTyped) + std::to_string(ask.at.map) + "_" + std::to_string(ask.at.at.x) + "_" + std::to_string(ask.at.at.y);
    if (leave_minute >= 0 && leave_minute < 24 * 60) out += ", chờ tới " + two(leave_minute / 60) + ":" + two(leave_minute % 60);
    out += ". Tới nơi mình mời vào đội.";
    const auto chars = std::count_if(out.begin(), out.end(), [](unsigned char c) { return (c & 0xC0) != 0x80; });
    return std::size_t(chars) <= kChatChars ? out : std::string{};
}

std::optional<HelpWords> help_read(const std::string& text) {
    if (help_answer_read(text) || shout_read(text)) return {};
    const auto said = typed(text);
    const auto fold = fold_text(said), word = word_text(said);
    const bool no = fold == word ? any(fold, kHelpNotPlain) || any_first(fold, kHelpNotPlainFirst) : any(word, kHelpNot) || any_first(word, kHelpNotFirst);
    if (no || !any(fold, kHelpYes)) return {};
    HelpWords out;
    out.place = place_read(text);
    const auto words = split(fold);
    for (std::size_t i = 0; i + 1 < words.size(); ++i) {
        if (const auto n = number(words[i]); !out.people && n && words[i + 1] == "nguoi" && *n >= 1 && *n <= 5) out.people = *n;
        if (const auto n = number(words[i + 1]); !out.level && n && words[i] == "cap" && *n > 0) out.level = *n;
    }
    return out;
}

std::string help_answer_text(const std::string& who, bool where) { return who + std::string(where ? kWhere : kComing); }
std::optional<std::string> help_answer_read(const std::string& text) {
    for (const auto tail : {kComing, kWhere})
        if (text.size() > tail.size() && std::string_view(text).ends_with(tail)) return text.substr(0, text.size() - tail.size());
    return {};
}

std::uint64_t help_turn(std::int64_t role, const std::string& who, int hops) {
    std::uint64_t h = 1469598103934665603ULL;   // FNV-1a: cùng đầu vào luôn ra một số, ở mọi máy
    const auto mix = [&](std::uint8_t b) { h = (h ^ b) * 1099511628211ULL; };
    for (int i = 0; i < 8; ++i) mix(std::uint8_t(std::uint64_t(role) >> (8 * i)));
    for (const char c : who) mix(std::uint8_t(c));
    h ^= h >> 32;
    return 2000 + h % 10001 + std::uint64_t(std::clamp(hops, 0, 3)) * 6000;
}

std::optional<ChatChannel> help_channel(bool guild, bool family, int level, int said, std::uint64_t waited_ms, int coming, int people) {
    if (said >= kHelpAskMax) return {};
    if (said == 0 && guild) return ChatChannel::guild;
    if (said == 0 && family) return ChatChannel::family;
    if (said > 0 && (waited_ms < kHelpWidenMs || coming >= people)) return {};
    return level >= kWorldChatLevel ? std::optional(ChatChannel::world) : std::nullopt;
}

namespace {
constexpr std::size_t kCallsMost = 32;   // số lời nhờ nhớ cùng lúc: kênh thế giới ai cũng gõ được

class LiveHelpDesk final : public HelpDesk {
public:
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override { config_ = std::move(config); }

    bool ask(const HelpAsk& ask) override {
        const auto refuse = [&](const char* why) { reason_ = why; return false; };
        if (!config_) return refuse("chưa nhận config hành vi (set_behavior_config)");
        if (!config_->flag("help_ask")) return refuse("khóa help_ask đang tắt");
        if (ask.target.empty() || ask.at.map <= 0 || ask.people < 1) return refuse("lời nhờ thiếu con cần hạ, chỗ hoặc số người");
        if (ask_ && ask_->why == ask.why) { ask_ = ask; return true; }
        if (seen_me_ && !help_channel(guild_, family_, level_, 0, 0, 0, ask.people)) return refuse("không có bang, gia tộc và chưa đủ cấp chat thế giới");
        stop_asking();
        ask_ = ask;
        reason_.clear();
        return true;
    }
    void stop_asking() override { ask_.reset(); answered_.clear(); said_ = 0; first_at_ = 0; }
    [[nodiscard]] int coming() const override { return ask_ ? int(answered_.size()) : 0; }

    [[nodiscard]] std::vector<HelpCall> calls(const GameIo& io) const override {
        std::vector<HelpCall> out;
        if (!config_ || !config_->flag("help_go")) return out;
        for (const auto& c : calls_)
            if (open(c, io.now_ms) && !c.gone && (c.mine || int(c.takers.size()) < needed(c, c.call.at.has_value()))) out.push_back(c.call);
        return out;
    }

    Answer answer(const std::string& who, int hops, const GameIo& io) override {
        auto* c = find(who, io.now_ms);
        if (!c || c->gone || !config_ || !config_->flag("help_go") || !io.view.server_state) return Answer::closed;
        const bool knows = hops >= 0 && c->call.at;
        if (c->mine) {   // đã nhận lời từ trước, chỉ đợi họ gửi vị trí
            if (!knows) return Answer::waiting;
            c->gone = true;
            return Answer::said;
        }
        if (const int taken = int(c->takers.size()); taken >= needed(*c, knows)) {
            if (!std::exchange(c->yielded, true)) std::cout << "help=YIELD to=" << who << " taken=" << taken << "\n" << std::flush;
            return Answer::taken;
        }
        if (io.now_ms < c->call.heard_ms + help_turn(io.view.session.role_id, who, hops)) return Answer::waiting;
        const auto channel = ChatChannel(c->call.channel);
        if (channel == ChatChannel::world && io.view.server_state->character.role.number(5) < kWorldChatLevel) return Answer::closed;
        if (!say(io, channel == ChatChannel::whisper ? who : std::string(), help_answer_text(who, !knows), channel)) return Answer::waiting;
        c->mine = true;
        c->gone = knows;
        std::cout << "help=SAY to=" << who << " where=" << (knows ? 0 : 1) << " channel=" << c->call.channel << "\n" << std::flush;
        return Answer::said;
    }

    TickResult tick(GameIo& io) override {
        if (!config_ || !io.view.server_state) return TickResult::idle;
        remember(io);
        const auto now = io.now_ms;
        std::erase_if(calls_, [&](const Call& c) { return !open(c, now); });
        if (sent_at_ && now >= sent_at_ + std::uint64_t(config_->integer("reply_ms"))) {
            std::cout << "help=LOST ms=" << now - sent_at_ << "\n" << std::flush;   // server không gửi lại câu của mình: không nhận
            sent_at_ = 0;
        }
        if (!ask_ || now >= ask_->until_ms || !config_->flag("help_ask")) return TickResult::idle;
        const auto channel = help_channel(guild_, family_, level_, said_, said_ ? now - first_at_ : 0, coming(), ask_->people);
        if (!channel) return TickResult::idle;
        const auto text = help_ask_text(*ask_, ask_->until_server_ms > 0 ? int((ask_->until_server_ms + 30000) / 60000 % (24 * 60)) : -1);
        if (text.empty()) {
            if (said_ < kHelpAskMax) std::cout << "help=SKIP reason=câu nhờ quá dài\n" << std::flush;
            said_ = kHelpAskMax;
            return TickResult::idle;
        }
        if (!say(io, {}, text, *channel)) return TickResult::idle;
        if (!said_++) first_at_ = now;
        std::cout << "help=ASK channel=" << int(*channel) << " people=" << ask_->people << " count=" << said_ << " text=" << text << "\n" << std::flush;
        return TickResult::idle;
    }

    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& ev, const GameIo& io) override {
        if (!io.view.server_state) return;
        remember(io);
        if (frame.command != 159 || !ev.profile.row || !config_) return;
        const ktmcore::state::Entity chat(*ev.profile.row);
        auto from = chat.text(1);
        if (const auto bar = from.rfind('|'); bar != from.npos) from.erase(0, bar + 1);   // người nhận là GM thì tên có dạng "mã|tên"
        if (from.empty()) return;   // câu của server
        const auto channel = ChatChannel(chat.number(4));
        const auto text = chat.text(3);
        const auto& me = io.view.server_state->character.role.text(2);
        if (from == me) {
            if (channel == ChatChannel::world) world_at_ = io.now_ms;
            if (sent_at_ && channel == sent_channel_) sent_at_ = 0;
            return;
        }
        if (channel != ChatChannel::world && channel != ChatChannel::guild && channel != ChatChannel::family && channel != ChatChannel::near && channel != ChatChannel::whisper) return;
        if (const auto to = help_answer_read(text)) {
            if (*to == me && ask_ && answered_.insert(from).second) std::cout << "help=ANSWERED by=" << from << " coming=" << answered_.size() << "\n" << std::flush;
            if (auto* c = find(*to, io.now_ms)) c->takers.insert(from);
            return;
        }
        const auto words = help_read(text);
        auto* c = find(from, io.now_ms);
        const auto place = words ? words->place : c && !c->call.at && c->call.channel == int(channel) ? place_read(text) : std::nullopt;
        if (!words && !place) return;
        const bool fresh = !c;
        if (fresh) {
            if (calls_.size() >= kCallsMost) calls_.erase(calls_.begin());
            calls_.push_back({{from, int(channel), {}, 0, 0, io.now_ms}});
            c = &calls_.back();
        }
        const bool found = place && !c->call.at;
        if (place) c->call.at = place;
        if (words && words->people) c->call.people = words->people;
        if (words && words->level) c->call.level = words->level;
        if (found) { c->call.heard_ms = io.now_ms; c->yielded = false; }   // giờ mới biết chỗ: mọi người đợi lượt lại. Chỉ một lần, nhờ dồn dập không kéo dài thêm.
        if (fresh || found)
            std::cout << "help=HEARD from=" << from << " channel=" << c->call.channel << " people=" << c->call.people << " map=" << (c->call.at ? c->call.at->map : 0) << "\n" << std::flush;
    }
    void interrupted(const contracts::FinishIntent&) override { stop_asking(); calls_.clear(); sent_at_ = 0; }
    [[nodiscard]] CapabilityStatus status() const override { return {false, reason_}; }

private:
    struct Call {
        HelpCall call;
        std::set<std::string> takers = {};   // người khác đã nhận lời
        bool mine = false;                   // mình đã nhận lời
        bool gone = false;                   // mình đã nhận lời và biết chỗ: xong phần chat
        bool yielded = false;
    };
    [[nodiscard]] static bool open(const Call& c, std::uint64_t now) { return now < c.call.heard_ms + kHelpOpenMs; }
    [[nodiscard]] Call* find(const std::string& who, std::uint64_t now) {
        const auto it = std::find_if(calls_.begin(), calls_.end(), [&](const Call& c) { return c.call.who == who && open(c, now); });
        return it == calls_.end() ? nullptr : &*it;
    }
    // Chưa biết chỗ thì một người hỏi là đủ.
    [[nodiscard]] int needed(const Call& c, bool knows) const { return !knows ? 1 : c.call.people > 0 ? c.call.people : int(config_->integer("help_people")); }
    void remember(const GameIo& io) {
        const auto& role = io.view.server_state->character.role;
        seen_me_ = true;
        level_ = int(role.number(5));
        guild_ = role.number(6) > 0;
        family_ = role.number(8) > 0;
    }
    bool say(const GameIo& io, const std::string& to, const std::string& text, ChatChannel channel) {
        if (!io.send || !io.budget.can_dispatch(io.view)) return false;
        if (channel == ChatChannel::world && world_at_ && io.now_ms < world_at_ + kWorldChatGapMs) return false;
        const auto packet = ktmcore::session::Outgoing{io.schema, io.view.session.role_id, true}.chat(io.view.server_state->character.role.text(2), to, text, int(channel));
        if (!packet || !io.send(packet->command, packet->body)) return false;
        if (channel == ChatChannel::world) world_at_ = io.now_ms;
        sent_at_ = io.now_ms;
        sent_channel_ = channel;
        return true;
    }

    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<HelpAsk> ask_;
    std::set<std::string> answered_;
    int said_ = 0;
    std::uint64_t first_at_ = 0;
    std::vector<Call> calls_;              // cũ trước
    bool seen_me_ = false, guild_ = false, family_ = false;
    int level_ = 0;
    std::uint64_t world_at_ = 0;           // câu thế giới gần nhất của mình, của bất kỳ module nào
    std::uint64_t sent_at_ = 0;            // câu vừa nói, chờ nghe lại
    ChatChannel sent_channel_ = ChatChannel::world;
    std::string reason_;
};
} // namespace

std::unique_ptr<HelpDesk> make_help_desk(std::shared_ptr<const ktmbot::contracts::GameData>) { return std::make_unique<LiveHelpDesk>(); }
} // namespace ktmbot::gameplay::social
