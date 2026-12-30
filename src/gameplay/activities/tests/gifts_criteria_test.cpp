// Tiêu chí xong của contract nhận quà hằng ngày (KiemTheMobile#386, AGENTS.md mục cùng tên). Chạy khi bật KTMBOT_GIFT_CRITERIA.
// Mốc quà lấy từ KTEveryDayEvent.xml, KTSevenDaysLogin.xml, KTTotalDaySeriesLogin.xml, KTLevelUpEvent.xml. Đây là dữ liệu test, bot đọc từ gói server.
#include "../contract/gifts.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>

namespace a = ktmbot::gameplay::activities;
using t::check; using t::I;
using P = t::c::RequestPhase;
using R = a::GiftReply;
using G = a::GiftPage;

static void replies() {
    check(a::read_gift_reply(G::online, "17:1:2:601:184,2") == R::given, "online: được");
    check(a::read_gift_reply(G::online, "17:-1:2:300:") == R::refused, "online: -1 là túi hoặc chưa tới giờ, không nói rõ");
    check(a::read_gift_reply(G::login, "17:1:1:2:183,5") == R::given, "đăng nhập: được");
    check(a::read_gift_reply(G::login, "17:-1:0:2:183,5") == R::bag_short, "đăng nhập: -1 luôn là túi");
    check(a::read_gift_reply(G::total, "17:2:1") == R::given && a::read_gift_reply(G::total, "17:2:-3") == R::bag_short, "tích lũy: 1, -3");
    check(a::read_gift_reply(G::total, "17:2:-1") == R::refused && a::read_gift_reply(G::total, "17:2:-2") == R::refused, "tích lũy: -1, -2");
    check(a::read_gift_reply(G::level, "1:1") == R::given && a::read_gift_reply(G::level, "5:1") == R::bag_short, "thăng cấp: 1, 5");
    check(a::read_gift_reply(G::level, "-101:1") == R::refused && a::read_gift_reply(G::level, "-103:1") == R::refused, "thăng cấp: -101, -103");
    for (const char* bad : {"", "17", "17:x:1:1:", "a:b"})
        for (G page : {G::online, G::login, G::total, G::level}) check(a::read_gift_reply(page, bad) == R::malformed, "trả lời hỏng");
}

static void timing() {
    const std::vector<a::OnlineStep> steps{{1, 180}, {2, 600}, {3, 1200}, {4, 2400}};
    check(a::next_online_ms(181, 0, steps) == 0u, "quá mốc một giây: mở được");
    check(a::next_online_ms(180, 0, steps) == 1000u, "đúng mốc: server đòi lớn hơn");
    check(a::next_online_ms(181, 1, steps) == 420000u, "đã nhận mốc 1: chờ mốc 2");
    check(a::next_online_ms(5000, 1, steps) == 0u, "còn mốc 2, 3, 4 đều mở");
    check(!a::next_online_ms(5000, 4, steps) && !a::next_online_ms(5000, 0, {}), "hết mốc");
}

// Server giả: trạng thái bốn trang, trả lời đúng định dạng mã server.
struct Game {
    t::World w;
    std::unique_ptr<ktmbot::gameplay::Capability> gifts;
    int seconds = 100, online = 0, days = 1, login = 0, total_days = 0, total = 0, level_flags = 0, level = 50, used = 0, hp = 100, map = 1;
    bool total_open = true, mute_claims = false, mute_pages = false;
    std::size_t seen = 0;
    std::vector<int> all;   // mọi gói bot gửi

    explicit Game(const std::string& config = "{}") {
        auto schema = t::s::build_schema({{"award_item", "int int int", {}}, {"every_day_on_line", "int int *award_item", {}},
            {"every_day_on_line_event", "text bool *every_day_on_line int int text", {}}, {"roll_award_item", "int int int", {}},
            {"seven_days_login_item", "*roll_award_item int int", {}}, {"seven_days_login", "*seven_days_login_item text bool int int text", {}},
            {"gift", "int int text", {}}, {"total_day_login_series", "*gift text bool int int", {}},
            {"level_up_item", "int int text", {}}, {"level_up_gift_config", "*level_up_item *int", {}}});
        check(schema.has_value(), "schema"); w.schema = *schema;
        fresh(config);
    }
    void fresh(const std::string& config = "{}") {
        gifts = a::make_gifts(); gifts->set_behavior_config(fixture::behavior(config)); role();
    }
    void role() {
        t::s::List goods;
        for (I i = 0; i < used; ++i)
            goods.push_back({t::s::Object{{1, {i + 1}}, {2, {I(700)}}, {3, {I(-1)}}, {7, {I(0)}}, {9, {I(1)}}, {11, {i}}}});
        w.receiver.world.bind({{1, {I(17)}}, {4, {I(1)}}, {5, {I(level)}}, {12, {I(map)}}, {16, {I(hp)}}, {17, {I(100)}}, {25, {I(100)}}, {27, {goods}}});
    }
    void text(int command, const std::string& body) {
        t::s::Frame frame{command, t::s::Bytes(body.begin(), body.end())};
        const auto ev = w.receiver.world.receive(frame, w.schema, true, I(w.now));
        w.with([&](t::c::GameIo& io) { gifts->observe(frame, ev, io); return 0; });
    }
    static t::s::Value row(I x, I y, t::s::Value z) { return {t::s::Object{{1, {x}}, {2, {y}}, {3, std::move(z)}}}; }
    void answer(int command, const std::string& body) {
        const t::s::Value prize{t::s::List{row(184, 1, {I(100)})}};
        t::s::List rows;
        if (command == 541 && !mute_pages) {
            I id = 0; for (I at : {180, 600, 1200, 2400}) rows.push_back(row(++id, at, prize));
            w.message(*gifts, 541, "every_day_on_line_event", {{2, {true}}, {3, {rows}}, {4, {I(seconds)}}, {5, {I(online)}}});
        } else if (command == 543 && !mute_pages) {
            for (I i = 1; i <= 7; ++i) rows.push_back({t::s::Object{{1, prize}, {2, {i}}, {3, {i}}}});
            w.message(*gifts, 543, "seven_days_login", {{1, {rows}}, {3, {true}}, {4, {I(std::min(days, 7) + 1)}}, {5, {I(login)}}});
        } else if (command == 553 && !mute_pages) {
            I id = 0; for (I at : {1, 7, 14}) rows.push_back(row(++id, at, {std::string("185,5")}));
            w.message(*gifts, 553, "total_day_login_series", {{1, {rows}}, {3, {total_open}}, {4, {I(total_days)}}, {5, {I(total)}}});
        } else if (command == 634 && !mute_pages) {
            rows.push_back(row(1, 90, {std::string("389,2|538,5")}));
            w.message(*gifts, 634, "level_up_gift_config", {{1, {rows}}, {2, {t::s::List{{I(level_flags)}}}}});
        } else if (!mute_claims && command == 542) { ++online; text(542, "17:1:" + std::to_string(online) + ":" + std::to_string(seconds) + ":184,1"); }
        else if (!mute_claims && command == 544) { ++login; text(544, "17:1:" + std::to_string(login) + ":2:184,1"); }
        else if (!mute_claims && command == 554) { const int id = std::stoi(body.substr(3)); total |= 1 << id; text(554, "17:" + std::to_string(id) + ":1"); }
        else if (!mute_claims && command == 635) { const int id = std::stoi(body.substr(3)); level_flags |= 1 << (id * 2 + 1); text(635, "1:" + std::to_string(id)); }
    }
    // Chạy ms của bot; mỗi nhịp gửi nhiều nhất một gói, server trả lời ngay sau nhịp.
    void run(std::uint64_t ms) {
        for (std::uint64_t t0 = w.now; w.now < t0 + ms;) {
            const auto r = w.tick(*gifts, 1000); ++seconds;
            check(r != t::c::TickResult::failed, "quà không bao giờ làm bot dừng");
            check(w.frames.size() <= seen + 1, "mỗi nhịp nhiều nhất một gói");
            if (w.frames.size() == seen) continue;
            const auto f = w.frames[seen++]; all.push_back(f.command);
            answer(f.command, std::string(f.body.begin(), f.body.end()));
        }
    }
    int sent(int command) const { return int(std::count(all.begin(), all.end(), command)); }
    int claims() const { return sent(542) + sent(544) + sent(554) + sent(635); }
};

static void asks_first() {
    Game off(R"({"gift_claim": false})"); off.seconds = 5000; off.total_days = 9; off.run(60000);
    check(off.all.empty() && !off.gifts->status().busy, "tắt thì không gửi gói nào");
    Game g; g.login = 1; g.run(30000);
    check(g.all == std::vector<int>({541, 543, 553, 634}), "vào game: hỏi bốn trang theo thứ tự, chưa tới mốc thì không nhận");
}

static void claims_all() {
    Game g; g.seconds = 5000; g.total_days = 8; g.level = 95; g.role(); g.run(180000);
    check(g.sent(542) == 4 && g.online == 4, "bốn mốc online, mỗi mốc một lần");
    check(g.sent(544) == 1 && g.sent(554) == 2 && g.sent(635) == 1, "đăng nhập 1, tích lũy 2, thăng cấp 1");
    check(g.w.finished.size() == 8 && std::all_of(g.w.finished.begin(), g.w.finished.end(), [](P p) { return p == P::confirmed; }), "đóng đủ ý định");
    const int before = g.claims(); g.fresh(); g.run(60000);
    check(g.claims() == before && g.sent(541) >= 2, "khởi động lại: hỏi lại trang, không gửi lại mốc đã nhận");
}

static void delivery_gap() {
    Game g; g.seconds = 5000; std::uint64_t last = 0;
    for (int i = 0; i < 90; ++i) {
        const int had = g.sent(542) + g.sent(544); g.run(1000);
        if (g.sent(542) + g.sent(544) == had) continue;
        check(!last || g.w.now >= last + a::kGiftDeliveryMs, "chờ món vào túi rồi mới nhận tiếp"); last = g.w.now;
        check(!g.gifts->status().busy, "đã có trả lời thì không giữ bot");
    }
    check(g.online == 4, "vẫn nhận đủ");
}

static void online_later() {
    Game g; g.login = 1; g.run(60000); check(g.claims() == 0, "chưa tới mốc");
    const int asked = g.sent(541); g.run(60000);
    check(g.sent(542) == 1 && g.sent(541) <= asked + 3, "tới mốc thì hỏi lại rồi nhận, không hỏi dồn");
}

static void bag() {
    Game g; g.seconds = 5000; g.total_days = 1; g.used = 91; g.role(); g.run(60000);
    check(g.claims() == 0 && !g.gifts->status().busy, "còn 9 ô: chờ, không giữ bot");
    g.used = 90; g.role(); g.run(60000);
    check(g.online == 4 && g.login == 1 && g.sent(554) == 1, "đủ 10 ô: nhận hết, không mất quà");
    Game h; h.login = 0; h.mute_claims = true;
    for (int i = 0; i < 60 && !h.sent(544); ++i) h.run(1000);
    h.text(544, "17:-1:0:2:184,1"); h.mute_claims = false; h.run(60000);
    check(h.sent(544) == 1, "server nói thiếu ô: không gửi lại khi số ô chưa tăng");
}

// Số ô trong log khi túi thiếu ô: có free, need; đổi số ô liên tục thì không ghi dồn.
static void bag_log() {
    std::ostringstream text; auto* const old = std::cout.rdbuf(text.rdbuf());
    struct Back { std::streambuf* old; ~Back() { std::cout.rdbuf(old); } } back{old};
    const auto count = [&](const std::string& what) { int n = 0; const auto s = text.str(); for (auto i = s.find(what); i != s.npos; i = s.find(what, i + 1)) ++n; return n; };
    Game g; g.login = 1; g.seconds = 5000; g.used = 94; g.role(); g.run(20000);
    const std::string line = "gift=STATE page=online claimed=0 total=4 wait=bag next_ms=0 free=";
    check(count(line + "6 need=10\n") == 1 && count(line) == 1, "túi thiếu ô: ghi số ô một lần");
    for (int i = 0; i < 120; ++i) { g.used = 92 + i % 2; g.role(); g.run(1000); }
    check(count(line) >= 2 && count(line) <= 3, "số ô đổi mỗi giây trong 120 giây: không ghi dồn, " + std::to_string(count(line)));
    g.used = 0; g.role(); g.run(60000);
    check(g.online == 4 && count("free=") == count("wait=bag"), "đủ ô thì nhận; free chỉ có khi wait=bag");
}

// Đang chờ trả lời mà chết, bị đánh, đổi map: bỏ chờ ngay, chờ reply_ms (15000), hỏi lại trang rồi mới nhận.
static void let_go() {
    for (const int why : {0, 1, 2}) {
        const auto ca = ", ca " + std::to_string(why);
        Game g; g.login = 1; g.total_days = 1; g.mute_claims = true;
        for (int i = 0; i < 60 && !g.claims(); ++i) g.run(1000);
        check(g.gifts->status().busy, "đang chờ trả lời" + ca);
        if (why == 0) g.hp = 0; else if (why == 1) g.hp = 60; else g.map = 2;
        g.role(); const int asked = g.sent(553); g.mute_claims = false;
        g.run(1000);
        check(!g.gifts->status().busy && g.w.finished == std::vector<P>({P::rejected}), "bỏ chờ ngay" + ca);
        g.run(12000); check(g.sent(554) == 1 && g.sent(553) == asked, "chưa hết reply_ms: chưa hỏi, chưa nhận" + ca);
        if (why == 0) { const auto all = g.all.size(); g.run(60000); check(g.all.size() == all, "đang chết: không gửi gì"); g.hp = 100; g.role(); }
        g.run(30000); check(g.sent(553) > asked && g.sent(554) == 2 && g.total, "hỏi lại trang rồi nhận" + ca);
    }
}

static void silent_and_new_day() {
    Game g; g.online = 4; g.total_days = 1; g.mute_claims = true; g.run(120000);
    check(g.sent(544) == 1 && g.sent(554) == 1, "im lặng: mỗi trang thôi sau một lần, trang khác vẫn nhận");
    check(g.w.finished == std::vector<P>({P::rejected, P::rejected}) && !g.gifts->status().busy, "im lặng: đóng ý định, không treo");
    g.mute_claims = false; g.run(60000); check(g.sent(544) == 1, "chưa sang ngày thì chưa thử lại");
    g.online = 0; g.seconds = 1; g.days = 2; g.text(833, "639000000000000000"); g.run(60000);
    check(g.login == 2 && g.sent(554) == 2, "gói sang ngày: hỏi lại và nhận");
    Game q; q.seconds = 5000; q.mute_pages = true; q.run(300000);
    check(q.all == std::vector<int>({541, 543, 553, 634}), "trang không trả lời: không hỏi dồn");
}

static void closed_level_break() {
    Game g; g.login = 1; g.total_days = 9; g.total_open = false; g.run(60000);
    check(g.sent(554) == 0, "trang tích lũy đóng thì không nhận");
    g.level = 90; g.role(); g.run(30000); check(g.sent(634) >= 2 && g.sent(635) == 1, "lên cấp: hỏi lại và nhận quà thăng cấp");
    Game b; b.total_days = 1; b.mute_claims = true;
    for (int i = 0; i < 60 && !b.claims(); ++i) b.run(1000);
    check(b.gifts->status().busy, "đang chờ trả lời");
    b.w.with([&](t::c::GameIo& io) { b.gifts->interrupted(io.finish); return 0; });
    check(b.w.finished == std::vector<P>({P::indeterminate}), "mất kết nối: đóng indeterminate");
    Game n; n.w.start_ok = false; n.run(60000); check(n.claims() == 0, "chưa ghi được nhật ký thì không gửi");
}

int main() {
    try { replies(); timing(); asks_first(); claims_all(); delivery_gap(); online_later(); bag(); bag_log(); let_go(); silent_and_new_day(); closed_level_break(); }
    catch (const std::exception& e) { std::cerr << "gifts-criteria=FAIL " << e.what() << "\n"; return 1; }
    std::cout << "gifts-criteria=PASS " << t::checks << "\n"; return 0;
}
