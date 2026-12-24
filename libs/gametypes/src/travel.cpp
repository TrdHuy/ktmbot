// Đọc tĩnh nhánh ChangeScene trong script Lua của NPC (contract đi đường an toàn). Xem travel.hpp và AGENTS.md.
#include "travel.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <set>

namespace ktmbot::gamedata::travel {
namespace {

// ---------------------------------------------------------------------------------------------------------------
// Tách từ Lua (chú thích, chuỗi dài, số hệ 10/16). Không cần đủ ngữ pháp: chỉ đủ để chia câu lệnh và khối.

enum class Kind { name, number, string, symbol };
struct Token {
    Kind kind = Kind::symbol;
    std::string text;
    std::optional<std::int64_t> integer;   // số nguyên đọc chắc chắn
};

bool name_start(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool digit(unsigned char c) { return c >= '0' && c <= '9'; }

// "[[", "[==[" ... : trả số dấu '=' nếu s[i] mở chuỗi dài, -1 nếu không.
int long_open(std::string_view s, std::size_t i) {
    if (i >= s.size() || s[i] != '[') return -1;
    std::size_t j = i + 1;
    while (j < s.size() && s[j] == '=') ++j;
    return j < s.size() && s[j] == '[' ? int(j - i - 1) : -1;
}
// Vị trí ngay sau dấu đóng "]==]" của chuỗi dài mở ở i; npos nếu không đóng.
std::size_t long_close(std::string_view s, std::size_t i, int level) {
    const std::string close = "]" + std::string(std::size_t(level), '=') + "]";
    const auto at = s.find(close, i + std::size_t(level) + 2);
    return at == std::string_view::npos ? at : at + close.size();
}

bool lex(std::string_view s, std::vector<Token>& out) {
    std::size_t i = 0;
    if (s.substr(0, 3) == "\xEF\xBB\xBF") i = 3;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') { ++i; continue; }
        if (s.substr(i, 2) == "--") {
            if (const int level = long_open(s, i + 2); level >= 0) {
                i = long_close(s, i + 2, level);
                if (i == std::string_view::npos) return false;
            } else {
                const auto end = s.find('\n', i);
                i = end == std::string_view::npos ? s.size() : end + 1;
            }
            continue;
        }
        Token t;
        if (name_start(c)) {
            std::size_t j = i;
            while (j < s.size() && (name_start(static_cast<unsigned char>(s[j])) || digit(static_cast<unsigned char>(s[j])))) ++j;
            t.kind = Kind::name;
            t.text = std::string(s.substr(i, j - i));
            i = j;
        } else if (digit(c) || (c == '.' && i + 1 < s.size() && digit(static_cast<unsigned char>(s[i + 1])))) {
            std::size_t j = i;
            const bool hex = s.substr(i, 2) == "0x" || s.substr(i, 2) == "0X";
            if (hex) j += 2;
            while (j < s.size()) {
                const unsigned char d = static_cast<unsigned char>(s[j]);
                const bool exponent = !hex && (d == 'e' || d == 'E');
                if (exponent && j + 1 < s.size() && (s[j + 1] == '+' || s[j + 1] == '-')) { j += 2; continue; }
                if (!(name_start(d) || digit(d) || d == '.')) break;
                ++j;
            }
            t.kind = Kind::number;
            t.text = std::string(s.substr(i, j - i));
            std::int64_t value = 0;
            const auto body = hex ? t.text.substr(2) : t.text;
            const auto [end, ec] = std::from_chars(body.data(), body.data() + body.size(), value, hex ? 16 : 10);
            if (!body.empty() && ec == std::errc{} && end == body.data() + body.size()) t.integer = value;
            i = j;
        } else if (c == '"' || c == '\'') {
            std::size_t j = i + 1;
            while (j < s.size() && s[j] != static_cast<char>(c)) {
                if (s[j] == '\\') ++j;
                if (j < s.size() && s[j] == '\n') return false;
                ++j;
            }
            if (j >= s.size()) return false;
            t.kind = Kind::string;
            t.text = std::string(s.substr(i + 1, j - i - 1));
            i = j + 1;
        } else if (const int level = long_open(s, i); level >= 0) {
            const auto end = long_close(s, i, level);
            if (end == std::string_view::npos) return false;
            t.kind = Kind::string;
            i = end;
        } else {
            static constexpr std::string_view pairs[] = {"...", "==", "~=", "<=", ">=", "..", "::"};
            std::size_t len = 1;
            for (const auto p : pairs)
                if (s.substr(i, p.size()) == p) { len = p.size(); break; }
            t.kind = Kind::symbol;
            t.text = std::string(s.substr(i, len));
            i += len;
        }
        out.push_back(std::move(t));
    }
    return true;
}

bool keyword(const Token& t) {
    static const std::set<std::string, std::less<>> words = {
        "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "goto", "if", "in",
        "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    return t.kind == Kind::name && words.contains(t.text);
}

// ---------------------------------------------------------------------------------------------------------------
// Cây câu lệnh tối thiểu: if/elseif/else, for, while, do, function, return; còn lại là câu lệnh đơn (gán, gọi hàm).

struct Stmt;
using Block = std::vector<Stmt>;
struct Stmt {
    enum class Type { simple, branch, for_in, loop, block, function, ret } type = Type::simple;
    std::vector<Token> tokens;                 // simple, ret: cả câu; for_in, loop: phần đầu giữa từ khóa và "do"
    std::vector<std::vector<Token>> conds;     // branch: điều kiện của if và từng elseif
    std::vector<Block> blocks;                 // branch: khối theo conds, thêm khối else nếu has_else; khác: blocks[0]
    bool has_else = false;
    std::vector<std::string> name;             // function: a.b:c -> {a, b, c}
    bool method = false;                       // function khai báo bằng ':'
    std::vector<std::string> params;
};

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
            if (tok.kind == Kind::symbol && (tok.text == "(" || tok.text == "[" || tok.text == "{")) ++depth;
            if (tok.kind == Kind::symbol && (tok.text == ")" || tok.text == "]" || tok.text == "}")) --depth;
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
            if (t_[i_].kind == Kind::name || t_[i_].text == "...") params.push_back(t_[i_].text);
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
        static const std::set<std::string, std::less<>> words = {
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
            if (tok.kind == Kind::symbol && (tok.text == "(" || tok.text == "[" || tok.text == "{")) ++depth;
            if (tok.kind == Kind::symbol && (tok.text == ")" || tok.text == "]" || tok.text == "}")) --depth;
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
                if (t_[i_].kind == Kind::name) s.name.push_back(t_[i_].text);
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

std::optional<Block> parse(std::string_view source) {
    std::vector<Token> tokens;
    if (!lex(source, tokens)) return std::nullopt;
    Parser parser(tokens);
    auto top = parser.block();
    if (!parser.done()) return std::nullopt;
    return top;
}

// ---------------------------------------------------------------------------------------------------------------
// Bảng hằng cấp file.

std::size_t skip_balanced(const std::vector<Token>& t, std::size_t i) {
    int depth = 0;
    for (; i < t.size(); ++i) {
        if (t[i].kind != Kind::symbol) { if (depth == 0) return i + 1; continue; }
        if (t[i].text == "(" || t[i].text == "[" || t[i].text == "{") ++depth;
        else if (t[i].text == ")" || t[i].text == "]" || t[i].text == "}") { if (--depth == 0) return i + 1; }
        else if (depth == 0) return i + 1;
    }
    return i;
}

// { [số] = { Tên = giá trị, ... }, ... } bắt đầu ở t[i] == "{" và kết thúc đúng ở cuối câu lệnh.
std::optional<Table> constructor(const std::vector<Token>& t, std::size_t i) {
    auto is = [&](std::size_t at, std::string_view text) {
        return at < t.size() && t[at].kind == Kind::symbol && t[at].text == text;
    };
    if (!is(i, "{")) return std::nullopt;
    ++i;
    Table out;
    while (i < t.size() && !is(i, "}")) {
        if (!is(i, "[")) return std::nullopt;
        std::int64_t sign = 1;
        std::size_t k = i + 1;
        if (is(k, "-")) { sign = -1; ++k; }
        if (k >= t.size() || !t[k].integer || !is(k + 1, "]") || !is(k + 2, "=") || !is(k + 3, "{")) return std::nullopt;
        const auto key = sign * *t[k].integer;
        Entry entry;
        i = k + 4;
        while (i < t.size() && !is(i, "}")) {
            if (t[i].kind != Kind::name || keyword(t[i]) || !is(i + 1, "=")) return std::nullopt;
            const auto field = t[i].text;
            i += 2;
            std::int64_t value_sign = 1;
            std::size_t v = i;
            if (is(v, "-")) { value_sign = -1; ++v; }
            const bool number = v < t.size() && t[v].integer && (is(v + 1, ",") || is(v + 1, ";") || is(v + 1, "}"));
            if (number) {
                entry.numbers[field] = value_sign * *t[v].integer;
                i = v + 1;
            } else {
                while (i < t.size() && !is(i, ",") && !is(i, ";") && !is(i, "}")) i = skip_balanced(t, i);
            }
            if (is(i, ",") || is(i, ";")) ++i;
        }
        if (!is(i, "}")) return std::nullopt;
        ++i;
        if (!out.emplace(key, std::move(entry)).second) return std::nullopt;
        if (is(i, ",") || is(i, ";")) ++i;
    }
    if (!is(i, "}") || i + 1 != t.size()) return std::nullopt;
    return out;
}

Tables collect(const Block& top) {
    Tables out;
    for (const auto& s : top) {
        if (s.type != Stmt::Type::simple || s.tokens.empty()) continue;
        std::size_t i = s.tokens[0].kind == Kind::name && s.tokens[0].text == "local" ? 1 : 0;
        if (i >= s.tokens.size() || s.tokens[i].kind != Kind::name || keyword(s.tokens[i])) continue;
        const auto& name = s.tokens[i].text;
        const bool assign = i + 1 < s.tokens.size() && s.tokens[i + 1].text == "=";
        const bool touch = i + 1 < s.tokens.size() && (s.tokens[i + 1].text == "[" || s.tokens[i + 1].text == ".");
        if (!assign && !touch) continue;
        auto table = assign ? constructor(s.tokens, i + 2) : std::nullopt;
        if (out.contains(name) || touch) out[name] = std::nullopt;
        else out[name] = std::move(table);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Chạy tĩnh OnOpen/OnSelection với scene và selectionID đã biết.

struct Val {
    enum class K { unknown, nil, boolean, number, entry } k = K::unknown;
    std::int64_t n = 0;
    bool b = false;
    const Entry* e = nullptr;
};
Val unknown() { return {}; }
Val number(std::int64_t n) { Val v; v.k = Val::K::number; v.n = n; return v; }
Val boolean(std::optional<bool> b) { Val v; if (b) { v.k = Val::K::boolean; v.b = *b; } return v; }
std::optional<bool> truthy(const Val& v) {
    switch (v.k) {
    case Val::K::unknown: return std::nullopt;
    case Val::K::nil: return false;
    case Val::K::boolean: return v.b;
    default: return true;
    }
}

struct Run {
    int scene = 0;
    std::optional<std::int64_t> selection;
    std::string scene_name, player_name, selection_name;
    const Tables* locals = nullptr;
    const Tables* globals = nullptr;
    bool strict = false;                      // OnSelection: điều kiện không đọc được mà ảnh hưởng hành động thì bỏ
    std::map<std::string, Val> vars;          // biến vòng lặp for ... in pairs(T)

    std::vector<int> selections;              // AddSelection theo thứ tự
    std::optional<std::pair<int, contracts::Point>> dest;
    std::int64_t price = 0;
    std::string currency;
    bool uncertain = false, stopped = false;

    const Table* table(const std::string& name) const {
        if (const auto it = locals->find(name); it != locals->end()) return it->second ? &*it->second : nullptr;
        if (const auto it = globals->find(name); it != globals->end()) return it->second ? &*it->second : nullptr;
        return nullptr;
    }
};

class Expr {
    const std::vector<Token>& t_;
    std::size_t i_, end_;
    const Run& r_;

    [[nodiscard]] bool is(std::string_view text) const {
        return i_ < end_ && (t_[i_].kind == Kind::symbol || t_[i_].kind == Kind::name) && t_[i_].text == text;
    }
    // Bỏ phần đuôi .a :b(...) [..] (...) còn lại; true nếu có đuôi.
    bool skip_postfix() {
        bool any = false;
        while (i_ < end_) {
            if ((is(".") || is(":")) && i_ + 1 < end_ && t_[i_ + 1].kind == Kind::name) { i_ += 2; any = true; continue; }
            if (is("(") || is("[") || is("{")) { i_ = std::min(skip_balanced(t_, i_), end_); any = true; continue; }
            if (i_ < end_ && t_[i_].kind == Kind::string) { ++i_; any = true; continue; }
            break;
        }
        return any;
    }
    Val field(const Val& base) {
        if (base.k != Val::K::entry || !is(".") || i_ + 1 >= end_ || t_[i_ + 1].kind != Kind::name) return unknown();
        const auto& name = t_[i_ + 1].text;
        i_ += 2;
        const auto it = base.e->numbers.find(name);
        return it == base.e->numbers.end() ? unknown() : number(it->second);
    }
    Val atom() {
        if (i_ >= end_) return unknown();
        const auto& tok = t_[i_];
        if (is("(")) {
            ++i_;
            auto v = disjunction();
            if (!is(")")) return unknown();
            ++i_;
            return skip_postfix() ? unknown() : v;
        }
        if (is("-") && i_ + 1 < end_ && t_[i_ + 1].integer) { i_ += 2; return number(-*t_[i_ - 1].integer); }
        if (tok.kind == Kind::number) { ++i_; return tok.integer ? number(*tok.integer) : unknown(); }
        if (tok.kind == Kind::string) { ++i_; skip_postfix(); return unknown(); }
        if (is("nil")) { ++i_; Val v; v.k = Val::K::nil; return v; }
        if (is("true") || is("false")) { ++i_; return boolean(tok.text == "true"); }
        if (tok.kind != Kind::name || keyword(tok)) { ++i_; return unknown(); }
        ++i_;
        const auto& name = tok.text;
        if (!r_.selection_name.empty() && name == r_.selection_name) {
            if (skip_postfix() || !r_.selection) return unknown();
            return number(*r_.selection);
        }
        if (name == r_.scene_name && is(":") && i_ + 3 < end_ + 0 && t_[i_ + 1].text == "GetID" && t_[i_ + 2].text == "(" &&
            t_[i_ + 3].text == ")") {
            i_ += 4;
            return skip_postfix() ? unknown() : number(r_.scene);
        }
        if (const auto it = r_.vars.find(name); it != r_.vars.end()) {
            auto v = is(".") ? field(it->second) : it->second;
            return skip_postfix() ? unknown() : v;
        }
        if (const auto* table = r_.table(name); table && is("[")) {
            ++i_;
            const auto key = disjunction();
            if (!is("]")) return unknown();
            ++i_;
            if (key.k != Val::K::number) { skip_postfix(); return unknown(); }
            Val v;
            if (const auto it = table->find(key.n); it == table->end()) v.k = Val::K::nil;
            else { v.k = Val::K::entry; v.e = &it->second; }
            if (is(".")) {
                if (v.k == Val::K::nil) { skip_postfix(); return unknown(); }   // nil.x là lỗi Lua: không đoán
                v = field(v);
            }
            return skip_postfix() ? unknown() : v;
        }
        skip_postfix();
        return unknown();
    }
    Val arithmetic() {
        auto v = atom();
        while (is("+") || is("-") || is("*") || is("/") || is("%") || is("..") || is("^")) {
            const auto op = t_[i_].text;
            ++i_;
            const auto rhs = atom();
            if (v.k == Val::K::number && rhs.k == Val::K::number && (op == "+" || op == "-" || op == "*"))
                v = number(op == "+" ? v.n + rhs.n : op == "-" ? v.n - rhs.n : v.n * rhs.n);
            else v = unknown();
        }
        return v;
    }
    Val comparison() {
        auto lhs = arithmetic();
        if (!(is("==") || is("~=") || is("<") || is(">") || is("<=") || is(">="))) return lhs;
        const auto op = t_[i_].text;
        ++i_;
        const auto rhs = arithmetic();
        if (lhs.k == Val::K::unknown || rhs.k == Val::K::unknown) return unknown();
        if (op == "==" || op == "~=") {
            bool same = lhs.k == rhs.k;
            if (same && lhs.k == Val::K::number) same = lhs.n == rhs.n;
            if (same && lhs.k == Val::K::boolean) same = lhs.b == rhs.b;
            if (same && lhs.k == Val::K::entry) same = lhs.e == rhs.e;
            return boolean(op == "==" ? same : !same);
        }
        if (lhs.k != Val::K::number || rhs.k != Val::K::number) return unknown();
        const bool r = op == "<" ? lhs.n < rhs.n : op == ">" ? lhs.n > rhs.n : op == "<=" ? lhs.n <= rhs.n : lhs.n >= rhs.n;
        return boolean(r);
    }
    Val negation() {
        if (!is("not")) return comparison();
        ++i_;
        const auto v = truthy(negation());
        return boolean(v ? std::optional<bool>(!*v) : std::nullopt);
    }
    Val conjunction() {
        auto v = negation();
        while (is("and")) {
            ++i_;
            const auto a = truthy(v), b = truthy(negation());
            v = boolean(a == false || b == false ? std::optional<bool>(false) : a && b ? std::optional<bool>(true) : std::nullopt);
        }
        return v;
    }

public:
    Expr(const std::vector<Token>& t, std::size_t begin, std::size_t end, const Run& r) : t_(t), i_(begin), end_(end), r_(r) {}
    Val disjunction() {
        auto v = conjunction();
        while (is("or")) {
            ++i_;
            const auto a = truthy(v), b = truthy(conjunction());
            v = boolean(a == true || b == true ? std::optional<bool>(true) : a && b ? std::optional<bool>(false) : std::nullopt);
        }
        return v;
    }
    // Cả đoạn [begin, end) phải là đúng một biểu thức.
    Val whole() {
        auto v = disjunction();
        return i_ == end_ ? v : unknown();
    }
};

Val evaluate(const std::vector<Token>& t, std::size_t begin, std::size_t end, const Run& r) {
    return Expr(t, begin, end, r).whole();
}

// Tham số của lời gọi bắt đầu ở t[open] == "(": các đoạn [begin, end) ngăn bởi dấu phẩy độ sâu 0.
std::optional<std::vector<std::pair<std::size_t, std::size_t>>> arguments(const std::vector<Token>& t, std::size_t open) {
    if (open >= t.size() || t[open].text != "(") return std::nullopt;
    std::vector<std::pair<std::size_t, std::size_t>> out;
    int depth = 0;
    std::size_t start = open + 1;
    for (std::size_t i = open + 1; i < t.size(); ++i) {
        const auto& x = t[i].text;
        if (t[i].kind != Kind::symbol) continue;
        if (x == "(" || x == "[" || x == "{") ++depth;
        else if ((x == ")" || x == "]" || x == "}") && depth > 0) --depth;
        else if (x == ")" && depth == 0) {
            if (i > start) out.emplace_back(start, i);
            return out;
        } else if (x == "," && depth == 0) { out.emplace_back(start, i); start = i + 1; }
    }
    return std::nullopt;
}

bool mentions(const Block& block);
bool mentions(const Stmt& s) {
    if (s.type == Stmt::Type::ret) return true;
    if (s.type == Stmt::Type::function) return false;
    for (const auto& tok : s.tokens)
        if (tok.kind == Kind::name && (tok.text == "AddSelection" || tok.text == "ChangeScene" || tok.text == "MinusMoney")) return true;
    for (const auto& c : s.conds)
        for (const auto& tok : c)
            if (tok.kind == Kind::name && tok.text == "ChangeScene") return true;
    for (const auto& b : s.blocks)
        if (mentions(b)) return true;
    return false;
}
bool mentions(const Block& block) {
    return std::any_of(block.begin(), block.end(), [](const Stmt& s) { return mentions(s); });
}

const char* currency_of(std::int64_t type) {
    switch (type) {
    case 0: return "bound_silver";
    case 1: return "silver";
    case 2: return "coin";
    case 3: return "bound_coin";
    default: return nullptr;
    }
}

void doubt(Run& r) { r.uncertain = true; r.stopped = true; }

void effects(const std::vector<Token>& t, Run& r) {
    for (std::size_t i = 0; i + 2 < t.size(); ++i) {
        if (t[i + 1].kind != Kind::name || (t[i].text != ":" && t[i].text != ".")) continue;
        const auto& fn = t[i + 1].text;
        if (fn != "AddSelection" && fn != "ChangeScene" && fn != "MinusMoney") continue;
        const auto args = arguments(t, i + 2);
        if (!args) { if (r.strict && fn != "AddSelection") doubt(r); return; }
        if (fn == "AddSelection") {
            if (args->empty()) continue;
            const auto v = evaluate(t, (*args)[0].first, (*args)[0].second, r);
            if (v.k == Val::K::number && v.n > 0 && v.n <= INT32_MAX) r.selections.push_back(int(v.n));
        } else if (fn == "ChangeScene") {
            // Chỉ player:ChangeScene(map, x, y) của chính người chơi trong hàm (không phải hàm cùng tên của script).
            if (i == 0 || t[i].text != ":" || t[i - 1].text != r.player_name) continue;
            std::vector<Val> v;
            for (const auto& [b, e] : *args) v.push_back(evaluate(t, b, e, r));
            if (v.size() != 3 || std::any_of(v.begin(), v.end(), [](const Val& x) { return x.k != Val::K::number; }) ||
                v[0].n <= 0 || v[0].n > INT32_MAX || v[1].n < INT32_MIN || v[1].n > INT32_MAX || v[2].n < INT32_MIN || v[2].n > INT32_MAX) {
                if (r.strict) doubt(r);
                return;
            }
            const std::pair<int, contracts::Point> d{int(v[0].n), {int(v[1].n), int(v[2].n)}};
            if (r.dest && (r.dest->first != d.first || r.dest->second.x != d.second.x || r.dest->second.y != d.second.y)) {
                doubt(r);   // hai lần đổi map khác nhau trên một nhánh: không đoán lần nào thắng
                return;
            }
            r.dest = d;
        } else {
            if (i == 0 || t[i].text != "." || t[i - 1].text != "Player") continue;
            std::vector<Val> v;
            for (const auto& [b, e] : *args) v.push_back(evaluate(t, b, e, r));
            const char* currency = v.size() == 3 && v[1].k == Val::K::number ? currency_of(v[1].n) : nullptr;
            if (!currency || v[2].k != Val::K::number || v[2].n < 0 || (!r.currency.empty() && r.currency != currency)) {
                doubt(r);
                return;
            }
            r.price += v[2].n;
            r.currency = currency;
        }
    }
}

void execute(const Block& block, Run& r);

// for k, v in pairs(T) / ipairs(T): lặp khóa theo thứ tự tăng dần (pairs không có thứ tự; mọi khóa đều được thử).
void iterate(const Stmt& s, Run& r) {
    const auto& h = s.tokens;
    std::vector<std::string> names;
    std::size_t i = 0;
    for (; i < h.size() && !(h[i].kind == Kind::name && h[i].text == "in"); ++i)
        if (h[i].kind == Kind::name) names.push_back(h[i].text);
    const Table* table = nullptr;
    if (i + 5 == h.size() && (h[i + 1].text == "pairs" || h[i + 1].text == "ipairs") && h[i + 2].text == "(" &&
        h[i + 3].kind == Kind::name && h[i + 4].text == ")" && !names.empty() && names.size() <= 2)
        table = r.table(h[i + 3].text);
    if (!table) {
        if (r.strict && mentions(s.blocks[0])) doubt(r);
        return;
    }
    const auto saved = r.vars;
    for (const auto& [key, entry] : *table) {
        if (r.stopped) break;
        r.vars[names[0]] = number(key);
        if (names.size() == 2) { Val v; v.k = Val::K::entry; v.e = &entry; r.vars[names[1]] = v; }
        execute(s.blocks[0], r);
    }
    r.vars = saved;
}

void execute(const Block& block, Run& r) {
    for (const auto& s : block) {
        if (r.stopped) return;
        switch (s.type) {
        case Stmt::Type::simple:
            effects(s.tokens, r);
            break;
        case Stmt::Type::ret:
            r.stopped = true;
            return;
        case Stmt::Type::function:
            break;
        case Stmt::Type::block:
            execute(s.blocks[0], r);
            break;
        case Stmt::Type::loop:
            if (r.strict && mentions(s.blocks[0])) doubt(r);
            break;
        case Stmt::Type::for_in:
            iterate(s, r);
            break;
        case Stmt::Type::branch: {
            bool taken = false;
            for (std::size_t c = 0; c < s.conds.size() && !taken; ++c) {
                const auto v = truthy(evaluate(s.conds[c], 0, s.conds[c].size(), r));
                if (!v) {
                    // Điều kiện không đọc được (tiền, phái, cấp...): không đoán nhánh nào chạy.
                    bool matters = false;
                    for (std::size_t b = c; b < s.blocks.size(); ++b) matters = matters || mentions(s.blocks[b]);
                    if (r.strict && matters) doubt(r);
                    taken = true;   // OnOpen: bỏ cả câu if, lựa chọn bên trong không tính
                    break;
                }
                if (*v) { execute(s.blocks[c], r); taken = true; }
            }
            if (!taken && s.has_else) execute(s.blocks.back(), r);
            break;
        }
        }
    }
}

const Stmt* handler(const Block& top, std::string_view name) {
    const Stmt* found = nullptr;
    for (const auto& s : top)
        if (s.type == Stmt::Type::function && s.method && s.name.size() == 2 && s.name[1] == name) found = &s;
    return found;
}

} // namespace

Tables tables(std::string_view source) {
    const auto top = parse(source);
    return top ? collect(*top) : Tables{};
}

std::vector<Hop> analyze(std::string_view source, int scene, const Tables& globals) {
    const auto top = parse(source);
    if (!top) return {};
    const auto locals = collect(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};

    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    Run first = base;
    first.scene_name = open->params[0];
    first.player_name = open->params[2];
    execute(open->blocks[0], first);

    // Duyệt theo chiều rộng: lựa chọn mở đầu, rồi lựa chọn của hộp thoại con (tối đa 3 bước).
    constexpr std::size_t max_depth = 3;
    std::vector<Hop> out;
    std::vector<std::vector<int>> queue;
    std::set<int> seen_first;
    for (int s : first.selections)
        if (seen_first.insert(s).second) queue.push_back({s});
    for (std::size_t q = 0; q < queue.size() && queue.size() < 4096; ++q) {
        const auto path = queue[q];
        Run r = base;
        r.strict = true;
        r.scene_name = select->params[0];
        r.player_name = select->params[2];
        r.selection_name = select->params[3];
        r.selection = path.back();
        execute(select->blocks[0], r);
        if (r.uncertain) continue;
        if (r.dest) {
            out.push_back({path, r.dest->first, r.dest->second, r.price, r.currency});
            continue;
        }
        if (path.size() >= max_depth) continue;
        std::set<int> seen;
        for (int s : r.selections) {
            if (!seen.insert(s).second || std::find(path.begin(), path.end(), s) != path.end()) continue;
            auto next = path;
            next.push_back(s);
            queue.push_back(std::move(next));
        }
    }
    return out;
}

} // namespace ktmbot::gamedata::travel
