#pragma once
// Fixture config hành vi cho test của module (chép nguyên trong từng module gameplay con vì test của module không
// include module khác). Dựng BehaviorConfig qua interface contract (libs/gametypes/src/contract/behavior_config.hpp),
// không dùng phần cài đặt của libs/gametypes: kiểu và khoảng của khóa đọc từ config/behavior.schema.json, giá trị từ
// config/behavior.default.json (owner duyệt), tắt các công tắc hoạt động, cộng lớp ghi đè JSON của từng ca test. Đọc khóa lạ hoặc sai kiểu ném
// std::logic_error như contract; ghi đè khóa lạ, sai kiểu hoặc ngoài khoảng ném std::invalid_argument.
// Đường dẫn hai file do CMake truyền vào: KTMBOT_BEHAVIOR_SCHEMA, KTMBOT_BEHAVIOR_DEFAULT.
#include "../../../../libs/gametypes/src/contract/behavior_config.hpp"
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fixture {
namespace bc=ktmbot::contracts;

// JSON tối giản đủ cho hai file config (object, mảng, chuỗi không escape unicode, số, true/false/null).
struct Json {
    enum class Kind { null, boolean, number, string, array, object } kind = Kind::null;
    bool b = false; double n = 0; std::string s;
    std::vector<Json> a; std::vector<std::pair<std::string, Json>> o;
    [[nodiscard]] const Json* get(const std::string& key) const {
        for (const auto& [k, v] : o) if (k == key) return &v;
        return nullptr;
    }
};
class Parser {
    const std::string& t_; std::size_t i_ = 0;
    void ws() { while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\n' || t_[i_] == '\r' || t_[i_] == '\t')) ++i_; }
    [[noreturn]] void bad() const { throw std::invalid_argument("JSON hỏng ở vị trí " + std::to_string(i_)); }
    void expect(char c) { ws(); if (i_ >= t_.size() || t_[i_] != c) bad(); ++i_; }
    std::string str() {
        expect('"'); std::string out;
        while (i_ < t_.size() && t_[i_] != '"') {
            if (t_[i_] == '\\') { ++i_; if (i_ >= t_.size()) bad();
                const char e = t_[i_]; out += e == 'n' ? '\n' : e == 't' ? '\t' : e; }
            else out += t_[i_];
            ++i_;
        }
        expect('"'); return out;
    }
public:
    explicit Parser(const std::string& text) : t_(text) {}
    Json value() {
        ws(); if (i_ >= t_.size()) bad();
        Json v; const char c = t_[i_];
        if (c == '{') {
            v.kind = Json::Kind::object; ++i_; ws();
            if (i_ < t_.size() && t_[i_] == '}') { ++i_; return v; }
            for (;;) { auto k = str(); expect(':'); v.o.emplace_back(std::move(k), value()); ws();
                if (i_ < t_.size() && t_[i_] == ',') { ++i_; continue; } expect('}'); return v; }
        }
        if (c == '[') {
            v.kind = Json::Kind::array; ++i_; ws();
            if (i_ < t_.size() && t_[i_] == ']') { ++i_; return v; }
            for (;;) { v.a.push_back(value()); ws();
                if (i_ < t_.size() && t_[i_] == ',') { ++i_; continue; } expect(']'); return v; }
        }
        if (c == '"') { v.kind = Json::Kind::string; v.s = str(); return v; }
        if (t_.compare(i_, 4, "true") == 0) { i_ += 4; v.kind = Json::Kind::boolean; v.b = true; return v; }
        if (t_.compare(i_, 5, "false") == 0) { i_ += 5; v.kind = Json::Kind::boolean; return v; }
        if (t_.compare(i_, 4, "null") == 0) { i_ += 4; return v; }
        std::size_t used = 0; v.kind = Json::Kind::number;
        try { v.n = std::stod(t_.substr(i_), &used); } catch (const std::exception&) { bad(); }
        i_ += used; return v;
    }
    Json document() { auto v = value(); ws(); if (i_ != t_.size()) bad(); return v; }
};
inline Json parse_json(const std::string& text) { return Parser(text).document(); }
inline std::string read_file(const char* path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("không đọc được ") + path);
    std::ostringstream out; out << in.rdbuf(); return out.str();
}

// Schema đọc một lần cho cả chương trình test: khóa → (kiểu, khoảng, enum).
inline const bc::BehaviorSchema& schema() {
    static const bc::BehaviorSchema s = [] {
        bc::BehaviorSchema out;
        const auto root = parse_json(read_file(KTMBOT_BEHAVIOR_SCHEMA));
        out.version = int(root.get("x-version")->n);
        for (const auto& [key, p] : root.get("properties")->o) {
            bc::BehaviorKey k; k.key = key;
            const auto& type = p.get("type")->s;
            const Json* items = p.get("items");
            const Json* options = type == "array" ? (items ? items->get("enum") : nullptr) : p.get("enum");
            if (type == "boolean") k.type = bc::BehaviorType::boolean;
            else if (type == "integer") k.type = bc::BehaviorType::integer;
            else if (type == "number") k.type = bc::BehaviorType::number;
            else if (type == "string") k.type = bc::BehaviorType::choice;
            else k.type = bc::BehaviorType::list;
            if (const auto* lo = p.get("minimum")) k.minimum = lo->n;
            if (const auto* hi = p.get("maximum")) k.maximum = hi->n;
            if (options) for (const auto& o : options->a) k.options.push_back({o.s, o.s});
            if (const auto* m = p.get("maxItems")) k.max_items = std::size_t(m->n);
            out.keys.push_back(std::move(k));
        }
        return out;
    }();
    return s;
}

// BehaviorSchema::find nằm trong phần cài đặt của libs/gametypes: fixture tự tra.
inline const bc::BehaviorKey* key(std::string_view name) {
    for (const auto& k : schema().keys) if (k.key == name) return &k;
    return nullptr;
}

class Config final : public bc::BehaviorConfig {
    struct Value { bool flag = false; std::int64_t integer = 0; double number = 0; std::string choice;
                   std::vector<std::string> list; std::string origin; };
    std::map<std::string, Value, std::less<>> values_;
    std::string sha_ = std::string(64, 'b');
    const Value& at(std::string_view key, bc::BehaviorType type) const {
        const auto* k = fixture::key(key);
        if (!k) throw std::logic_error("khóa không có trong schema: " + std::string(key));
        const bool ok = k->type == type || (type == bc::BehaviorType::number && k->type == bc::BehaviorType::integer);
        if (!ok) throw std::logic_error("đọc sai kiểu khóa " + std::string(key));
        return values_.find(key)->second;
    }
    void set(const Json& layer, const std::string& origin) {
        if (layer.kind != Json::Kind::object) throw std::invalid_argument("lớp config phải là JSON object");
        for (const auto& [key, v] : layer.o) {
            const auto* k = fixture::key(key);
            if (!k) throw std::invalid_argument("khóa lạ trong config test: " + key);
            Value out; out.origin = origin;
            auto range = [&](double x) {
                if (x < k->minimum || x > k->maximum) throw std::invalid_argument(key + " ngoài khoảng");
            };
            auto option = [&](const std::string& x) {
                if (k->options.empty()) return;
                for (const auto& o : k->options) if (o.value == x) return;
                throw std::invalid_argument(key + " không có giá trị " + x);
            };
            switch (k->type) {
            case bc::BehaviorType::boolean:
                if (v.kind != Json::Kind::boolean) throw std::invalid_argument(key + " phải là true/false");
                out.flag = v.b; break;
            case bc::BehaviorType::integer:
                if (v.kind != Json::Kind::number || std::floor(v.n) != v.n) throw std::invalid_argument(key + " phải là số nguyên");
                range(v.n); out.integer = std::int64_t(v.n); out.number = v.n; break;
            case bc::BehaviorType::number:
                if (v.kind != Json::Kind::number) throw std::invalid_argument(key + " phải là số");
                range(v.n); out.number = v.n; break;
            case bc::BehaviorType::choice:
                if (v.kind != Json::Kind::string) throw std::invalid_argument(key + " phải là chuỗi");
                option(v.s); out.choice = v.s; break;
            case bc::BehaviorType::list:
                if (v.kind != Json::Kind::array) throw std::invalid_argument(key + " phải là mảng");
                for (const auto& x : v.a) {
                    if (x.kind != Json::Kind::string) throw std::invalid_argument(key + " phải là mảng chuỗi");
                    option(x.s); out.list.push_back(x.s);
                }
                break;
            }
            values_[key] = std::move(out);
        }
    }
public:
    explicit Config(const std::string& overrides) {
        set(parse_json(read_file(KTMBOT_BEHAVIOR_DEFAULT)), "default");
        for (const auto& k : schema().keys)
            if (!values_.contains(k.key)) throw std::invalid_argument("behavior.default.json thiếu khóa " + k.key);
        // Mặc định bật mọi hoạt động; ca test tự bật đúng thứ nó cần nên lớp này tắt hết trước.
        set(parse_json(R"({"activity_army":false,"army_craft":false,"activity_train":false,"activity_pirate":false,"pirate_party":false,"boss_party":false,)"
                       R"("activity_xoyo":false,"activity_you_long":false,"activity_mi_jing":false,"activity_bai_hu_tang":false,"activity_song_jin":false,"activity_faction_battle":false,"activity_lantern":false,"activity_firm":false,"activity_emperor_tomb":false,"activity_family_fuben":false,"activity_military_camp":false,"activity_guild_war":false})"), "test");
        set(parse_json(overrides), "bot:test");
    }
    [[nodiscard]] bool flag(std::string_view key) const override { return at(key, bc::BehaviorType::boolean).flag; }
    [[nodiscard]] std::int64_t integer(std::string_view key) const override { return at(key, bc::BehaviorType::integer).integer; }
    [[nodiscard]] double number(std::string_view key) const override { return at(key, bc::BehaviorType::number).number; }
    [[nodiscard]] const std::string& choice(std::string_view key) const override { return at(key, bc::BehaviorType::choice).choice; }
    [[nodiscard]] const std::vector<std::string>& list(std::string_view key) const override { return at(key, bc::BehaviorType::list).list; }
    [[nodiscard]] const std::string& origin(std::string_view key) const override {
        if (!fixture::key(key)) throw std::logic_error("khóa không có trong schema: " + std::string(key));
        return values_.find(key)->second.origin;
    }
    [[nodiscard]] const std::string& sha() const override { return sha_; }
    [[nodiscard]] std::string json() const override { return "{}"; }
    [[nodiscard]] const bc::BehaviorSchema& schema() const override { return fixture::schema(); }
};

// Config hiệu lực = default + ghi đè (JSON object phẳng, ví dụ R"({"loot":false,"loot_radius":300})").
inline std::shared_ptr<const bc::BehaviorConfig> behavior(const std::string& overrides = "{}") {
    return std::make_shared<const Config>(overrides);
}
} // namespace fixture
