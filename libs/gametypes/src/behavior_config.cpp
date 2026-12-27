// Cài đặt contract config hành vi (contract/behavior_config.hpp, config/README.md). Không chứa khóa hay giá trị mặc
// định nào: mọi khóa đến từ schema, mọi giá trị đến từ behavior.default.json và các file ghi đè.
#include "contract/behavior_config.hpp"
#include "json.hpp"
#include <openssl/evp.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace ktmbot::contracts {
namespace {
namespace json = gametypes::json;
using json::Kind;

constexpr std::size_t kMaxFileBytes = 1 << 20;   // giới hạn bộ đọc: file config lớn hơn 1 MiB là lỗi

std::string sha256_hex(std::string_view data) {
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    if (EVP_Digest(data.data(), data.size(), out, &size, EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("không băm được SHA-256");
    static constexpr char hex[] = "0123456789abcdef";
    std::string text;
    text.reserve(size * 2);
    for (unsigned int i = 0; i < size; ++i) { text.push_back(hex[out[i] >> 4]); text.push_back(hex[out[i] & 15]); }
    return text;
}

std::string join(const std::vector<std::string>& items, std::string_view sep) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) { if (i) out += sep; out += items[i]; }
    return out;
}

// ----- Schema -----

const std::set<std::string, std::less<>> kRootFields{"$schema", "$id", "title", "description", "x-version", "type",
                                                     "additionalProperties", "x-groups", "x-checks", "properties"};
const std::set<std::string, std::less<>> kKeyFields{"type", "description", "x-label", "x-group", "x-kind", "x-unit",
                                                    "minimum", "maximum", "enum", "x-enum-labels", "items",
                                                    "uniqueItems", "minItems", "maxItems", "x-ordered", "x-suggest"};
const std::set<std::string, std::less<>> kItemFields{"type", "enum", "pattern"};
const std::set<std::string, std::less<>> kCheckFields{"left", "op", "right", "factor", "value", "when", "message"};

bool has_default_keyword(const json::Value& v) {
    if (v.kind == Kind::object)
        for (const auto& [k, child] : v.members)
            if (k == "default" || has_default_keyword(child)) return true;
    if (v.kind == Kind::array)
        for (const auto& child : v.items) if (has_default_keyword(child)) return true;
    return false;
}

const std::string* text_field(const json::Value& obj, std::string_view key) {
    const auto* v = obj.get(key);
    return v && v->kind == Kind::string && !v->text.empty() ? &v->text : nullptr;
}

bool safe_key_name(const std::string& key) {
    if (key.empty() || key.size() > 64 || key[0] < 'a' || key[0] > 'z') return false;
    return std::all_of(key.begin(), key.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

bool parse_key(const std::string& name, const json::Value& spec, const std::set<std::string>& groups, BehaviorKey& key,
               std::string& error) {
    auto bad = [&](const std::string& why) { error = "khóa " + name + ": " + why; return false; };
    if (!safe_key_name(name)) return bad("tên khóa chỉ gồm chữ thường, số, gạch dưới, bắt đầu bằng chữ");
    if (spec.kind != Kind::object) return bad("phải là object");
    for (const auto& [field, v] : spec.members)
        if (!kKeyFields.contains(field)) return bad("trường không hỗ trợ " + field);
    key.key = name;
    for (const char* field : {"type", "description", "x-label", "x-group", "x-kind"})
        if (!text_field(spec, field)) return bad(std::string("thiếu ") + field);
    key.description = *text_field(spec, "description");
    key.label = *text_field(spec, "x-label");
    key.group = *text_field(spec, "x-group");
    if (!groups.contains(key.group)) return bad("nhóm " + key.group + " không có trong x-groups");
    const auto& kind = *text_field(spec, "x-kind");
    if (kind == "behavior") key.kind = BehaviorKind::behavior;
    else if (kind == "technical") key.kind = BehaviorKind::technical;
    else return bad("x-kind phải là behavior hoặc technical");
    if (const auto* unit = spec.get("x-unit")) {
        if (unit->kind != Kind::string) return bad("x-unit phải là chuỗi");
        key.unit = unit->text;
    }
    if (const auto* ordered = spec.get("x-ordered")) {
        if (ordered->kind != Kind::boolean) return bad("x-ordered phải là true/false");
        key.ordered = ordered->boolean;
    }
    if (const auto* suggest = spec.get("x-suggest"); suggest && suggest->kind != Kind::string)
        return bad("x-suggest phải là chuỗi");

    auto read_enum = [&](const json::Value* list) {
        if (!list || list->kind != Kind::array || list->items.empty()) return bad("enum phải là mảng chuỗi khác rỗng");
        std::set<std::string> seen;
        for (const auto& item : list->items) {
            if (item.kind != Kind::string || item.text.empty() || !seen.insert(item.text).second)
                return bad("enum phải là mảng chuỗi khác rỗng, không trùng");
            key.options.push_back({item.text, item.text});
        }
        if (const auto* labels = spec.get("x-enum-labels")) {
            if (labels->kind != Kind::object || labels->members.size() != key.options.size())
                return bad("x-enum-labels phải có đúng các giá trị của enum");
            for (auto& option : key.options) {
                const auto* label = text_field(*labels, option.value);
                if (!label) return bad("x-enum-labels phải có đúng các giá trị của enum");
                option.label = *label;
            }
        }
        return true;
    };

    const auto& type = *text_field(spec, "type");
    if (type == "boolean") {
        key.type = BehaviorType::boolean;
    } else if (type == "integer" || type == "number") {
        key.type = type == "integer" ? BehaviorType::integer : BehaviorType::number;
        const auto* lo = spec.get("minimum");
        const auto* hi = spec.get("maximum");
        if (!lo || !hi || lo->kind != Kind::number || hi->kind != Kind::number || lo->number > hi->number)
            return bad("cần minimum <= maximum");
        if (key.type == BehaviorType::integer && (std::floor(lo->number) != lo->number || std::floor(hi->number) != hi->number))
            return bad("integer cần minimum, maximum nguyên");
        key.minimum = lo->number;
        key.maximum = hi->number;
    } else if (type == "string") {
        key.type = BehaviorType::choice;
        if (!read_enum(spec.get("enum"))) return false;
    } else if (type == "array") {
        key.type = BehaviorType::list;
        const auto* items = spec.get("items");
        if (!items || items->kind != Kind::object) return bad("list cần items");
        for (const auto& [field, v] : items->members)
            if (!kItemFields.contains(field)) return bad("items chỉ hỗ trợ type, enum, pattern");
        const auto* item_type = text_field(*items, "type");
        if (!item_type || *item_type != "string") return bad("items phải có type string");
        const auto* pattern = items->get("pattern");
        if (items->get("enum")) {
            if (pattern) return bad("items có enum thì không có pattern");
            if (!read_enum(items->get("enum"))) return false;
        } else if (pattern && pattern->kind == Kind::string && !pattern->text.empty()) {
            try { (void)std::regex(pattern->text, std::regex::ECMAScript); }
            catch (const std::regex_error&) { return bad("pattern không phải biểu thức chính quy hợp lệ"); }
            key.pattern = pattern->text;
        } else {
            return bad("list cần items có enum hoặc pattern");
        }
        const auto* unique = spec.get("uniqueItems");
        const auto* min_items = spec.get("minItems");
        const auto* max_items = spec.get("maxItems");
        if (!unique || unique->kind != Kind::boolean || !unique->boolean || !min_items || !max_items ||
            min_items->kind != Kind::number || !min_items->integral || min_items->integer < 0 ||
            max_items->kind != Kind::number || !max_items->integral || min_items->integer > max_items->integer)
            return bad("list cần uniqueItems true và minItems <= maxItems");
        key.min_items = std::size_t(min_items->integer);
        key.max_items = std::size_t(max_items->integer);
    } else {
        return bad("kiểu " + type + " không hỗ trợ");
    }
    if (key.type != BehaviorType::choice && key.type != BehaviorType::list && spec.get("x-enum-labels"))
        return bad("x-enum-labels chỉ dùng cho enum");
    return true;
}

bool numeric(const BehaviorSchema& s, const std::string& name) {
    const auto* k = s.find(name);
    return k && (k->type == BehaviorType::integer || k->type == BehaviorType::number);
}

bool parse_check(const json::Value& v, BehaviorSchema& s, std::string& error) {
    auto bad = [&](const std::string& why) { error = "x-checks: " + why; return false; };
    if (v.kind != Kind::object) return bad("mỗi ràng buộc phải là object");
    for (const auto& [field, x] : v.members)
        if (!kCheckFields.contains(field)) return bad("chỉ hỗ trợ left, op, right, factor, value, when, message");
    BehaviorCheck check;
    const auto* left = v.get("left");
    if (left && left->kind == Kind::string) check.left.push_back(left->text);
    else if (left && left->kind == Kind::array && !left->items.empty())
        for (const auto& item : left->items) {
            if (item.kind != Kind::string) return bad("left phải là tên khóa hoặc mảng tên khóa");
            check.left.push_back(item.text);
        }
    else return bad("left phải là tên khóa hoặc mảng tên khóa");
    for (const auto& name : check.left) if (!numeric(s, name)) return bad(name + " không phải khóa số");
    const auto* op = text_field(v, "op");
    if (!op || (*op != ">" && *op != ">=" && *op != "<" && *op != "<=")) return bad("op phải là >, >=, < hoặc <=");
    check.op = *op;
    const auto* right = v.get("right");
    const auto* value = v.get("value");
    if (bool(right) == bool(value)) return bad("cần đúng một trong right, value");
    if (right) {
        if (right->kind != Kind::string || !numeric(s, right->text)) return bad("right phải là tên một khóa số");
        check.right = right->text;
    } else {
        if (value->kind != Kind::number) return bad("value phải là số");
        check.value = value->number;
    }
    if (const auto* factor = v.get("factor")) {
        if (factor->kind != Kind::number) return bad("factor phải là số");
        check.factor = factor->number;
    }
    if (const auto* when = v.get("when")) {
        const auto* key = when->kind == Kind::object ? text_field(*when, "key") : nullptr;
        const auto* equals = when->kind == Kind::object ? when->get("equals") : nullptr;
        const auto* target = key ? s.find(*key) : nullptr;
        if (!target || target->type != BehaviorType::choice || !equals || equals->kind != Kind::string ||
            std::none_of(target->options.begin(), target->options.end(),
                         [&](const BehaviorOption& o) { return o.value == equals->text; }))
            return bad("when phải nhắc khóa choice và một giá trị trong enum của nó");
        check.when_key = *key;
        check.when_equals = equals->text;
    }
    const auto* message = text_field(v, "message");
    if (!message) return bad("thiếu message");
    check.message = *message;
    s.checks.push_back(std::move(check));
    return true;
}

// ----- Giá trị -----

// Lý do tiếng Việt khi giá trị sai kiểu hay ngoài khoảng (cùng luật với tests/behavior_schema_test.py), rỗng nếu đúng.
std::string value_problem(const BehaviorKey& key, const json::Value& v) {
    switch (key.type) {
    case BehaviorType::boolean:
        return v.kind == Kind::boolean ? "" : "chỉ nhận true hoặc false";
    case BehaviorType::integer:
    case BehaviorType::number: {
        const bool integer = key.type == BehaviorType::integer;
        if (v.kind != Kind::number || (integer && !v.integral)) return integer ? "phải là số nguyên" : "phải là số";
        if (v.number < key.minimum || v.number > key.maximum)
            return "phải từ " + json::number_text(key.minimum) + " đến " + json::number_text(key.maximum);
        return "";
    }
    case BehaviorType::choice: {
        if (v.kind == Kind::string)
            for (const auto& o : key.options) if (o.value == v.text) return "";
        std::vector<std::string> values;
        for (const auto& o : key.options) values.push_back(o.value);
        return "chỉ nhận " + join(values, ", ");
    }
    case BehaviorType::list: {
        if (v.kind != Kind::array) return "phải là danh sách chuỗi";
        for (const auto& item : v.items) if (item.kind != Kind::string) return "phải là danh sách chuỗi";
        std::vector<std::string> wrong;
        std::optional<std::regex> pattern;
        if (key.options.empty()) pattern.emplace(key.pattern, std::regex::ECMAScript);
        for (const auto& item : v.items) {
            const bool ok = pattern ? std::regex_match(item.text, *pattern)
                                    : std::any_of(key.options.begin(), key.options.end(),
                                                  [&](const BehaviorOption& o) { return o.value == item.text; });
            if (!ok) wrong.push_back(item.text);
        }
        if (!wrong.empty()) return "giá trị không hợp lệ: " + join(wrong, ", ");
        std::set<std::string> seen;
        for (const auto& item : v.items) if (!seen.insert(item.text).second) return "không được trùng";
        if (v.items.size() < key.min_items || v.items.size() > key.max_items)
            return "số phần tử phải từ " + std::to_string(key.min_items) + " đến " + std::to_string(key.max_items);
        return "";
    }
    }
    return "kiểu không hỗ trợ";
}

// Kiểm một lớp đã đọc; out nhận object (nullptr nếu JSON hỏng hay không phải object).
std::vector<BehaviorProblem> check_layer(const BehaviorSchema& schema, const BehaviorLayer& layer, bool complete,
                                         json::Value& out, bool& usable) {
    std::vector<BehaviorProblem> problems;
    usable = false;
    std::string error;
    if (!json::parse(layer.json, out, error)) {
        problems.push_back({layer.origin, "", (layer.path.empty() ? "" : layer.path + ": ") + error});
        return problems;
    }
    if (out.kind != Kind::object) {
        problems.push_back({layer.origin, "", (layer.path.empty() ? "" : layer.path + ": ") + "file phải là JSON object"});
        return problems;
    }
    usable = true;
    for (const auto& [name, v] : out.members) {
        const auto* key = schema.find(name);
        if (!key) { problems.push_back({layer.origin, name, "khóa " + name + " không có trong schema"}); continue; }
        if (auto why = value_problem(*key, v); !why.empty()) problems.push_back({layer.origin, name, name + " " + why});
    }
    if (complete)
        for (const auto& key : schema.keys)
            if (!out.get(key.key)) problems.push_back({layer.origin, key.key, "thiếu khóa " + key.key});
    return problems;
}

// ----- Bản hiệu lực -----

struct Slot {
    BehaviorType type = BehaviorType::boolean;
    bool flag = false;
    std::int64_t integer = 0;
    double number = 0;
    std::string choice;
    std::vector<std::string> list;
    std::string origin;
    json::Value raw;
};

class Config final : public BehaviorConfig {
public:
    Config(std::shared_ptr<const BehaviorSchema> schema, std::vector<Slot> slots)
        : schema_(std::move(schema)), slots_(std::move(slots)) {
        std::string canonical = "{";
        std::string detailed = "{";
        for (std::size_t i = 0; i < slots_.size(); ++i) {
            const auto& name = schema_->keys[i].key;
            index_.emplace(name, i);
            std::string value;
            json::write(slots_[i].raw, value);
            if (i) { canonical.push_back(','); detailed.push_back(','); }
            canonical += json::quote(name) + ":" + value;
            detailed += json::quote(name) + ":{\"value\":" + value + ",\"origin\":" + json::quote(slots_[i].origin) + "}";
        }
        canonical.push_back('}');
        detailed.push_back('}');
        sha_ = sha256_hex(canonical);
        json_ = std::move(detailed);
    }
    bool flag(std::string_view key) const override { return slot(key, BehaviorType::boolean).flag; }
    std::int64_t integer(std::string_view key) const override { return slot(key, BehaviorType::integer).integer; }
    double number(std::string_view key) const override {
        const auto& s = at(key);
        if (s.type == BehaviorType::number) return s.number;
        if (s.type == BehaviorType::integer) return double(s.integer);
        throw std::logic_error("khóa hành vi " + std::string(key) + " không phải số");
    }
    const std::string& choice(std::string_view key) const override { return slot(key, BehaviorType::choice).choice; }
    const std::vector<std::string>& list(std::string_view key) const override { return slot(key, BehaviorType::list).list; }
    const std::string& origin(std::string_view key) const override { return at(key).origin; }
    const std::string& sha() const override { return sha_; }
    std::string json() const override { return json_; }
    const BehaviorSchema& schema() const override { return *schema_; }

private:
    const Slot& at(std::string_view key) const {
        auto it = index_.find(key);
        if (it == index_.end()) throw std::logic_error("khóa hành vi " + std::string(key) + " không có trong schema");
        return slots_[it->second];
    }
    const Slot& slot(std::string_view key, BehaviorType type) const {
        const auto& s = at(key);
        if (s.type != type) throw std::logic_error("khóa hành vi " + std::string(key) + " đọc sai kiểu");
        return s;
    }
    std::shared_ptr<const BehaviorSchema> schema_;
    std::vector<Slot> slots_;
    std::map<std::string, std::size_t, std::less<>> index_;
    std::string sha_, json_;
};

Slot to_slot(const BehaviorKey& key, const json::Value& v, const std::string& origin) {
    Slot s;
    s.type = key.type;
    s.origin = origin;
    s.raw = v;
    switch (key.type) {
    case BehaviorType::boolean: s.flag = v.boolean; break;
    case BehaviorType::integer: s.integer = v.integer; break;
    case BehaviorType::number:
        s.number = v.number;
        s.raw.integral = false;   // chuẩn hóa: 200 và 200.0 cùng một giá trị, cùng sha
        break;
    case BehaviorType::choice: s.choice = v.text; break;
    case BehaviorType::list: for (const auto& item : v.items) s.list.push_back(item.text); break;
    }
    return s;
}

bool compare(double left, const std::string& op, double right) {
    if (op == ">") return left > right;
    if (op == ">=") return left >= right;
    if (op == "<") return left < right;
    return left <= right;
}

// Ghi lớp ghi đè theo thứ tự schema, thụt 2 dấu cách, xuống dòng cuối. Lớp rỗng là "{}\n".
std::string normalize(const BehaviorSchema& schema, const json::Value& layer) {
    std::string out = "{";
    bool first = true;
    for (const auto& key : schema.keys) {
        const auto* v = layer.get(key.key);
        if (!v) continue;
        out += first ? "\n" : ",\n";
        first = false;
        out += "  " + json::quote(key.key) + ": ";
        if (v->kind == Kind::array) {
            out.push_back('[');
            for (std::size_t i = 0; i < v->items.size(); ++i) {
                if (i) out += ", ";
                json::write(v->items[i], out);
            }
            out.push_back(']');
        } else {
            json::write(*v, out);
        }
    }
    out += first ? "}\n" : "\n}\n";
    return out;
}

// ----- Thư mục -----

bool safe_name(const std::string& name) {
    if (name.empty() || name.size() > 64 || name[0] == '.') return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    });
}

const char* scope_dir(BehaviorScope scope) {
    switch (scope) {
    case BehaviorScope::world: return "worlds";
    case BehaviorScope::group: return "groups";
    case BehaviorScope::bot: return "bots";
    }
    return "bots";
}
const char* scope_origin(BehaviorScope scope) {
    switch (scope) {
    case BehaviorScope::world: return "world:";
    case BehaviorScope::group: return "group:";
    case BehaviorScope::bot: return "bot:";
    }
    return "bot:";
}

// Đọc file: nullopt khi không có; error khác rỗng khi có mà không đọc được.
std::optional<std::string> read_file(const std::string& path, std::string& error) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        if (errno == ENOENT || errno == ENOTDIR) return std::nullopt;
        error = path + ": không đọc được (" + std::strerror(errno) + ")";
        return std::string{};
    }
    if (!S_ISREG(st.st_mode)) { error = path + ": không phải file thường"; return std::string{}; }
    if (std::size_t(st.st_size) > kMaxFileBytes) { error = path + ": file lớn hơn 1 MiB"; return std::string{}; }
    std::ifstream in(path, std::ios::binary);
    if (!in) { error = path + ": không đọc được"; return std::string{}; }
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

bool write_atomic(const std::string& dir, const std::string& path, const std::string& content, std::string& error) {
    static std::atomic<unsigned> counter{0};
    if (::mkdir(dir.c_str(), 0755) != 0 && errno != EEXIST) {
        error = "không tạo được thư mục " + dir + " (" + std::strerror(errno) + ")";
        return false;
    }
    const auto tmp = path + ".tmp-" + std::to_string(::getpid()) + "-" + std::to_string(counter++);
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) { error = "không ghi được " + tmp + " (" + std::strerror(errno) + ")"; return false; }
    std::size_t done = 0;
    bool ok = true;
    while (done < content.size()) {
        const auto n = ::write(fd, content.data() + done, content.size() - done);
        if (n < 0) { if (errno == EINTR) continue; ok = false; break; }
        done += std::size_t(n);
    }
    ok = ok && ::fsync(fd) == 0;
    ok = ::close(fd) == 0 && ok;
    if (!ok || ::rename(tmp.c_str(), path.c_str()) != 0) {
        error = "không ghi được " + path + " (" + std::strerror(errno) + ")";
        ::unlink(tmp.c_str());
        return false;
    }
    if (const int d = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); d >= 0) { (void)::fsync(d); ::close(d); }
    return true;
}

class Files final : public BehaviorFiles {
public:
    Files(std::string dir, BehaviorSchema schema, BehaviorLayer defaults)
        : dir_(std::move(dir)), schema_(std::move(schema)), default_(std::move(defaults)) {}

    const BehaviorSchema& schema() const override { return schema_; }
    std::string defaults() const override { return default_.json; }

    BehaviorResult load(const BotRecord& bot) const override {
        std::vector<BehaviorLayer> layers{default_};
        std::vector<BehaviorProblem> problems;
        for (const auto& [scope, subject] : subjects(bot)) {
            const std::string origin = scope_origin(scope) + subject;
            if (!safe_name(subject)) {
                problems.push_back({origin, "", "tên " + subject + " không dùng làm tên file được ([A-Za-z0-9_.-], 1–64)"});
                continue;
            }
            const auto file = path(scope, subject);
            std::string error;
            auto text = read_file(file, error);
            if (!error.empty()) { problems.push_back({origin, "", error}); continue; }
            if (text) layers.push_back({origin, file, std::move(*text)});
        }
        auto result = merge_behavior(schema_, layers);
        if (!problems.empty()) {
            result.config = nullptr;
            result.problems.insert(result.problems.begin(), problems.begin(), problems.end());
        }
        return result;
    }

    std::string stamp(const BotRecord& bot) const override {
        std::string out;
        for (const auto& [scope, subject] : subjects(bot)) {
            if (!safe_name(subject)) { out += "unsafe:" + subject + ";"; continue; }
            const auto file = path(scope, subject);
            struct stat st{};
            out += file;
            if (::stat(file.c_str(), &st) == 0)
                out += ":" + std::to_string(std::int64_t(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec) + ":" +
                       std::to_string(st.st_size) + ":" + std::to_string(st.st_ino);
            else
                out += ":-";
            out.push_back(';');
        }
        return out;
    }

    std::string read(BehaviorScope scope, const std::string& subject) const override {
        if (!safe_name(subject)) return "{}\n";
        std::string error;
        auto text = read_file(path(scope, subject), error);
        return text && error.empty() ? *text : "{}\n";
    }

    std::vector<std::string> overrides(BehaviorScope scope) const override {
        std::vector<std::string> out;
        const auto dir = dir_ + "/" + scope_dir(scope);
        DIR* d = ::opendir(dir.c_str());
        if (!d) return out;   // chưa ai ghi đè ở scope này
        while (const auto* e = ::readdir(d)) {
            const std::string name = e->d_name;
            if (!name.ends_with(".json")) continue;
            const auto subject = name.substr(0, name.size() - 5);
            if (safe_name(subject)) out.push_back(subject);
        }
        ::closedir(d);
        std::sort(out.begin(), out.end());
        return out;
    }

    BehaviorWrite write(BehaviorScope scope, const std::string& subject, std::string_view patch,
                        const std::string& base_sha, const BotRecord* bot, bool dry_run) override {
        BehaviorWrite out;
        const std::string origin = scope_origin(scope) + subject;
        if (!safe_name(subject)) {
            out.problems.push_back({origin, "", "tên " + subject + " không dùng làm tên file được ([A-Za-z0-9_.-], 1–64)"});
            return out;
        }
        const auto file = path(scope, subject);
        std::string error;
        const auto current = read_file(file, error);
        if (!error.empty()) { out.problems.push_back({origin, "", error}); return out; }
        out.before_sha = current ? sha256_hex(*current) : "";
        if (!base_sha.empty() && base_sha != out.before_sha && !(!current && base_sha == sha256_hex("{}\n"))) {
            out.conflict = true;
            out.problems.push_back({origin, "", "file đã đổi từ lúc tải, tải lại rồi sửa"});
            return out;
        }
        std::vector<BehaviorProblem> problems;
        auto next = patch_behavior_layer(schema_, current ? *current : "{}", patch, problems);
        if (!next) {
            for (auto& p : problems) p.origin = origin;
            out.problems = std::move(problems);
            return out;
        }
        // Kiểm bản hợp nhất với lớp mới: bot thì với đúng các lớp của bot, world/group thì default + lớp mới.
        std::vector<BehaviorLayer> layers{default_};
        if (scope == BehaviorScope::bot && bot) {
            for (const auto& [s, name] : subjects(*bot)) {
                if (s == BehaviorScope::bot) continue;
                const std::string o = scope_origin(s) + name;
                if (!safe_name(name)) {
                    out.problems.push_back({o, "", "tên " + name + " không dùng làm tên file được ([A-Za-z0-9_.-], 1–64)"});
                    continue;
                }
                std::string e;
                auto text = read_file(path(s, name), e);
                if (!e.empty()) out.problems.push_back({o, "", e});
                else if (text) layers.push_back({o, path(s, name), std::move(*text)});
            }
        }
        layers.push_back({origin, file, *next});
        auto merged = merge_behavior(schema_, layers);
        out.problems.insert(out.problems.end(), merged.problems.begin(), merged.problems.end());
        if (!out.problems.empty()) return out;
        const bool empty = *next == "{}\n";
        out.json = *next;
        out.after_sha = empty ? "" : sha256_hex(*next);
        if (!dry_run) {
            if (empty) {
                if (current && ::unlink(file.c_str()) != 0 && errno != ENOENT) {
                    out.problems.push_back({origin, "", "không xóa được " + file + " (" + std::strerror(errno) + ")"});
                    return out;
                }
            } else {
                if (::mkdir(dir_.c_str(), 0755) != 0 && errno != EEXIST) {
                    out.problems.push_back({origin, "", "không tạo được thư mục " + dir_});
                    return out;
                }
                std::string e;
                if (!write_atomic(dir_ + "/" + scope_dir(scope), file, *next, e)) {
                    out.problems.push_back({origin, "", e});
                    return out;
                }
            }
        }
        out.ok = true;
        return out;
    }

private:
    // Các lớp ghi đè của bot theo thứ tự hợp nhất; world/group rỗng thì không có lớp đó.
    static std::vector<std::pair<BehaviorScope, std::string>> subjects(const BotRecord& bot) {
        std::vector<std::pair<BehaviorScope, std::string>> out;
        if (!bot.world.empty()) out.emplace_back(BehaviorScope::world, bot.world);
        if (!bot.group.empty()) out.emplace_back(BehaviorScope::group, bot.group);
        out.emplace_back(BehaviorScope::bot, bot.id);
        return out;
    }
    std::string path(BehaviorScope scope, const std::string& subject) const {
        return dir_ + "/" + scope_dir(scope) + "/" + subject + ".json";
    }

    std::string dir_;
    BehaviorSchema schema_;
    BehaviorLayer default_;
};

} // namespace

const BehaviorKey* BehaviorSchema::find(std::string_view key) const {
    for (const auto& k : keys) if (k.key == key) return &k;
    return nullptr;
}

bool parse_behavior_schema(std::string_view text, BehaviorSchema& out, std::string& error) {
    out = BehaviorSchema{};
    error.clear();
    json::Value root;
    if (!json::parse(text, root, error)) return false;
    auto bad = [&](const std::string& why) { error = why; out = BehaviorSchema{}; return false; };
    if (root.kind != Kind::object) return bad("schema phải là JSON object");
    for (const auto& [field, v] : root.members)
        if (!kRootFields.contains(field)) return bad("từ khóa gốc không hỗ trợ: " + field);
    if (has_default_keyword(root))
        return bad("schema không được có từ khóa default: giá trị mặc định chỉ nằm trong behavior.default.json");
    const auto* version = root.get("x-version");
    if (!version || version->kind != Kind::number || !version->integral || version->integer != kBehaviorSchemaVersion)
        return bad("x-version phải là " + std::to_string(kBehaviorSchemaVersion));
    out.version = int(version->integer);
    const auto* type = text_field(root, "type");
    const auto* extra = root.get("additionalProperties");
    if (!type || *type != "object" || !extra || extra->kind != Kind::boolean || extra->boolean)
        return bad("schema phải là object với additionalProperties false");

    const auto* groups = root.get("x-groups");
    if (!groups || groups->kind != Kind::array || groups->items.empty()) return bad("thiếu x-groups");
    std::set<std::string> group_ids;
    for (const auto& g : groups->items) {
        const auto* id = g.kind == Kind::object ? text_field(g, "id") : nullptr;
        const auto* label = g.kind == Kind::object ? text_field(g, "label") : nullptr;
        if (!id || !label || g.members.size() != 2 || !group_ids.insert(*id).second)
            return bad("x-groups trùng id hoặc thiếu id, label");
        out.groups.push_back({*id, *label});
    }

    const auto* props = root.get("properties");
    if (!props || props->kind != Kind::object || props->members.empty()) return bad("schema không có khóa nào");
    for (const auto& [name, spec] : props->members) {
        BehaviorKey key;
        if (!parse_key(name, spec, group_ids, key, error)) { out = BehaviorSchema{}; return false; }
        out.keys.push_back(std::move(key));
    }
    if (const auto* checks = root.get("x-checks")) {
        if (checks->kind != Kind::array) return bad("x-checks phải là mảng");
        for (const auto& c : checks->items)
            if (!parse_check(c, out, error)) { out = BehaviorSchema{}; return false; }
    }
    out.sha = sha256_hex(text);
    out.text = std::string(text);
    return true;
}

std::vector<BehaviorProblem> check_behavior_layer(const BehaviorSchema& schema, const BehaviorLayer& layer,
                                                  bool complete) {
    json::Value parsed;
    bool usable = false;
    return check_layer(schema, layer, complete, parsed, usable);
}

BehaviorResult merge_behavior(const BehaviorSchema& schema, std::span<const BehaviorLayer> layers) {
    BehaviorResult result;
    if (layers.empty()) {
        result.problems.push_back({"default", "", "thiếu lớp default"});
        return result;
    }
    std::vector<json::Value> parsed(layers.size());
    for (std::size_t i = 0; i < layers.size(); ++i) {
        bool usable = false;
        auto problems = check_layer(schema, layers[i], i == 0, parsed[i], usable);
        result.problems.insert(result.problems.end(), problems.begin(), problems.end());
    }
    if (!result.problems.empty()) return result;

    std::vector<Slot> slots;
    std::vector<std::size_t> source(schema.keys.size(), 0);   // lớp đặt giá trị đang dùng
    slots.reserve(schema.keys.size());
    for (std::size_t k = 0; k < schema.keys.size(); ++k) {
        const auto& key = schema.keys[k];
        std::size_t from = 0;
        for (std::size_t i = layers.size(); i-- > 0;)
            if (parsed[i].get(key.key)) { from = i; break; }
        source[k] = from;
        slots.push_back(to_slot(key, *parsed[from].get(key.key), layers[from].origin));
    }
    auto index_of = [&](const std::string& name) {
        for (std::size_t k = 0; k < schema.keys.size(); ++k) if (schema.keys[k].key == name) return k;
        throw std::logic_error("x-checks nhắc khóa " + name + " không có trong schema");
    };
    auto numeric_value = [&](std::size_t k) {
        return slots[k].type == BehaviorType::integer ? double(slots[k].integer) : slots[k].number;
    };
    for (const auto& check : schema.checks) {
        std::vector<std::size_t> involved;
        if (!check.when_key.empty()) {
            const auto w = index_of(check.when_key);
            if (slots[w].choice != check.when_equals) continue;
            involved.push_back(w);
        }
        double left = 0;
        for (const auto& name : check.left) {
            const auto k = index_of(name);
            left += numeric_value(k);
            involved.push_back(k);
        }
        double right = check.value;
        if (!check.right.empty()) {
            const auto k = index_of(check.right);
            right = numeric_value(k) * check.factor;
            involved.push_back(k);
        }
        if (compare(left, check.op, right)) continue;
        std::size_t layer = 0;
        for (const auto k : involved) layer = std::max(layer, source[k]);
        result.problems.push_back({layers[layer].origin, check.left.front(), check.message});
    }
    if (!result.problems.empty()) return result;
    result.config = std::make_shared<Config>(std::make_shared<const BehaviorSchema>(schema), std::move(slots));
    return result;
}

std::optional<std::string> patch_behavior_layer(const BehaviorSchema& schema, std::string_view current,
                                                std::string_view patch, std::vector<BehaviorProblem>& problems) {
    json::Value base, change;
    std::string error;
    if (!json::parse(current, base, error) || base.kind != Kind::object) {
        problems.push_back({"file", "", error.empty() ? "file hiện tại phải là JSON object" : error});
        return std::nullopt;
    }
    if (!json::parse(patch, change, error) || change.kind != Kind::object) {
        problems.push_back({"patch", "", error.empty() ? "patch phải là JSON object" : error});
        return std::nullopt;
    }
    for (auto& [name, v] : change.members) {
        auto it = std::find_if(base.members.begin(), base.members.end(), [&](const auto& m) { return m.first == name; });
        if (v.kind == Kind::null) {
            if (it != base.members.end()) base.members.erase(it);
        } else if (it != base.members.end()) {
            it->second = v;
        } else {
            base.members.emplace_back(name, v);
        }
    }
    // Kiểm cả lớp kết quả (khóa của patch và khóa sẵn có): không bao giờ trả lớp sai.
    std::string text;
    json::write(base, text);
    json::Value checked;
    bool usable = false;
    auto found = check_layer(schema, BehaviorLayer{"patch", "", text}, false, checked, usable);
    if (!found.empty()) {
        problems.insert(problems.end(), found.begin(), found.end());
        return std::nullopt;
    }
    return normalize(schema, base);
}

std::unique_ptr<BehaviorFiles> open_behavior_files(const std::string& dir, std::vector<BehaviorProblem>& problems) {
    const auto schema_path = dir + "/behavior.schema.json";
    const auto default_path = dir + "/behavior.default.json";
    std::string error;
    const auto schema_text = read_file(schema_path, error);
    if (!error.empty() || !schema_text) {
        problems.push_back({"schema", "", error.empty() ? schema_path + ": không có file" : error});
        return nullptr;
    }
    BehaviorSchema schema;
    if (!parse_behavior_schema(*schema_text, schema, error)) {
        problems.push_back({"schema", "", schema_path + ": " + error});
        return nullptr;
    }
    error.clear();
    auto default_text = read_file(default_path, error);
    if (!error.empty() || !default_text) {
        problems.push_back({"default", "", error.empty() ? default_path + ": không có file" : error});
        return nullptr;
    }
    BehaviorLayer defaults{"default", default_path, std::move(*default_text)};
    const auto check = merge_behavior(schema, std::span(&defaults, 1));
    if (!check.ok()) {
        problems.insert(problems.end(), check.problems.begin(), check.problems.end());
        return nullptr;
    }
    return std::make_unique<Files>(dir, std::move(schema), std::move(defaults));
}

} // namespace ktmbot::contracts
