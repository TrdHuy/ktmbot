// Tiêu chí xong của contract thao tác treo cho manager (KiemTheMobile#250; AGENTS.md, "API thao tác treo").
// Chỉ build khi bật -DKTMBOT_RECONCILE_CRITERIA=ON; PR cài đặt bỏ cờ. Chỉ dùng contract: handle_request với Store giả.
#include "../contract/manager.hpp"
#include <iostream>
#include <string>

namespace c = ktmbot::contracts;
static int failures = 0;
static void check(bool ok, const std::string& why) { if (!ok) { ++failures; std::cerr << "FAIL: " << why << "\n"; } }
static bool has(const std::string& body, const std::string& part) { return body.find(part) != std::string::npos; }

struct FakeStore : c::Store {
    c::BotRecord record{"b1", "qa", "", "acc01", "eco", "offline", "offline", 7};
    c::ReleaseOutcome answer = c::ReleaseOutcome::released;
    std::vector<c::IntentRelease> releases;
    std::size_t limit = 0;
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
    std::vector<c::OpenIntent> open_intents(const std::string& bot) override {
        if (bot != "b1") return {};
        c::OpenIntent o;
        o.request = {{"b1", "qa", 7, 2, 1}, "economy.buy", "eco-2-1-9-buy-item", 1, true};
        o.before_state = "item=128;why=\"x\"";
        o.receipt = "connection lost; no replay";
        o.at_ms = 1798198285515;
        return {o};
    }
    c::ReleaseOutcome release_intent(const c::IntentRelease& r) override { releases.push_back(r); return answer; }
    std::vector<c::AuditRow> audits(const std::string& action, const std::string& subject, std::size_t n) override {
        limit = n;
        if (subject != "b1") return {};
        if (action == "quarantined") return {{5, 100, action, subject, R"({"reason":"kẹt","worker":"wk1","intents":[]})"}};
        if (action == "intent_released") return {{9, 200, action, subject, R"({"actor":"huy@127.0.0.1"})"}};
        return {};
    }
};

int main() {
    FakeStore store;
    const std::string secret = "s3cret-token";
    auto call = [&](const std::string& line, bool auth = true) {
        return ktmbot::manager::handle_request(store, line + " HTTP/1.1\r\n" + (auth ? "Authorization: Bearer " + secret + "\r\n" : "") +
                                                          "Content-Length: 0\r\n\r\n", secret);
    };
    auto r = call("GET /intents?id=b1");
    check(r.status == 200, "đọc được thao tác treo");
    for (const char* part : {R"("id":"b1")", R"("stopped":true)", R"("intent":"eco-2-1-9-buy-item")", R"("operation":"economy.buy")",
                             R"("status":"indeterminate")", R"("at_ms":1798198285515)", R"("before":"item=128;why=\"x\"")",
                             R"("receipt":"connection lost; no replay")"})
        check(has(r.body, part), std::string("GET /intents thiếu ") + part);
    store.record.desired = "online";
    check(has(call("GET /intents?id=b1").body, R"("stopped":false)"), "bot đang bật thì stopped=false");
    store.record.desired = "offline";

    r = call("GET /intents/history?id=b1&limit=20");
    check(r.status == 200 && store.limit == 20, "đọc lịch sử với limit");
    const auto released = r.body.find(R"("action":"intent_released")"), quarantined = r.body.find(R"("action":"quarantined")");
    check(released != std::string::npos && quarantined != std::string::npos && released < quarantined, "gộp hai loại, mới trước");
    check(has(r.body, R"("detail":{"reason":"kẹt","worker":"wk1","intents":[]})") && has(r.body, R"("at_ms":100)"), "lý do cách ly nguyên văn");

    const std::string release = "POST /intents/release?id=b1&intent=eco-2-1-9-buy-item&actor=huy%40127.0.0.1&note=da+xem+tui";
    r = call(release);
    check(r.status == 200 && has(r.body, R"("released":"eco-2-1-9-buy-item")"), "gỡ được");
    check(store.releases.size() == 1 && store.releases[0].bot == "b1" && store.releases[0].intent_id == "eco-2-1-9-buy-item" &&
              store.releases[0].actor == "huy@127.0.0.1" && store.releases[0].note == "da xem tui",
          "chuyển nguyên văn người gỡ và ghi chú cho Store");
    store.answer = c::ReleaseOutcome::running;   check(call(release).status == 409, "bot chưa dừng: 409");
    store.answer = c::ReleaseOutcome::invalid;   check(call(release).status == 422, "thiếu người gỡ hoặc ghi chú: 422");
    store.answer = c::ReleaseOutcome::not_found; check(call(release).status == 404, "không còn ý định đó: 404");

    const auto before = store.releases.size();
    check(call("GET /intents?id=nobody").status == 404 && call("GET /intents/history?id=nobody").status == 404 &&
              call("POST /intents/release?id=nobody&intent=x&actor=a&note=b").status == 404, "bot lạ: 404");
    check(call(release, false).status == 401, "không có token: 401");
    check(call("GET /intents/release?id=b1&intent=x&actor=a&note=b").status == 404, "gỡ chỉ nhận POST");
    check(store.releases.size() == before, "các request bị từ chối không tới Store::release_intent");
    if (failures) { std::cerr << "manager-release-criteria=FAIL " << failures << "\n"; return 1; }
    std::cout << "manager-release-criteria=PASS\n";
    return 0;
}
