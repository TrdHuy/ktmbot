// Lệnh một lần behavior-migrate (config/README.md, mục "Chuyển đổi"): khóa hành vi trong bảng settings và, nếu có,
// policy.txt/file ngưỡng của lượt chạy QA chuyển thành file ghi đè JSON. Tên khóa cũ, tên file và cách đọc lấy từ bảng
// behavior.migrate.json; kiểu giá trị lấy từ schema. Khóa đã bỏ khỏi schema (overrides_drop) được xóa khỏi file ghi đè. Không có tên khóa hay giá trị hành vi nào viết trong file này.
#include "behavior_api.hpp"
#include "json.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>

namespace ktmbot::manager {
namespace {
namespace c = ktmbot::contracts;

struct Target {
    c::BehaviorScope scope = c::BehaviorScope::world;
    std::string subject;
    std::vector<std::pair<std::string, std::string>> values;   // khóa → JSON, theo thứ tự gặp
    std::vector<std::string> from_file;                        // khóa lấy từ file ngưỡng (lọc theo default)
    std::vector<c::SettingRow> rows;                           // dòng settings sẽ xóa
    std::vector<std::string> dropped;                          // khóa đã bỏ khỏi schema, đang có trong file, sẽ xóa
    [[nodiscard]] bool writes() const { return !values.empty() || !dropped.empty(); }
    void set(const std::string& key, std::string value) {
        for (auto& [k, v] : values) if (k == key) { v = std::move(value); return; }
        values.emplace_back(key, std::move(value));
    }
    [[nodiscard]] bool has(const std::string& key) const {
        return std::any_of(values.begin(), values.end(), [&](const auto& kv) { return kv.first == key; });
    }
};

// Giá trị dạng chữ (bảng settings, file ngưỡng) đổi sang JSON theo kiểu của khóa trong schema.
bool convert(const c::BehaviorKey& key, const std::string& text, std::string& out, std::string& why) {
    switch (key.type) {
    case c::BehaviorType::boolean:
        if (text == "enabled" || text == "true" || text == "1") { out = "true"; return true; }
        if (text == "disabled" || text == "false" || text == "0") { out = "false"; return true; }
        why = "chỉ nhận enabled/disabled, true/false hoặc 1/0";
        return false;
    case c::BehaviorType::integer: {
        std::int64_t n = 0;
        auto [p, ec] = std::from_chars(text.data(), text.data() + text.size(), n);
        if (text.empty() || ec != std::errc{} || p != text.data() + text.size()) { why = "không phải số nguyên"; return false; }
        out = std::to_string(n);
        return true;
    }
    case c::BehaviorType::number: {
        json::Value v;
        std::string error;
        if (!json::parse(text, v, error) || v.kind != json::Kind::number) { why = "không phải số"; return false; }
        out = v.raw;
        return true;
    }
    case c::BehaviorType::choice:
        out = json::quote(text);
        return true;
    case c::BehaviorType::list: {
        out = "[";
        std::stringstream in(text);
        std::string item;
        while (std::getline(in, item, ',')) {
            const auto b = item.find_first_not_of(' '), e = item.find_last_not_of(' ');
            if (b == std::string::npos) continue;
            if (out.size() > 1) out += ',';
            out += json::quote(item.substr(b, e - b + 1));
        }
        out += "]";
        return true;
    }
    }
    why = "kiểu không hỗ trợ";
    return false;
}

std::string dir_of(c::BehaviorScope scope) { return behavior::scope_name(scope) + "s"; }

} // namespace

int behavior_migrate(c::Store& store, c::BehaviorFiles& files, std::string_view table, const std::string& knowledge_dir,
                     const std::string& world, std::ostream& log) {
    std::vector<std::string> errors;
    auto fail = [&](const std::string& origin, const std::string& key, const std::string& reason) {
        errors.push_back("origin=" + origin + " key=" + key + " reason=" + reason);
    };
    auto report = [&]() {
        for (const auto& e : errors) log << "behavior-migrate=FAIL " << e << "\n";
        log << "behavior-migrate=FAIL errors=" << errors.size() << " (không ghi file nào, không xóa dòng nào)\n"
            << std::flush;
        return 1;
    };
    const auto& schema = files.schema();
    json::Value spec;
    std::string error;
    if (!json::parse(table, spec, error) || spec.kind != json::Kind::object) {
        fail("table", "", "behavior.migrate.json hỏng: " + error);
        return report();
    }
    const auto* version = spec.get("x-version");
    if (!version || version->kind != json::Kind::number || version->number != c::kBehaviorSchemaVersion) {
        fail("table", "x-version", "bảng chuyển đổi phải cùng x-version với schema (" +
                                       std::to_string(c::kBehaviorSchemaVersion) + ")");
        return report();
    }
    std::vector<std::pair<std::string, std::string>> rename;
    if (const auto* r = spec.get("settings_rename")) {
        for (const auto& [old_key, v] : r->members) {
            if (v.kind != json::Kind::string || !schema.find(v.text))
                fail("table", old_key, "settings_rename phải trỏ tới khóa có trong schema");
            else rename.emplace_back(old_key, v.text);
        }
    }

    std::vector<Target> targets;
    auto target = [&](c::BehaviorScope scope, const std::string& subject) -> Target& {
        for (auto& t : targets) if (t.scope == scope && t.subject == subject) return t;
        targets.push_back(Target{scope, subject, {}, {}, {}, {}});
        return targets.back();
    };

    // 1. Bảng settings.
    for (const auto& row : store.settings()) {
        std::string key = row.key;
        for (const auto& [from, to] : rename) if (from == row.key) key = to;
        const auto* def = schema.find(key);
        if (!def) continue;   // không phải khóa hành vi: ở lại settings
        const auto origin = row.scope + ":" + row.subject;
        c::BehaviorScope scope{};
        if (!behavior::parse_scope(row.scope, scope)) {
            fail(origin, row.key, "khóa hành vi ở scope " + row.scope + " không chuyển được (chỉ world, group, bot)");
            continue;
        }
        std::string value, why;
        if (!convert(*def, row.value, value, why)) {
            fail(origin, row.key, "giá trị " + json::quote(row.value) + " " + why);
            continue;
        }
        auto& t = target(scope, row.subject);
        t.set(key, value);
        t.rows.push_back(row);
    }

    // 2. policy.txt và file ngưỡng (tùy chọn) vào worlds/<world>.json; dòng settings scope world đè giá trị từ file.
    if (!knowledge_dir.empty()) {
        auto& t = target(c::BehaviorScope::world, world);
        const auto* list = spec.get("files");
        if (!list || list->kind != json::Kind::array) fail("table", "files", "bảng thiếu danh sách files");
        for (const auto& f : list ? list->items : std::vector<json::Value>{}) {
            const auto* name = f.get("file");
            const auto* fields = f.get("fields");
            if (!name || name->kind != json::Kind::string || !fields || fields->kind != json::Kind::array) {
                fail("table", "files", "mỗi mục files cần file và fields");
                continue;
            }
            const auto origin = "file:" + name->text;
            std::ifstream in(knowledge_dir + "/" + name->text);
            if (!in) continue;   // file không có: bỏ qua
            std::vector<std::string> words;
            for (std::string w; in >> w;) words.push_back(w);
            std::size_t pos = 0;
            if (const auto* skip = f.get("skip")) pos = static_cast<std::size_t>(skip->number);
            if (const auto* word = f.get("word")) {
                if (pos >= words.size() || words[pos] != word->text) {
                    fail(origin, "", "cần từ " + word->text + " ở đầu file");
                    continue;
                }
                ++pos;
            }
            const auto optional_from = f.get("optional_from")
                                           ? static_cast<std::size_t>(f.get("optional_from")->number)
                                           : fields->items.size();
            if (words.size() < pos + optional_from || words.size() > pos + fields->items.size()) {
                fail(origin, "", "số trường phải từ " + std::to_string(optional_from) + " đến " +
                                     std::to_string(fields->items.size()));
                continue;
            }
            for (std::size_t i = 0; i < fields->items.size() && pos + i < words.size(); ++i) {
                const auto& key = fields->items[i].text;
                const auto* def = schema.find(key);
                if (!def) { fail("table", key, "khóa không có trong schema"); continue; }
                std::string value, why;
                if (!convert(*def, words[pos + i], value, why)) {
                    fail(origin, key, "giá trị " + json::quote(words[pos + i]) + " " + why);
                    continue;
                }
                if (!t.has(key)) { t.set(key, value); t.from_file.push_back(key); }
            }
            if (const auto* extra = f.get("set")) {
                for (const auto& [key, v] : extra->members) {
                    if (!schema.find(key)) { fail("table", key, "khóa không có trong schema"); continue; }
                    if (!t.has(key)) { t.set(key, v.raw); t.from_file.push_back(key); }
                }
            }
        }
        // Chỉ giữ giá trị từ file khác behavior.default.json.
        json::Value defaults;
        if (!json::parse(files.defaults(), defaults, error)) fail("default", "", "behavior.default.json hỏng: " + error);
        std::erase_if(t.values, [&](const auto& kv) {
            if (std::find(t.from_file.begin(), t.from_file.end(), kv.first) == t.from_file.end()) return false;
            json::Value v;
            std::string e;
            const auto* d = defaults.get(kv.first);
            return d && json::parse(kv.second, v, e) && json::equal(v, *d);
        });
    }

    // 3. Khóa đã bỏ khỏi schema (overrides_drop, KiemTheMobile#298): xóa khỏi mọi file ghi đè, không đổi sang giá trị nào.
    std::vector<std::string> drop;
    if (const auto* d = spec.get("overrides_drop")) {
        for (const auto& v : d->items) {
            if (v.kind != json::Kind::string || schema.find(v.text)) fail("table", v.text, "overrides_drop chỉ nhận khóa không còn trong schema");
            else drop.push_back(v.text);
        }
    }
    for (const auto scope : {c::BehaviorScope::world, c::BehaviorScope::group, c::BehaviorScope::bot}) {
        for (const auto& subject : files.overrides(scope)) {
            const auto origin = behavior::scope_name(scope) + ":" + subject;
            json::Value file;
            if (!json::parse(files.read(scope, subject), file, error) || file.kind != json::Kind::object) {
                fail(origin, "", "file ghi đè hỏng: " + error);
                continue;
            }
            for (const auto& [key, v] : file.members) {
                if (std::find(drop.begin(), drop.end(), key) != drop.end()) target(scope, subject).dropped.push_back(key);
                else if (!schema.find(key)) fail(origin, key, "khóa không có trong schema");
            }
        }
    }
    if (!errors.empty()) return report();

    std::erase_if(targets, [](const Target& t) { return !t.writes() && t.rows.empty(); });
    std::stable_sort(targets.begin(), targets.end(),
                     [](const Target& a, const Target& b) { return int(a.scope) < int(b.scope); });
    auto patch_of = [](const Target& t) {
        std::string patch = "{";
        for (const auto& [k, v] : t.values) patch += (patch.size() > 1 ? "," : "") + json::quote(k) + ":" + v;
        for (const auto& k : t.dropped) patch += (patch.size() > 1 ? "," : "") + json::quote(k) + ":null";
        return patch + "}";
    };

    // 4. Kiểm hết trước khi ghi. Lớp dưới của bot lấy bản sẽ ghi: file world, nhóm đang còn khóa đã bỏ thì chưa hợp lệ.
    auto layer_of = [&](c::BehaviorScope scope, const std::string& subject, std::vector<c::BehaviorProblem>& problems) {
        std::string patch = "{}";
        for (const auto& t : targets) if (t.scope == scope && t.subject == subject) patch = patch_of(t);
        const auto origin = behavior::scope_name(scope) + ":" + subject;
        auto text = c::patch_behavior_layer(schema, files.read(scope, subject), patch, problems);
        for (auto& p : problems) if (p.origin == "patch" || p.origin == "file") p.origin = origin;
        return c::BehaviorLayer{origin, dir_of(scope) + "/" + subject + ".json", text.value_or("{}\n")};
    };
    for (const auto& t : targets) {
        if (!t.writes()) continue;
        std::vector<c::BehaviorProblem> problems;
        std::vector<c::BehaviorLayer> layers{{"default", "", files.defaults()}};
        if (t.scope == c::BehaviorScope::bot) {
            const auto bot = store.bot(t.subject);
            if (!bot && !t.values.empty()) problems.push_back({"bot:" + t.subject, "", "không có bot " + t.subject});
            if (bot && !bot->world.empty()) layers.push_back(layer_of(c::BehaviorScope::world, bot->world, problems));
            if (bot && !bot->group.empty()) layers.push_back(layer_of(c::BehaviorScope::group, bot->group, problems));
        }
        layers.push_back(layer_of(t.scope, t.subject, problems));
        if (problems.empty()) problems = c::merge_behavior(schema, layers).problems;
        for (const auto& p : problems) fail(p.origin, p.key, p.reason);
    }
    if (!errors.empty()) return report();

    // 5. Ghi (mỗi file một dòng audit behavior_set), rồi xóa dòng settings đã chuyển.
    std::size_t written = 0, removed = 0;
    for (const auto& t : targets) {
        const auto file = dir_of(t.scope) + "/" + t.subject + ".json";
        if (t.writes()) {
            auto w = behavior::write_audited(store, files, t.scope, t.subject, patch_of(t), "", "migrate", false, t.values.empty());
            if (w.status != 200) {
                for (const auto& p : w.result.problems) fail(p.origin, p.key, p.reason);
                for (const auto& e : errors) log << "behavior-migrate=FAIL " << e << "\n";
                log << "behavior-migrate=FAIL file=" << file << " đã ghi " << written
                    << " file trước đó; sửa lỗi rồi chạy lại (lệnh chạy lại được)\n" << std::flush;
                return 1;
            }
            ++written;
            for (const auto& k : t.dropped)
                log << "behavior-migrate dropped=" << k << " scope=" << behavior::scope_name(t.scope) << " subject=" << t.subject << "\n";
            log << "behavior-migrate file=" << file << " keys=" << t.values.size() << " sha=" << w.result.after_sha
                << "\n";
        }
        for (const auto& row : t.rows) {
            store.config_unset(row.scope, row.subject, row.key, "migrate");
            ++removed;
            log << "behavior-migrate settings-removed=" << row.scope << ":" << row.subject << ":" << row.key << "\n";
        }
    }
    log << "behavior-migrate=PASS files=" << written << " settings_removed=" << removed << "\n" << std::flush;
    return 0;
}

} // namespace ktmbot::manager
