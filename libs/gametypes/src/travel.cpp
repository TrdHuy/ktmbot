// Đọc tĩnh nhánh ChangeScene trong script Lua của NPC (contract đi đường an toàn) trên phần đọc Lua chung
// lua_syntax.hpp. Xem travel.hpp và AGENTS.md.
#include "travel.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <set>

namespace ktmbot::gamedata::travel {
namespace {

using lua::Block;
using lua::Entry;
using lua::Kind;
using lua::Stmt;
using lua::Table;
using lua::Tables;
using lua::Token;
using lua::arguments;
using lua::keyword;
using lua::skip_balanced;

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
    std::map<std::string, Val, std::less<>> vars;   // biến vòng lặp for ... in pairs(T)

    std::vector<int> selections;              // AddSelection theo thứ tự
    std::optional<std::pair<int, contracts::Point>> dest;
    std::int64_t price = 0;
    std::string currency;
    bool uncertain = false, stopped = false;

    const Table* table(std::string_view name) const {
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
        if (h[i].kind == Kind::name) names.emplace_back(h[i].text);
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

std::vector<Hop> analyze(std::string_view source, int scene, const Tables& globals) {
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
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
