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
using lua::Records;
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
    const Records* records = nullptr;         // bảng phẳng cấp file của script
    // Chỉ event_entry đặt: giờ máy chủ đang thử, và cả file để tính self:Ham() không tham số.
    std::optional<int> hour;
    const Block* top = nullptr;
    int depth = 0;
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

Val call(std::string_view method, const Run& r);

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
        // System.GetHour() và self:Ham(): chỉ khi đang thử từng giờ.
        if (r_.hour && i_ + 3 < end_ && t_[i_ + 1].kind == Kind::name && t_[i_ + 2].text == "(" && t_[i_ + 3].text == ")") {
            const auto method = t_[i_ + 1].text;
            const bool clock = name == "System" && is(".") && method == "GetHour";
            if (clock || (name == "self" && is(":"))) {
                i_ += 4;
                const auto v = clock ? number(*r_.hour) : call(method, r_);
                return skip_postfix() ? unknown() : v;
            }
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
        if (r_.records && is("."))
            if (const auto it = r_.records->find(name); it != r_.records->end() && it->second) {
                Val base;
                base.k = Val::K::entry;
                base.e = &*it->second;
                const auto v = field(base);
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

// ---------------------------------------------------------------------------------------------------------------
// Tính một hàm của script không gửi gì, ví dụ IsRegisterTime: gán biến, if và return.

// Mọi tên được gán trong câu lệnh thành không biết.
void forget(const Stmt& s, Run& r) {
    if (s.type == Stmt::Type::simple)
        for (const auto& tok : s.tokens) {
            if (tok.text == "=") break;
            if (tok.kind == Kind::name && !keyword(tok)) r.vars[std::string(tok.text)] = unknown();
        }
    for (const auto& b : s.blocks) for (const auto& inner : b) forget(inner, r);
}
// Giá trị trả về của khối; nullopt khi chạy hết khối mà chưa return.
std::optional<Val> value_of(const Block& block, Run& r, bool nested) {
    for (const auto& s : block) {
        switch (s.type) {
        case Stmt::Type::ret: return s.tokens.empty() ? Val{Val::K::nil} : evaluate(s.tokens, 0, s.tokens.size(), r);
        case Stmt::Type::function: break;
        case Stmt::Type::simple: {
            const auto& t = s.tokens;
            const std::size_t i = !t.empty() && t[0].text == "local" ? 1 : 0;
            const bool one = i + 1 < t.size() && t[i].kind == Kind::name && t[i + 1].text == "=";
            const auto v = one && !nested ? evaluate(t, i + 2, t.size(), r) : unknown();   // biến gán trong khối con: không theo phạm vi, coi như không biết
            forget(s, r);
            if (one && !nested) r.vars[std::string(t[i].text)] = v;
            break;
        }
        case Stmt::Type::branch: {
            bool taken = false;
            for (std::size_t c = 0; c < s.conds.size() && !taken; ++c) {
                const auto v = truthy(evaluate(s.conds[c], 0, s.conds[c].size(), r));
                if (!v) return unknown();
                if (!*v) continue;
                taken = true;
                if (const auto out = value_of(s.blocks[c], r, true)) return out;
            }
            if (!taken && s.has_else)
                if (const auto out = value_of(s.blocks.back(), r, true)) return out;
            break;
        }
        default: return unknown();   // vòng lặp, khối do: không tính
        }
    }
    return std::nullopt;
}
Val call(std::string_view method, const Run& r) {
    const auto* f = r.top ? handler(*r.top, method) : nullptr;
    if (!f || !f->params.empty() || r.depth >= 4) return unknown();
    Run inner = r;
    ++inner.depth;
    inner.vars.clear();
    inner.scene_name = inner.player_name = inner.selection_name = "";
    const auto v = value_of(f->blocks[0], inner, false);
    return v ? *v : Val{Val::K::nil};
}

// Mọi số đầu của AddSelection trong khối, kể cả trong nhánh không biết có chạy không.
void offered(const Block& block, const Run& r, std::vector<int>& out) {
    for (const auto& s : block) {
        if (s.type == Stmt::Type::function) continue;
        Run one = r;
        if (s.type == Stmt::Type::simple) effects(s.tokens, one);
        out.insert(out.end(), one.selections.begin(), one.selections.end());
        for (const auto& b : s.blocks) offered(b, r, out);
    }
}

// Như offered, nhưng bỏ nhánh chắc chắn không chạy (điều kiện theo lựa chọn đang xét) và phần sau return. Trả true khi khối chắc chắn return.
bool shown(const Block& block, const Run& r, std::vector<int>& out) {
    for (const auto& s : block) {
        if (s.type == Stmt::Type::function) continue;
        if (s.type == Stmt::Type::simple) {
            Run one = r;
            effects(s.tokens, one);
            out.insert(out.end(), one.selections.begin(), one.selections.end());
            continue;
        }
        if (s.type == Stmt::Type::ret) return true;
        if (s.type != Stmt::Type::branch) {
            for (const auto& b : s.blocks) if (shown(b, r, out) && s.type == Stmt::Type::block) return true;
            continue;
        }
        bool every = true, taken = false;
        for (std::size_t c = 0; c < s.conds.size() && !taken; ++c) {
            const auto v = truthy(evaluate(s.conds[c], 0, s.conds[c].size(), r));
            if (v == false) continue;
            taken = v == true;
            every = shown(s.blocks[c], r, out) && every;
        }
        if (!taken) every = s.has_else && shown(s.blocks.back(), r, out) && every;
        if (every) return true;
    }
    return false;
}

// Token chuỗi (còn hoặc đã bỏ dấu nháy) có đúng nội dung này.
bool quoted(std::string_view token, std::string_view text) {
    if (token.size() == text.size() + 2 && (token.front() == '"' || token.front() == '\'')) token = token.substr(1, text.size());
    return token == text;
}

// Lời gọi cần tìm: object.method với đúng count tham số, số cần đọc ở tham số thứ at. literal khác rỗng: tham số thứ literal_at phải là chuỗi đó.
struct Call { std::string_view object, method; std::size_t count = 2, at = 1; std::string_view literal = {}; std::size_t literal_at = 0; std::int64_t least = 1; };
// Các số truyền cho lời gọi đó (EventManager.<event>(player, số)) ở mọi đường có thể tới. Điều kiện không đọc được (giờ, cấp, đội) thì đi cả hai phía.
// nullopt trong out: có lời gọi mà số không đọc được. Trả true khi khối chắc chắn return.
bool starts(const Block& block, const Run& given, const Call& event, std::set<std::optional<int>>& out) {
    Run r = given;
    for (const auto& s : block) {
        // local x = biểu thức: dùng cho phần sau của khối (local nIndex = selectionID - 1).
        if (const auto& t = s.tokens; s.type == Stmt::Type::simple && t.size() > 3 && t[0].text == "local" && t[1].kind == Kind::name && t[2].text == "=")
            r.vars[std::string(t[1].text)] = evaluate(t, 3, t.size(), r);
        for (std::size_t i = 0; s.type == Stmt::Type::simple && i + 3 < s.tokens.size(); ++i) {
            const auto& t = s.tokens;
            if (t[i].text != event.object || t[i + 1].text != "." || t[i + 2].text != event.method) continue;
            const auto args = arguments(t, i + 3);
            if (args && args->size() == 1 && event.count == 2) { out.insert(0); continue; }   // EventManager.X(player): sự kiện không có tham số
            if (args && !event.literal.empty()) {
                const auto* side = event.literal_at < args->size() ? &(*args)[event.literal_at] : nullptr;
                if (!side || side->second != side->first + 1 || !quoted(t[side->first].text, event.literal)) continue;
            }
            const auto v = args && args->size() == event.count ? evaluate(t, (*args)[event.at].first, (*args)[event.at].second, r) : unknown();
            out.insert(v.k == Val::K::number && v.n >= event.least && v.n <= INT32_MAX ? std::optional(int(v.n)) : std::nullopt);
        }
        if (s.type == Stmt::Type::ret) return true;
        if (s.type == Stmt::Type::block && starts(s.blocks[0], r, event, out)) return true;
        if (s.type == Stmt::Type::loop || s.type == Stmt::Type::for_in) starts(s.blocks[0], r, event, out);
        if (s.type != Stmt::Type::branch) continue;
        bool every = true, taken = false;   // mọi phía có thể đi đều return; đã gặp phía chắc chắn đi
        for (std::size_t c = 0; c < s.conds.size() && !taken; ++c) {
            const auto v = truthy(evaluate(s.conds[c], 0, s.conds[c].size(), r));
            if (v == false) continue;
            taken = v == true;
            every = starts(s.blocks[c], r, event, out) && every;
        }
        if (!taken) every = s.has_else && starts(s.blocks.back(), r, event, out) && every;
        if (every) return true;
    }
    return false;
}

// Lựa chọn hiện ra ở mọi đường có thể tới, bỏ nhánh chắc chắn không đi.
void possible(const Block& block, const Run& r, std::vector<int>& out) {
    for (const auto& s : block) {
        if (s.type == Stmt::Type::function) continue;
        if (s.type == Stmt::Type::simple) {
            Run one = r;
            effects(s.tokens, one);
            out.insert(out.end(), one.selections.begin(), one.selections.end());
        }
        if (s.type != Stmt::Type::branch) { for (const auto& b : s.blocks) possible(b, r, out); continue; }
        bool taken = false;
        for (std::size_t c = 0; c < s.conds.size() && !taken; ++c) {
            const auto v = truthy(evaluate(s.conds[c], 0, s.conds[c].size(), r));
            if (v == false) continue;
            taken = v == true;
            possible(s.blocks[c], r, out);
        }
        if (!taken && s.has_else) possible(s.blocks.back(), r, out);
    }
}

} // namespace

std::vector<int> event_path(std::string_view source, int scene, const Tables& globals, std::string_view event) {
    if (source.find(event) == std::string_view::npos) return {};
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
    const auto records = lua::records(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};
    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    base.records = &records;
    Run first = base;
    first.scene_name = open->params[0];
    first.player_name = open->params[2];
    std::vector<int> choices;
    possible(open->blocks[0], first, choices);
    std::vector<std::vector<int>> queue;
    std::set<int> seen;
    const auto add = [&](const std::vector<int>& path) { for (const int c : choices) if (seen.insert(c).second) { auto next = path; next.push_back(c); queue.push_back(std::move(next)); } };
    add({});
    for (std::size_t q = 0; q < queue.size(); ++q) {
        const auto path = queue[q];
        Run r = base;
        r.scene_name = select->params[0];
        r.player_name = select->params[2];
        r.selection_name = select->params[3];
        r.selection = path.back();
        std::set<std::optional<int>> found;
        starts(select->blocks[0], r, Call{"EventManager", event}, found);
        if (!found.empty()) return path;
        if (path.size() >= 3) continue;
        choices.clear();
        possible(select->blocks[0], r, choices);
        add(path);
    }
    return {};
}

std::map<int, int> event_choices(std::string_view source, int scene, const Tables& globals, std::string_view event) {
    if (source.find(event) == std::string_view::npos) return {};
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
    const auto records = lua::records(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};
    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    base.records = &records;
    Run first = base;
    first.scene_name = open->params[0];
    first.player_name = open->params[2];
    std::vector<int> choices;
    possible(open->blocks[0], first, choices);
    Call wanted{"EventManager", event};
    wanted.least = 0;
    std::map<int, int> out;
    for (const int choice : choices) {
        Run r = base;
        r.scene_name = select->params[0];
        r.player_name = select->params[2];
        r.selection_name = select->params[3];
        r.selection = choice;
        std::set<std::optional<int>> found;
        starts(select->blocks[0], r, wanted, found);
        if (found.size() == 1 && *found.begin()) out.try_emplace(**found.begin(), choice);
    }
    return out;
}

std::vector<int> call_choices(std::string_view source, int scene, const Tables& globals, std::string_view object, std::string_view method) {
    if (source.find(method) == std::string_view::npos) return {};
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
    const auto records = lua::records(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};
    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    base.records = &records;
    Run first = base;
    first.scene_name = open->params[0];
    first.player_name = open->params[2];
    std::vector<int> choices;
    possible(open->blocks[0], first, choices);
    std::vector<int> out;
    for (const int choice : choices) {
        Run r = base;
        r.scene_name = select->params[0];
        r.player_name = select->params[2];
        r.selection_name = select->params[3];
        r.selection = choice;
        std::set<std::optional<int>> found;
        starts(select->blocks[0], r, Call{object, method}, found);
        if (!found.empty() && std::find(out.begin(), out.end(), choice) == out.end()) out.push_back(choice);
    }
    return out;
}

std::optional<LevelGate> level_gate(std::string_view source, int scene) {
    std::vector<lua::Token> t;
    if (!lua::tokenize(source, t)) return {};
    const auto is = [&](std::size_t i, std::string_view text) { return i < t.size() && t[i].text == text; };
    LevelGate out;
    for (std::size_t i = 0; i + 4 < t.size() && !out.to_map; ++i) {
        if (!is(i, "[") || lua::int_value(t[i + 1]) != scene || !is(i + 2, "]") || !is(i + 3, "=") || !is(i + 4, "{")) continue;
        const auto end = lua::skip_balanced(t, i + 4);
        const auto field = [&](std::string_view name) {
            for (auto k = i + 5; k + 2 < end; ++k) if (is(k, name) && is(k + 1, "=")) return lua::int_value(t[k + 2]).value_or(0);
            return 0;
        };
        out.min_level = field("Min"); out.max_level = field("Max"); out.to_map = field("SceneID");
    }
    std::optional<int> chosen;
    for (std::size_t i = 0; i < t.size() && !out.selection; ++i) {
        if (is(i, "selectionID") && is(i + 1, "==") && i + 2 < t.size()) chosen = lua::int_value(t[i + 2]);
        if (is(i, "ChangeScene") && is(i + 1, "(")) out.selection = chosen.value_or(0);
    }
    if (out.min_level <= 0 || out.max_level < out.min_level || out.to_map <= 0 || out.selection <= 0) return {};
    return out;
}

EventEntry event_entry(std::string_view source, int scene, const Tables& globals, std::string_view event) {
    if (source.find(event) == std::string_view::npos) return {};
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
    const auto records = lua::records(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};
    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    base.records = &records;
    Run first = base;
    first.scene_name = open->params[0];
    first.player_name = open->params[2];

    EventEntry out;
    std::vector<int> choices;
    offered(open->blocks[0], first, choices);
    for (const int choice : choices) {
        Run r = base;
        r.scene_name = select->params[0];
        r.player_name = select->params[2];
        r.selection_name = select->params[3];
        r.selection = choice;
        std::set<std::optional<int>> found;
        starts(select->blocks[0], r, Call{"EventManager", event}, found);
        if (found.size() == 1 && *found.begin()) out.selections.try_emplace(**found.begin(), choice);
    }
    if (out.selections.empty()) return out;

    for (int hour = 0; hour < 24; ++hour) {
        Run r = first;
        r.strict = true;
        r.hour = hour;
        r.top = &*top;
        execute(open->blocks[0], r);
        const auto shown = std::count_if(out.selections.begin(), out.selections.end(), [&](const auto& s) {
            return std::find(r.selections.begin(), r.selections.end(), s.second) != r.selections.end();
        });
        if (r.uncertain || (shown != 0 && std::size_t(shown) != out.selections.size())) { out.open_hours.clear(); return out; }
        if (shown == 0) continue;
        if (out.open_hours.empty() || out.open_hours.back().second != hour) out.open_hours.emplace_back(hour, hour);
        out.open_hours.back().second = hour + 1;
    }
    return out;
}

std::map<int, int> battle_doors(std::string_view source, int scene, const Tables& globals, std::string_view side) {
    if (source.find("JoinSongJinBattle") == std::string_view::npos) return {};
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
    const auto records = lua::records(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};
    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    base.records = &records;
    Run first = base;
    first.scene_name = open->params[0];
    first.player_name = open->params[2];
    std::vector<int> choices;
    offered(open->blocks[0], first, choices);
    std::map<int, int> out;
    for (const int choice : choices) {
        Run r = base;
        r.scene_name = select->params[0];
        r.player_name = select->params[2];
        r.selection_name = select->params[3];
        r.selection = choice;
        std::set<std::optional<int>> found;
        starts(select->blocks[0], r, Call{"Player", "JoinSongJinBattle", 4, 3, side, 2}, found);
        if (found.size() == 1 && *found.begin()) out.try_emplace(**found.begin(), choice);
    }
    return out;
}

std::vector<int> faction_battle_path(std::string_view source, int scene, const Tables& globals) {
    if (source.find("JoinFactionBattle") == std::string_view::npos) return {};
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
    const auto records = lua::records(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};
    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    base.records = &records;
    Run first = base;
    first.scene_name = open->params[0];
    first.player_name = open->params[2];
    std::vector<int> choices;
    shown(open->blocks[0], first, choices);
    // Duyệt theo chiều rộng, mỗi lựa chọn xét một lần: đường tìm thấy đầu tiên là ngắn nhất.
    std::set<int> seen;
    std::vector<std::vector<int>> queue;
    for (const int s : choices) if (seen.insert(s).second) queue.push_back({s});
    for (std::size_t q = 0; q < queue.size(); ++q) {
        const auto path = queue[q];
        Run r = base;
        r.scene_name = select->params[0];
        r.player_name = select->params[2];
        r.selection_name = select->params[3];
        r.selection = path.back();
        std::set<std::optional<int>> found;
        starts(select->blocks[0], r, Call{"Player", "JoinFactionBattle"}, found);
        if (!found.empty()) return path;
        choices.clear();
        shown(select->blocks[0], r, choices);
        for (const int s : choices) if (seen.insert(s).second) { queue.push_back(path); queue.back().push_back(s); }
    }
    return {};
}

std::vector<Hop> analyze(std::string_view source, int scene, const Tables& globals) {
    const auto top = lua::parse(source);
    if (!top) return {};
    const auto locals = lua::tables(*top);
    const auto records = lua::records(*top);
    const auto* open = handler(*top, "OnOpen");
    const auto* select = handler(*top, "OnSelection");
    if (!open || !select || open->params.size() < 3 || select->params.size() < 4) return {};

    Run base;
    base.scene = scene;
    base.locals = &locals;
    base.globals = &globals;
    base.records = &records;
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
