// Tiêu chí xong của contract thao tác treo cho persistence (KiemTheMobile#250; store.hpp, open_intents và release_intent).
// Chỉ build khi bật -DKTMBOT_RECONCILE_CRITERIA=ON; PR cài đặt bỏ cờ. Chỉ dùng contract: open_store và Store.
#include "../contract/persistence.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>

namespace c = ktmbot::contracts;
static void req(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int main() {
    char name[] = "/tmp/ktmbot-release-XXXXXX";
    if (!mkdtemp(name)) return 1;
    const std::string path = std::string(name) + "/bots.sqlite";
    try {
        auto store = ktmbot::persistence::open_store(path);
        store->register_bot({"b1", "qa", "g", "acc1", "eco"});
        req(store->update_role("b1", 7), "gán role");
        store->desired("b1", "online");
        auto lease = store->acquire("b1", "wk1", 60000, 100);
        const c::SessionIdentity old{"b1", "qa", 7, std::uint64_t(lease.epoch), 3};
        const c::ProtocolRequest request{old, "economy.buy", "eco-1-3-9-buy-item", 5000, true};
        req(store->open_intents("b1").empty(), "chưa có ý định treo");
        req(store->start_gameplay_intent(request, lease, "item=128;before-count=0"), "ghi ý định");

        auto open = store->open_intents("b1");
        req(open.size() == 1 && open[0].phase == c::RequestPhase::pending, "ý định pending cũng là ý định treo");
        req(store->finish_gameplay_intent({request, c::RequestPhase::indeterminate}, old, lease, "mất kết nối", false), "đóng indeterminate");
        open = store->open_intents("b1");
        req(open.size() == 1, "một ý định treo");
        const auto& o = open[0];
        req(o.request.valid() && c::same_authority(o.request.session, old) && o.request.capability_id == "economy.buy" &&
                o.request.intent_id == request.intent_id && o.request.has_side_effect,
            "đủ quyền của phiên cũ để đóng qua finish_gameplay_intent");
        req(o.phase == c::RequestPhase::indeterminate && o.before_state == "item=128;before-count=0" &&
                o.receipt == "mất kết nối" && o.at_ms > 0,
            "nguyên văn before_state, receipt và thời điểm");
        req(store->open_intents("nobody").empty(), "bot lạ thì rỗng");

        const c::IntentRelease ok{"b1", request.intent_id, "huy@127.0.0.1", "đã xem túi: chưa có món 128"};
        auto refused = [&](c::ReleaseOutcome want, c::IntentRelease r, const char* why) {
            const auto audits = store->audit_count();
            req(store->release_intent(r) == want, why);
            req(store->open_intents("b1").size() == 1 && store->audit_count() == audits, "từ chối thì không ghi gì");
        };
        refused(c::ReleaseOutcome::running, ok, "đang online và còn lease");
        store->desired("b1", "offline");
        refused(c::ReleaseOutcome::running, ok, "đã tắt nhưng worker còn giữ lease");
        store->release("b1", lease);
        store->desired("b1", "online");
        refused(c::ReleaseOutcome::running, ok, "không còn lease nhưng đang được đặt online");
        store->desired("b1", "offline");
        auto bad = ok; bad.actor.clear(); refused(c::ReleaseOutcome::invalid, bad, "thiếu người gỡ");
        bad = ok; bad.actor = std::string(65, 'a'); refused(c::ReleaseOutcome::invalid, bad, "người gỡ quá dài");
        bad = ok; bad.actor = "huy\nx"; refused(c::ReleaseOutcome::invalid, bad, "ký tự điều khiển");
        bad = ok; bad.note.clear(); refused(c::ReleaseOutcome::invalid, bad, "thiếu ghi chú");
        bad = ok; bad.note = std::string(501, 'a'); refused(c::ReleaseOutcome::invalid, bad, "ghi chú quá dài");
        bad = ok; bad.intent_id = "eco-1-3-8-buy-item"; refused(c::ReleaseOutcome::not_found, bad, "sai mã ý định");
        bad = ok; bad.bot = "nobody"; refused(c::ReleaseOutcome::not_found, bad, "bot lạ");

        req(store->release_intent(ok) == c::ReleaseOutcome::released, "gỡ được khi bot đã dừng");
        req(store->open_intents("b1").empty() && store->unresolved_intents("b1").empty(), "không còn treo");
        const auto rows = store->audits("intent_released", "b1", 10);
        req(rows.size() == 1 && rows[0].at_ms > 0, "một dòng audit có giờ");
        for (const char* part : {R"("actor":"huy@127.0.0.1")", R"("note":"đã xem túi: chưa có món 128")", R"("intent":"eco-1-3-9-buy-item")",
                                 R"("operation":"economy.buy")", R"("status":"indeterminate")", R"("before":"item=128;before-count=0")",
                                 R"("receipt":"mất kết nối")"})
            req(has(rows[0].detail, part), part);
        req(store->release_intent(ok) == c::ReleaseOutcome::not_found, "gỡ lần hai: không còn gì để gỡ");

        // Gỡ xong thì bot làm được thao tác mới, và mở lại DB vẫn vậy.
        auto again = ktmbot::persistence::open_store(path);
        again->desired("b1", "online");
        lease = again->acquire("b1", "wk2", 60000, 100);
        const c::SessionIdentity now{"b1", "qa", 7, std::uint64_t(lease.epoch), 1};
        req(again->start_gameplay_intent({now, "b1.move", "main-2-1-1-move", 5000, true}, lease, "map=1"), "thao tác mới được nhận");
        req(!again->finish_gameplay_intent({request, c::RequestPhase::confirmed, true, true}, now, lease, "server", true),
            "ý định đã gỡ không đóng lại được");
    } catch (const std::exception& e) {
        std::cerr << "persistence-release-criteria=FAIL " << e.what() << "\n";
        return 1;
    }
    std::cout << "persistence-release-criteria=PASS\n";
    return 0;
}
