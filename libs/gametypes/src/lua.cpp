// Đọc tĩnh script Lua của server (contract B3). Chỉ nhận các mẫu ghi trong AGENTS.md; mẫu khác bỏ, không đoán.
#include "lua.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <deque>
#include <optional>
#include <set>
#include <string>

namespace ktmbot::gamedata::lua {
namespace {

using contracts::NpcServiceKind;

constexpr std::size_t npos = std::string_view::npos;
constexpr std::size_t max_tokens = 4'000'000;
constexpr std::size_t max_call_depth = 4;     // self:F gọi tiếp self:G...
constexpr std::size_t max_selections = 4;     // độ dài chuỗi lựa chọn hội thoại

enum class Kind { name, number, string, op };
struct Token { Kind kind = Kind::op; std::string_view text; };
using Expr = std::vector<Token>;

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
        Kind kind = Kind::op;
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
            while (i < s.size()) {
                const auto d = static_cast<unsigned char>(s[i]);
                const auto prev = static_cast<unsigned char>(s[i - 1]);
                const bool exponent = (d == '+' || d == '-') && (prev == 'e' || prev == 'E') && digit(static_cast<unsigned char>(s[begin])) &&
                                      s.substr(begin, 2) != "0x" && s.substr(begin, 2) != "0X";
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
        out.push_back({kind, s.substr(begin, i - begin)});
        if (out.size() > max_tokens) return false;
    }
    return true;
}

std::optional<int> integer(const Token& token) {
    if (token.kind != Kind::number) return std::nullopt;
    int value = 0;
    const auto [end, ec] = std::from_chars(token.text.data(), token.text.data() + token.text.size(), value);
    if (ec != std::errc{} || end != token.text.data() + token.text.size()) return std::nullopt;
    return value;
}

bool same(const Expr& a, const Expr& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Token& x, const Token& y) {
        return x.kind == y.kind && x.text == y.text;
    });
}

struct Function {
    std::string_view name;
    bool method = false;                   // khai báo bằng ':' (có self ngầm)
    std::vector<std::string_view> params;
    std::size_t begin = 0, end = 0;        // thân hàm: [begin, end), end là token 'end'
};

struct Guards { int min_level = 0; int free_slots = 0; };

struct Found {
    NpcServiceKind kind = NpcServiceKind::join_faction;
    bool certain = false;                  // luôn chạy khi tới nhánh (không nằm trong khối con)
    Expr arg;                              // join: phái; shop: mã cửa hàng (đã thay tham số bằng đối số)
    Guards guards;
};

class Script {
public:
    std::vector<Token> t;
    std::vector<int> depth;                // số khối đang mở trước token i
    std::vector<std::size_t> close;        // token mở khối -> token đóng
    std::map<std::size_t, std::vector<std::size_t>> arms;   // 'if' -> vị trí 'elseif'/'else'
    std::map<std::string_view, Function> functions;          // định nghĩa sau cùng thắng, như Lua
    std::set<std::string_view> owners;     // tên bảng chứa hàm (local X = Scripts[...])

    bool parse(std::string_view source) {
        if (!tokenize(source, t)) return false;
        depth.assign(t.size(), 0);
        close.assign(t.size(), npos);
        std::vector<std::size_t> stack;
        for (std::size_t i = 0; i < t.size(); ++i) {
            depth[i] = static_cast<int>(stack.size());
            if (t[i].kind != Kind::name) continue;
            const auto w = t[i].text;
            if (w == "function" || w == "if" || w == "do" || w == "repeat") {
                stack.push_back(i);
            } else if (w == "end" || w == "until") {
                if (stack.empty() || (t[stack.back()].text == "repeat") != (w == "until")) return false;
                close[stack.back()] = i;
                stack.pop_back();
            } else if (w == "elseif" || w == "else") {
                if (stack.empty() || t[stack.back()].text != "if") return false;
                arms[stack.back()].push_back(i);
            }
        }
        if (!stack.empty()) return false;
        for (std::size_t i = 0; i < t.size(); ++i)
            if (depth[i] == 0 && is(i, "function")) function_at(i);
        return true;
    }

    [[nodiscard]] bool is(std::size_t i, std::string_view text) const {
        return i < t.size() && t[i].kind != Kind::string && t[i].text == text;
    }
    [[nodiscard]] bool name(std::size_t i) const { return i < t.size() && t[i].kind == Kind::name; }
    [[nodiscard]] std::optional<int> number(std::size_t i) const { return i < t.size() ? integer(t[i]) : std::nullopt; }

    // Đối số của lời gọi có '(' tại open, tách theo ',' ở mức ngoài cùng. nullopt nếu không đóng.
    [[nodiscard]] std::optional<std::vector<Expr>> args(std::size_t open) const {
        if (!is(open, "(")) return std::nullopt;
        std::vector<Expr> out;
        Expr current;
        int nest = 0;
        for (std::size_t i = open + 1; i < t.size(); ++i) {
            const bool op = t[i].kind == Kind::op;
            if (op && (t[i].text == "(" || t[i].text == "[" || t[i].text == "{")) ++nest;
            if (op && (t[i].text == ")" || t[i].text == "]" || t[i].text == "}")) {
                if (nest == 0) {
                    if (!current.empty() || !out.empty()) out.push_back(std::move(current));
                    return out;
                }
                --nest;
            }
            if (op && nest == 0 && t[i].text == ",") { out.push_back(std::move(current)); current.clear(); continue; }
            current.push_back(t[i]);
        }
        return std::nullopt;
    }

private:
    void function_at(std::size_t i) {
        Function f;
        std::size_t j = i + 1;
        std::string_view owner;
        if (!name(j)) return;                              // hàm ẩn danh ở mức ngoài: bỏ
        f.name = t[j].text;
        for (++j; is(j, ".") || is(j, ":"); j += 2) {
            if (!name(j + 1)) return;
            owner = f.name;
            f.method = is(j, ":");
            f.name = t[j + 1].text;
            if (f.method) { j += 2; break; }
        }
        if (!is(j, "(")) return;
        for (++j; !is(j, ")"); ++j) {
            if (j >= t.size()) return;
            if (is(j, ",")) continue;
            if (!name(j) && !is(j, "...")) return;
            f.params.push_back(t[j].text);
        }
        f.begin = j + 1;
        f.end = close[i];
        if (f.end == npos) return;
        if (!owner.empty()) owners.insert(owner);
        functions[f.name] = std::move(f);
    }
};

using Bindings = std::map<std::string_view, Expr>;

Expr resolve(const Expr& expr, const Bindings& bind) {
    if (expr.size() == 1 && expr[0].kind == Kind::name)
        if (const auto it = bind.find(expr[0].text); it != bind.end()) return it->second;
    return expr;
}

class Analyzer {
    const Script& s_;
    std::string_view item_;                // tham số vật phẩm của OnSelection (chỉ khi mở bằng vật phẩm)

    // Player.RemoveItem(player, item:GetID()): đối số thứ hai là đúng vật phẩm đang dùng.
    [[nodiscard]] bool removes_used_item(std::size_t open, const Bindings& bind) const {
        if (item_.empty()) return false;
        const auto a = s_.args(open);
        if (!a || a->size() != 2) return false;
        const auto& e = (*a)[1];
        if (e.size() != 5 || e[0].kind != Kind::name || e[1].text != ":" || e[2].text != "GetID" || e[3].text != "(" || e[4].text != ")")
            return false;
        const auto owner = resolve({e[0]}, bind);
        return owner.size() == 1 && owner[0].kind == Kind::name && owner[0].text == item_;
    }

    // Gom lời gọi hành động trong [b, e). top là độ sâu khối của câu lệnh ngoài cùng trong đoạn này.
    void collect(std::size_t b, std::size_t e, int top, const Bindings& bind, bool certain, Guards g,
                 std::vector<const Function*>& stack, std::vector<Found>& out) const {
        for (std::size_t i = b; i < e; ++i) {
            const bool here = certain && s_.depth[i] == top;
            // player:GetLevel() < N
            if (s_.is(i, ":") && s_.is(i + 1, "GetLevel") && s_.is(i + 2, "(") && s_.is(i + 3, ")") && s_.is(i + 4, "<"))
                if (const auto n = s_.number(i + 5)) g.min_level = std::max(g.min_level, *n);
            const bool player_call = s_.is(i, "Player") && s_.is(i + 1, ".") && s_.name(i + 2) && s_.is(i + 3, "(");
            if (player_call && s_.is(i + 2, "HasFreeBagSpaces"))
                if (const auto a = s_.args(i + 3); a && a->size() >= 2) {
                    const auto n = resolve((*a)[1], bind);
                    if (n.size() == 1)
                        if (const auto v = integer(n[0])) g.free_slots = std::max(g.free_slots, *v);
                }
            if (player_call && s_.is(i + 2, "OpenShop")) {
                const auto a = s_.args(i + 3);
                out.push_back({NpcServiceKind::shop, here && a && a->size() == 3, a && a->size() == 3 ? resolve((*a)[2], bind) : Expr{}, g});
                continue;
            }
            if (player_call && s_.is(i + 2, "RepairAllItem")) {
                out.push_back({NpcServiceKind::repair, here, {}, g});
                continue;
            }
            if (player_call && s_.is(i + 2, "RemoveItem") && removes_used_item(i + 3, bind)) {
                out.push_back({NpcServiceKind::consume, here, {}, g});
                continue;
            }
            if (!s_.name(i) || !(s_.is(i + 1, ":") || s_.is(i + 1, ".")) || !s_.name(i + 2) || !s_.is(i + 3, "(")) continue;
            const bool internal = s_.is(i, "self") || s_.owners.contains(s_.t[i].text);
            // player:JoinFaction(phái): hành động vào phái.
            if (!internal && s_.is(i + 1, ":") && s_.is(i + 2, "JoinFaction")) {
                const auto a = s_.args(i + 3);
                out.push_back({NpcServiceKind::join_faction, here && a && a->size() == 1, a && a->size() == 1 ? resolve((*a)[0], bind) : Expr{}, g});
                continue;
            }
            if (!internal) continue;
            // self:F(...) hoặc <Tên>:F(...): đi vào thân F, thay tham số bằng đối số.
            const auto f = s_.functions.find(s_.t[i + 2].text);
            if (f == s_.functions.end() || f->second.method != s_.is(i + 1, ":")) continue;
            if (stack.size() >= max_call_depth || std::find(stack.begin(), stack.end(), &f->second) != stack.end()) continue;
            const auto a = s_.args(i + 3);
            if (!a) continue;
            Bindings inner;
            for (std::size_t k = 0; k < f->second.params.size() && k < a->size(); ++k)
                inner[f->second.params[k]] = resolve((*a)[k], bind);
            stack.push_back(&f->second);
            collect(f->second.begin, f->second.end, s_.depth[f->second.begin], inner, here, g, stack, out);
            stack.pop_back();
        }
    }

public:
    Analyzer(const Script& script, std::string_view item) : s_(script), item_(item) {}

    std::vector<Found> found(std::size_t b, std::size_t e, int top) const {
        std::vector<Found> out;
        std::vector<const Function*> stack;
        collect(b, e, top, {}, true, {}, stack, out);
        return out;
    }
};

struct Branch { std::size_t begin = 0, end = 0; int top = 0; };

// Bỏ cặp ngoặc bao ngoài điều kiện.
Expr unwrap(Expr cond) {
    while (cond.size() >= 2 && cond.front().text == "(" && cond.back().text == ")" && cond.front().kind == Kind::op) {
        int nest = 0;
        bool whole = true;
        for (std::size_t i = 0; i < cond.size(); ++i) {
            if (cond[i].kind != Kind::op) continue;
            if (cond[i].text == "(") ++nest;
            if (cond[i].text == ")" && --nest == 0 && i + 1 < cond.size()) { whole = false; break; }
        }
        if (!whole) break;
        cond = Expr(cond.begin() + 1, cond.end() - 1);
    }
    return cond;
}

} // namespace

std::vector<Action> analyze(std::string_view source, std::string_view opener) {
    Script s;
    if (!s.parse(source)) return {};
    const auto open = s.functions.find(opener);
    if (open == s.functions.end()) return {};
    std::vector<Action> out;
    const bool by_item = opener == "OnUse";
    // B4: Player.SetLastEquipMasterNPC(player, npc) ở mức ngoài cùng của :OnOpen (luôn chạy khi mở NPC).
    if (!by_item) {
        const auto& f = open->second;
        const int top = s.depth[f.begin];
        for (std::size_t i = f.begin; i + 3 < f.end; ++i)
            if (s.depth[i] == top && s.is(i, "Player") && s.is(i + 1, ".") && s.is(i + 2, "SetLastEquipMasterNPC") && s.is(i + 3, "(")) {
                Action a;
                a.kind = NpcServiceKind::enhance;
                out.push_back(std::move(a));
                break;
            }
    }
    const auto sel = s.functions.find("OnSelection");
    if (sel == s.functions.end() || sel->second.params.size() < 4) return out;
    const auto scene = sel->second.params[0];
    const auto selection = sel->second.params[3];
    const Token sel_token{Kind::name, selection};

    // Nhánh ngoài cùng của OnSelection: if selectionID == N then / if selectionID >= B [and ...] then.
    std::map<int, std::vector<Branch>> literal, ranged;
    const auto& fn = sel->second;
    const int body = s.depth[fn.begin];
    for (std::size_t i = fn.begin; i < fn.end; ++i) {
        if (s.depth[i] != body || !s.is(i, "if")) continue;
        std::vector<std::size_t> starts{i};
        const auto arm = s.arms.find(i);
        if (arm != s.arms.end()) starts.insert(starts.end(), arm->second.begin(), arm->second.end());
        for (std::size_t k = 0; k < starts.size(); ++k) {
            const auto start = starts[k];
            const auto stop = k + 1 < starts.size() ? starts[k + 1] : s.close[i];
            if (s.is(start, "else")) continue;
            std::size_t then = start + 1;
            while (then < stop && !(s.is(then, "then") && s.depth[then] == body + 1)) ++then;
            if (then >= stop) continue;
            const auto cond = unwrap(Expr(s.t.begin() + static_cast<std::ptrdiff_t>(start + 1), s.t.begin() + static_cast<std::ptrdiff_t>(then)));
            const Branch branch{then + 1, stop, body + 1};
            const auto is_sel = [&](std::size_t j) { return j < cond.size() && cond[j].kind == Kind::name && cond[j].text == selection; };
            if (cond.size() == 3 && is_sel(0) && cond[1].text == "==")
                if (const auto n = integer(cond[2])) literal[*n].push_back(branch);
            if (cond.size() == 3 && is_sel(2) && cond[1].text == "==")
                if (const auto n = integer(cond[0])) literal[*n].push_back(branch);
            if (cond.size() >= 3 && is_sel(0) && cond[1].text == ">=" && (cond.size() == 3 || cond[3].text == "and"))
                if (const auto n = integer(cond[2])) ranged[*n].push_back(branch);
        }
    }

    // Lựa chọn thêm bằng AddSelection trong [b, e): số cố định, hoặc B + biến (danh sách phái).
    const auto selections = [&](std::size_t b, std::size_t e, std::vector<int>& fixed, std::vector<int>& bases) {
        for (std::size_t i = b; i + 4 < e; ++i) {
            if (!(s.is(i, ".") || s.is(i, ":")) || !s.is(i + 1, "AddSelection") || !s.is(i + 2, "(")) continue;
            if (const auto n = s.number(i + 3); n && s.is(i + 4, ",")) fixed.push_back(*n);
            else if (n && s.is(i + 4, "+") && s.name(i + 5) && s.is(i + 6, ",")) bases.push_back(*n);
            else if (const auto m = s.number(i + 5); m && s.name(i + 3) && s.is(i + 4, "+") && s.is(i + 6, ",")) bases.push_back(*m);
        }
    };

    // local v = Global_NameMapItemPhaiID[scene:GetID()] trong nhánh, hoặc dùng thẳng biểu thức đó.
    const auto map_lookup = [&](const Expr& e, std::size_t at) {
        return e.size() >= at + 8 && e[at].text == "Global_NameMapItemPhaiID" && e[at + 1].text == "[" && e[at + 2].text == scene &&
               e[at + 3].text == ":" && e[at + 4].text == "GetID" && e[at + 5].text == "(" && e[at + 6].text == ")" && e[at + 7].text == "]";
    };
    const auto by_map = [&](const Expr& arg, const Branch& br) {
        if (arg.size() == 10 && map_lookup(arg, 0) && arg[8].text == "." && arg[9].text == "FactionID") return true;
        if (arg.size() != 3 || arg[0].kind != Kind::name || arg[1].text != "." || arg[2].text != "FactionID") return false;
        for (std::size_t i = br.begin; i + 10 < br.end; ++i) {
            if (!s.is(i, "local") || !s.is(i + 1, arg[0].text) || !s.is(i + 2, "=")) continue;
            const Expr rest(s.t.begin() + static_cast<std::ptrdiff_t>(i + 3), s.t.begin() + static_cast<std::ptrdiff_t>(i + 11));
            if (map_lookup(rest, 0)) return true;
        }
        return false;
    };

    const Analyzer analyzer(s, by_item ? sel->second.params[1] : std::string_view{});
    const auto take = [&](const Branch& br, const std::vector<int>& path, int base) {
        const auto found = analyzer.found(br.begin, br.end, br.top);
        // consume (B4): nhánh có Player.RemoveItem(player, item:GetID()) là nhánh thật sự dùng vật phẩm, kể cả khi lời
        // gọi nằm trong điều kiện (ví dụ PhaoHoa.lua chỉ xóa khi UseSkill thành công).
        if (base == 0 && std::any_of(found.begin(), found.end(), [](const Found& f) { return f.kind == NpcServiceKind::consume; })) {
            Action a;
            a.kind = NpcServiceKind::consume;
            a.selections = path;
            out.push_back(std::move(a));
        }
        for (const auto kind : {NpcServiceKind::join_faction, NpcServiceKind::shop, NpcServiceKind::repair}) {
            const Found* only = nullptr;
            int count = 0;
            for (const auto& f : found)
                if (f.kind == kind) { only = &f; ++count; }
            if (count != 1 || !only->certain) continue;          // nhiều lời gọi hoặc nằm trong điều kiện: không chắc
            Action a;
            a.kind = kind;
            a.selections = path;
            a.min_level = only->guards.min_level;
            a.free_slots = only->guards.free_slots;
            if (base > 0) {
                // Nhánh danh sách: chỉ nhận JoinFaction(selectionID - B).
                const auto& arg = only->arg;
                if (kind != NpcServiceKind::join_faction || arg.size() != 3 || !same({arg[0], arg[1]}, {sel_token, {Kind::op, "-"}}) ||
                    integer(arg[2]) != base)
                    continue;
                a.faction_from = Action::FactionFrom::chosen;
                a.faction_selection_base = base;
            } else if (kind == NpcServiceKind::join_faction) {
                if (only->arg.size() == 1 && integer(only->arg[0])) {
                    a.faction = *integer(only->arg[0]);
                } else if (by_map(only->arg, br)) {
                    a.faction_from = Action::FactionFrom::by_map;
                } else {
                    continue;
                }
            } else if (kind == NpcServiceKind::shop) {
                if (only->arg.size() != 1 || !integer(only->arg[0])) continue;
                a.shop = *integer(only->arg[0]);
            }
            out.push_back(std::move(a));
        }
    };

    // Đi từ lựa chọn mở đầu (OnOpen/OnUse) theo các lựa chọn nhánh thêm vào, đường ngắn nhất trước.
    std::vector<int> first, first_bases;
    selections(open->second.begin, open->second.end, first, first_bases);
    std::deque<std::vector<int>> queue;
    std::set<int> seen, seen_bases;
    for (const int n : first)
        if (seen.insert(n).second) queue.push_back({n});
    while (!queue.empty()) {
        const auto path = std::move(queue.front());
        queue.pop_front();
        const auto it = literal.find(path.back());
        if (it == literal.end()) continue;
        for (const auto& br : it->second) {
            take(br, path, 0);
            std::vector<int> next, bases;
            selections(br.begin, br.end, next, bases);
            for (const int b : bases) {
                const auto r = ranged.find(b);
                if (r == ranged.end() || !seen_bases.insert(b).second) continue;
                for (const auto& rb : r->second) take(rb, path, b);
            }
            if (path.size() >= max_selections) continue;
            for (const int n : next)
                if (seen.insert(n).second) {
                    auto longer = path;
                    longer.push_back(n);
                    queue.push_back(std::move(longer));
                }
        }
    }
    return out;
}

std::map<int, int> faction_by_map(std::string_view source) {
    std::vector<Token> t;
    if (!tokenize(source, t)) return {};
    const auto is = [&](std::size_t i, std::string_view text) { return i < t.size() && t[i].kind != Kind::string && t[i].text == text; };
    std::size_t at = npos;
    for (std::size_t i = 0; i + 2 < t.size(); ++i) {
        if (!is(i, "Global_NameMapItemPhaiID") || !is(i + 1, "=")) continue;
        if (at != npos || !is(i + 2, "{")) return {};           // gán nhiều lần hoặc không phải hằng bảng: không chắc
        at = i + 3;
    }
    if (at == npos) return {};
    std::map<int, int> out;
    for (std::size_t i = at; i < t.size();) {
        if (is(i, "}")) return out;
        // [map] = { ..., FactionID = N, ... }
        if (!is(i, "[") || !is(i + 2, "]") || !is(i + 3, "=") || !is(i + 4, "{")) return {};
        const auto map = integer(t[i + 1]);
        if (!map) return {};
        std::optional<int> faction;
        int nest = 0;
        std::size_t j = i + 5;
        for (; j < t.size(); ++j) {
            if (is(j, "{")) ++nest;
            if (is(j, "}") && nest-- == 0) break;
            if (nest == 0 && is(j, "FactionID") && is(j + 1, "=") && j + 2 < t.size()) {
                if (faction) return {};
                faction = integer(t[j + 2]);
                if (!faction) return {};
            }
        }
        if (j >= t.size() || !faction) return {};
        out[*map] = *faction;
        i = j + 1;
        if (is(i, ",") || is(i, ";")) ++i;
    }
    return {};
}

} // namespace ktmbot::gamedata::lua
