#include "xml.hpp"
#include <charconv>
#include <cstdint>

namespace ktmbot::gamedata::xml {
namespace {

constexpr std::size_t max_depth = 64;
constexpr std::size_t max_elements = 2'000'000;

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

void append_utf8(std::uint32_t code, std::string& out) {
    const auto put = [&](std::uint32_t byte) { out += static_cast<char>(byte); };
    if (code < 0x80) { put(code); }
    else if (code < 0x800) { put(0xc0 | (code >> 6)); put(0x80 | (code & 63)); }
    else if (code < 0x10000) { put(0xe0 | (code >> 12)); put(0x80 | ((code >> 6) & 63)); put(0x80 | (code & 63)); }
    else { put(0xf0 | (code >> 18)); put(0x80 | ((code >> 12) & 63)); put(0x80 | ((code >> 6) & 63)); put(0x80 | (code & 63)); }
}

bool unescape(std::string_view raw, std::string& out) {
    for (std::size_t i = 0; i < raw.size();) {
        if (raw[i] != '&') { out += raw[i++]; continue; }
        const auto end = raw.find(';', i + 1);
        if (end == std::string_view::npos) return false;
        auto name = raw.substr(i + 1, end - i - 1);
        if (name == "amp") out += '&';
        else if (name == "lt") out += '<';
        else if (name == "gt") out += '>';
        else if (name == "quot") out += '"';
        else if (name == "apos") out += '\'';
        else {
            if (name.size() < 2 || name[0] != '#') return false;
            name.remove_prefix(1);
            int base = 10;
            if (name[0] == 'x') { name.remove_prefix(1); base = 16; }
            std::uint32_t code = 0;
            const auto [last, ec] = std::from_chars(name.data(), name.data() + name.size(), code, base);
            if (ec != std::errc{} || last != name.data() + name.size() || code == 0 || code > 0x10ffff) return false;
            append_utf8(code, out);
        }
        i = end + 1;
    }
    return true;
}

class Parser {
    std::string_view text_;
    std::size_t at_ = 0;
    std::size_t elements_ = 0;

    bool starts(std::string_view prefix) const { return text_.substr(at_).starts_with(prefix); }
    bool skip_past(std::string_view mark) {
        const auto end = text_.find(mark, at_);
        if (end == std::string_view::npos) return false;
        at_ = end + mark.size();
        return true;
    }
    void skip_space() { while (at_ < text_.size() && space(text_[at_])) ++at_; }
    std::string_view name() {
        const auto begin = at_;
        while (at_ < text_.size() && !space(text_[at_]) && text_[at_] != '=' && text_[at_] != '/' &&
               text_[at_] != '>' && text_[at_] != '<') ++at_;
        return text_.substr(begin, at_ - begin);
    }
    // Chú thích, CDATA, khai báo xử lý. true nếu đã bỏ qua một mục; ok=false nếu mục không đóng.
    bool skip_misc(bool& ok) {
        ok = true;
        if (starts("<!--")) { at_ += 4; ok = skip_past("-->"); return true; }
        if (starts("<![CDATA[")) { ok = skip_past("]]>"); return true; }
        if (starts("<?")) { ok = skip_past("?>"); return true; }
        return false;
    }
    // Đứng tại '<' của thẻ mở.
    bool element(Element& out, std::size_t depth) {
        if (depth > max_depth || ++elements_ > max_elements) return false;
        ++at_;
        out.name = name();
        if (out.name.empty() || out.name[0] == '!') return false;
        for (;;) {
            skip_space();
            if (at_ >= text_.size()) return false;
            if (starts("/>")) { at_ += 2; return true; }
            if (text_[at_] == '>') { ++at_; break; }
            std::string key{name()};
            skip_space();
            if (key.empty() || at_ >= text_.size() || text_[at_++] != '=') return false;
            skip_space();
            if (at_ >= text_.size() || (text_[at_] != '"' && text_[at_] != '\'')) return false;
            const char quote = text_[at_++];
            const auto end = text_.find(quote, at_);
            if (end == std::string_view::npos || out.attribute(key)) return false;
            std::string value;
            if (!unescape(text_.substr(at_, end - at_), value)) return false;
            out.attributes.emplace_back(std::move(key), std::move(value));
            at_ = end + 1;
        }
        for (;;) {
            const auto from = at_;
            at_ = text_.find('<', at_);
            if (at_ == std::string_view::npos) return false;
            auto chunk = text_.substr(from, at_ - from);
            while (!chunk.empty() && space(chunk.front())) chunk.remove_prefix(1);
            while (!chunk.empty() && space(chunk.back())) chunk.remove_suffix(1);
            if (!chunk.empty()) {
                if (!out.text.empty()) out.text += ' ';
                // Chữ trước đây bị bỏ qua: thực thể hỏng thì giữ nguyên chữ gốc, không làm hỏng lần nạp.
                std::string decoded;
                if (unescape(chunk, decoded)) out.text += decoded;
                else out.text += chunk;
            }
            bool ok = true;
            if (skip_misc(ok)) { if (!ok) return false; continue; }
            if (starts("</")) {
                at_ += 2;
                if (name() != out.name) return false;
                skip_space();
                return at_ < text_.size() && text_[at_++] == '>';
            }
            if (!element(out.children.emplace_back(), depth + 1)) return false;
        }
    }

public:
    explicit Parser(std::string_view text) : text_(text) {
        if (text_.starts_with("\xef\xbb\xbf")) text_.remove_prefix(3);
    }
    bool document(Element& root) {
        bool found = false;
        for (;;) {
            skip_space();
            if (at_ >= text_.size()) return found;
            if (text_[at_] != '<') return false;
            bool ok = true;
            if (skip_misc(ok)) { if (!ok) return false; continue; }
            if (found || !element(root, 0)) return false;
            found = true;
        }
    }
    [[nodiscard]] std::size_t offset() const { return at_ < text_.size() ? at_ : text_.size(); }
};

} // namespace

const std::string* Element::attribute(std::string_view key) const {
    for (const auto& [k, v] : attributes)
        if (k == key) return &v;
    return nullptr;
}

const Element* Element::child(std::string_view tag) const {
    for (const auto& c : children)
        if (c.name == tag) return &c;
    return nullptr;
}

bool parse(std::string_view text, Element& root, std::string& error) {
    root = {};
    Parser parser(text);
    if (parser.document(root)) return true;
    error = "XML hỏng gần byte " + std::to_string(parser.offset());
    return false;
}

} // namespace ktmbot::gamedata::xml
