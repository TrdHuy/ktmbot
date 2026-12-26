#include "behavior_api.hpp"
#include "json.hpp"
#include <openssl/evp.h>
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace ktmbot::manager::behavior {
namespace {
namespace c = ktmbot::contracts;

std::string val(const Query& q, std::string_view key, const std::string& fallback = "") {
    auto it = q.find(std::string(key));
    return it == q.end() ? fallback : it->second;
}
bool safe_actor(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    for (char ch : s)
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
              ch == '.'))
            return false;
    return true;
}
Response problem(int status, const std::string& origin, const std::string& key, const std::string& reason) {
    return Response{status, problems_json({c::BehaviorProblem{origin, key, reason}})};
}
// Nội dung JSON có thể nhúng nguyên văn (đọc được); nếu không thì chuỗi có dấu nháy.
std::string embed(const std::string& text) {
    json::Value v;
    std::string error;
    return json::parse(text, v, error) ? v.raw : json::quote(text);
}
std::string write_json(const c::BehaviorWrite& w, bool dry_run) {
    const std::string sha = w.after_sha.empty() ? sha256_hex("{}\n") : w.after_sha;
    return "{\"json\":" + embed(w.json.empty() ? "{}" : w.json) + ",\"sha\":" + json::quote(sha) +
           ",\"before_sha\":" + json::quote(w.before_sha) + ",\"after_sha\":" + json::quote(w.after_sha) +
           ",\"dry_run\":" + (dry_run ? "true" : "false") + "}";
}

Response get_override(c::BehaviorFiles& files, c::BehaviorScope scope, const std::string& subject) {
    const auto content = files.read(scope, subject);
    json::Value v;
    std::string error;
    const auto origin = scope_name(scope) + ":" + subject;
    if (!json::parse(content, v, error) || v.kind != json::Kind::object)
        return Response{200, "{\"json\":{},\"sha\":" + json::quote(sha256_hex(content)) + ",\"text\":" + json::quote(content) +
                                 ",\"problems\":" +
                                 problems_json({{origin, "", "file không phải JSON object: " + error}}).substr(12)};
    return Response{200, "{\"json\":" + v.raw + ",\"sha\":" + json::quote(sha256_hex(content)) + ",\"problems\":[]}"};
}

// Contract bản config đang chạy (config/README.md, "Bản đang chạy"): bản worker báo, chỉ khi bot đang chạy. Store lỗi
// khi đọc thì null, không làm hỏng request.
std::string running_json(c::Store& store, const c::BotRecord& bot, const std::string& sha) {
    if (bot.status != "starting" && bot.status != "online") return "null";
    std::optional<c::RunningBehavior> run;
    try { run = store.running_behavior(bot.id); } catch (const std::exception&) { return "null"; }
    if (!run) return "null";
    return "{\"sha\":" + json::quote(run->sha) + ",\"values\":" + embed(run->values.empty() ? "{}" : run->values) +
           ",\"worker\":" + json::quote(run->worker) + ",\"applied_ms\":" + std::to_string(run->applied_ms) +
           ",\"checked_ms\":" + std::to_string(run->checked_ms) + ",\"file_ok\":" + (run->file_ok ? "true" : "false") +
           ",\"problems\":" + embed(run->problems.empty() ? "[]" : run->problems) +
           ",\"matches\":" + (run->sha == sha ? "true" : "false") + "}";
}

Response effective(c::Store& store, c::BehaviorFiles& files, const std::string& id) {
    const auto bot = store.bot(id);
    if (!bot) return problem(404, "bot:" + id, "", "không có bot " + id);
    const auto r = files.load(*bot);
    std::string out = "{\"bot\":" + json::quote(id) + ",\"values\":" + (r.config ? r.config->json() : std::string("{}")) +
                      ",\"sha\":" + json::quote(r.config ? r.config->sha() : std::string()) +
                      ",\"running\":" + running_json(store, *bot, r.config ? r.config->sha() : std::string()) + ",";
    return Response{200, out + problems_json(r.problems).substr(1)};
}

Response history(c::Store& store, const Query& q) {
    const auto scope_text = val(q, "scope"), subject = val(q, "subject");
    std::string key;
    if (!scope_text.empty() || !subject.empty()) {
        c::BehaviorScope scope{};
        if (!parse_scope(scope_text, scope) || subject.empty())
            return problem(422, "request", "scope", "scope phải là world, group hoặc bot và có subject");
        key = scope_name(scope) + ":" + subject;
    }
    std::size_t limit = 50;
    if (const auto text = val(q, "limit"); !text.empty()) {
        try { limit = std::clamp<std::size_t>(std::stoul(text), 1, 500); }
        catch (const std::exception&) { return problem(422, "request", "limit", "limit phải là số từ 1 đến 500"); }
    }
    std::string out = "{\"rows\":[";
    bool first = true;
    for (const auto& row : store.audits("behavior_set", key, limit)) {
        if (!first) out += ',';
        first = false;
        out += "{\"id\":" + std::to_string(row.id) + ",\"at_ms\":" + std::to_string(row.at_ms) +
               ",\"subject\":" + json::quote(row.subject) + ",\"detail\":" + embed(row.detail) + "}";
    }
    return Response{200, out + "]}"};
}

Response rollback(c::Store& store, c::BehaviorFiles& files, c::BehaviorScope scope, const std::string& subject,
                  const Query& q, const std::string& actor) {
    const auto origin = scope_name(scope) + ":" + subject;
    std::int64_t id = 0;
    try { id = std::stoll(val(q, "audit")); }
    catch (const std::exception&) { return problem(422, origin, "", "audit phải là id dòng lịch sử"); }
    const auto row = store.audit_row(id);
    if (!row || row->action != "behavior_set" || row->subject != origin)
        return problem(404, origin, "", "không có dòng lịch sử " + std::to_string(id) + " của " + origin);
    json::Value detail, before, current;
    std::string error;
    const auto* text = json::parse(row->detail, detail, error) ? detail.get("before") : nullptr;
    if (!text || text->kind != json::Kind::string || !json::parse(text->text, before, error) ||
        before.kind != json::Kind::object)
        return problem(422, origin, "", "dòng lịch sử " + std::to_string(id) + " không có nội dung trước hợp lệ");
    if (!json::parse(files.read(scope, subject), current, error) || current.kind != json::Kind::object)
        current = json::Value{json::Kind::object};
    // Merge patch đưa file về đúng nội dung trước: khóa hiện có mà bản trước không có thì null.
    std::string patch = "{";
    for (const auto& [key, v] : current.members) {
        if (before.get(key)) continue;
        if (patch.size() > 1) patch += ',';
        patch += json::quote(key) + ":null";
    }
    for (const auto& [key, v] : before.members) {
        if (patch.size() > 1) patch += ',';
        patch += json::quote(key) + ":" + v.raw;
    }
    patch += "}";
    auto w = write_audited(store, files, scope, subject, patch, val(q, "base"), actor, false);
    if (w.status != 200) return Response{w.status, problems_json(w.result.problems)};
    return Response{200, write_json(w.result, false)};
}

} // namespace

std::string sha256_hex(std::string_view text) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int size = 0;
    if (EVP_Digest(text.data(), text.size(), digest, &size, EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("sha256 failed");
    std::string out;
    char buf[3];
    for (unsigned i = 0; i < size; ++i) { std::snprintf(buf, sizeof buf, "%02x", digest[i]); out += buf; }
    return out;
}

bool parse_scope(const std::string& text, c::BehaviorScope& scope) {
    if (text == "world") scope = c::BehaviorScope::world;
    else if (text == "group") scope = c::BehaviorScope::group;
    else if (text == "bot") scope = c::BehaviorScope::bot;
    else return false;
    return true;
}

std::string scope_name(c::BehaviorScope scope) {
    switch (scope) {
    case c::BehaviorScope::world: return "world";
    case c::BehaviorScope::group: return "group";
    case c::BehaviorScope::bot: return "bot";
    }
    return "bot";
}

std::string problems_json(const std::vector<c::BehaviorProblem>& problems) {
    std::string out = "{\"problems\":[";
    bool first = true;
    for (const auto& p : problems) {
        if (!first) out += ',';
        first = false;
        out += "{\"origin\":" + json::quote(p.origin) + ",\"key\":" + json::quote(p.key) + ",\"reason\":" +
               json::quote(p.reason) + "}";
    }
    return out + "]}";
}

Written write_audited(c::Store& store, c::BehaviorFiles& files, c::BehaviorScope scope, const std::string& subject,
                      const std::string& patch, const std::string& base, const std::string& actor, bool dry_run,
                      bool orphan) {
    Written out;
    const auto origin = scope_name(scope) + ":" + subject;
    std::optional<c::BotRecord> bot;
    if (scope == c::BehaviorScope::bot) {
        bot = store.bot(subject);
        if (!bot && !orphan) {
            out.status = 404;
            out.result.problems.push_back({origin, "", "không có bot " + subject});
            return out;
        }
    }
    const auto before = files.read(scope, subject);
    out.result = files.write(scope, subject, patch, base, bot ? &*bot : nullptr, dry_run);
    if (out.result.conflict) { out.status = 409; return out; }
    if (!out.result.ok) { out.status = 422; return out; }
    out.status = 200;
    if (!dry_run) {
        const std::string detail = "{\"scope\":" + json::quote(scope_name(scope)) + ",\"subject\":" + json::quote(subject) +
                                   ",\"actor\":" + json::quote(actor) + ",\"patch\":" + embed(patch) +
                                   ",\"before_sha\":" + json::quote(out.result.before_sha) +
                                   ",\"after_sha\":" + json::quote(out.result.after_sha) +
                                   ",\"before\":" + json::quote(before) + "}";
        // File đã đổi: chỉ làm lại dòng lịch sử. Vẫn bận thì nói rõ, vì gửi lại cả lệnh sẽ bị coi là sửa trên bản cũ.
        try { patient([&] { return store.audit("behavior_set", origin, detail); }); }
        catch (const c::StoreBusy&) { throw std::runtime_error("đã lưu cấu hình nhưng chưa ghi được lịch sử vì kho đang bận"); }
    }
    return out;
}

std::optional<Response> route(c::Store& store, c::BehaviorFiles& files, const std::string& method, const std::string& path,
                              const Query& q, const std::string& body) {
    if (path != "/behavior" && !path.starts_with("/behavior/")) return std::nullopt;
    if (method == "GET" && path == "/behavior/schema")
        return Response{200, "{\"sha\":" + json::quote(files.schema().sha) + ",\"json\":" + files.schema().text + "}"};
    if (method == "GET" && path == "/behavior/default") {
        const auto text = files.defaults();
        return Response{200, "{\"sha\":" + json::quote(sha256_hex(text)) + ",\"json\":" + embed(text) + "}"};
    }
    if (method == "GET" && path == "/behavior/effective") return effective(store, files, val(q, "id"));
    if (method == "GET" && path == "/behavior/history") return history(store, q);
    const bool write = method == "POST" && (path == "/behavior" || path == "/behavior/rollback");
    if (!(write || (method == "GET" && path == "/behavior"))) return Response{404, "{\"error\":\"unknown endpoint\"}"};
    c::BehaviorScope scope{};
    const auto subject = val(q, "subject");
    if (!parse_scope(val(q, "scope"), scope) || subject.empty())
        return problem(422, "request", "scope", "scope phải là world, group hoặc bot và có subject");
    if (method == "GET") return get_override(files, scope, subject);
    const auto actor = val(q, "actor", "operator");
    if (!safe_actor(actor)) return problem(422, "request", "actor", "actor chỉ gồm [A-Za-z0-9_.-], dài 1–64");
    if (path == "/behavior/rollback") return rollback(store, files, scope, subject, q, actor);
    const auto dry = val(q, "dry_run");
    if (dry != "" && dry != "0" && dry != "1") return problem(422, "request", "dry_run", "dry_run chỉ nhận 0 hoặc 1");
    auto w = write_audited(store, files, scope, subject, body, val(q, "base"), actor, dry == "1");
    if (w.status != 200) return Response{w.status, problems_json(w.result.problems)};
    return Response{200, write_json(w.result, dry == "1")};
}

} // namespace ktmbot::manager::behavior
