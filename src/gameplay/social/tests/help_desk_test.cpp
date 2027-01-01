// HelpDesk với server giả chuyển gói 159 giữa nhiều bot và người chơi (KiemTheMobile#468, AGENTS.md "Nhờ giúp, đi giúp qua chat", phần Tiêu chí xong).
#include "../contract/help_chat.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/session/batch.hpp>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace c = ktmbot::contracts;
namespace g = ktmbot::gameplay;
namespace so = ktmbot::gameplay::social;
namespace s = ktmcore::serialization;
using I = std::int64_t;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static s::Schema schema() {
    s::Schema out{{"sprite_chat", {{"text", "text", "text", "int"}, {}}}};
    ktmcore::session::install_world_layouts(out);
    return out;
}
struct Line { std::string from, to, text; I channel = 8; };

struct Bot {
    ktmcore::session::Receiver receiver;
    s::Schema schema = ::schema();
    c::SessionIdentity id{"A", "qa", 17, 2, 3};
    std::unique_ptr<g::HelpDesk> desk = so::make_help_desk(nullptr);
    std::string name;
    std::vector<Line> sent;
    Bot(I role, std::string called, const std::string& patch = "{}", I level = 60, I guild = 0, I family = 0) : name(std::move(called)) {
        id.role_id = role;
        receiver.world.bind(s::Object{{1, {role}}, {2, {name}}, {5, {level}}, {6, {guild}}, {8, {family}}, {12, {I(6)}}, {16, {I(100)}}, {17, {I(100)}}});
        desk->set_behavior_config(fixture::behavior(patch));
    }
    template<class F> auto with(std::uint64_t now, F&& f) {
        const c::CoreStateView view{id, &receiver.world, now, false};
        const c::WorkerBudget budget{id, 1, 0, 4096, 1, true, true, true};
        const c::StartIntent start = [](const c::ProtocolRequest&, const std::string&) { throw std::runtime_error("chat không được mở ý định"); return false; };
        const c::FinishIntent finish;
        const c::Send send = [&](int command, std::span<const std::uint8_t> body) {
            check(command == 159, "chỉ gửi gói chat");
            const auto row = s::decode_message(schema, "sprite_chat", s::Bytes(body.begin(), body.end()));
            check(bool(row), "đọc lại gói 159");
            const ktmcore::state::Entity e(*row);
            sent.push_back({e.text(1), e.text(2), e.text(3), e.number(4)});
            return true;
        };
        c::GameIo io{view, budget, receiver, schema, now, start, finish, send};
        return f(io);
    }
    void hear(std::uint64_t now, const Line& l) {
        auto body = s::encode_message(schema, "sprite_chat", s::Object{{1, {l.from}}, {2, {l.to}}, {3, {l.text}}, {4, {l.channel}}});
        check(bool(body), "dựng chat");
        const s::Frame frame{159, std::move(*body)};
        const auto ev = receiver.world.receive(frame, schema, true, I(now));
        with(now, [&](c::GameIo& io) { desk->observe(frame, ev, io); return 0; });
    }
    std::vector<g::HelpCall> calls(std::uint64_t now) { return with(now, [&](c::GameIo& io) { return desk->calls(io); }); }
};
// Mọi người nghe mọi câu, trừ kênh mật. Bot rảnh thì cứ thấy lời nhờ là xin trả lời.
struct Town {
    std::map<std::string, std::unique_ptr<Bot>> bots;
    std::set<std::string> idle;
    std::vector<Line> said;
    std::map<std::string, int> went;
    std::uint64_t now = 100000;
    std::ostringstream log;
    Bot& add(I role, const std::string& name, bool free = true, const std::string& patch = "{}", I level = 60, I guild = 0, I family = 0) {
        if (free) idle.insert(name);
        return *(bots[name] = std::make_unique<Bot>(role, name, patch, level, guild, family));
    }
    void say(const Line& l) {
        said.push_back(l);
        for (auto& [name, b] : bots) if (l.channel != 7 || name == l.to || name == l.from) b->hear(now, l);
    }
    void run(std::uint64_t ms) {
        auto* old = std::cout.rdbuf(log.rdbuf());
        for (const auto end = now + ms; now < end; now += 500)
            for (auto& [name, b] : bots) {
                b->with(now, [&](c::GameIo& io) { return b->desk->tick(io); });
                if (idle.contains(name))
                    for (const auto& call : b->calls(now))
                        if (b->with(now, [&](c::GameIo& io) { return b->desk->answer(call.who, call.at ? 1 : -1, io); }) == g::HelpDesk::Answer::said && call.at) ++went[name];
                for (const auto& l : std::exchange(b->sent, {})) say(l);
            }
        std::cout.rdbuf(old);
    }
    int answers(const std::string& who) const { int n = 0; for (const auto& l : said) n += so::help_answer_read(l.text) == who; return n; }
};

static void many() {
    Town t;
    for (I i = 1; i <= 8; ++i) t.add(100 + i, "Bot" + std::to_string(i));
    t.say({"TieuLong", "", "giúp mình với @GOTO_6_100_200"});
    t.run(60000);
    check(t.went.size() == 2 && t.answers("TieuLong") == 2, "tám bot rảnh, một lời nhờ: hai bot đi, " + std::to_string(t.went.size()));
    for (const auto& l : t.said) check(l.channel == 8 && l.to.empty(), "trả lời đúng kênh đã nghe");
    Town n;
    for (I i = 1; i <= 8; ++i) n.add(100 + i, "Bot" + std::to_string(i));
    n.say({"TieuLong", "", "cần giúp 3 người cấp 60 @GOTO_6_100_200"});
    n.run(60000);
    check(n.went.size() == 3, "nói cần ba thì ba bot");
}
static void spam() {
    Town t;
    for (I i = 1; i <= 8; ++i) t.add(100 + i, "Bot" + std::to_string(i));
    for (int i = 0; i < 40; ++i) { t.say({"TieuLong", "", "giúp mình với @GOTO_6_" + std::to_string(100 + i) + "_200"}); t.run(2000); }
    check(t.went.size() == 2 && t.answers("TieuLong") == 2, "nhờ dồn dập trong 80 giây vẫn là một lời: " + std::to_string(t.answers("TieuLong")));
    check(t.bots.at("Bot1")->calls(t.now).empty(), "đủ người rồi thì không còn là lời đang mở");
    for (int i = 0; i < 500; ++i) t.say({"Ai" + std::to_string(i), "", "giúp mình với"});
    check(t.bots.at("Bot1")->calls(t.now).size() <= 32, "không phình bộ nhớ");
}
static void where() {
    Town t;
    for (I i = 1; i <= 5; ++i) t.add(100 + i, "Bot" + std::to_string(i));
    t.say({"TieuLong", "", "giúp mình với", 2});
    t.run(40000);
    check(t.said.size() == 2 && t.said[1].text.find("gửi vị trí") != std::string::npos && t.went.empty(), "chưa biết chỗ: đúng một bot hỏi");
    const auto asker = t.said[1].from;
    t.say({"TieuLong", "", "@GOTO_6_100_200", 8});
    t.run(1000);
    check(t.went.empty(), "vị trí ở kênh khác thì không ghép");
    t.say({"TieuLong", "", "@GOTO_6_100_200", 2});
    t.run(600);
    check(t.went.size() == 1 && t.went.contains(asker), "người đã nhận lời đi luôn, không nói lại");
    t.run(40000);
    check(t.went.size() == 2 && t.answers("TieuLong") == 2, "còn thiếu một thì một bot nữa tới");
    Town w;
    w.add(1, "Bot1"); w.add(2, "Bot2");
    w.say({"TieuLong", "Bot1", "cứu với @GOTO_6_1_2", 7});
    w.run(40000);
    check(w.said.size() == 2 && w.said[1].to == "TieuLong" && w.said[1].channel == 7, "nhắn mật thì trả lời mật");
}
static void ignored() {
    Town t;
    auto& b = t.add(1, "Bot1");
    t.say({"Bot1", "", "giúp mình với @GOTO_6_1_2"});
    t.say({"12|Bot1", "", "giúp mình với @GOTO_6_1_2"});
    t.say({"", "", "giúp mình với @GOTO_6_1_2"});
    t.say({"A", "", "giúp mình với @GOTO_6_1_2", 4});
    check(b.calls(t.now).empty(), "câu của mình, của server, kênh đội: bỏ");
    t.say({"77|TieuLong", "", "giúp mình với @GOTO_6_1_2"});
    check(b.calls(t.now).size() == 1 && b.calls(t.now)[0].who == "TieuLong", "GM thấy tên kèm mã");
    t.now += so::kHelpOpenMs;
    check(b.calls(t.now).empty(), "quá hạn thì quên");
    Town off;
    off.add(1, "Bot1", true, R"({"help_go":false,"help_ask":false})");
    off.say({"TieuLong", "", "giúp mình với @GOTO_6_1_2"});
    off.run(60000);
    check(off.said.size() == 1, "tắt help_go: không trả lời ai");
    check(!off.bots.at("Bot1")->desk->ask({"Hắc Hùng", 65, 800000, 1, {6, {100, 200}}, off.now + 300000, 0, "firm"}), "tắt help_ask: không nhờ");
    Town low;
    low.add(1, "Bot1", true, "{}", 15);
    low.say({"TieuLong", "", "giúp mình với @GOTO_6_1_2"});
    low.run(60000);
    check(low.said.size() == 1, "dưới cấp 20 không nói được ở kênh thế giới");
}
static void asks() {
    Town t;
    auto& me = t.add(1, "TieuLong", false, "{}", 60, 9, 7);
    for (I i = 1; i <= 5; ++i) t.add(100 + i, "Bot" + std::to_string(i));
    const auto need = [&](int people) { g::HelpAsk a{"Hắc Hùng", 65, 800000, people, {6, {100, 200}}, t.now + 300000, 0, "firm 1"}; return me.desk->ask(a); };
    check(need(2), "nhận việc nhờ");
    t.run(55000);
    check(t.said[0].from == "TieuLong" && t.said[0].channel == 2, "câu đầu ở kênh bang");
    check(t.answers("TieuLong") == 2 && me.desk->coming() == 2 && t.went.size() == 2, "hai bot nhận lời, đếm đủ");
    t.run(120000);
    int asked = 0;
    for (const auto& l : t.said) asked += l.from == "TieuLong";
    check(asked == 1, "đủ người hẹn thì không nói câu hai");
    me.desk->stop_asking();
    check(me.desk->coming() == 0, "thôi nhờ");
    Town lone;
    auto& x = lone.add(1, "TieuLong", false);
    check(x.desk->ask({"Hắc Hùng", 65, 0, 1, {6, {100, 200}}, lone.now + 300000, 0, "firm 1"}), "không bang, không gia tộc");
    lone.run(290000);
    check(lone.said.size() == 2 && lone.said[0].channel == 8 && lone.said[1].channel == 8, "nhờ thế giới, một phút sau nhắc lại, không có câu ba");
    check(x.desk->ask({"Hắc Hùng", 65, 0, 1, {6, {100, 200}}, lone.now + 300000, 0, "firm 1"}), "cùng việc");
    lone.run(100000);
    check(lone.said.size() == 2, "gọi lại cùng việc thì không nói lại từ đầu");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"many", &many}, {"spam", &spam}, {"where", &where}, {"ignored", &ignored}, {"asks", &asks}})
        try { run(); std::cout << "help-desk " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "help-desk " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "help-desk checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
