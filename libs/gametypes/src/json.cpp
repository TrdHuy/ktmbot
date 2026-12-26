// Bộ đọc JSON tối thiểu (RFC 8259) cho config hành vi. Xem json.hpp.
#include "json.hpp"
#include <charconv>
#include <cmath>
#include <cstdio>
#include <system_error>

namespace ktmbot::gametypes::json {
namespace {

constexpr int kMaxDepth = 64;

class Parser {
public:
    explicit Parser(std::string_view text) : s_(text) {}

    bool run(Value& out, std::string& error) {
        skip();
        if (!value(out, 0)) { error = error_; return false; }
        skip();
        if (i_ != s_.size()) { fail("dữ liệu thừa sau giá trị JSON"); error = error_; return false; }
        return true;
    }

private:
    bool fail(const std::string& what) {
        if (error_.empty()) error_ = "JSON hỏng ở byte " + std::to_string(i_) + ": " + what;
        return false;
    }
    void skip() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
    }
    bool literal(std::string_view word) {
        if (s_.substr(i_, word.size()) != word) return fail("giá trị không hợp lệ");
        i_ += word.size();
        return true;
    }
    bool value(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("lồng quá sâu");
        if (i_ >= s_.size()) return fail("thiếu giá trị");
        const char c = s_[i_];
        if (c == '{') return object(out, depth);
        if (c == '[') return array(out, depth);
        if (c == '"') { out.kind = Kind::string; return string(out.text); }
        if (c == 't') { out.kind = Kind::boolean; out.boolean = true; return literal("true"); }
        if (c == 'f') { out.kind = Kind::boolean; out.boolean = false; return literal("false"); }
        if (c == 'n') { out.kind = Kind::null; return literal("null"); }
        if (c == '-' || (c >= '0' && c <= '9')) return number(out);
        return fail("giá trị không hợp lệ");
    }
    bool object(Value& out, int depth) {
        out.kind = Kind::object;
        ++i_;
        skip();
        if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
        for (;;) {
            skip();
            if (i_ >= s_.size() || s_[i_] != '"') return fail("cần tên khóa trong dấu nháy");
            std::string key;
            if (!string(key)) return false;
            for (const auto& [k, v] : out.members)
                if (k == key) return fail("khóa \"" + key + "\" bị trùng");
            skip();
            if (i_ >= s_.size() || s_[i_] != ':') return fail("cần dấu ':'");
            ++i_;
            skip();
            Value child;
            if (!value(child, depth + 1)) return false;
            out.members.emplace_back(std::move(key), std::move(child));
            skip();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
            return fail("cần ',' hoặc '}'");
        }
    }
    bool array(Value& out, int depth) {
        out.kind = Kind::array;
        ++i_;
        skip();
        if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
        for (;;) {
            skip();
            Value child;
            if (!value(child, depth + 1)) return false;
            out.items.push_back(std::move(child));
            skip();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
            return fail("cần ',' hoặc ']'");
        }
    }
    static void utf8(std::uint32_t cp, std::string& out) {
        if (cp < 0x80) out.push_back(char(cp));
        else if (cp < 0x800) { out.push_back(char(0xC0 | (cp >> 6))); out.push_back(char(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) {
            out.push_back(char(0xE0 | (cp >> 12)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (cp >> 18)));
            out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        }
    }
    bool hex4(std::uint32_t& out) {
        if (i_ + 4 > s_.size()) return fail("\\u thiếu chữ số");
        out = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s_[i_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= std::uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') out |= std::uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= std::uint32_t(c - 'A' + 10);
            else return fail("\\u có ký tự không phải hệ 16");
        }
        return true;
    }
    bool string(std::string& out) {
        ++i_;   // dấu nháy mở
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("ký tự điều khiển trong chuỗi");
            if (c != '\\') { out.push_back(c); continue; }
            if (i_ >= s_.size()) break;
            const char e = s_[i_++];
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                std::uint32_t cp = 0;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    std::uint32_t low = 0;
                    if (s_.substr(i_, 2) != "\\u") return fail("thiếu nửa sau của cặp \\u");
                    i_ += 2;
                    if (!hex4(low) || low < 0xDC00 || low > 0xDFFF) return fail("cặp \\u không hợp lệ");
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    return fail("cặp \\u không hợp lệ");
                }
                utf8(cp, out);
                break;
            }
            default: return fail("ký tự thoát không hợp lệ");
            }
        }
        return fail("chuỗi chưa đóng");
    }
    bool number(Value& out) {
        const std::size_t begin = i_;
        bool integral = true;
        if (s_[i_] == '-') ++i_;
        if (i_ >= s_.size()) return fail("số không hợp lệ");
        if (s_[i_] == '0') ++i_;
        else if (s_[i_] >= '1' && s_[i_] <= '9') while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        else return fail("số không hợp lệ");
        if (i_ < s_.size() && s_[i_] == '.') {
            integral = false;
            ++i_;
            if (i_ >= s_.size() || s_[i_] < '0' || s_[i_] > '9') return fail("số không hợp lệ");
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            integral = false;
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
            if (i_ >= s_.size() || s_[i_] < '0' || s_[i_] > '9') return fail("số không hợp lệ");
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        }
        const char* first = s_.data() + begin;
        const char* last = s_.data() + i_;
        out.kind = Kind::number;
        if (integral) {
            auto [end, ec] = std::from_chars(first, last, out.integer);
            out.integral = ec == std::errc{} && end == last;
        }
        auto [end, ec] = std::from_chars(first, last, out.number);
        if (ec != std::errc{} || end != last || !std::isfinite(out.number)) return fail("số ngoài khoảng biểu diễn");
        if (out.integral) out.number = double(out.integer);
        return true;
    }

    std::string_view s_;
    std::size_t i_ = 0;
    std::string error_;
};

} // namespace

const Value* Value::get(std::string_view key) const {
    for (const auto& [k, v] : members) if (k == key) return &v;
    return nullptr;
}

bool parse(std::string_view text, Value& out, std::string& error) {
    out = Value{};
    return Parser(text).run(out, error);
}

std::string quote(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", unsigned(static_cast<unsigned char>(c)));
                out += buf;
            } else {
                out.push_back(c);
            }
        }
    }
    out.push_back('"');
    return out;
}

std::string number_text(double value) {
    if (std::floor(value) == value && std::fabs(value) < 9.0e15) return std::to_string(std::int64_t(value));
    char buf[64];
    auto [end, ec] = std::to_chars(buf, buf + sizeof buf, value);
    return ec == std::errc{} ? std::string(buf, end) : std::string("0");
}

void write(const Value& value, std::string& out) {
    switch (value.kind) {
    case Kind::null: out += "null"; break;
    case Kind::boolean: out += value.boolean ? "true" : "false"; break;
    case Kind::number: out += value.integral ? std::to_string(value.integer) : number_text(value.number); break;
    case Kind::string: out += quote(value.text); break;
    case Kind::array:
        out.push_back('[');
        for (std::size_t k = 0; k < value.items.size(); ++k) {
            if (k) out.push_back(',');
            write(value.items[k], out);
        }
        out.push_back(']');
        break;
    case Kind::object:
        out.push_back('{');
        for (std::size_t k = 0; k < value.members.size(); ++k) {
            if (k) out.push_back(',');
            out += quote(value.members[k].first);
            out.push_back(':');
            write(value.members[k].second, out);
        }
        out.push_back('}');
        break;
    }
}

} // namespace ktmbot::gametypes::json
