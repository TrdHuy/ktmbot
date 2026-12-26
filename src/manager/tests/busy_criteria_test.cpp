// Tiêu chí xong của contract kho bận ở manager (KiemTheMobile#275; AGENTS.md, "Kho bận"). Chỉ dùng contract: handle_request với
// Store giả ném StoreBusy.
#include "../contract/manager.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
static int failures = 0;
static void check(bool ok, const std::string& why) { if (!ok) { ++failures; std::cerr << "FAIL: " << why << "\n"; } }

struct FakeStore : c::Store {
    c::BotRecord record{"b1", "qa", "", "acc01", "eco", "offline", "offline", 7};
    int busy = 0, calls = 0;                    // số lần desired còn ném StoreBusy; số lần được gọi
    bool broken = false;
    void register_bot(const c::BotRecord&) override {}
    std::optional<c::BotRecord> bot(const std::string& id) override { return id == record.id ? std::optional(record) : std::nullopt; }
    std::vector<c::BotRecord> bots(const std::string&) override { return {record}; }
    void desired(const std::string&, const std::string& v) override {
        ++calls;
        if (broken) throw std::runtime_error("Bot does not exist");
        if (busy > 0) { --busy; throw c::StoreBusy("database is locked"); }
        record.desired = v;
    }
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
    std::vector<c::OpenIntent> open_intents(const std::string&) override { return {}; }
};

int main() {
    using clock = std::chrono::steady_clock;
    const std::string secret = "s3cret-token";
    const auto start = [&](FakeStore& store) {
        return ktmbot::manager::handle_request(store, "POST /start?id=b1 HTTP/1.1\r\nAuthorization: Bearer " + secret +
                                                          "\r\nContent-Length: 0\r\n\r\n", secret);
    };
    {
        FakeStore store;
        store.busy = 2;
        const auto r = start(store);
        check(r.status == 200 && store.calls == 3 && store.record.desired == "online", "bận ngắn: tự làm lại rồi trả 200");
    }
    {
        FakeStore store;
        store.busy = 1 << 30;
        const auto begin = clock::now();
        const auto r = start(store);
        check(r.status == 503 && r.body == R"({"error":"kho đang bận, thử lại"})", "bận mãi: 503, nhận " + std::to_string(r.status) + " " + r.body);
        check(store.calls > 1 && clock::now() - begin < std::chrono::seconds(2) && store.record.desired == "offline", "làm lại có giới hạn, chưa ghi gì");
    }
    {
        FakeStore store;
        store.broken = true;
        const auto r = start(store);
        check(r.status == 400 && store.calls == 1, "lỗi khác: 400 như cũ, không làm lại");
    }
    if (failures) return 1;
    std::cout << "manager-busy-criteria PASS\n";
    return 0;
}
