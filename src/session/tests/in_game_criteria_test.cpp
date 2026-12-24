// Tiêu chí xong của contract "luôn ở trong game" cho session (owner chốt 24/12/2026). Chỉ build khi bật
// -DKTMBOT_IN_GAME_CRITERIA=ON; PR cài đặt bỏ cờ cho test này. Không cần server: SDK ở cổng đóng.
//
// - Không nối được SDK: đúng một lượt đăng nhập, on_ended một lần với cause network, pha ended; poll tiếp vài giây
//   (lâu hơn backoff cũ 200 ms nhiều lần) vẫn một lượt, không có pha connecting nào nữa.
// - close() trước khi vào game: on_ended một lần với operator_stop, pha ended, poll sau đó không đăng nhập.
// - end() do worker gọi: giữ nguyên cause, reason, code; gọi lần hai không đổi gì.
// - Trace không chứa mật khẩu.
#include "../contract/session.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace ktmbot;
using contracts::ConnectionPhase;
using contracts::SessionEndCause;

namespace {
int failures = 0;
void expect(bool ok, const char* what) { if (!ok) { ++failures; std::cerr << "FAIL " << what << "\n"; } }

struct Recorder final : contracts::BotTracer {
    std::vector<std::string> lines;
    bool enabled() const override { return true; }
    void enable(bool) override {}
    void add(std::string_view kind, std::string_view text) override { lines.push_back(std::string(kind) + " " + std::string(text)); }
    void fault(std::string_view text) override { lines.push_back("fault " + std::string(text)); }
    void flush() override {}
};

int closed_port() {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof addr;
    if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&addr), len) != 0 ||
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) std::abort();
    ::close(fd);
    return ntohs(addr.sin_port);
}
std::uint64_t now_ms() {
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
const contracts::GameConnection::OnFrame ignore = [](const auto&, const auto&) {};

struct Ends {
    std::vector<std::pair<contracts::SessionIdentity, contracts::SessionEnd>> seen;
    contracts::ConnectionHooks hooks() {
        contracts::ConnectionHooks h;
        h.on_ended = [this](const contracts::SessionIdentity& id, const contracts::SessionEnd& e) { seen.push_back({id, e}); };
        return h;
    }
};
} // namespace

int main() {
    const auto pool = session::make_connection_pool(2);
    const std::string secret = "s" + std::to_string(now_ms()) + "-" + std::to_string(::getpid());
    contracts::ConnectionConfig cfg;
    cfg.bot_id = "b1"; cfg.world_id = "qa"; cfg.user = "ktt001"; cfg.password = secret;
    cfg.sdk_port = closed_port(); cfg.lease_epoch = 1;
    cfg.owns_lease = [] { return true; };
    Recorder tracer; cfg.tracer = &tracer;

    {   // Không nối được SDK: một lượt, network, ended mãi.
        Ends ends;
        auto c = pool->open(cfg);
        c->set_hooks(ends.hooks());
        c->poll(now_ms(), ignore);
        expect(c->phase() == ConnectionPhase::connecting && c->metrics().auth_attempts == 1, "poll đầu bắt đầu đăng nhập");
        const auto deadline = now_ms() + 10000;
        while (now_ms() < deadline && c->phase() != ConnectionPhase::ended) { pool->wait(10); c->poll(now_ms(), ignore); }
        expect(c->phase() == ConnectionPhase::ended, "không nối được SDK: pha ended");
        expect(ends.seen.size() == 1 && ends.seen[0].second.cause == SessionEndCause::network, "on_ended một lần, cause network");
        expect(ends.seen.size() == 1 && !ends.seen[0].second.reason.empty(), "có lý do");
        expect(c->ended() && c->ended()->cause == SessionEndCause::network, "ended() giữ lý do");
        bool reconnected = false;
        const auto hold = now_ms() + 2500;
        while (now_ms() < hold) {
            pool->wait(10); c->poll(now_ms(), ignore);
            reconnected = reconnected || c->phase() != ConnectionPhase::ended;
        }
        expect(!reconnected && c->phase() == ConnectionPhase::ended, "2,5 s sau vẫn ended, không đăng nhập lại");
        expect(c->metrics().auth_attempts == 1 && pool->pending_auth() == 0, "đúng một lượt đăng nhập");
        expect(ends.seen.size() == 1, "on_ended không gọi lại");
        c->close();
        expect(ends.seen.size() == 1 && c->phase() == ConnectionPhase::ended, "close() sau khi ended: không gì thêm");
    }
    {   // Người vận hành tắt trước khi vào game.
        Ends ends;
        auto c = pool->open(cfg);
        c->set_hooks(ends.hooks());
        c->poll(now_ms(), ignore);
        c->close();
        expect(ends.seen.size() == 1 && ends.seen[0].second.cause == SessionEndCause::operator_stop, "close(): operator_stop");
        expect(c->phase() == ConnectionPhase::ended, "close(): pha ended");
        for (int i = 0; i < 50; ++i) { pool->wait(5); c->poll(now_ms(), ignore); }
        expect(c->phase() == ConnectionPhase::ended && c->metrics().auth_attempts == 1, "đã tắt thì poll không đăng nhập");
    }
    {   // Worker kết thúc phiên vì lỗi trong bot: giữ nguyên cause, reason, code; lần hai không đổi.
        Ends ends;
        auto c = pool->open(cfg);
        c->set_hooks(ends.hooks());
        c->poll(now_ms(), ignore);
        c->end({SessionEndCause::bot_fault, "lỗi thử", 9});
        c->end({SessionEndCause::network, "lần hai", 1});
        expect(ends.seen.size() == 1 && ends.seen[0].second.cause == SessionEndCause::bot_fault &&
               ends.seen[0].second.reason == "lỗi thử" && ends.seen[0].second.server_code == 9, "end() giữ nguyên lý do");
        expect(c->ended() && c->ended()->reason == "lỗi thử", "ended() là lần đầu");
        for (int i = 0; i < 50; ++i) { pool->wait(5); c->poll(now_ms(), ignore); }
        expect(c->phase() == ConnectionPhase::ended && c->metrics().auth_attempts == 1, "end(): không đăng nhập lại");
    }
    for (const auto& line : tracer.lines) expect(line.find(secret) == std::string::npos, "trace không chứa mật khẩu");
    pool->wait(0);
    if (failures) return 1;
    std::cout << "session-in-game-criteria=PASS\n";
    return 0;
}
