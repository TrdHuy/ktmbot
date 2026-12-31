#include "item_use.hpp"

#include <algorithm>
#include <climits>
#include <string>

namespace ktmbot::gamedata::lua {
namespace {
using Tokens = std::vector<Token>;

bool texts(const Tokens& t, std::size_t at, std::initializer_list<std::string_view> want) {
    if (at + want.size() > t.size()) return false;
    for (const auto w : want) if (t[at].kind == Kind::string || t[at++].text != w) return false;
    return true;
}
Tokens cut(const Tokens& t, std::size_t from, std::size_t to) {
    return Tokens(t.begin() + std::ptrdiff_t(from), t.begin() + std::ptrdiff_t(to));
}
// Tên được gán trong câu lệnh đơn: "[local] v = <vế phải>".
struct Assign { std::string_view name; Tokens value; };
std::optional<Assign> assign(const Stmt& s) {
    if (s.type != Stmt::Type::simple) return std::nullopt;
    const std::size_t at = texts(s.tokens, 0, {"local"}) ? 1 : 0;
    if (s.tokens.size() < at + 3 || s.tokens[at].kind != Kind::name || !texts(s.tokens, at + 1, {"="})) return std::nullopt;
    return Assign{s.tokens[at].text, cut(s.tokens, at + 2, s.tokens.size())};
}
// Hằng cấp file: số, hoặc { n, n, ... }. Tên gán hai lần thì bỏ.
struct Constants { std::map<std::string_view, std::vector<int>> lists; std::map<std::string_view, int> numbers; };
Constants constants(const Block& top) {
    Constants out;
    std::map<std::string_view, int> seen;
    for (const auto& s : top) if (const auto a = assign(s)) ++seen[a->name];
    for (const auto& s : top) {
        const auto a = assign(s);
        if (!a || seen[a->name] != 1) continue;
        if (a->value.size() == 1) { if (const auto n = int_value(a->value[0])) out.numbers[a->name] = *n; continue; }
        if (a->value.size() < 3 || a->value.front().text != "{" || a->value.back().text != "}") continue;
        std::vector<int> list;
        bool ok = true;
        for (std::size_t i = 1; ok && i + 1 < a->value.size(); ++i) {
            const auto n = int_value(a->value[i]);
            if (i % 2 == 1 && n) list.push_back(*n);
            else if (i % 2 == 1 || a->value[i].text != ",") ok = false;
        }
        if (ok) out.lists[a->name] = std::move(list);
    }
    return out;
}
const Stmt* function(const Block& top, std::string_view name) {
    const Stmt* found = nullptr;                       // định nghĩa sau cùng thắng, như Lua
    for (const auto& s : top)
        if (s.type == Stmt::Type::function && s.method && !s.name.empty() && s.name.back() == name && s.params.size() >= 3) found = &s;
    return found;
}

// Giá trị của biến địa phương mà script dùng được.
struct Value { enum class K { param, level, listed, used_today, found, number } k = K::param; int param = 0; std::string_view list; Opens opens; };

class Reader {
    const Constants constants_;
    const std::string item_;
    std::map<std::string_view, Value> vars_;
    std::map<std::string_view, std::optional<Value>> over_;   // hằng số cấp file bị hàm gán lại: giá trị mới, nullopt là không rõ
    bool bad_ = false, removes_ = false, counts_ = false, adds_ = false, random_ = false, compared_ = false;   // compared_: có so số đã dùng hôm nay theo cách không đọc được
    Points repute_;
    int reputes_ = 0;
    Energy energy_;
    std::optional<Opens> opens_;
    int finds_ = 0;

    std::optional<int> param(const Tokens& e) const {
        if (e.size() == 1) {
            const auto v = vars_.find(e[0].text);
            return v != vars_.end() && v->second.k == Value::K::param ? std::optional(v->second.param) : std::nullopt;
        }
        if (e.size() != 6 || !texts(e, 0, {item_, ":", "GetExtParam", "("}) || !texts(e, 5, {")"})) return std::nullopt;
        const auto n = int_value(e[4]);
        return n && *n > 0 ? n : std::nullopt;
    }
    bool level(const Tokens& e) const {
        if (e.size() == 1) { const auto v = vars_.find(e[0].text); return v != vars_.end() && v->second.k == Value::K::level; }
        return e.size() == 5 && texts(e, 0, {item_, ":", "GetItemLevel", "(", ")"});
    }
    std::optional<Tokens> call(const Tokens& e, std::string_view name, std::size_t arg, std::size_t count, std::size_t at = 0) const {
        if (!texts(e, at, {"Player", ".", name, "("})) return std::nullopt;
        const auto a = arguments(e, at + 3);
        if (!a || a->size() != count) return std::nullopt;
        return cut(e, (*a)[arg].first, (*a)[arg].second);
    }
    std::optional<Value> value(const Tokens& e) const {
        if (const auto n = param(e)) return Value{Value::K::param, *n, {}, {}};
        if (level(e)) return Value{Value::K::level, 0, {}, {}};
        if (e.size() == 1) {
            if (const auto o = over_.find(e[0].text); o != over_.end()) return o->second;
            if (const auto v = vars_.find(e[0].text); v != vars_.end()) return v->second;
            const auto k = constants_.numbers.find(e[0].text);
            return k == constants_.numbers.end() ? std::nullopt : std::optional(Value{Value::K::number, k->second, {}, {}});
        }
        if (e.size() >= 4 && texts(e, 1, {"["}) && e.back().text == "]" && constants_.lists.contains(e[0].text) && level(cut(e, 2, e.size() - 1)))
            return Value{Value::K::listed, 0, e[0].text, {}};
        if (const auto what = call(e, "GetValueOfDailyRecore", 1, 2); what && texts(*what, 0, {item_, ":", "GetItemID", "(", ")"}) && what->size() == 5)
            return Value{Value::K::used_today, 0, {}, {}};
        if (texts(e, 0, {"Player", ".", "FindItemID", "("})) {
            const auto a = arguments(e, 3);
            if (!a || a->size() != 4) return std::nullopt;
            int index[4];
            for (std::size_t k = 0; k < 4; ++k) {
                const auto n = param(cut(e, (*a)[k].first, (*a)[k].second));
                if (!n) return std::nullopt;
                index[k] = *n;
            }
            return Value{Value::K::found, 0, {}, {index[0], index[1], index[2], index[3], 0}};
        }
        return std::nullopt;
    }
    static bool mentions(const Tokens& t, std::string_view name) {
        return std::any_of(t.begin(), t.end(), [&](const Token& x) { return x.kind == Kind::name && x.text == name; });
    }
    // Lời gọi cộng điểm. sure: câu lệnh luôn chạy khi món được dùng; guard: điều kiện "x > 0" bao ngay ngoài.
    void add_points(const Tokens& t, bool sure, std::string_view guard) {
        for (const bool gather : {true, false}) {
            const std::string_view name = gather ? "AddCurGatherPoint" : "AddMakePoint";
            if (!mentions(t, name)) continue;
            const auto what = call(t, name, 1, 2);
            const auto v = what ? value(*what) : std::nullopt;
            auto& to = gather ? energy_.gather : energy_.make;
            const bool guarded = what && what->size() == 1 && (*what)[0].text == guard;
            if (!v || (!sure && !guarded) || to.param || !to.by_level.empty()) { bad_ = true; return; }
            if (v->k == Value::K::param) to.param = v->param;
            else if (v->k == Value::K::listed) to.by_level = constants_.lists.at(v->list);
            else bad_ = true;
        }
    }
    // Player.AddRetupeValue(player, loại, điểm): câu lệnh phải luôn chạy khi món được dùng. Dạng khác thì không nhận là lệnh bài.
    void add_repute(const Tokens& t, bool sure) {
        if (!mentions(t, "AddRetupeValue")) return;
        ++reputes_;
        const auto what = call(t, "AddRetupeValue", 2, 3);
        const auto v = what ? value(*what) : std::nullopt;
        if (!v || !sure) return;
        if (v->k == Value::K::param) repute_.param = v->param;
        else if (v->k == Value::K::listed) repute_.by_level = constants_.lists.at(v->list);
        else if (v->k == Value::K::number) repute_.flat = v->param;
    }
    // "for k, v in pairs(bảng) do if HẰNG == k then <khối> end end": khối chạy nhiều nhất một lần. nullptr: không phải dạng đó.
    static const Block* once(const Stmt& s) {
        if (s.type != Stmt::Type::for_in || s.tokens.size() != 8 || !texts(s.tokens, 1, {","}) || !texts(s.tokens, 3, {"in", "pairs", "("}) || s.blocks.size() != 1 || s.blocks[0].size() != 1) return nullptr;
        const auto& inner = s.blocks[0][0];
        if (inner.type != Stmt::Type::branch || inner.conds.size() != 1 || inner.blocks.size() != 1) return nullptr;
        const auto c = bare(inner.conds[0]);
        const auto key = s.tokens[0].text;
        if (c.size() != 3 || c[1].text != "==" || c[0].kind != Kind::name || c[2].kind != Kind::name || (c[0].text == key) == (c[2].text == key)) return nullptr;
        return &inner.blocks[0];
    }
    void open_random(const Tokens& t) {
        for (std::size_t i = 0; i < t.size(); ++i)
            if (const auto what = call(t, "OpenRandomBox", 1, 2, i); what && what->size() == 5 && texts(*what, 0, {item_, ":", "GetID", "(", ")"})) random_ = true;
    }
    void remove_item(const Tokens& t) {
        for (std::size_t i = 0; i < t.size(); ++i)
            if (const auto what = call(t, "RemoveItem", 1, 2, i); what && what->size() == 5 && texts(*what, 0, {item_, ":", "GetID", "(", ")"})) removes_ = true;
    }
    void add_item(const Tokens& t) {
        for (std::size_t i = 0; i < t.size(); ++i) {
            if (!texts(t, i, {"Player", ".", "AddItemLua", "("})) continue;
            const auto a = arguments(t, i + 3);
            if (adds_ || !a || a->size() < 3) { bad_ = true; return; }
            adds_ = true;
            const auto item = value(cut(t, (*a)[1].first, (*a)[1].second));
            const auto count = param(cut(t, (*a)[2].first, (*a)[2].second));
            if (!item || item->k != Value::K::found || !count) { bad_ = true; return; }
            opens_ = item->opens;
            opens_->count = *count;
        }
    }
    static Tokens bare(Tokens c) {
        while (c.size() >= 2 && c.front().text == "(" && skip_balanced(c, 0) == c.size()) c = cut(c, 1, c.size() - 1);
        return c;
    }
    static bool returns(const Block& b) { return !b.empty() && b.back().type == Stmt::Type::ret; }
    // "đã dùng hôm nay >= N" rồi return: trần mỗi ngày.
    void daily_limit(const Tokens& c, const Block& then) {
        const auto v = c.size() == 3 ? vars_.find(c[0].text) : vars_.end();
        if (v == vars_.end() || v->second.k != Value::K::used_today || !returns(then) || over_.contains(c[2].text)) return;
        std::optional<int> n = int_value(c[2]);
        if (const auto k = constants_.numbers.find(c[2].text); !n && k != constants_.numbers.end()) n = k->second;
        if (n && c[1].text == ">" && *n < INT_MAX) ++*n;
        else if (c[1].text != ">=") return;
        if (n && *n > 0 && !energy_.per_day) energy_.per_day = *n;
    }
    void walk(const Block& block, bool sure, std::string_view guard, bool loop) {
        for (const auto& s : block) {
            const auto touch = [&](const Tokens& t) { remove_item(t); add_item(t); open_random(t); if (mentions(t, "GetValueOfDailyRecore")) counts_ = true; };
            if (loop && (mentions(s.tokens, "AddCurGatherPoint") || mentions(s.tokens, "AddMakePoint") || mentions(s.tokens, "AddItemLua"))) bad_ = true;
            touch(s.tokens);
            if (mentions(s.tokens, "FindItemID")) ++finds_;
            if (const auto a = assign(s)) {
                if (constants_.lists.contains(a->name)) bad_ = true;
                const auto v = value(a->value);
                if (constants_.numbers.contains(a->name)) { over_[a->name] = sure && !loop ? v : std::nullopt; continue; }
                const auto had = vars_.find(a->name);
                // Gán lại số đã dùng (đổi -1 thành 0, cộng thêm lần này) không làm mất ý nghĩa của biến đếm.
                if (had != vars_.end() && had->second.k == Value::K::used_today) continue;
                if (v && had == vars_.end() && (sure || !guard.empty() || v->k != Value::K::listed)) vars_[a->name] = *v;
                else if (had != vars_.end() && !(v && v->k == had->second.k && v->param == had->second.param)) vars_.erase(had);
                continue;
            }
            if (s.type == Stmt::Type::simple) { add_points(s.tokens, sure, guard); add_repute(s.tokens, sure && !loop); }
            else if (mentions(s.tokens, "AddRetupeValue")) ++reputes_;
            if (const auto* one = once(s); one && !loop) { walk(*one, sure, {}, false); continue; }
            for (std::size_t k = 0; k < s.blocks.size(); ++k) {
                std::string_view inner;
                if (k < s.conds.size()) {
                    const auto c = bare(s.conds[k]);
                    touch(c);
                    if (mentions(c, "AddCurGatherPoint") || mentions(c, "AddMakePoint")) bad_ = true;
                    const auto limit = energy_.per_day;
                    if (sure && k == 0) {
                        daily_limit(c, s.blocks[0]);
                        if (c.size() == 3 && c[1].text == ">" && int_value(c[2]) == 0) inner = c[0].text;
                    }
                    // Đổi -1 (chưa dùng) thành 0 không phải trần.
                    if (energy_.per_day == limit && !(c.size() == 4 && texts(c, 1, {"==", "-", "1"})) && !(c.size() == 3 && texts(c, 1, {"==", "-1"})) &&
                        std::any_of(c.begin(), c.end(), [&](const Token& x) { const auto v = vars_.find(x.text); return v != vars_.end() && v->second.k == Value::K::used_today; })) compared_ = true;
                }
                walk(s.blocks[k], s.type == Stmt::Type::block && sure, inner, loop || s.type == Stmt::Type::loop || s.type == Stmt::Type::for_in);
            }
        }
    }

public:
    Reader(const Block& top, const Stmt& f) : constants_(constants(top)), item_(f.params[1]) {
        if (!f.blocks.empty()) walk(f.blocks[0], true, {}, false);
    }
    [[nodiscard]] std::optional<Energy> energy() const {
        const auto some = [](const Points& p) { return p.param > 0 || !p.by_level.empty(); };
        if (bad_ || !over_.empty() || !removes_ || (!some(energy_.gather) && !some(energy_.make)) || (counts_ && !energy_.per_day)) return std::nullopt;
        return energy_;
    }
    [[nodiscard]] std::optional<Repute> repute() const {
        if (bad_ || !removes_ || reputes_ != 1 || (repute_.param <= 0 && repute_.by_level.empty() && repute_.flat <= 0) || (counts_ && !energy_.per_day && compared_)) return std::nullopt;
        return Repute{repute_, energy_.per_day};
    }
    [[nodiscard]] bool opens_random() const { return random_; }
    [[nodiscard]] std::optional<Opens> opens() const { return bad_ || !removes_ || !over_.empty() || finds_ != 1 ? std::nullopt : opens_; }
};
} // namespace

int Points::of(int level, const std::map<int, int>& ext) const {
    int n = 0;
    if (param > 0) { const auto it = ext.find(param); n = it == ext.end() ? 0 : it->second; }
    else if (flat > 0) n = flat;
    else if (level >= 1 && std::size_t(level) <= by_level.size()) n = by_level[std::size_t(level - 1)];
    return std::max(n, 0);
}
std::optional<Energy> energy(std::string_view source) {
    const auto top = parse(source);
    const auto* f = top ? function(*top, "OnUse") : nullptr;
    return f ? Reader(*top, *f).energy() : std::nullopt;
}
std::optional<Opens> opens(std::string_view source) {
    const auto top = parse(source);
    const auto* f = top ? function(*top, "OnSelection") : nullptr;
    return f ? Reader(*top, *f).opens() : std::nullopt;
}
std::optional<Repute> repute(std::string_view source) {
    const auto top = parse(source);
    const auto* f = top ? function(*top, "OnUse") : nullptr;
    return f ? Reader(*top, *f).repute() : std::nullopt;
}
bool opens_random(std::string_view source) {
    const auto top = parse(source);
    const auto* f = top ? function(*top, "OnSelection") : nullptr;
    return f && Reader(*top, *f).opens_random();
}
} // namespace ktmbot::gamedata::lua
