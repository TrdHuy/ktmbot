#include "json.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace ktmbot::manager::json {
namespace {

class Reader {
public:
    explicit Reader(std::string_view s) : s_(s) {}
    bool document(Value& out, std::string& error) {
        if (!value(out, 0)) { error = error_ + " (byte " + std::to_string(pos_) + ")"; return false; }
        space();
        if (pos_ != s_.size()) { error = "dữ liệu thừa sau JSON (byte " + std::to_string(pos_) + ")"; return false; }
        return true;
    }

private:
    bool fail(const char* why) { error_ = why; return false; }
    void space() { while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\n' || s_[pos_] == '\r')) ++pos_; }
    bool literal(std::string_view word) {
        if (s_.substr(pos_, word.size()) != word) return false;
        pos_ += word.size();
        return true;
    }
    static void utf8(std::uint32_t cp, std::string& out) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
        else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
    }
    bool hex4(std::uint32_t& cp) {
        if (pos_ + 4 > s_.size()) return false;
        cp = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = s_[pos_++];
            cp <<= 4;
            if (c >= '0' && c <= '9') cp |= std::uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') cp |= std::uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') cp |= std::uint32_t(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool string(std::string& out) {
        ++pos_;   // "
        while (pos_ < s_.size()) {
            const char c = s_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("ký tự điều khiển trong chuỗi");
            if (c != '\\') { out += c; continue; }
            if (pos_ >= s_.size()) break;
            const char e = s_[pos_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                std::uint32_t cp = 0;
                if (!hex4(cp)) return fail("\\u sai");
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    std::uint32_t low = 0;
                    if (!literal("\\u") || !hex4(low) || low < 0xDC00 || low > 0xDFFF) return fail("cặp surrogate sai");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return fail("cặp surrogate sai");
                }
                utf8(cp, out);
                break;
            }
            default: return fail("ký tự thoát sai");
            }
        }
        return fail("chuỗi chưa đóng");
    }
    bool value(Value& out, int depth) {
        if (depth > 32) return fail("JSON sâu quá 32 mức");
        space();
        if (pos_ >= s_.size()) return fail("thiếu giá trị");
        const auto start = pos_;
        const char c = s_[pos_];
        if (c == '{') {
            out.kind = Kind::object;
            ++pos_;
            space();
            std::set<std::string, std::less<>> seen;
            if (pos_ < s_.size() && s_[pos_] == '}') ++pos_;
            else for (;;) {
                space();
                if (pos_ >= s_.size() || s_[pos_] != '"') return fail("cần tên khóa");
                std::string key;
                if (!string(key)) return false;
                if (!seen.insert(key).second) return fail("khóa trùng");
                space();
                if (pos_ >= s_.size() || s_[pos_] != ':') return fail("cần dấu :");
                ++pos_;
                Value v;
                if (!value(v, depth + 1)) return false;
                out.members.emplace_back(std::move(key), std::move(v));
                space();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; break; }
                return fail("cần , hoặc }");
            }
        } else if (c == '[') {
            out.kind = Kind::array;
            ++pos_;
            space();
            if (pos_ < s_.size() && s_[pos_] == ']') ++pos_;
            else for (;;) {
                Value v;
                if (!value(v, depth + 1)) return false;
                out.items.push_back(std::move(v));
                space();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; break; }
                return fail("cần , hoặc ]");
            }
        } else if (c == '"') {
            out.kind = Kind::string;
            if (!string(out.text)) return false;
        } else if (literal("true")) { out.kind = Kind::boolean; out.boolean = true; }
        else if (literal("false")) { out.kind = Kind::boolean; out.boolean = false; }
        else if (literal("null")) { out.kind = Kind::null; }
        else if (c == '-' || (c >= '0' && c <= '9')) {
            auto end = pos_;
            if (s_[end] == '-') ++end;
            const auto digits = end;
            while (end < s_.size() && s_[end] >= '0' && s_[end] <= '9') ++end;
            if (end == digits || (s_[digits] == '0' && end - digits > 1)) return fail("số sai");
            if (end < s_.size() && s_[end] == '.') {
                const auto frac = ++end;
                while (end < s_.size() && s_[end] >= '0' && s_[end] <= '9') ++end;
                if (end == frac) return fail("số sai");
            }
            if (end < s_.size() && (s_[end] == 'e' || s_[end] == 'E')) {
                ++end;
                if (end < s_.size() && (s_[end] == '+' || s_[end] == '-')) ++end;
                const auto exp = end;
                while (end < s_.size() && s_[end] >= '0' && s_[end] <= '9') ++end;
                if (end == exp) return fail("số sai");
            }
            const std::string text(s_.substr(pos_, end - pos_));
            out.kind = Kind::number;
            out.number = std::strtod(text.c_str(), nullptr);
            if (!std::isfinite(out.number)) return fail("số không hữu hạn");
            pos_ = end;
        } else {
            return fail("ký tự lạ");
        }
        out.raw = std::string(s_.substr(start, pos_ - start));
        return true;
    }

    std::string_view s_;
    std::size_t pos_ = 0;
    std::string error_;
};

} // namespace

const Value* Value::get(std::string_view key) const {
    for (const auto& [k, v] : members) if (k == key) return &v;
    return nullptr;
}

bool parse(std::string_view text, Value& out, std::string& error) {
    out = Value{};
    error.clear();
    Reader reader(text);
    return reader.document(out, error);
}

std::string quote(std::string_view text) {
    std::string out = "\"";
    for (const unsigned char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) { char tmp[8]; std::snprintf(tmp, sizeof tmp, "\\u%04x", c); out += tmp; }
            else out += char(c);
        }
    }
    return out + "\"";
}

bool equal(const Value& a, const Value& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
    case Kind::null: return true;
    case Kind::boolean: return a.boolean == b.boolean;
    case Kind::number: return a.number == b.number;
    case Kind::string: return a.text == b.text;
    case Kind::array:
        if (a.items.size() != b.items.size()) return false;
        for (std::size_t i = 0; i < a.items.size(); ++i) if (!equal(a.items[i], b.items[i])) return false;
        return true;
    case Kind::object:
        if (a.members.size() != b.members.size()) return false;
        for (const auto& [k, v] : a.members) {
            const auto* other = b.get(k);
            if (!other || !equal(v, *other)) return false;
        }
        return true;
    }
    return false;
}

} // namespace ktmbot::manager::json
