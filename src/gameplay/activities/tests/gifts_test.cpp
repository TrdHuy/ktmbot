// Nhận quà hằng ngày (KiemTheMobile#386), phần contract giao cho PR cài đặt ngoài gifts_criteria_test.cpp: ý định gift.claim đóng được trong
// nhật ký như kho thật đòi, không bao giờ treo (chết, đổi map, bị đánh, gửi lỗi), log gift=GOT và gift=STATE. Dữ liệu trang là dữ liệu test.
#include "../contract/gifts.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>

namespace a = ktmbot::gameplay::activities;
using t::check; using t::I;
using P = t::c::RequestPhase;

struct Log {
    std::ostringstream text; std::streambuf* old;
    Log() : old(std::cout.rdbuf(text.rdbuf())) {}
    ~Log() { std::cout.rdbuf(old); }
    int count(const std::string& what) const { int n = 0; const auto s = text.str(); for (auto i = s.find(what); i != s.npos; i = s.find(what, i + 1)) ++n; return n; }
};

// Kho và server giả. Kho nhận mỗi lúc một ý định và chỉ đóng theo luật Store::finish_gameplay_intent. reply: trả lời của các gói nhận quà,
// rỗng là im lặng.
struct Game {
    t::World w;
    std::unique_ptr<ktmbot::gameplay::Capability> gifts = a::make_gifts();
    std::vector<t::c::ProtocolRequest> open; std::vector<std::string> before, ids, closed;
    std::vector<int> sent;
    bool send_claims = true;
    int seconds = 100, online = 0, days = 1, login = 1, total_days = 0, total = 0, flags = 0, used = 0;
    I hp = 100, map = 1, level = 50;
    std::function<std::string(int)> reply;

    Game() {
        auto schema = t::s::build_schema({{"award_item", "int int int", {}}, {"every_day_on_line", "int int *award_item", {}},
            {"every_day_on_line_event", "text bool *every_day_on_line int int text", {}}, {"roll_award_item", "int int int", {}},
            {"seven_days_login_item", "*roll_award_item int int", {}}, {"seven_days_login", "*seven_days_login_item text bool int int text", {}},
            {"gift", "int int text", {}}, {"total_day_login_series", "*gift text bool int int", {}},
            {"level_up_item", "int int text", {}}, {"level_up_gift_config", "*level_up_item *int", {}}});
        check(schema.has_value(), "schema"); w.schema = *schema;
        gifts->set_behavior_config(fixture::behavior()); role();
    }
    void role() {
        t::s::List goods;
        for (I i = 0; i < used; ++i) goods.push_back({t::s::Object{{1, {i + 1}}, {2, {I(700)}}, {3, {I(-1)}}, {7, {I(0)}}, {9, {I(1)}}, {11, {i}}}});
        w.receiver.world.bind({{1, {I(17)}}, {4, {I(1)}}, {5, {level}}, {12, {map}}, {16, {hp}}, {17, {I(100)}}, {25, {I(100)}}, {27, {goods}}});
    }
    bool finish(const t::c::ProtocolOutcome& o, const std::string& receipt) {
        const auto it = std::ranges::find_if(open, [&](const auto& q) { return q.intent_id == o.request.intent_id; });
        if (it == open.end()) return false;
        if (o.phase != P::indeterminate && (!o.server_observed || !o.postcondition_verified || receipt.empty())) return false;
        if (o.phase != P::indeterminate && o.phase != P::confirmed && o.phase != P::rejected) return false;
        closed.push_back(o.phase == P::confirmed ? "được" : o.phase == P::rejected ? "từ chối" : "chưa rõ");
        open.erase(it);
        return true;
    }
    template<class F> auto with(F&& f) {
        const t::c::CoreStateView view{w.id, &w.receiver.world, w.now, false};
        const t::c::WorkerBudget budget{w.id, 1, 0, 4096, 1, true, true, true};
        const t::c::StartIntent start = [&](const t::c::ProtocolRequest& q, const std::string& b) {
            const bool token = q.intent_id.size() <= 64 && q.intent_id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos;
            check(q.valid() && q.has_side_effect && token && q.capability_id == "gift.claim", "ý định đúng dạng kho nhận: " + q.intent_id);
            check(std::ranges::find(ids, q.intent_id) == ids.end(), "mã ý định không lặp");
            if (!open.empty()) return false;
            open.push_back(q); before.push_back(b); ids.push_back(q.intent_id); return true; };
        const t::c::FinishIntent finish_intent = [&](const t::c::ProtocolOutcome& o, const t::c::SessionIdentity&, const std::string& r, bool) { return finish(o, r); };
        const t::c::Send send = [&](int command, std::span<const std::uint8_t>) {
            const bool claim = command == 542 || command == 544 || command == 554 || command == 635;
            check(claim || command == 541 || command == 543 || command == 553 || command == 634, "không gửi gói nào khác: " + std::to_string(command));
            if (claim && !send_claims) return false;
            sent.push_back(command); return true; };
        t::c::GameIo io{view, budget, w.receiver, w.schema, w.now, start, finish_intent, send};
        return f(io);
    }
    void observe(int command, t::s::Bytes body) {
        const t::s::Frame frame{command, std::move(body)};
        const auto ev = w.receiver.world.receive(frame, w.schema, true, I(w.now));
        with([&](t::c::GameIo& io) { gifts->observe(frame, ev, io); return 0; });
    }
    void text(int command, const std::string& body) { observe(command, t::s::Bytes(body.begin(), body.end())); }
    void page(int command) {
        const auto row = [](I x, I y, t::s::Value z) { return t::s::Value{t::s::Object{{1, {x}}, {2, {y}}, {3, std::move(z)}}}; };
        const t::s::Value prize{t::s::List{row(184, 1, {I(100)})}};
        t::s::List rows; t::s::Object body; std::string_view form;
        if (command == 541) {
            I id = 0; for (I at : {180, 600, 1200, 2400}) rows.push_back(row(++id, at, prize));
            form = "every_day_on_line_event"; body = {{2, {true}}, {3, {rows}}, {4, {I(seconds)}}, {5, {I(online)}}};
        } else if (command == 543) {
            for (I i = 1; i <= 7; ++i) rows.push_back({t::s::Object{{1, prize}, {2, {i}}, {3, {i}}}});
            form = "seven_days_login"; body = {{1, {rows}}, {3, {true}}, {4, {I(days + 1)}}, {5, {I(login)}}};
        } else if (command == 553) {
            I id = 0; for (I at : {1, 7, 14}) rows.push_back(row(++id, at, {std::string("185,5")}));
            form = "total_day_login_series"; body = {{1, {rows}}, {3, {true}}, {4, {I(total_days)}}, {5, {I(total)}}};
        } else {
            rows.push_back(row(1, 90, {std::string("389,2|538,5")}));
            form = "level_up_gift_config"; body = {{1, {rows}}, {2, {t::s::List{{I(flags)}}}}};
        }
        auto bytes = t::s::encode_message(w.schema, form, body); check(bytes.has_value(), "gói trang quà");
        observe(command, std::move(*bytes));
    }
    t::c::TickResult step(std::uint64_t ms = 1000) {
        w.now += ms; seconds += int(ms / 1000);
        const auto had = sent.size();
        const auto r = with([&](t::c::GameIo& io) { return gifts->tick(io); });
        check(r != t::c::TickResult::failed, "quà không bao giờ làm bot dừng");
        if (sent.size() == had) return r;
        const int command = sent.back();
        if (command == 541 || command == 543 || command == 553 || command == 634) page(command);
        else if (reply) if (const auto body = reply(command); !body.empty()) text(command, body);
        return r;
    }
    void run(int seconds_) { for (int i = 0; i < seconds_; ++i) (void)step(); }
    void until_claim() { for (int i = 0; i < 60 && open.empty(); ++i) (void)step(); check(open.size() == 1 && gifts->status().busy, "đang chờ trả lời"); }
    int count(int command) const { return int(std::ranges::count(sent, command)); }
    std::string answer(int command) {   // server cho nhận
        if (command == 542) return "17:1:" + std::to_string(++online) + ":" + std::to_string(seconds) + ":184,1";
        if (command == 544) return "17:1:" + std::to_string(++login) + ":2:187,2";
        if (command == 554) { for (int i = 1; i <= 3; ++i) if (!(total >> i & 1)) { total |= 1 << i; return "17:" + std::to_string(i) + ":1"; } }
        flags |= 1 << 3; return "1:1";
    }
};

static void journal() {
    Game g; g.total_days = 1; g.until_claim();
    check(g.before == std::vector<std::string>{"page=553;id=1"}, "before_state: " + g.before.front());
    g.run(20);
    check(g.closed == std::vector<std::string>{"từ chối"} && g.open.empty(), "im lặng: kho đóng được ý định, không treo");
    Game n; n.total_days = 1; n.reply = [](int) { return "17:1:-2"; }; n.run(30);
    check(n.closed == std::vector<std::string>{"từ chối"} && n.count(554) == 1, "server từ chối: kho đóng được, thôi trang");
}

// Lệnh đang chờ phải nhả ngay khi chết, bị đánh, đổi map; sau đó hỏi lại trang rồi mới nhận.
static void never_hangs() {
    for (const int why : {0, 1, 2}) {
        Game g; g.total_days = 1; g.until_claim();
        if (why == 0) g.hp = 0; else if (why == 1) g.hp = 60; else g.map = 2;
        g.role();
        check(g.step(50) == t::c::TickResult::idle && g.open.empty() && !g.gifts->status().busy, "nhả ngay ở nhịp đó, ca " + std::to_string(why));
        check(g.closed == std::vector<std::string>{"từ chối"}, "đóng được trong kho, ca " + std::to_string(why));
        const int asked = g.count(553);
        g.run(10); check(g.count(554) == 1 && g.count(553) == asked, "không nhận dồn ngay sau khi nhả, ca " + std::to_string(why));
        g.reply = [&](int command) { return g.answer(command); };
        if (why == 0) {
            const auto n = g.sent.size(); g.run(60); check(g.sent.size() == n, "đang chết thì không gửi gì");
            g.hp = 100; g.role();
        }
        g.run(40);
        check(g.count(553) > asked && g.closed.back() == "được" && g.count(554) == 2, "hỏi lại trang rồi nhận được, ca " + std::to_string(why));
    }
    Game s; s.total_days = 1; s.send_claims = false; s.run(10);
    check(s.closed == std::vector<std::string>{"từ chối"} && s.open.empty(), "gửi lỗi: đóng ngay, không treo");
    Game b; b.total_days = 1; b.until_claim();
    b.with([&](t::c::GameIo& io) { b.gifts->interrupted(io.finish); return 0; });
    check(b.closed == std::vector<std::string>{"chưa rõ"} && !b.gifts->status().busy, "mất kết nối: chưa rõ");
}

// Sang ngày đúng lúc đang chờ trả lời: lời từ chối của ngày cũ không khóa trang của ngày mới.
static void new_day_in_flight() {
    Game g; g.total_days = 1; g.until_claim();
    g.text(833, "639000000000000000"); g.text(554, "17:1:-1");
    g.reply = [&](int command) { return g.answer(command); };
    g.run(20); check(g.count(554) == 2 && g.closed.back() == "được", "vẫn hỏi lại và nhận");
}

static void logs() {
    Log log; Game g; g.seconds = 200; g.total_days = 1; g.level = 90; g.role(); g.reply = [&](int command) { return g.answer(command); };
    g.run(60);
    check(log.count("gift=GOT page=online id=1 item=184 count=1\n") == 1, "GOT quà quay, món từ trả lời:\n" + log.text.str());
    check(log.count("gift=GOT page=total id=1 item=185 count=5\n") == 1, "GOT quà mốc, món từ trang");
    check(log.count("gift=GOT page=level id=1 item=389|538 count=2|5\n") == 1, "GOT nhiều món");
    check(log.count("gift=STATE page=online claimed=1 total=4 wait=time next_ms=") == 1, "online chờ mốc 2, ghi một lần");
    const auto at = log.text.str().find("claimed=1 total=4 wait=time next_ms="); const auto left = std::stoll(log.text.str().substr(at + 36));
    check(left > 380000 && left <= 400000, "còn lại tới mốc 600 giây: " + std::to_string(left));
    check(log.count("gift=STATE page=login claimed=1 total=7 wait=time next_ms=0\n") == 1, "đăng nhập chờ ngày sau");
    check(log.count("gift=STATE page=level claimed=1 total=1 wait=none next_ms=0\n") == 1, "nhận hết: none");
    const int lines = log.count("gift=STATE"); g.run(120); check(log.count("gift=STATE") == lines, "không đổi thì không ghi thêm");

    Log full; Game b; b.seconds = 5000; b.used = 95; b.role(); b.reply = [&](int command) { return b.answer(command); }; b.run(30);
    check(full.count("gift=STATE page=online claimed=0 total=4 wait=bag next_ms=0 free=5 need=10\n") == 1 && b.count(542) == 0, "túi thiếu ô:\n" + full.text.str());
    b.used = 93; b.role(); b.run(10); check(full.count("page=online claimed=0 total=4 wait=bag") == 1, "số ô vừa đổi: chưa ghi");
    b.run(50); check(full.count("page=online claimed=0 total=4 wait=bag next_ms=0 free=7 need=10\n") == 1, "đủ kGiftBagLogMs thì ghi số ô mới");
    b.run(130); check(full.count("page=online claimed=0 total=4 wait=bag") == 2, "số ô không đổi thì không ghi lại");
    Log more; Game m; m.total_days = 1; m.reply = [](int) { return "17:1:-3"; }; m.run(30);
    check(more.count("gift=STATE page=total claimed=0 total=3 wait=bag next_ms=0 free=100 need=101\n") == 1, "server đếm khác bot: need là số ô phải có\n" + more.text.str());
    Log quiet; Game q; q.total_days = 1; q.reply = [](int) { return ""; }; q.run(40);
    check(quiet.count("gift=STATE page=total claimed=0 total=3 wait=silent next_ms=0\n") == 1, "im lặng:\n" + quiet.text.str());
    Log refused; Game r; r.total_days = 1; r.reply = [](int) { return "17:1:-1"; }; r.run(30);
    check(refused.count("gift=STATE page=total claimed=0 total=3 wait=refused next_ms=0\n") == 1, "bị từ chối:\n" + refused.text.str());
}

int main() {
    try { journal(); never_hangs(); new_day_in_flight(); logs(); }
    catch (const std::exception& e) { std::cerr << "gifts=FAIL " << e.what() << "\n"; return 1; }
    std::cout << "gifts=PASS " << t::checks << "\n"; return 0;
}
