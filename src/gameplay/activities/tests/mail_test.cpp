// Nhận thư có quà (KiemTheMobile#454) với server giả: đúng điều kiện của KT_TCPHandler_Mail.cs, kho chỉ đóng ý định theo luật
// Store::finish_gameplay_intent. Các trang Phúc Lợi tắt (gift_claim) để chỉ thấy gói thư. Vật phẩm là dữ liệu test.
#include "../contract/gifts.hpp"
#include "../contract/mail.hpp"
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
struct Letter { std::vector<std::pair<I, I>> goods; I money = 0; bool left = true; };

struct Game {
    t::World w;
    std::shared_ptr<t::Data> data = std::make_shared<t::Data>();
    std::unique_ptr<ktmbot::gameplay::Capability> gifts;
    std::map<I, Letter> letters;
    std::vector<t::c::ProtocolRequest> open; std::vector<std::string> before, closed;
    std::vector<int> sent; std::vector<std::string> bodies; std::vector<std::uint64_t> at;
    I used = 0, hp = 100, map = 1;
    bool mute = false, send_claims = true; int code = 1;   // code khác 1: server trả mã đó thay vì cho nhận

    explicit Game(const std::string& config = R"({"gift_claim":false})", bool with_data = true) {
        auto schema = t::s::build_schema({{"goods_data", "int int int int text text int text int int int int int %text", {}},
            {"mail_data", "int int text text int text text int int int text text int int *goods_data", {}}, {"mail", "*mail_data", {}}});
        check(schema.has_value(), "schema"); w.schema = *schema;
        data->item_list[1026].stack = 100; data->item_list[590].stack = 1;
        gifts = a::make_gifts(with_data ? data : nullptr); gifts->set_behavior_config(fixture::behavior(config)); role();
    }
    void role() {
        t::s::List goods;
        for (I i = 0; i < used; ++i) goods.push_back({t::s::Object{{1, {i + 1}}, {2, {I(700)}}, {3, {I(-1)}}, {7, {I(0)}}, {9, {I(1)}}, {11, {i}}}});
        w.receiver.world.bind({{1, {I(17)}}, {4, {I(1)}}, {5, {I(50)}}, {12, {map}}, {16, {hp}}, {17, {I(100)}}, {25, {I(100)}}, {27, {goods}}});
    }
    template<class F> auto with(F&& f) {
        const t::c::CoreStateView view{w.id, &w.receiver.world, w.now, false};
        const t::c::WorkerBudget budget{w.id, 1, 0, 4096, 1, true, true, true};
        const t::c::StartIntent start = [&](const t::c::ProtocolRequest& q, const std::string& b) {
            check(q.valid() && q.has_side_effect && q.capability_id == "mail.claim" && q.intent_id.size() <= 64, "ý định đúng dạng: " + q.intent_id);
            if (!open.empty()) return false;
            open.push_back(q); before.push_back(b); return true; };
        const t::c::FinishIntent finish = [&](const t::c::ProtocolOutcome& o, const t::c::SessionIdentity&, const std::string& r, bool) {
            check(!open.empty() && open.front().intent_id == o.request.intent_id, "đóng đúng ý định đang mở");
            const bool known = o.phase == P::confirmed || o.phase == P::rejected;
            check(!known || (o.server_observed && o.postcondition_verified && !r.empty()), "kho đòi đã đối chiếu và có biên nhận");
            closed.push_back(o.phase == P::confirmed ? "được" : o.phase == P::rejected ? "từ chối" : "chưa rõ"); open.clear(); return true; };
        const t::c::Send send = [&](int command, std::span<const std::uint8_t> body) {
            check(command >= 365 && command <= 367, "không gửi gói nào khác, kể cả xóa thư: " + std::to_string(command));
            if (command == 367 && !send_claims) return false;
            check(at.empty() || w.now - at.back() >= a::kMailGapMs, "hai gói thư cách nhau đủ xa");
            sent.push_back(command); bodies.emplace_back(body.begin(), body.end()); at.push_back(w.now); return true; };
        t::c::GameIo io{view, budget, w.receiver, w.schema, w.now, start, finish, send};
        return f(io);
    }
    void observe(int command, t::s::Bytes body) {
        const t::s::Frame frame{command, std::move(body)};
        const auto ev = w.receiver.world.receive(frame, w.schema, true, I(w.now));
        with([&](t::c::GameIo& io) { gifts->observe(frame, ev, io); return 0; });
    }
    void text(int command, const std::string& body) { observe(command, t::s::Bytes(body.begin(), body.end())); }
    t::s::Object row(I id, bool detail) const {
        const auto& l = letters.at(id); t::s::List goods;
        if (detail) for (const auto& [item, count] : l.goods) goods.push_back({t::s::Object{{1, {I(1)}}, {2, {item}}, {9, {count}}}});
        return {{1, {id}}, {5, {I(17)}}, {10, {I(l.left)}}, {14, {l.money}}, {15, {goods}}};
    }
    void message(int command, std::string_view form, t::s::Object body) {
        auto bytes = t::s::encode_message(w.schema, form, body); check(bytes.has_value(), "gói thư"); observe(command, std::move(*bytes));
    }
    void answer(int command, const std::string& body) {
        if (command == 365) {
            t::s::List rows; for (auto it = letters.rbegin(); it != letters.rend(); ++it) rows.push_back({row(it->first, false)});   // mới nhất trước
            return message(365, "mail", {{1, {rows}}});
        }
        const I id = std::stoll(body.substr(3));
        if (command == 366) return message(366, "mail_data", row(id, true));
        if (mute) return;
        auto& l = letters.at(id);
        const int reply = code != 1 ? code : !l.left ? -121 : used + I(l.goods.size()) > 100 ? -125 : 1;
        if (reply == 1) l.left = false;
        text(367, std::to_string(reply) + ":17:" + std::to_string(id));
    }
    t::c::TickResult step(std::uint64_t ms = 1000) {
        w.now += ms; const auto had = sent.size();
        const auto r = with([&](t::c::GameIo& io) { return gifts->tick(io); });
        check(r != t::c::TickResult::failed, "thư không bao giờ làm bot dừng");
        if (sent.size() > had) answer(sent.back(), bodies.back());
        return r;
    }
    void run(int seconds) { for (int i = 0; i < seconds; ++i) (void)step(); }
    int count(int command) const { return int(std::ranges::count(sent, command)); }
};

static void takes_all() {
    Log log; Game g; g.letters = {{200006, {{{1026, 5}}}}, {200007, {{{590, 1}}, 300}}, {200001, {{{7, 1}}, 0, false}}}; g.run(30);
    check(g.sent == std::vector<int>({365, 366, 367, 366, 367}) && g.bodies[1] == "17:200006" && g.bodies[3] == "17:200007", "thư cũ trước, bỏ thư đã lấy");
    check(g.closed == std::vector<std::string>{"được", "được"} && g.before.front() == "mail=200006" && !g.gifts->status().busy, "đóng đủ ý định");
    check(log.count("mail=GOT id=200006 items=1026*5 token=0 money=0\n") == 1 && log.count("mail=GOT id=200007 items=590*1 token=0 money=300\n") == 1, "log:\n" + log.text.str());
    g.letters[200008] = {{{590, 1}}}; g.run(60); check(g.count(365) == 1, "chưa tới chu kỳ thì không hỏi");
    g.text(833, "639000000000000000"); g.run(10); check(!g.letters.at(200008).left, "sang ngày: hỏi lại và nhận");
    g.letters[200009] = {{}, 50}; g.used = 100; g.role(); g.run(int(a::kMailRecheckMs / 1000) + 5);
    check(!g.letters.at(200009).left && g.count(365) == 3, "đủ chu kỳ thì hỏi lại; thư chỉ có tiền không cần ô");
}
static void switches() {
    Game off(R"({"gift_claim":false,"mail_claim":false})"); off.letters = {{9, {{{590, 1}}}}}; off.run(60); check(off.sent.empty(), "tắt thì không gửi gói nào");
    Game none(R"({"gift_claim":false})", false); none.run(30); check(none.sent.empty(), "không có dữ liệu game thì không đụng tới thư");
}
static void bag() {
    Log log; Game g; g.used = 99; g.role(); g.letters = {{5, {{{590, 3}}}}, {6, {{{1026, 5}}}}}; g.run(20);
    check(!g.letters.at(6).left && g.letters.at(5).left && g.count(367) == 1, "thư thiếu ô để lại, thư sau vẫn nhận; server chỉ đếm một dòng nên bot phải tự đếm");
    g.used = 98; g.role(); g.run(100); check(g.count(367) == 1 && log.count("mail=STATE left=1 wait=bag free=2 need=3\n") == 1, "chờ, có log:\n" + log.text.str());
    const int lines = log.count("mail=STATE"); g.run(200); check(log.count("mail=STATE") == lines, "không đổi thì không ghi thêm");
    g.used = 97; g.role(); g.run(10); check(!g.letters.at(5).left && g.closed.size() == 2, "có ô thì nhận, không phải hỏi lại danh sách");
    Game s; s.code = -125; s.letters = {{5, {{{590, 1}}}}}; s.run(60); check(s.count(367) == 1, "server báo thiếu ô: chờ có thêm ô");
    s.code = 1; s.letters[4] = {{}, 9}; s.run(60); check(s.count(367) == 1, "số ô chưa đổi thì chưa thử lại");
}
static void refused_or_silent() {
    for (const bool silent : {false, true}) {
        Game g; g.letters = {{5, {{{590, 1}}}}, {6, {{{590, 1}}}}};
        if (silent) g.mute = true; else g.code = -140;
        for (int i = 0; i < 60 && g.closed.empty(); ++i) (void)g.step();
        g.mute = false; g.code = 1; g.run(int(a::kMailRecheckMs / 1000) + 30);
        check(g.closed == std::vector<std::string>{"từ chối", "được"} && g.letters.at(5).left && !g.letters.at(6).left, "bỏ thư hỏng, nhận thư sau");
        g.with([&](t::c::GameIo& io) { g.gifts->interrupted(io.finish); return 0; }); g.run(20);
        check(!g.letters.at(5).left, "vào game lại thì thử lại");
    }
}
static void never_hangs() {
    for (const int why : {0, 1, 2}) {
        Game g; g.mute = true; g.letters = {{5, {{{590, 1}}}}};
        for (int i = 0; i < 20 && g.open.empty(); ++i) (void)g.step();
        check(g.open.size() == 1 && g.gifts->status().busy, "đang chờ trả lời");
        if (why == 0) g.hp = 0; else if (why == 1) g.hp = 60; else g.map = 2;
        g.role(); check(g.step(50) == t::c::TickResult::idle && g.open.empty() && !g.gifts->status().busy, "nhả ngay, ca " + std::to_string(why));
        g.letters.at(5).left = false; g.hp = 100; g.role();   // server đã cho nhận, lời đáp tới muộn
        g.text(367, "1:17:5"); g.mute = false; g.run(60);
        check(g.count(365) == 2 && g.count(367) == 1, "hỏi lại danh sách, không nhận trùng, ca " + std::to_string(why));
    }
    Game s; s.send_claims = false; s.letters = {{5, {{{590, 1}}}}}; s.run(10); check(!s.closed.empty() && s.closed.front() == "từ chối" && s.open.empty(), "gửi lỗi: đóng ngay");
    Game b; b.mute = true; b.letters = {{5, {{{590, 1}}}}};
    for (int i = 0; i < 20 && b.open.empty(); ++i) (void)b.step();
    b.with([&](t::c::GameIo& io) { b.gifts->interrupted(io.finish); return 0; });
    check(b.closed == std::vector<std::string>{"chưa rõ"} && !b.gifts->status().busy, "mất kết nối: chưa rõ");
}
int main() {
    try { takes_all(); switches(); bag(); refused_or_silent(); never_hangs(); }
    catch (const std::exception& e) { std::cerr << "mail=FAIL " << e.what() << "\n"; return 1; }
    std::cout << "mail=PASS " << t::checks << "\n"; return 0;
}
