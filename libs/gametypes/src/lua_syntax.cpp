// Phần đọc Lua dùng chung: tách từ, cây câu lệnh tối thiểu, bảng hằng cấp file. Xem lua_syntax.hpp và AGENTS.md.
#include "lua_syntax.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <limits>
#include <set>

namespace ktmbot::gamedata::lua {
namespace {

constexpr std::size_t npos = std::string_view::npos;
constexpr std::size_t max_tokens = 4'000'000;

bool space(unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }
bool digit(unsigned char c) { return c >= '0' && c <= '9'; }
bool name_start(unsigned char c) { return std::isalpha(c) || c == '_' || c >= 0x80; }
bool name_char(unsigned char c) { return name_start(c) || digit(c); }

// Độ dài dấu mở chuỗi dài "[==[" tại i; 0 nếu không phải.
std::size_t long_open(std::string_view s, std::size_t i) {
    if (i >= s.size() || s[i] != '[') return 0;
    std::size_t j = i + 1;
    while (j < s.size() && s[j] == '=') ++j;
    return j < s.size() && s[j] == '[' ? j - i + 1 : 0;
}

// Vị trí ngay sau dấu đóng của chuỗi dài mở tại i; npos nếu không đóng.
std::size_t long_close(std::string_view s, std::size_t i, std::size_t open) {
    const std::string close = "]" + std::string(open - 2, '=') + "]";
    const auto end = s.find(close, i + open);
    return end == npos ? npos : end + close.size();
}

std::optional<std::int64_t> parse_integer(std::string_view text) {
    const bool hex = text.starts_with("0x") || text.starts_with("0X");
    if (hex) text.remove_prefix(2);
    std::int64_t value = 0;
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value, hex ? 16 : 10);
    if (text.empty() || ec != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

bool open_bracket(const Token& t) { return t.kind == Kind::symbol && (t.text == "(" || t.text == "[" || t.text == "{"); }
bool close_bracket(const Token& t) { return t.kind == Kind::symbol && (t.text == ")" || t.text == "]" || t.text == "}"); }

class Parser {
    const std::vector<Token>& t_;
    std::size_t i_ = 0;
    bool ok_ = true;

    [[nodiscard]] bool is(std::string_view text) const {
        return i_ < t_.size() && (t_[i_].kind == Kind::name || t_[i_].kind == Kind::symbol) && t_[i_].text == text;
    }
    bool expect(std::string_view text) {
        if (!is(text)) { ok_ = false; return false; }
        ++i_;
        return true;
    }
    [[nodiscard]] bool block_end() const {
        return i_ >= t_.size() || is("end") || is("else") || is("elseif") || is("until");
    }
    // Lấy token tới từ khóa stop ở độ sâu ngoặc 0 (không lấy stop). Hàm ẩn danh bên trong bị bỏ qua nguyên khối.
    std::vector<Token> until(std::string_view stop) {
        std::vector<Token> out;
        int depth = 0;
        while (ok_ && i_ < t_.size()) {
            if (depth == 0 && is(stop)) return out;
            if (is("function")) { skip_function(); out.push_back({Kind::name, "function", {}}); continue; }
            const auto& tok = t_[i_];
            if (open_bracket(tok)) ++depth;
            if (close_bracket(tok)) --depth;
            if (depth < 0) break;
            out.push_back(tok);
            ++i_;
        }
        ok_ = false;
        return out;
    }
    // function [tên] (tham số) khối end; con trỏ đang ở "function".
    void skip_function() {
        ++i_;
        while (i_ < t_.size() && !is("(")) ++i_;
        (void)until_close();
        (void)block();
        expect("end");
    }
    std::vector<std::string> until_close() {
        std::vector<std::string> params;
        if (!expect("(")) return params;
        while (ok_ && i_ < t_.size() && !is(")")) {
            if (t_[i_].kind == Kind::name || t_[i_].text == "...") params.emplace_back(t_[i_].text);
            ++i_;
        }
        expect(")");
        return params;
    }
    static bool terminal(const Token& t) {
        if (t.kind == Kind::number || t.kind == Kind::string) return true;
        if (t.kind == Kind::name) return !keyword(t) || t.text == "nil" || t.text == "true" || t.text == "false" || t.text == "end";
        return t.text == ")" || t.text == "]" || t.text == "}" || t.text == "...";
    }
    [[nodiscard]] bool statement_keyword() const {
        static const std::set<std::string_view> words = {
            "if", "for", "while", "do", "local", "return", "end", "else", "elseif", "repeat", "until", "break", "goto"};
        return i_ < t_.size() && t_[i_].kind == Kind::name && words.contains(t_[i_].text);
    }
    // Câu lệnh đơn: tới khi gặp đầu câu lệnh mới ở độ sâu 0.
    std::vector<Token> simple() {
        std::vector<Token> out;
        int depth = 0;
        while (ok_ && i_ < t_.size()) {
            if (!out.empty() && depth == 0) {
                if (is(";") || statement_keyword() || is("::")) break;
                const bool next_name = t_[i_].kind == Kind::name && (!keyword(t_[i_]) || t_[i_].text == "function");
                if (next_name && terminal(out.back())) break;
            }
            if (is("function")) { skip_function(); out.push_back({Kind::name, "end", {}}); continue; }
            const auto& tok = t_[i_];
            if (open_bracket(tok)) ++depth;
            if (close_bracket(tok)) --depth;
            if (depth < 0) { ok_ = false; break; }
            out.push_back(tok);
            ++i_;
        }
        if (depth != 0) ok_ = false;
        return out;
    }
    Stmt statement() {
        Stmt s;
        if (is("if")) {
            s.type = Stmt::Type::branch;
            ++i_;
            s.conds.push_back(until("then"));
            expect("then");
            s.blocks.push_back(block());
            while (ok_ && is("elseif")) {
                ++i_;
                s.conds.push_back(until("then"));
                expect("then");
                s.blocks.push_back(block());
            }
            if (ok_ && is("else")) {
                ++i_;
                s.has_else = true;
                s.blocks.push_back(block());
            }
            expect("end");
        } else if (is("for") || is("while")) {
            const bool loop_for = is("for");
            ++i_;
            s.tokens = until("do");
            expect("do");
            s.type = Stmt::Type::loop;
            if (loop_for)
                for (const auto& tok : s.tokens)
                    if (tok.kind == Kind::name && tok.text == "in") s.type = Stmt::Type::for_in;
            s.blocks.push_back(block());
            expect("end");
        } else if (is("do")) {
            ++i_;
            s.type = Stmt::Type::block;
            s.blocks.push_back(block());
            expect("end");
        } else if (is("repeat")) {
            ok_ = false;   // repeat ... until <biểu thức>: không chia được ranh giới chắc chắn, bỏ cả file
        } else if (is("function") || (is("local") && i_ + 1 < t_.size() && t_[i_ + 1].text == "function")) {
            if (is("local")) ++i_;
            ++i_;
            s.type = Stmt::Type::function;
            while (ok_ && i_ < t_.size() && !is("(")) {
                if (t_[i_].kind == Kind::name) s.name.emplace_back(t_[i_].text);
                else if (t_[i_].text == ":") s.method = true;
                else if (t_[i_].text != ".") ok_ = false;
                ++i_;
            }
            s.params = until_close();
            s.blocks.push_back(block());
            expect("end");
        } else if (is("return")) {
            s.type = Stmt::Type::ret;
            ++i_;
            while (ok_ && !block_end() && !is(";")) {
                auto part = simple();
                if (part.empty()) break;
                s.tokens.insert(s.tokens.end(), part.begin(), part.end());
            }
        } else {
            s.tokens = simple();
            if (s.tokens.empty()) ok_ = false;
        }
        return s;
    }

public:
    explicit Parser(const std::vector<Token>& tokens) : t_(tokens) {}
    Block block() {
        Block out;
        while (ok_ && !block_end()) {
            if (is(";")) { ++i_; continue; }
            out.push_back(statement());
        }
        return out;
    }
    [[nodiscard]] bool done() const { return ok_ && i_ >= t_.size(); }
};

bool symbol(const std::vector<Token>& t, std::size_t at, std::string_view text) {
    return at < t.size() && t[at].kind == Kind::symbol && t[at].text == text;
}

// { Trường = giá trị, ... } bắt đầu ở t[i] == "{"; xong thì i ở ngay sau "}". Chỉ giữ trường số viết thẳng.
std::optional<Entry> fields(const std::vector<Token>& t, std::size_t& i) {
    if (!symbol(t, i, "{")) return std::nullopt;
    ++i;
    Entry entry;
    while (i < t.size() && !symbol(t, i, "}")) {
        if (t[i].kind != Kind::name || keyword(t[i]) || !symbol(t, i + 1, "=")) return std::nullopt;
        const std::string field(t[i].text);
        i += 2;
        std::int64_t sign = 1;
        std::size_t v = i;
        if (symbol(t, v, "-")) { sign = -1; ++v; }
        if (v < t.size() && t[v].integer && (symbol(t, v + 1, ",") || symbol(t, v + 1, ";") || symbol(t, v + 1, "}"))) {
            entry.numbers[field] = sign * *t[v].integer;
            i = v + 1;
        } else {
            entry.numbers.erase(field);   // viết lại trường thì Lua lấy giá trị sau
            while (i < t.size() && !symbol(t, i, ",") && !symbol(t, i, ";") && !symbol(t, i, "}")) i = skip_balanced(t, i);
        }
        if (symbol(t, i, ",") || symbol(t, i, ";")) ++i;
    }
    if (!symbol(t, i, "}")) return std::nullopt;
    ++i;
    return entry;
}

// { [số] = { Tên = giá trị, ... }, ... } bắt đầu ở t[i] == "{" và kết thúc đúng ở cuối câu lệnh.
std::optional<Table> constructor(const std::vector<Token>& t, std::size_t i) {
    if (!symbol(t, i, "{")) return std::nullopt;
    ++i;
    Table out;
    while (i < t.size() && !symbol(t, i, "}")) {
        if (!symbol(t, i, "[")) return std::nullopt;
        std::int64_t sign = 1;
        std::size_t k = i + 1;
        if (symbol(t, k, "-")) { sign = -1; ++k; }
        if (k >= t.size() || !t[k].integer || !symbol(t, k + 1, "]") || !symbol(t, k + 2, "=")) return std::nullopt;
        const auto key = sign * *t[k].integer;
        i = k + 3;
        auto entry = fields(t, i);
        if (!entry || !out.emplace(key, std::move(*entry)).second) return std::nullopt;
        if (symbol(t, i, ",") || symbol(t, i, ";")) ++i;
    }
    if (!symbol(t, i, "}") || i + 1 != t.size()) return std::nullopt;
    return out;
}

std::optional<Entry> record(const std::vector<Token>& t, std::size_t i) {
    auto entry = fields(t, i);
    if (!entry || i != t.size()) return std::nullopt;
    return entry;
}

// Mọi tên được gán ở cấp file, đọc bằng read; gán hai lần hay sửa một phần (T[..] =, T.x =) thì nullopt.
template <class Value> std::map<std::string, std::optional<Value>, std::less<>> constants(
    const Block& top, std::optional<Value> (*read)(const std::vector<Token>&, std::size_t)) {
    std::map<std::string, std::optional<Value>, std::less<>> out;
    for (const auto& s : top) {
        if (s.type != Stmt::Type::simple || s.tokens.empty()) continue;
        std::size_t i = s.tokens[0].kind == Kind::name && s.tokens[0].text == "local" ? 1 : 0;
        if (i >= s.tokens.size() || s.tokens[i].kind != Kind::name || keyword(s.tokens[i])) continue;
        const std::string name(s.tokens[i].text);
        const bool assign = i + 1 < s.tokens.size() && s.tokens[i + 1].text == "=";
        const bool touch = i + 1 < s.tokens.size() && (s.tokens[i + 1].text == "[" || s.tokens[i + 1].text == ".");
        if (!assign && !touch) continue;
        auto value = assign ? read(s.tokens, i + 2) : std::nullopt;
        if (out.contains(name) || touch) out[name] = std::nullopt;
        else out[name] = std::move(value);
    }
    return out;
}

} // namespace

bool tokenize(std::string_view s, std::vector<Token>& out) {
    if (s.starts_with("\xef\xbb\xbf")) s.remove_prefix(3);
    static constexpr std::string_view two[] = {"==", "~=", "<=", ">=", "..", "::", "//", "<<", ">>"};
    std::size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (space(c)) { ++i; continue; }
        if (s.substr(i, 2) == "--") {
            i += 2;
            if (const auto open = long_open(s, i)) {
                i = long_close(s, i, open);
                if (i == npos) return false;
            } else {
                const auto line = s.find('\n', i);
                i = line == npos ? s.size() : line;
            }
            continue;
        }
        const auto begin = i;
        Kind kind = Kind::symbol;
        if (c == '"' || c == '\'') {
            ++i;
            while (i < s.size() && s[i] != static_cast<char>(c) && s[i] != '\n') i += s[i] == '\\' ? 2 : 1;
            if (i >= s.size() || s[i] != static_cast<char>(c)) return false;
            ++i;
            kind = Kind::string;
        } else if (const auto open = long_open(s, i)) {
            i = long_close(s, i, open);
            if (i == npos) return false;
            kind = Kind::string;
        } else if (digit(c) || (c == '.' && i + 1 < s.size() && digit(static_cast<unsigned char>(s[i + 1])))) {
            ++i;
            const bool hex = s.substr(begin, 2) == "0x" || s.substr(begin, 2) == "0X";
            while (i < s.size()) {
                const auto d = static_cast<unsigned char>(s[i]);
                const auto prev = static_cast<unsigned char>(s[i - 1]);
                const bool exponent = (d == '+' || d == '-') && (prev == 'e' || prev == 'E') && !hex;
                if (!(name_char(d) || d == '.' || exponent)) break;
                ++i;
            }
            kind = Kind::number;
        } else if (name_start(c)) {
            while (i < s.size() && name_char(static_cast<unsigned char>(s[i]))) ++i;
            kind = Kind::name;
        } else if (s.substr(i, 3) == "...") {
            i += 3;
        } else if (std::find(std::begin(two), std::end(two), s.substr(i, 2)) != std::end(two)) {
            i += 2;
        } else {
            ++i;
        }
        Token token{kind, s.substr(begin, i - begin), {}};
        if (kind == Kind::number) token.integer = parse_integer(token.text);
        out.push_back(token);
        if (out.size() > max_tokens) return false;
    }
    return true;
}

bool keyword(const Token& t) {
    static const std::set<std::string_view> words = {
        "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in",
        "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    return t.kind == Kind::name && words.contains(t.text);
}

std::optional<int> int_value(const Token& token) {
    if (!token.integer || *token.integer < std::numeric_limits<int>::min() || *token.integer > std::numeric_limits<int>::max())
        return std::nullopt;
    return static_cast<int>(*token.integer);
}

std::size_t skip_balanced(const std::vector<Token>& t, std::size_t i) {
    int depth = 0;
    for (; i < t.size(); ++i) {
        if (t[i].kind != Kind::symbol) { if (depth == 0) return i + 1; continue; }
        if (open_bracket(t[i])) ++depth;
        else if (close_bracket(t[i])) { if (--depth == 0) return i + 1; }
        else if (depth == 0) return i + 1;
    }
    return i;
}

std::optional<std::vector<std::pair<std::size_t, std::size_t>>> arguments(const std::vector<Token>& t, std::size_t open) {
    if (open >= t.size() || t[open].kind != Kind::symbol || t[open].text != "(") return std::nullopt;
    std::vector<std::pair<std::size_t, std::size_t>> out;
    int depth = 0;
    std::size_t start = open + 1;
    for (std::size_t i = open + 1; i < t.size(); ++i) {
        if (t[i].kind != Kind::symbol) continue;
        const auto x = t[i].text;
        if (open_bracket(t[i])) ++depth;
        else if (close_bracket(t[i]) && depth > 0) --depth;
        else if (x == ")" && depth == 0) {
            if (i > start || !out.empty()) out.emplace_back(start, i);
            return out;
        } else if (x == "," && depth == 0) { out.emplace_back(start, i); start = i + 1; }
    }
    return std::nullopt;
}

std::optional<Block> parse(std::string_view source) {
    std::vector<Token> tokens;
    if (!tokenize(source, tokens)) return std::nullopt;
    Parser parser(tokens);
    auto top = parser.block();
    if (!parser.done()) return std::nullopt;
    return top;
}

Tables tables(const Block& top) { return constants<Table>(top, constructor); }
Records records(const Block& top) { return constants<Entry>(top, record); }

Tables tables(std::string_view source) {
    const auto top = parse(source);
    return top ? tables(*top) : Tables{};
}

} // namespace ktmbot::gamedata::lua
