// Tiêu chí xong của PR cài đặt manager (contract bản config đang chạy, config/README.md "Bản đang chạy"; ca 3b của
// PR #81). Chỉ build khi bật -DKTMBOT_RUNNING_CONFIG_CRITERIA=ON; PR cài đặt bỏ cờ cho test này. Chỉ dùng contract:
// handle_request với Store giả và BehaviorFiles thật trên thư mục tạm.
#include "../contract/manager.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace c = ktmbot::contracts;
namespace fs = std::filesystem;
static int failures = 0;
static void check(bool ok, const std::string& why) { if (!ok) { ++failures; std::cerr << "FAIL: " << why << "\n"; } }

struct FakeStore : c::Store {
    c::BotRecord record{"b1", "qa", "", "acc01", "eco", "online", "online", 7};
    std::optional<c::RunningBehavior> running;
    void register_bot(const c::BotRecord&) override {}
    std::optional<c::BotRecord> bot(const std::string& id) override { return id == record.id ? std::optional(record) : std::nullopt; }
    std::vector<c::BotRecord> bots(const std::string&) override { return {record}; }
    void desired(const std::string&, const std::string&) override {}
    bool update_role(const std::string&, std::int64_t) override { return true; }
    void mark_status(const std::string&, const std::string&) override {}
    c::Lease acquire(const std::string&, const std::string&, std::int64_t, std::int64_t) override { return {}; }
    bool renew(const std::string&, const c::Lease&, std::int64_t) override { return false; }
    bool holds(const std::string&, const c::Lease&) override { return false; }
    void release(const std::string&, const c::Lease&) override {}
    void config_set(const std::string&, const std::string&, const std::string&, const std::string&, const std::string&, bool) override {}
    void config_unset(const std::string&, const std::string&, const std::string&, const std::string&) override {}
    void config_rollback(std::int64_t) override {}
    std::map<std::string, c::ConfigValue> effective(const c::BotRecord&) override { return {}; }
    bool start_gameplay_intent(const c::ProtocolRequest&, const c::Lease&, const std::string&) override { return false; }
    bool finish_gameplay_intent(const c::ProtocolOutcome&, const c::SessionIdentity&, const c::Lease&, const std::string&, bool) override { return false; }
    std::vector<std::pair<std::string, std::string>> unresolved_intents(const std::string&) override { return {}; }
    std::int64_t audit_count() override { return 0; }
    std::optional<c::RunningBehavior> running_behavior(const std::string& bot) override {
        return running && running->bot == bot ? running : std::nullopt;
    }
};

static void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path.string() + ".tmp", std::ios::binary) << text;
    fs::rename(path.string() + ".tmp", path);
}
static bool has(const std::string& body, const std::string& part) { return body.find(part) != std::string::npos; }

int main() {
    const fs::path dir = fs::temp_directory_path() / ("ktmbot-manager-running-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    put(dir / "behavior.schema.json", std::string(R"({"x-version": )") + std::to_string(c::kBehaviorSchemaVersion) +
        R"(, "type": "object", "additionalProperties": false,
  "x-groups": [{"id": "a", "label": "A"}],
  "properties": {"n": {"type": "integer", "x-group": "a", "x-kind": "behavior", "x-label": "Số", "description": "Số.",
                       "minimum": 0, "maximum": 50}}})");
    put(dir / "behavior.default.json", R"({"n": 2})");
    std::vector<c::BehaviorProblem> problems;
    auto files = c::open_behavior_files(dir.string(), problems);
    check(files && problems.empty(), "mở thư mục config hành vi thử");
    if (!files) return 1;

    const std::string secret = "s3cret-" + std::to_string(::getpid());
    auto get = [&](FakeStore& store) {
        return ktmbot::manager::handle_request(store, *files,
            "GET /behavior/effective?id=b1 HTTP/1.1\r\nAuthorization: Bearer " + secret + "\r\n\r\n", secret);
    };
    const std::string values = R"({"n":{"value":7,"origin":"bot:b1"}})";
    const std::string run_sha(64, 'c');
    const std::string run_problems = R"([{"origin":"bot:b1","key":"n","reason":"n phải từ 0 đến 50"}])";

    // 1. File bot sai, worker báo bản đang chạy: running đủ trường, matches = false, problems của file vẫn có.
    put(dir / "bots/b1.json", R"({"n": 99})");
    FakeStore store;
    store.running = c::RunningBehavior{"b1", "wk1", run_sha, values, 1000, 2000, false, run_problems};
    auto r = get(store);
    check(r.status == 200, "200 khi file sai: " + r.body);
    check(has(r.body, R"("running":{)"), "có running: " + r.body);
    check(has(r.body, R"("sha":")" + run_sha + "\""), "running.sha");
    check(has(r.body, R"("values":)" + values), "running.values nguyên văn object của worker");
    check(has(r.body, R"("worker":"wk1")") && has(r.body, R"("applied_ms":1000)") && has(r.body, R"("checked_ms":2000)"),
          "worker, applied_ms, checked_ms");
    check(has(r.body, R"("file_ok":false)") && has(r.body, R"("matches":false)"), "file_ok, matches");
    check(has(r.body, R"("problems":[{"origin":"bot:b1","key":"n")"), "problems của lần nạp (cả của manager và của worker)");

    // 2. File đúng, worker chạy đúng bản manager vừa hợp nhất: matches = true.
    put(dir / "bots/b1.json", R"({"n": 7})");
    c::BotRecord record = store.record;
    const auto loaded = files->load(record);
    check(loaded.ok(), "file đúng nạp được");
    if (loaded.ok()) {
        store.running = c::RunningBehavior{"b1", "wk1", loaded.config->sha(), loaded.config->json(), 1000, 3000, true, "[]"};
        r = get(store);
        check(has(r.body, R"("file_ok":true)") && has(r.body, R"("matches":true)"), "cùng sha thì matches = true: " + r.body);
    }

    // 3. Bot không chạy (offline): dòng cũ do worker chết giữa chừng không được hiện.
    store.record.status = "offline";
    r = get(store);
    check(r.status == 200 && has(r.body, R"("running":null)"), "bot offline: running null: " + r.body);

    // 4. Chưa có bản đang chạy: running null, các trường cũ giữ nguyên.
    store.record.status = "online";
    store.running.reset();
    r = get(store);
    check(has(r.body, R"("running":null)") && has(r.body, R"("values":{)") && has(r.body, R"("sha":")"),
          "không có dòng: running null, values/sha như cũ: " + r.body);

    fs::remove_all(dir);
    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "manager-running-criteria=PASS\n";
    return 0;
}
