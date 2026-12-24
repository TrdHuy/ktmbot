// Tiêu chí xong của contract "luôn ở trong game" cho Mover (owner chốt 24/12/2026). Chỉ build khi bật
// -DKTMBOT_IN_GAME_CRITERIA=ON; PR cài đặt bỏ cờ cho test này.
//
// Như client thật (PlayZone_Network.cs:599-614, 4210-4223): server đổi map bằng 123, client đặt map và tọa độ từ gói
// đó rồi tải map, gửi 106, 124 trên cùng socket. Mover xác nhận chặng cổng / Xa Phu ngay trong phiên (cùng thế hệ kết
// nối), không chờ đăng nhập lại. Không có 123 thì chờ thêm stuck_reload_timeout_ms rồi bỏ chặng, tìm lại đường; không
// bao giờ dừng hẳn chỉ vì thế. Server tự chuyển map thì Mover không failed.
#include "../contract/movement.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;

static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra = "") {
    return fixture::behavior(R"({"decision_ms":500,"move_wait_ms":10000,"reply_ms":3000,"search_limit":2000,)"
        R"("max_waypoints":64,"origin_tolerance":20,"arrival_tolerance":10,"stuck_recovery":false)" +
        (extra.empty() ? "" : "," + extra) + "}");
}
static std::unique_ptr<g::Mover> mover(std::shared_ptr<const c::GameData> d, const std::string& extra = "") {
    auto m = g::movement::make_mover(std::move(d)); m->set_behavior_config(cfg(extra)); return m;
}
// Như mover_test.cpp: map 6 có Xa Phu 3698 sang map 1, cổng 1 -> 38 (cổng 8 ở (400,100), cửa ra (100,100)).
static std::shared_ptr<Data> travel_data() {
    auto d = std::make_shared<Data>(); d->add_map(6); d->add_map(1); d->add_map(38); d->add_map(101);
    d->gate_list.push_back({6, 1, {400, 100}, 60, 101, {100, 100}});
    d->gate_list.push_back({101, 2, {400, 100}, 60, 38, {100, 100}});
    d->gate_list.push_back({1, 8, {400, 100}, 60, 38, {100, 100}});
    d->monsters.push_back({38, 2204, 15, "Quái bãi", true, {{{300, 300}, 100, 5}}});
    d->monsters.push_back({101, 3000, 60, "Quái mạnh", true, {{{300, 300}, 100, 5}}});
    d->npc_spots.push_back({6, 3698, {120, 100}});
    c::NpcService xa; xa.kind = c::NpcServiceKind::travel; xa.script = 13; xa.npc = 3698; xa.map = 6; xa.selections = {102, 1};
    xa.to_map = 1; xa.arrive = {100, 100};
    d->service_list.push_back(xa);
    return d;
}
static s::Schema travel_schema() {
    auto schema = s::build_schema({
        {"dialog_item_selection_info", "int int int", {}},
        {"c2_g_lua_npcdialog", "int int int dialog_item_selection_info %text", {}},
        {"g2_c_lua_npcdialog", "int int text %text *dialog_item_selection_info bool %text", {}},
        {"scmap_change", "int int int int int int int uint", {}}});
    if (!schema) throw std::runtime_error("schema");
    return *schema;
}
struct Log {
    std::ostringstream text; std::streambuf* old = std::cout.rdbuf(text.rdbuf());
    ~Log() { std::cout.rdbuf(old); }
    bool has(const std::string& x) const { return text.str().find(x) != std::string::npos; }
};
static void receive(World& w, g::Capability& m, int command, s::Bytes body) {
    auto ev = w.receiver.world.receive({command, body}, w.schema, true);
    w.with([&](c::GameIo& io) { m.observe({command, body}, ev, io); return 0; });
}
static void message(World& w, g::Capability& m, int command, const char* layout, s::Object fields) {
    auto body = s::encode_message(w.schema, layout, fields); check(bool(body), std::string("encode ") + layout);
    receive(w, m, command, *body);
}
static void dialog(World& w, g::Capability& m, I conversation, s::Object choices) {
    message(w, m, 50005, "g2_c_lua_npcdialog", {{1, {conversation}}, {2, {I(7)}}, {3, {std::string("Xa Phu")}}, {4, {std::move(choices)}}, {7, {s::Object{}}}});
}
// 123 thành công (ErrorCode -1) như server ClientManager.ChangeMap gửi (ClientManager.cs:2067-2100).
static void map_change(World& w, g::Capability& m, I teleport, I map, I x, I y, I attempt = 0) {
    message(w, m, 123, "scmap_change", {{1, {I(17)}}, {2, {teleport}}, {3, {map}}, {4, {x}}, {5, {y}}, {6, {I(0)}}, {7, {I(-1)}}, {8, {attempt}}});
}

// Xa Phu: 162 -> 123 -> đổi map; region_entered xác nhận ngay, cùng thế hệ, chặng sau ở nhịp kế.
static void travel_confirms_in_session() {
    Log log; World w; w.schema = travel_schema(); w.receiver.context.active = true; w.bind(6, 120, 100, {}, 12);
    w.receiver.world.population.residents[7] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(7)}}, {2, {I(3698)}}, {5, {I(120)}}, {6, {I(100)}}});
    auto m = mover(travel_data()); w.tick(*m);
    check(m->go({38, {100, 100}, 0, "task=137 hunt"}), "tới được map 38");
    w.tick(*m);
    dialog(w, *m, 1, {{-102, {std::string("Tân Thủ Thôn")}}});
    w.tick(*m, 600);
    dialog(w, *m, 2, {{-1, {std::string("Vân Trung Trấn")}}});
    w.tick(*m, 600);
    const std::string notice = "17:1:100:100:0:0";
    receive(w, *m, 162, s::Bytes(notice.begin(), notice.end()));
    w.tick(*m);
    check(w.sent.back() == 123, "trả lời 162 bằng 123");
    map_change(w, *m, -1, 1, 100, 100);
    const auto generation = w.id.connection_generation;
    auto entry = m->region_entry();
    check(entry && entry->destination_map == 1 && entry->cause == "travel", "region_entry: map 1, cause travel");
    check(w.with([&](c::GameIo& io) { return m->region_entered(io); }), "region_entered: đúng lần đổi map đang chờ");
    for (int i = 0; i < 3 && !w.confirmed; ++i) w.tick(*m);
    check(w.id.connection_generation == generation, "không có phiên mới");
    check(w.confirmed == 1 && w.indeterminate == 0, "xác nhận chặng NPC trong phiên, không indeterminate");
    check(log.has("main-travel=PASS npc=3698 from=6 to=1"), "log main-travel=PASS");
    for (int i = 0; i < 3 && !log.has("main-route=PLAN maps=1>38"); ++i) w.tick(*m);
    check(log.has("main-route=PLAN maps=1>38 legs=gate"), "nhịp sau đi tiếp chặng cổng 1 -> 38");
}

// Cổng: 123 đúng cửa ra; region_entered xác nhận ngay, tới đích thì done, cùng thế hệ.
static void portal_confirms_in_session() {
    Log log; World w; w.schema = travel_schema(); w.receiver.context.active = true; w.bind(1, 400, 100, {}, 12);
    auto m = mover(travel_data()); w.tick(*m);
    check(m->go({38, {100, 100}, 0, "task=1"}), "tới được map 38 qua cổng 8");
    check(w.tick(*m) == c::TickResult::working && w.sent == std::vector<int>{123}, "đứng ở tâm cổng: gửi 123");
    map_change(w, *m, 8, 38, 100, 100, 1);
    auto entry = m->region_entry();
    check(entry && entry->destination_map == 38 && entry->cause == "portal", "region_entry: map 38, cause portal");
    check(w.with([&](c::GameIo& io) { return m->region_entered(io); }), "region_entered: đúng cổng đang chờ");
    c::TickResult r = c::TickResult::working;
    for (int i = 0; i < 3 && r != c::TickResult::done; ++i) r = w.tick(*m);
    check(r == c::TickResult::done && m->arrived(), "tới đích ngay trong phiên");
    check(w.confirmed == 1 && w.indeterminate == 0 && w.reconciled.size() == 1 && !w.reconciled[0], "confirmed, không phải đối chiếu phiên mới");
    check(log.has("main-portal=PASS"), "log main-portal=PASS");
}

// Không có 123: chờ thêm stuck_reload_timeout_ms trong phiên, rồi bỏ chặng (indeterminate, REJECTED no-map-change),
// thử lại tối đa stuck_max_repaths lần; hết lượt thì bỏ mục tiêu có lý do. Không bao giờ failed.
static void portal_without_reply_stays_in_session() {
    Log log; World w; w.schema = travel_schema(); w.receiver.context.active = true; w.bind(1, 400, 100, {}, 12);
    auto m = mover(travel_data(), R"("stuck_recovery":true,"stuck_max_repaths":1,"stuck_retry_ms":250,"stuck_reload_timeout_ms":2000)");
    w.tick(*m);
    check(m->go({38, {100, 100}, 0, "task=1"}) && w.tick(*m) == c::TickResult::working, "gửi 123");
    check(w.tick(*m, 3500) != c::TickResult::failed && w.indeterminate == 0 && m->status().busy,
          "quá reply_ms nhưng chưa quá stuck_reload_timeout_ms: còn chờ trong phiên");
    const auto r = w.tick(*m, 2000);
    check(r != c::TickResult::failed && w.indeterminate == 1, "hết chờ thêm: đóng indeterminate, không failed");
    check(log.has("main-portal=REJECTED") && log.has("reason=no-map-change"), "log REJECTED no-map-change");
    for (int i = 0; i < 4 && std::count(w.sent.begin(), w.sent.end(), 123) < 2; ++i)
        check(w.tick(*m, 300) != c::TickResult::failed, "chờ thử lại: không failed");
    check(std::count(w.sent.begin(), w.sent.end(), 123) == 2 && w.started == 2, "thử lại cổng trong phiên với ý định mới");
    c::TickResult last = c::TickResult::working;
    for (int i = 0; i < 6; ++i) { last = w.tick(*m, 2000); check(last != c::TickResult::failed, "lần hai không có 123: không failed"); }
    check(last == c::TickResult::idle && !m->status().busy && !m->arrived() && !m->status().reason.empty(),
          "hết stuck_max_repaths: bỏ mục tiêu, có lý do");
    check(std::count(w.sent.begin(), w.sent.end(), 123) == 2, "không gửi lại quá số lần");
}

// Server tự chuyển map (không có chặng nào chờ): region_entered false, Mover vẫn chạy, không failed.
static void unexpected_map_change_is_not_fatal() {
    Log log; World w; w.schema = travel_schema(); w.receiver.context.active = true; w.bind(1, 120, 100, {}, 12);
    auto m = mover(travel_data()); w.tick(*m);
    map_change(w, *m, -1, 38, 100, 100);
    check(!m->region_entry(), "không chờ lần đổi map này");
    check(!w.with([&](c::GameIo& io) { return m->region_entered(io); }), "region_entered false");
    check(w.tick(*m) != c::TickResult::failed, "không failed");
    check(m->go({38, {100, 100}, 0, "task=1"}), "nhận mục tiêu mới từ map mới");
    c::TickResult r = c::TickResult::working;
    for (int i = 0; i < 3 && r != c::TickResult::done; ++i) r = w.tick(*m);
    check(r == c::TickResult::done, "đang ở đích trên map mới");
}

int main() {
    try {
        travel_confirms_in_session();
        portal_confirms_in_session();
        portal_without_reply_stays_in_session();
        unexpected_map_change_is_not_fatal();
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << "\n";
        return 1;
    }
    std::cout << "movement in-game criteria PASS checks=" << checks << "\n";
    return 0;
}
