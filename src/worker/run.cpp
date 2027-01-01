// Vòng worker theo contract (worker/contract/worker.hpp): chỉ dùng interface trong WorkerPorts.
// Kết nối thuộc module session (contracts::ConnectionPool), luật chơi thuộc gameplay (contracts::Brain),
// kho thuộc persistence (contracts::Store), trace thuộc observability (contracts::TraceBook).
// Tham số vận hành đọc từ biến môi trường, trừ KTM_BOT_MAX_AUTH (gốc đưa vào pool).
#include "contract/worker.hpp"
#include "latency.hpp"
#include "../../libs/gametypes/src/contract/activity.hpp"
#include <ktmcore/version.hpp>
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace ktmbot::worker {
namespace {

volatile std::sig_atomic_t alive = 1;
void on_signal(int) { alive = 0; }

std::uint64_t monotonic_ms() {
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
std::uint64_t wall_ms() {
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

int param(const char* key, int fallback, int min, int max) {
    const char* raw = std::getenv(key);
    if (!raw || !*raw) return fallback;
    int v = 0;
    try { v = std::stoi(raw); } catch (...) { throw std::runtime_error(std::string(key) + " is not a number"); }
    if (v < min || v > max) throw std::runtime_error(std::string(key) + " out of range");
    return v;
}
int from_policy(const std::map<std::string, contracts::ConfigValue>& p, const std::string& key, int fallback) {
    auto it = p.find(key);
    if (it == p.end()) return fallback;
    try { return std::stoi(it->second.value); } catch (...) { return fallback; }
}
// Chuỗi JSON (có ngoặc kép) cho problems của bản đang chạy.
std::string json_text(const std::string& value) {
    std::string out = "\"";
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) { char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", c); out += buf; }
        else out += char(c);
    }
    return out + "\"";
}
std::string problems_json(const std::vector<contracts::BehaviorProblem>& problems) {
    std::string out = "[";
    for (const auto& p : problems) {
        if (out.size() > 1) out += ",";
        out += "{\"origin\":" + json_text(p.origin) + ",\"key\":" + json_text(p.key) + ",\"reason\":" + json_text(p.reason) + "}";
    }
    return out + "]";
}
std::map<std::string, std::string> values_of(const std::map<std::string, contracts::ConfigValue>& p) {
    std::map<std::string, std::string> out;
    for (const auto& [key, value] : p) out[key] = value.value;
    return out;
}
bool trace_on(const std::map<std::string, std::string>& values) {
    auto it = values.find("trace");
    return it != values.end() && it->second == "enabled";
}

// hard_deny của world (bảng settings, architecture §3) thắng mọi lớp config hành vi: token X tắt công tắc
// "activity_X" nếu schema có khóa đó. Token khác (pvp, trading...) không ứng với hoạt động nào.
std::set<std::string> denied_keys(const std::map<std::string, std::string>& values,
                                  const contracts::BehaviorSchema& schema) {
    std::set<std::string> out;
    const auto it = values.find("hard_deny");
    if (it == values.end()) return out;
    std::string token;
    for (const char c : it->second + ',') {
        if (c == ',' || c == ';') {
            const auto* key = schema.find("activity_" + token);
            if (key && key->type == contracts::BehaviorType::boolean) out.insert(key->key);
            token.clear();
        } else if (c != ' ') token.push_back(c);
    }
    return out;
}

// Bản config bot đang chạy khi world chặn: khóa bị chặn luôn false, nguồn là world. sha giữ của bản hợp nhất từ file
// để manager so được với bản của nó (RunningBehavior::matches).
class DeniedConfig final : public contracts::BehaviorConfig {
public:
    DeniedConfig(std::shared_ptr<const contracts::BehaviorConfig> base, std::set<std::string> denied,
                 const std::string& world)
        : base_(std::move(base)), denied_(std::move(denied)), origin_("world:" + world) {}
    bool flag(std::string_view key) const override { return !denies(key) && base_->flag(key); }
    std::int64_t integer(std::string_view key) const override { return base_->integer(key); }
    double number(std::string_view key) const override { return base_->number(key); }
    const std::string& choice(std::string_view key) const override { return base_->choice(key); }
    const std::vector<std::string>& list(std::string_view key) const override { return base_->list(key); }
    const std::string& origin(std::string_view key) const override { return denies(key) ? origin_ : base_->origin(key); }
    const std::string& sha() const override { return base_->sha(); }
    std::string json() const override {
        auto out = base_->json();
        for (const auto& key : denied_) {
            const auto at = out.find(json_text(key) + ":{");
            if (at == std::string::npos) continue;
            out.replace(at, out.find('}', at) + 1 - at,
                        json_text(key) + ":{\"value\":false,\"origin\":" + json_text(origin_) + "}");
        }
        return out;
    }
    const contracts::BehaviorSchema& schema() const override { return base_->schema(); }
private:
    bool denies(std::string_view key) const { return denied_.contains(std::string(key)); }
    std::shared_ptr<const contracts::BehaviorConfig> base_;
    std::set<std::string> denied_;
    std::string origin_;
};

struct Settings {
    std::string password, host;
    int sdk_port = 23870, gs_port = 23011, capacity = 32, lease_ttl = 5000, duration = 0, min_heartbeat = 0;
    int world_limit = 100000;
    bool observe_gameplay = false;
    std::string latency_file;                         // rỗng: không đo độ trễ
    int latency_mb = 256;
};

// Một bot được giao: lease, bộ não, bên nhận khung và kết nối. Kết nối khai báo cuối để hủy trước,
// vì hook của nó trỏ vào bot.
struct Bot {
    // Kết quả thao tác bộ não đã đóng mà kho bận nên chưa lưu (AGENTS.md, "Kho bận").
    struct Kept {
        contracts::ProtocolOutcome outcome;
        contracts::SessionIdentity current;
        std::string receipt;
        bool reconciled = false;
    };
    contracts::BotRecord record;
    contracts::Lease lease;
    contracts::BotTracer* tracer = nullptr;
    contracts::BotJournal* journal = nullptr;         // nhật ký hoạt động (WorkerPorts::journal); nullptr = không ghi
    std::int64_t journal_days = -1, journal_mb = -1;  // giới hạn nhật ký đang áp
    std::unique_ptr<contracts::Brain> brain;
    std::unique_ptr<FrameSink> sink;
    std::map<std::string, std::string> config;       // cấu hình hiệu lực lần đọc gần nhất (bảng settings)
    // Config hành vi (WorkerPorts::behavior): bản hợp lệ đang chạy, dấu file lần đọc gần nhất, file hiện có đang sai.
    std::shared_ptr<const contracts::BehaviorConfig> behavior;
    std::string behavior_stamp;
    bool behavior_invalid = false;
    std::string behavior_problems = "[]";            // lỗi của lần nạp gần nhất
    std::set<std::string> denied;                     // công tắc bị hard_deny của world tắt
    std::shared_ptr<const contracts::BehaviorConfig> live;   // bản đưa cho bộ não: behavior đã áp hard_deny
    // Contract bản config đang chạy: giờ hệ thống lúc áp bản đang chạy, đã ghi dòng vào Store, đã log lỗi ghi.
    std::int64_t behavior_applied_ms = 0;
    bool running_written = false;
    bool running_fail_logged = false;
    bool policy_allows = true;                        // bot còn ở đúng world được giao
    std::uint64_t renewed_at = 0;                     // lần cuối nhận hoặc gia hạn được lease
    std::int64_t lease_until = 0;                     // giờ hệ thống (ms): trước lúc này chưa worker khác nào nhận được bot
    bool fenced = false;                              // worker khác đã nhận bot hoặc lease đã trả: mất quyền vĩnh viễn
    bool draining = false;                            // người vận hành xin dừng khi xong việc (desired=draining)
    bool stopped = false;                             // worker đã dừng bot (người vận hành tắt, mất lease, thoát)
    bool brain_failed = false;
    bool intents_settled = false;                     // đã đối chiếu ý định treo của phiên trước (#250)
    // Trí nhớ qua lần khởi động lại (KiemTheMobile#363): bản đang có trong kho; chưa đọc xong thì không ghi.
    bool recalled = false;
    std::map<std::string, std::string> memory;
    std::uint64_t next_memory = 0;
    bool memory_fail_logged = false;
    std::string kept;                                 // ý định treo không chứng minh được: "<loại> (<mã>: <bằng chứng>), ..."
    bool settle_fail_logged = false;
    // Việc ghi kho còn nợ vì kho bận; flush làm lại ở nhịp sau.
    std::vector<Kept> unsaved;
    std::int64_t role_due = 0;
    std::string status_due, quarantine_due;
    bool running_due = false;
    // Nhật ký vòng đời phiên (AGENTS.md, "Nhật ký vòng đời phiên"): đã vào game chưa, lúc nào, đang ở map nào.
    bool online = false;
    std::uint64_t online_since = 0;
    std::int64_t map = 0;
    std::string entry_cause;                          // lý do của lần đổi map đang diễn ra (portal/travel/revive/server)
    bool activity_known = false;
    std::string activity;
    std::uint64_t next_config = 0;
    // Người điều khiển bot (AGENTS.md, mục cùng tên). key là khóa lượt: không bao giờ vào log.
    struct Control {
        contracts::ControlState state = contracts::ControlState::bot;
        std::string key, by;
        contracts::ControlCode ending = contracts::ControlCode::none;   // returning: vì sao trả
        bool linked = false;                          // kết nối của người điều khiển còn sống
        bool driven = false;                          // từ lúc giao hoặc nối lại đã có gói đầu tiên của người
        bool settled = false;                         // mất kết nối: đã dọn xong những gì họ để dở
        std::uint64_t asked_at = 0, since = 0;        // lúc xin, lúc được giao
        std::uint64_t lost_at = 0, input_at = 0, transfer_at = 0;
        std::uint64_t packets = 0, dropped = 0;
        std::map<contracts::ControlCode, std::uint64_t> told;   // lần báo bỏ gói gần nhất theo mã
    } control;
    std::map<std::string, std::string> open_ops;      // ý định phiên này đã mở mà chưa có kết quả rõ -> loại, cho dòng log từ chối
    // Đo độ trễ (AGENTS.md, mục cùng tên): ý định đang mở và lúc gửi gói đầu tiên của nó. Chỉ dùng khi bật đo.
    struct Timed {
        std::string id, op;
        std::optional<LatencyLog::Clock::time_point> sent;
    };
    std::optional<Timed> timed;
    contracts::StartIntent start;
    contracts::FinishIntent finish;
    contracts::Send send;
    std::unique_ptr<contracts::GameConnection> connection;
};

class Loop {
public:
    Loop(WorkerPorts& ports, std::string world, Settings settings)
        : p_(ports), world_(std::move(world)), s_(std::move(settings)) {
        if (!s_.latency_file.empty())
            latency_ = std::make_unique<LatencyLog>(s_.latency_file, std::uint64_t(s_.latency_mb) * 1024 * 1024);
    }

    ~Loop() {
        for (auto& [id, bot] : active_) stop(*bot, "bot dừng");
    }

    int run() {
        try {
            return loop();
        } catch (const std::exception& e) {
            for (auto& [id, bot] : active_) bot->tracer->fault(std::string("worker stopped: ") + e.what());
            throw;
        }
    }

private:
    int loop() {
        const auto since = monotonic_ms();
        std::cout << "worker-ready=PASS worker=" << p_.worker_id << " core-api=" << ktmcore::api_version()
                  << " max_sessions=" << s_.capacity
                  << " io_threads=1\n" << std::flush;
        if (latency_) std::cout << "latency-file=ON path=" << s_.latency_file << " max-mb=" << s_.latency_mb << "\n" << std::flush;
        while (alive && (s_.duration == 0 || monotonic_ms() - since < std::uint64_t(s_.duration) * 1000)) {
            const auto now = monotonic_ms();
            ++pass_;
            if (now - last_admin_ >= 400) { last_admin_ = now; admit(now); }
            if (now - last_lease_ >= 800) { last_lease_ = now; renew(); }
            tidy();
            for (auto& [id, bot] : active_) refresh_config(*bot, now);
            // Có người đang lái: gói của họ tới qua FrameTap, không đánh thức được wait nên chờ ngắn hơn.
            const bool driven = std::any_of(active_.begin(), active_.end(), [](const auto& row) {
                return row.second->control.state == contracts::ControlState::human && row.second->control.linked; });
            p_.connections.wait(driven ? 10 : 30);
            for (auto& [id, bot] : active_) poll(*bot);
            for (auto& [id, bot] : active_) (void)flush(*bot);
            drain();
            for (auto& [id, bot] : active_) tick(*bot);
            // Ngoài tick: bot đã mất kết nối, bị cách ly hay có người lái vẫn còn điều chưa ghi.
            for (auto& [id, bot] : active_)
                if (now >= bot->next_memory) { bot->next_memory = now + 1000; save_memory(*bot); }
            if (p_.frames) p_.frames->poll();
            for (auto& [id, bot] : active_) control(*bot);
            std::uint64_t online = 0;
            for (const auto& [id, bot] : active_)
                if (bot->connection->phase() == contracts::ConnectionPhase::online) ++online;
            peak_online_ = std::max(peak_online_, online);
            if (now - last_report_ >= 2000) { last_report_ = now; report(online); }
            if (p_.journal && now - last_journal_ >= 1000) { last_journal_ = now; p_.journal->flush_all(); }
        }
        return shutdown();
    }

    // ----- Kho bận (AGENTS.md, "Kho bận") -----
    // Ghi nhận một lần bận: log lúc bắt đầu đợt, và thôi ghi kho tới nhịp sau để không chờ 75 ms cho từng bot.
    void busy(const char* where, const std::exception& e) {
        busy_pass_ = pass_;
        if (busy_since_) return;
        busy_since_ = monotonic_ms();
        std::cout << "store-busy=WAIT where=" << where << " reason=" << e.what() << "\n" << std::flush;
    }
    void usable() {
        if (!busy_since_) return;
        std::cout << "store-busy=OK waited-ms=" << monotonic_ms() - busy_since_ << "\n" << std::flush;
        busy_since_ = 0;
    }
    // Ghi kho. false: kho bận, chưa ghi gì, nơi gọi làm lại ở nhịp sau. Lỗi khác ném như cũ.
    template<class F> bool write(const char* where, F&& fn) {
        if (busy_pass_ == pass_) return false;
        try { fn(); } catch (const contracts::StoreBusy& e) { busy(where, e); return false; }
        usable();
        return true;
    }

    // Quyền với bot (AGENTS.md, "Giữ lease khi worker bị đứng"). Lease quá hạn vì máy đứng mà chưa ai nhận thì gia hạn và
    // chơi tiếp; worker khác đã nhận thì mất quyền vĩnh viễn; kho bận mà lease đã hết hạn thì chưa biết: không gửi gói,
    // không gọi bộ não, cũng không coi là mất.
    enum class Right { mine, lost, unknown };
    Right right(Bot& bot) {
        if (bot.fenced) return Right::lost;
        try {
            if (p_.store.holds(bot.record.id, bot.lease)) return Right::mine;
        } catch (const contracts::StoreBusy& e) {
            busy("lease", e);
            return std::int64_t(wall_ms()) < bot.lease_until ? Right::mine : Right::unknown;
        }
        bool renewed = false;
        const auto until = std::int64_t(wall_ms()) + s_.lease_ttl;
        if (!write("lease", [&] { renewed = p_.store.renew(bot.record.id, bot.lease, s_.lease_ttl); })) return Right::unknown;
        if (!renewed) {
            bot.fenced = true;
            return Right::lost;
        }
        bot.lease_until = until;
        const auto now = monotonic_ms();
        say(std::cout, bot.journal, "lease-kept=" + bot.record.id + " epoch=" + std::to_string(bot.lease.epoch) +
                                        " stalled-ms=" + std::to_string(now - bot.renewed_at));
        bot.renewed_at = now;
        return Right::mine;
    }

    // Lưu một kết quả; ném StoreBusy khi chưa lưu được. Store đòi lease còn hạn: vừa quá hạn mà vẫn còn quyền thì lưu lại.
    bool save(Bot& bot, const Bot::Kept& k) {
        if (busy_pass_ == pass_) throw contracts::StoreBusy("kho đang bận");
        bool ok = p_.store.finish_gameplay_intent(k.outcome, k.current, bot.lease, k.receipt, k.reconciled);
        if (!ok && lapsed(bot)) ok = p_.store.finish_gameplay_intent(k.outcome, k.current, bot.lease, k.receipt, k.reconciled);
        if (ok) usable();
        return ok;
    }
    bool save_kept(Bot& bot) {
        while (!bot.unsaved.empty()) {
            bool ok = false;
            try { ok = save(bot, bot.unsaved.front()); }
            catch (const contracts::StoreBusy& e) { busy("intent-finish", e); return false; }
            const auto id = bot.unsaved.front().outcome.request.intent_id;
            bot.unsaved.erase(bot.unsaved.begin());
            bot.tracer->add("intent", "finish=" + id + " saved=" + (ok ? "1" : "0") + " after-busy=1");
            // Bộ não đã được báo là lưu xong nên phải dừng nó: ý định còn treo trong kho.
            if (!ok && !bot.fenced && !bot.stopped && !bot.brain_failed) quarantine(bot, "kho từ chối kết quả thao tác " + id);
        }
        return true;
    }
    static bool due(const Bot& bot) {
        return bot.role_due || !bot.unsaved.empty() || !bot.status_due.empty() || !bot.quarantine_due.empty() || bot.running_due;
    }
    // Làm nốt việc ghi kho còn nợ của bot, theo thứ tự các việc sau cần việc trước. true: không còn nợ.
    bool flush(Bot& bot) {
        if (!due(bot)) return true;
        const auto own = right(bot);
        if (own != Right::mine) return own == Right::lost;
        if (bot.role_due) save_role(bot);
        if (!bot.role_due) (void)save_kept(bot);
        if (!bot.quarantine_due.empty()) save_quarantine(bot);
        if (!bot.status_due.empty()) save_status(bot);
        if (bot.running_due) {
            const bool over = bot.stopped || bot.brain_failed || bot.connection->phase() == contracts::ConnectionPhase::ended;
            if (over) clear_running(bot); else put_running(bot);
        }
        return !due(bot);
    }
    // Trạng thái hiện trên dashboard: giá trị mới nhất thắng; mất quyền thì không ghi.
    void set_status(Bot& bot, const char* status) {
        bot.status_due = status;
        save_status(bot);
    }
    void save_status(Bot& bot) {
        const auto own = right(bot);
        if (own == Right::unknown) return;
        if (own == Right::mine && !write("status", [&] { p_.store.mark_status(bot.record.id, bot.status_due); })) return;
        bot.status_due.clear();
    }
    // Role server báo lúc đăng nhập mà kho chưa ghi được. Không ghi được vì lý do khác thì chỉ bot này ra khỏi game.
    void save_role(Bot& bot) {
        try {
            bool ok = false;
            if (!write("role", [&] { ok = p_.store.update_role(bot.record.id, bot.role_due); })) return;
            if (!ok) bot.connection->end({contracts::SessionEndCause::login_rejected, "role không khớp role đã lưu của bot", 0});
        } catch (const std::exception& e) {
            journal_error(bot, "role", e.what());
            bot.connection->end({contracts::SessionEndCause::bot_fault, e.what(), 0});
        }
        bot.role_due = 0;
    }

    // Bot đã dừng: kết quả thao tác, trạng thái offline và trả lease phải vào kho rồi mới được nhận lại bot.
    void retire(std::unique_ptr<Bot> bot) { closing_[bot->record.id] = std::move(bot); }
    void tidy() {
        for (auto it = closing_.begin(); it != closing_.end();) it = close_out(*it->second) ? closing_.erase(it) : std::next(it);
    }
    bool close_out(Bot& bot) {
        bot.status_due.clear();                          // offline thay mọi trạng thái còn nợ
        if (bot.running_due) clear_running(bot);
        const auto own = right(bot);
        if (own == Right::lost) return !bot.running_due;
        if (own == Right::unknown || !flush(bot)) return false;
        return write("stop", [&] {
            p_.store.mark_status(bot.record.id, "offline");
            p_.store.release(bot.record.id, bot.lease);
        });
    }

    // Trạng thái mong muốn của người vận hành: bot ra khỏi game khi xong việc đang làm.
    static constexpr const char* desired_draining = "draining";
    static contracts::SessionEnd lost() {
        return {contracts::SessionEndCause::lease_lost, "worker khác đã nhận bot", 0};
    }

    // ----- Dừng khi xong việc đang làm (AGENTS.md, "Dừng khi xong việc") -----
    // Không còn thao tác nào chờ kết quả. Bot đã ra ngoài game hoặc bị cách ly thì phiên này không đóng thêm được thao tác
    // nào nữa: chỉ còn chờ kết quả chưa vào kho. Kho bận thì chưa biết: nhịp sau hỏi lại.
    bool at_rest(Bot& bot) {
        if (!bot.unsaved.empty()) return false;
        if (bot.brain_failed || bot.connection->phase() == contracts::ConnectionPhase::ended) return true;
        try {
            return p_.store.unresolved_intents(bot.record.id).empty();
        } catch (const contracts::StoreBusy& e) {
            busy("drain", e);
            return false;
        }
    }
    // Hỏi ở mỗi nhịp, sau khi đọc gói và trước khi bộ não quyết định: thao tác vừa xong thì bot ra ngay ở nhịp đó.
    void drain() {
        for (auto it = active_.begin(); it != active_.end();)
            it = it->second->draining && at_rest(*it->second) ? leave(it) : std::next(it);
    }
    using Active = std::map<std::string, std::unique_ptr<Bot>>;
    Active::iterator leave(Active::iterator it) {
        auto& bot = *it->second;
        totals_[it->first] = {bot.connection->metrics().hb_sent, bot.connection->metrics().hb_ack};
        if (right(bot) == Right::lost) bot.connection->end(lost());
        stop(bot, "bot dừng");
        say(std::cout, bot.journal, "bot-stopped=" + it->first);
        retire(std::move(it->second));
        return active_.erase(it);
    }

    void admit(std::uint64_t now) {
        std::vector<contracts::BotRecord> bots;
        try { bots = p_.store.bots(world_); } catch (const contracts::StoreBusy& e) { busy("bots", e); return; }
        std::set<std::string> wanted, draining;
        for (const auto& b : bots) {
            if (b.desired == "online") wanted.insert(b.id);
            else if (b.desired == desired_draining) draining.insert(b.id);
        }
        for (auto it = active_.begin(); it != active_.end();) {
            auto& bot = *it->second;
            const bool waits = draining.contains(it->first);
            if (waits && !bot.draining && !at_rest(bot)) say(std::cout, bot.journal, "bot-draining=" + it->first);
            bot.draining = waits;
            it = wanted.contains(it->first) || waits ? std::next(it) : leave(it);
        }
        drain();
        tidy();
        for (auto it = rejected_.begin(); it != rejected_.end();)
            it = wanted.contains(it->first) ? std::next(it) : rejected_.erase(it);
        try { take(bots, now); } catch (const contracts::StoreBusy& e) { busy("admit", e); }
    }

    // Nhận bot được bật mà chưa ai chạy. Kho bận trước khi có lease thì ném StoreBusy, lượt sau làm lại từ đầu.
    void take(const std::vector<contracts::BotRecord>& bots, std::uint64_t now) {
        for (const auto& b : bots) {
            if (b.desired != "online" || active_.contains(b.id) || closing_.contains(b.id) || int(active_.size()) >= s_.capacity)
                continue;
            // Config hành vi nạp trước khi xin lease: sai thì không chạy bot này tới khi file đổi.
            std::shared_ptr<const contracts::BehaviorConfig> behavior;
            std::string stamp;
            if (p_.behavior) {
                stamp = p_.behavior->stamp(b);
                if (auto r = rejected_.find(b.id); r != rejected_.end() && r->second == stamp) continue;
                auto loaded = p_.behavior->load(b);
                if (!loaded.ok()) {
                    p_.store.mark_status(b.id, "config_invalid");
                    report_invalid(b.id, loaded.problems);
                    rejected_[b.id] = stamp;
                    continue;
                }
                rejected_.erase(b.id);
                behavior = std::move(loaded.config);
            }
            auto pol = p_.store.effective(b);
            const auto max_world = std::min(s_.world_limit, from_policy(pol, "max_online", s_.world_limit));
            if (max_world <= 0) continue;
            auto lease = p_.store.acquire(b.id, p_.worker_id, s_.lease_ttl, max_world);
            if (!lease.granted) continue;
            try {
                start_bot(b, std::move(pol), lease, now, std::move(behavior), std::move(stamp));
            } catch (...) {
                (void)write("admit", [&] { p_.store.release(b.id, lease); });   // bận thì lease tự hết hạn
                throw;
            }
        }
    }

    void start_bot(const contracts::BotRecord& b, std::map<std::string, contracts::ConfigValue> pol,
                   const contracts::Lease& lease, std::uint64_t now,
                   std::shared_ptr<const contracts::BehaviorConfig> behavior, std::string stamp) {
        auto bot = std::make_unique<Bot>();
        Bot* self = bot.get();
        bot->record = b;
        bot->lease = lease;
        bot->renewed_at = monotonic_ms();
        bot->lease_until = lease.expires;
        bot->tracer = &p_.traces.bot(b.id);
        bot->config = values_of(pol);
        bot->tracer->enable(trace_on(bot->config));
        bot->journal = journal_of(b.id);
        bot->brain = p_.brain ? p_.brain(b, pol) : nullptr;
        if (!bot->brain) throw std::runtime_error("brain factory returned no brain for bot " + b.id);
        if (behavior) {
            // Trước nhịp đầu: bộ não chuyển bản này cho mọi module con.
            bot->behavior = std::move(behavior);
            bot->behavior_stamp = std::move(stamp);
            bot->denied = denied_keys(bot->config, bot->behavior->schema());
            apply_behavior(*bot);
            apply_journal_limits(*bot);
            report_applied(*bot);
            put_running(*bot);
        }
        bot->next_config = now + 1000;
        bind_io(*bot);
        session_line(*bot, "login-start", "bot=" + b.id + " world=" + b.world + " account=" + b.account +
                                              " cause=operator_start");

        contracts::ConnectionConfig cfg;
        cfg.bot_id = b.id;
        cfg.world_id = b.world;
        cfg.user = b.account;
        cfg.password = s_.password;
        cfg.host = s_.host;
        cfg.sdk_port = s_.sdk_port;
        cfg.game_port = s_.gs_port;
        cfg.expected_role = b.role;
        cfg.max_queued_bytes = std::size_t(from_policy(pol, "max_queued_bytes", 1048576));
        cfg.lease_epoch = std::uint64_t(lease.epoch);
        // Session chỉ biết còn quyền hay không; worker không gọi poll khi chưa biết, nên ở đây chưa biết không phải là mất.
        cfg.owns_lease = [this, self] {
            try {
                const auto record = p_.store.bot(self->record.id);
                if (!record || (record->desired != "online" && record->desired != desired_draining)) return false;
            } catch (const contracts::StoreBusy& e) { busy("bots", e); }
            return right(*self) != Right::lost;
        };
        cfg.stop_cause = [this, self] {
            return right(*self) == Right::lost ? contracts::SessionEndCause::lease_lost : contracts::SessionEndCause::operator_stop;
        };
        cfg.assign_role = [this, self](std::int64_t role) {
            if (right(*self) == Right::lost) return false;
            bool ok = false;
            if (write("role", [&] { ok = p_.store.update_role(self->record.id, role); })) return ok;
            if (role <= 0 || (self->record.role && self->record.role != role)) return false;   // Store cũng sẽ từ chối
            self->role_due = role;
            return true;
        };
        cfg.gameplay = true;
        cfg.observe_gameplay = s_.observe_gameplay;
        cfg.catalog = nullptr;                        // session dùng catalog gameplay mặc định
        cfg.tracer = bot->tracer;
        bot->connection = p_.connections.open(cfg);
        if (!bot->connection) throw std::runtime_error("connection pool refused bot " + b.id);

        contracts::ConnectionHooks hooks;
        // Vòng đời phiên (một phiên, một bộ não): role_loaded → on_online → (on_map_change → on_region_entered)* →
        // on_ended. Không có đường nào đăng nhập lại; chỉ người vận hành tắt rồi bật mới dựng phiên mới.
        hooks.on_role_loaded = [this, self](const contracts::SessionIdentity& identity) {
            if (self->stopped || self->brain_failed || identity.bot_id != self->record.id || right(*self) == Right::lost) return false;
            const bool ok = with_io(*self, [&](contracts::GameIo& io) { return self->brain->role_loaded(io); });
            if (!ok) self->tracer->fault("role load rejected by brain: " + self->brain->status().reason);
            return ok;
        };
        hooks.on_online = [this, self](const contracts::SessionIdentity& identity) {
            const auto at = where(*self);
            self->online = true;
            self->online_since = monotonic_ms();
            self->map = at.map;
            session_line(*self, "login-ok", "bot=" + self->record.id + " role=" + std::to_string(identity.role_id) +
                                                " map=" + std::to_string(at.map) + " x=" + std::to_string(at.x) +
                                                " y=" + std::to_string(at.y) + " level=" + std::to_string(at.level) +
                                                " generation=" + std::to_string(identity.connection_generation));
            set_status(*self, "online");
            control_notice(*self);
        };
        // Server đã gửi 123: kết nối luôn làm theo (cùng socket). Worker chỉ hỏi bộ não lần đổi map này có phải do
        // nó (cổng, Xa Phu, hồi sinh) để ghi lý do; không khớp thì lý do là server.
        hooks.on_map_change = [self](const contracts::SessionIdentity& identity, int destination) {
            const auto entry = self->brain_failed ? std::nullopt : self->brain->region_entry();
            const bool mine = entry && contracts::same_authority(entry->session, identity) &&
                              entry->destination_map == destination;
            self->entry_cause = mine ? (entry->cause.empty() ? std::string("portal") : entry->cause) : "server";
            self->tracer->add("phase", "region-entry map=" + std::to_string(destination) + " cause=" + self->entry_cause);
        };
        // Đã vào map mới trên cùng phiên: bộ não xác nhận (true) hoặc lập lại kế hoạch (false); phiên giữ nguyên.
        hooks.on_region_entered = [this, self](const contracts::SessionIdentity& identity) {
            const auto at = where(*self);
            const auto from = self->map;
            self->map = at.map;
            const auto cause = self->entry_cause.empty() ? std::string("server") : self->entry_cause;
            self->entry_cause.clear();
            session_line(*self, "map-change", "bot=" + self->record.id + " role=" + std::to_string(identity.role_id) +
                                                  " from=" + std::to_string(from) + " to=" + std::to_string(at.map) +
                                                  " x=" + std::to_string(at.x) + " y=" + std::to_string(at.y) +
                                                  " cause=" + cause +
                                                  " generation=" + std::to_string(identity.connection_generation));
            if (self->stopped || self->brain_failed || right(*self) == Right::lost) return;
            const bool expected =
                with_io(*self, [&](contracts::GameIo& io) { return self->brain->region_entered(io); });
            if (expected)
                say(std::cout, self->journal, "main-portal-region=PASS role=" + std::to_string(identity.role_id) +
                                                  " map=" + std::to_string(at.map) + " generation=" +
                                                  std::to_string(identity.connection_generation));
        };
        // Phiên kết thúc (contract connection.hpp): ghi đúng một dòng logout hoặc login-failed có lý do và ai gây ra.
        // Không do người vận hành thì bot ra ngoài game (disconnected) và chờ người vận hành tắt rồi bật lại.
        hooks.on_ended = [this, self](const contracts::SessionIdentity& old, const contracts::SessionEnd& end) {
            const auto cause = std::string(contracts::session_end_cause_name(end.cause));
            const bool stopping = end.cause == contracts::SessionEndCause::operator_stop ||
                                  end.cause == contracts::SessionEndCause::lease_lost;
            end_control(*self, stopping ? contracts::ControlCode::stopped : contracts::ControlCode::session_ended);
            if (self->online) {
                const auto at = where(*self);
                session_line(*self, "logout", "bot=" + self->record.id + " role=" + std::to_string(old.role_id) +
                                                  " cause=" + cause + " code=" + std::to_string(end.server_code) +
                                                  " map=" + std::to_string(at.map) + " x=" + std::to_string(at.x) +
                                                  " y=" + std::to_string(at.y) + " online-ms=" +
                                                  std::to_string(monotonic_ms() - self->online_since) +
                                                  " reason=\"" + end.reason + "\"");
            } else {
                session_line(*self, "login-failed", "bot=" + self->record.id + " cause=" + cause +
                                                        " code=" + std::to_string(end.server_code) +
                                                        " reason=\"" + end.reason + "\"");
            }
            const bool was_online = std::exchange(self->online, false);
            // Worker tự dừng bot (stop) đã báo bộ não và bên nhận khung.
            if (self->stopped) return;
            // Kho lỗi lúc đóng ý định dở: ý định còn treo trong nhật ký cho lần bật lại, không được làm dừng worker.
            try {
                self->brain->interrupted(self->finish);
                self->brain->socket_closed(old, monotonic_ms(), self->finish);
            } catch (const std::exception& e) {
                journal_error(*self, "session-end", e.what());
            }
            if (latency_ && !stopping) time_drop(*self, cause, was_online);
            if (self->sink) self->sink->disconnected(stopping ? "bot dừng" : "bot mất kết nối");
            if (!stopping && right(*self) != Right::lost) {
                set_status(*self, "disconnected");
                clear_running(*self);
            }
        };
        // Mọi gói kết nối đã gửi (cả đăng nhập, nhịp tim của session) tới bên nhận khung đúng một lần.
        hooks.on_sent = [self](int command, std::span<const std::uint8_t> body) {
            if (self->sink) self->sink->frame(FrameDirection::bot_to_server, command, body);
        };
        bot->connection->set_hooks(std::move(hooks));
        if (p_.frames) bot->sink = p_.frames->open(b.id);
        active_.emplace(b.id, std::move(bot));
        set_status(*self, "starting");
    }

    // Store từ chối vì lease vừa quá hạn mà worker vẫn còn quyền (đã gia hạn lại): làm lại được một lần. Chưa biết còn quyền
    // hay không thì ném StoreBusy, không coi là bị từ chối.
    bool lapsed(Bot& bot) {
        if (bot.fenced || p_.store.holds(bot.record.id, bot.lease)) return false;
        const auto own = right(bot);
        if (own == Right::unknown) throw contracts::StoreBusy("chưa xác nhận được quyền giữ bot");
        return own == Right::mine;
    }

    bool no_longer_wanted(const Bot& bot) {
        const auto record = p_.store.bot(bot.record.id);
        return record && record->desired != "online";
    }

    // Nhật ký ý định (ghi trước khi gửi, kèm lease) và đường gửi gói của bộ não.
    void bind_io(Bot& bot) {
        Bot* self = &bot;
        bot.start = [this, self](const contracts::ProtocolRequest& request, const std::string& before) {
            // Người sắp hoặc đang điều khiển: chưa làm lúc này, không phải lỗi của bộ não.
            if (self->control.state != contracts::ControlState::bot) throw contracts::StoreBusy("đang nhường người điều khiển");
            bool ok = false;
            try {
                // Kết quả còn giữ phải vào kho trước mọi ý định mới.
                if (busy_pass_ == pass_ || !self->unsaved.empty()) throw contracts::StoreBusy("kho đang bận");
                ok = p_.store.start_gameplay_intent(request, self->lease, before);
                // Store đòi lease còn hạn: vừa quá hạn mà vẫn còn quyền thì gia hạn rồi ghi lại.
                if (!ok && lapsed(*self)) ok = p_.store.start_gameplay_intent(request, self->lease, before);
                if (ok) usable();
            } catch (const contracts::StoreBusy& e) {
                busy("intent-start", e);
                throw;
            } catch (const std::exception& e) {
                journal_error(*self, "store", e.what());
                throw;
            }
            // Người vận hành vừa xin dừng: Store không nhận ý định mới. Đó không phải lỗi của bộ não, chỉ là chưa làm lúc này;
            // hỏi thẳng kho vì lệnh có thể tới giữa hai lần admit (KiemTheMobile#280).
            if (!ok && no_longer_wanted(*self)) {
                self->tracer->add("intent", "start=" + request.intent_id + " op=" + request.capability_id + " held=stopping");
                throw contracts::StoreBusy("bot đang chờ dừng");
            }
            if (ok) self->open_ops[request.intent_id] = request.capability_id;
            if (ok && latency_) self->timed = Bot::Timed{request.intent_id, request.capability_id, {}};
            const auto now = monotonic_ms();
            std::ostringstream text;
            text << "start=" << request.intent_id << " op=" << request.capability_id << " admitted=" << ok
                 << " allowed-ms=" << (request.deadline_monotonic_ms > now ? request.deadline_monotonic_ms - now : 0)
                 << " before=" << before;
            self->tracer->add("intent", text.str());
            if (self->journal)
                self->journal->record(contracts::JournalKind::intent, request.capability_id,
                                      "id=" + request.intent_id + " admitted=" + (ok ? "1" : "0") + " allowed-ms=" +
                                          std::to_string(request.deadline_monotonic_ms > now ? request.deadline_monotonic_ms - now : 0) +
                                          " before=" + quoted(before));
            return ok;
        };
        bot.finish = [this, self](const contracts::ProtocolOutcome& outcome, const contracts::SessionIdentity& current,
                                  const std::string& receipt, bool reconciled) {
            Bot::Kept kept{outcome, current, receipt, reconciled};
            bool ok = false, later = !self->unsaved.empty();
            try {
                if (!later) ok = save(*self, kept);
            } catch (const contracts::StoreBusy& e) {
                busy("intent-finish", e);
                later = true;
            } catch (const std::exception& e) {
                journal_error(*self, "store", e.what());
                throw;
            }
            if (later) { self->unsaved.push_back(std::move(kept)); ok = true; }
            if (ok && outcome.phase != contracts::RequestPhase::indeterminate) self->open_ops.erase(outcome.request.intent_id);
            if (ok && latency_) time_result(*self, outcome);
            const std::string saved = later ? "later" : ok ? "1" : "0";
            static constexpr const char* phases[] = {"not-sent", "pending", "confirmed", "rejected", "timed-out", "indeterminate",
                                                     "superseded"};
            const auto now = monotonic_ms();
            const auto deadline = outcome.request.deadline_monotonic_ms;
            std::ostringstream text;
            text << "finish=" << outcome.request.intent_id << " phase=" << phases[std::size_t(outcome.phase) % 7]
                 << (outcome.evidence == contracts::Evidence::client_prediction ? " evidence=client-prediction" : "")
                 << " saved=" << saved << " left-ms="
                 << (deadline > now ? std::int64_t(deadline - now) : -std::int64_t(now - deadline))
                 << " result=" << receipt;
            self->tracer->add("intent", text.str());
            if (self->journal)
                self->journal->record(contracts::JournalKind::result, outcome.request.capability_id,
                                      "id=" + outcome.request.intent_id + " phase=" + phases[std::size_t(outcome.phase) % 7] +
                                          " evidence=" + (outcome.evidence == contracts::Evidence::client_prediction ? "client-prediction" : "server") +
                                          " reconciled=" + (reconciled ? "1" : "0") + " saved=" + saved +
                                          " result=" + quoted(receipt));
            return ok;
        };
        bot.send = [this, self](int command, std::span<const std::uint8_t> body) {
            if (self->stopped || !self->connection || !self->policy_allows || right(*self) != Right::mine) return false;
            if (self->control.state == contracts::ControlState::human || self->control.state == contracts::ControlState::returning)
                return false;
            const bool first = latency_ && self->timed && !self->timed->sent;
            const auto sent_at = first ? LatencyLog::Clock::now() : LatencyLog::Clock::time_point{};
            const bool sent = self->connection->transmit(
                ktmcore::serialization::Frame{command, ktmcore::serialization::Bytes(body.begin(), body.end())});
            if (first && sent && self->timed) self->timed->sent = sent_at;
            std::ostringstream text;
            text << "cmd=" << command << " bytes=" << body.size()
                 << " queued=" << self->connection->queued_bytes() << " ok=" << sent;
            self->tracer->add("send", text.str());
            return sent;
        };
    }

    // ----- Đo độ trễ (AGENTS.md, mục cùng tên) -----
    // Kết quả của ý định đang đo. Chưa rõ kết quả mà còn trong hạn thì chưa phải kết thúc: chờ lần đóng sau hoặc lúc rớt mạng.
    void time_result(Bot& bot, const contracts::ProtocolOutcome& outcome) {
        if (!bot.timed || bot.timed->id != outcome.request.intent_id) return;
        using Phase = contracts::RequestPhase;
        const char* result = nullptr;
        switch (outcome.phase) {
        case Phase::confirmed: result = "confirmed"; break;
        case Phase::superseded: result = "superseded"; break;
        case Phase::timed_out: result = "timeout"; break;
        case Phase::rejected:
        case Phase::indeterminate:
            // Hết hạn chờ thì gameplay đóng bằng một trong hai pha này, dù server chưa trả lời gì.
            if (monotonic_ms() >= outcome.request.deadline_monotonic_ms) result = "timeout";
            else if (outcome.phase == Phase::rejected) result = "rejected";
            else return;
            break;
        case Phase::not_sent:
        case Phase::pending: break;
        }
        if (result)
            latency_->add(bot.record.id, bot.timed->op, result, bot.timed->sent,
                          outcome.evidence == contracts::Evidence::client_prediction ? ",\"evidence\":\"client-prediction\"" : "");
        bot.timed.reset();
    }
    void time_drop(Bot& bot, const std::string& cause, bool was_online) {
        const auto extra = ",\"cause\":\"" + cause + "\"";
        if (bot.timed) latency_->add(bot.record.id, bot.timed->op, "disconnect", bot.timed->sent, extra);
        bot.timed.reset();
        if (was_online) latency_->add(bot.record.id, "session", "disconnect", {}, extra);
    }

    // Dựng GameIo của bot cho một lần gọi bộ não; mượn, không giữ qua lần gọi sau.
    template<class F>
    auto with_io(Bot& bot, F&& fn) -> decltype(fn(std::declval<contracts::GameIo&>())) {
        const auto view = bot.connection->view();
        const auto budget = budget_of(bot, view);
        contracts::GameIo io{view, budget, bot.connection->receiver(), bot.connection->schema(),
                             monotonic_ms(), bot.start, bot.finish, bot.send, bot.tracer};
        return fn(io);
    }

    // Nhật ký của bot; lần đầu lấy thì che mật khẩu trước mọi dòng.
    contracts::BotJournal* journal_of(const std::string& id) {
        if (!p_.journal) return nullptr;
        auto& journal = p_.journal->bot(id);
        journal.hide(s_.password);
        return &journal;
    }
    // Dòng worker tự in ngoài phạm vi bot của gốc: ra log như cũ và vào nhật ký của bot theo classify_journal_line.
    static void say(std::ostream& out, contracts::BotJournal* journal, const std::string& line) {
        out << line << "\n" << std::flush;
        if (!journal) return;
        const auto entry = contracts::classify_journal_line(line);
        journal->record(entry.kind, entry.event, entry.text);
    }
    // Nhật ký (contract nhat-ky-bot, src/worker/AGENTS.md "Nhật ký"). Giá trị đặt trong "..." và cắt ở 512 byte.
    static std::string quoted(std::string_view text) {
        std::string out(text.substr(0, 512));
        for (char& c : out) if (c == '"') c = '\'';
        return "\"" + out + "\"";
    }
    // Một dòng nhật ký vòng đời phiên: stdout (worker.log), trace `phase` của bot cùng nội dung, và nhật ký của bot
    // (loại session, sự kiện bot-session, nội dung là phần sau "bot-session="; gốc bỏ qua dòng stdout này).
    // Không bao giờ chứa mật khẩu hay token: chỉ ghi các trường do worker chọn.
    static void session_line(Bot& bot, const char* kind, const std::string& fields) {
        const auto text = std::string("bot-session=") + kind + " " + fields;
        std::cout << text << "\n" << std::flush;
        bot.tracer->add("phase", text);
        if (bot.journal) bot.journal->record(contracts::JournalKind::session, "bot-session", text.substr(12));
    }
    static void journal_error(Bot& bot, const char* where, const std::string& reason) {
        if (bot.journal)
            bot.journal->record(contracts::JournalKind::error, "worker-error",
                                std::string("where=") + where + " reason=" + quoted(reason));
    }
    // Giới hạn giữ nhật ký từ config hành vi của bot; gọi lại chỉ khi một trong hai khóa đổi. Schema thiếu khóa (chỉ có
    // ở schema thu nhỏ của test) thì không gọi: không có giá trị dự phòng.
    static void apply_journal_limits(Bot& bot) {
        if (!bot.journal || !bot.behavior) return;
        const auto& schema = bot.behavior->schema();
        if (!schema.find("journal_keep_days") || !schema.find("journal_max_mb")) return;
        const auto days = bot.behavior->integer("journal_keep_days"), mb = bot.behavior->integer("journal_max_mb");
        if (days == bot.journal_days && mb == bot.journal_mb) return;
        bot.journal_days = days;
        bot.journal_mb = mb;
        bot.journal->limits({days, mb * 1024 * 1024});
        bot.journal->record(contracts::JournalKind::config, "journal-limits",
                            "keep_days=" + std::to_string(days) + " max_mb=" + std::to_string(mb) + " sha=" +
                                bot.behavior->sha());
    }
    struct Where { std::int64_t map = 0, x = 0, y = 0, level = 0; };
    // Vị trí server đặt cho role (gói 104 lúc vào game, 123 lúc đổi map); 0 khi không còn trạng thái.
    static Where where(Bot& bot) {
        try {
            const auto& role = bot.connection->receiver().world.character.role;
            return {role.number(12), role.number(13), role.number(14), role.number(5)};
        } catch (const std::exception&) { return {}; }
    }

    // Dừng chủ động: đóng ý định đang chờ, đóng kết nối, báo bên nhận khung.
    void stop(Bot& bot, const char* reason) {
        if (bot.stopped) return;
        bot.stopped = true;
        save_memory(bot);
        end_control(bot, contracts::ControlCode::stopped);
        clear_running(bot);
        try {
            bot.brain->interrupted(bot.finish);
            // Socket còn sống thì báo bộ não trước khi đóng; đã đóng rồi thì socket_closed đã được gọi.
            const auto old = bot.connection->identity();
            if (old.valid()) bot.brain->socket_closed(old, monotonic_ms(), bot.finish);
        } catch (const std::exception& e) {
            bot.tracer->fault(e.what());
            journal_error(bot, "stop", e.what());
        }
        bot.connection->close();
        if (bot.sink) bot.sink->disconnected(reason);
    }

    void renew() {
        for (auto it = active_.begin(); it != active_.end();) {
            auto& bot = *it->second;
            auto own = right(bot);
            if (own == Right::mine) {
                bool renewed = false;
                const auto until = std::int64_t(wall_ms()) + s_.lease_ttl;
                if (write("lease", [&] { renewed = p_.store.renew(bot.record.id, bot.lease, s_.lease_ttl); })) {
                    if (renewed) { bot.renewed_at = monotonic_ms(); bot.lease_until = until; }
                    else own = Right::lost;
                }
            }
            if (own != Right::lost) { ++it; continue; }
            bot.fenced = true;
            bot.tracer->fault("lease lost");
            say(std::cerr, bot.journal, "worker-fenced=" + it->first);
            bot.connection->end(lost());
            stop(bot, "bot dừng");
            retire(std::move(it->second));
            it = active_.erase(it);
        }
        if (busy_pass_ == pass_) last_lease_ = 0;        // gia hạn không đợi tới lượt sau
    }

    // Đọc lại cấu hình hiệu lực mỗi giây; đổi thì báo bộ não ngay, không cần đăng nhập lại.
    void refresh_config(Bot& bot, std::uint64_t now) {
        if (now < bot.next_config) return;
        bot.next_config = now + 1000;
        std::optional<contracts::BotRecord> record;
        std::map<std::string, std::string> values;
        try {
            record = p_.store.bot(bot.record.id);
            if (record) values = values_of(p_.store.effective(*record));
        } catch (const contracts::StoreBusy& e) { busy("config", e); return; }
        if (!record) return;
        bot.policy_allows = record->world == bot.record.world;
        if (p_.behavior) reload_behavior(bot, *record);
        if (bot.behavior) enforce_hard_deny(bot, values);
        if (values == bot.config) return;
        // Khóa hành vi chỉ đọc từ file config hành vi; bảng settings chỉ còn khóa vận hành (trace, trần...).
        bot.config = std::move(values);
    }

    // File config hành vi của bot đổi (so dấu file): hợp lệ và khác sha thì áp ngay, không vào lại game; sai thì giữ
    // bản hợp lệ đang chạy và báo INVALID (config/README.md, "Worker nạp và nạp lại").
    void reload_behavior(Bot& bot, const contracts::BotRecord& record) {
        auto stamp = p_.behavior->stamp(record);
        if (stamp == bot.behavior_stamp) return;
        bot.behavior_stamp = std::move(stamp);
        auto loaded = p_.behavior->load(record);
        if (!loaded.ok()) {
            report_invalid(bot.record.id, loaded.problems);
            bot.behavior_invalid = true;
            bot.tracer->add("phase", "config-invalid keep sha=" + bot.behavior->sha());
            bot.behavior_problems = problems_json(loaded.problems);
            put_running(bot);
            return;
        }
        const bool changed = loaded.config->sha() != bot.behavior->sha();
        if (!changed && !bot.behavior_invalid) return;
        bot.behavior_invalid = false;
        bot.behavior_problems = "[]";
        if (changed) {
            bot.behavior = std::move(loaded.config);
            apply_behavior(bot);
            apply_journal_limits(bot);
            bot.tracer->add("phase", "config-reloaded sha=" + bot.behavior->sha());
        }
        report_applied(bot);
        put_running(bot);
    }
    // World đặt hay gỡ hard_deny lúc bot đang chạy: áp ngay, không vào lại game.
    void enforce_hard_deny(Bot& bot, const std::map<std::string, std::string>& values) {
        auto denied = denied_keys(values, bot.behavior->schema());
        if (denied == bot.denied) return;
        bot.denied = std::move(denied);
        apply_behavior(bot);
        std::string keys;
        for (const auto& key : bot.denied) keys += (keys.empty() ? "" : ",") + key;
        bot.tracer->add("phase", "hard-deny keys=" + (keys.empty() ? std::string("none") : keys));
        report_applied(bot);
        put_running(bot);
    }
    void apply_behavior(Bot& bot) {
        bot.live = bot.denied.empty()
                       ? bot.behavior
                       : std::make_shared<const DeniedConfig>(bot.behavior, bot.denied, bot.record.world);
        bot.brain->set_behavior_config(bot.live);
        bot.behavior_applied_ms = std::int64_t(wall_ms());
    }
    // Contract bản config đang chạy (config/README.md, "Bản đang chạy"): ghi bản bot đang giữ; lỗi ghi không dừng bot.
    void put_running(Bot& bot) {
        bot.running_due = false;
        if (!bot.live || bot.stopped || bot.brain_failed) return;
        const auto own = right(bot);
        bot.running_due = own == Right::unknown;
        if (own != Right::mine) return;
        contracts::RunningBehavior row{bot.record.id, p_.worker_id, bot.live->sha(), bot.live->json(),
                                       bot.behavior_applied_ms, std::int64_t(wall_ms()), !bot.behavior_invalid,
                                       bot.behavior_problems};
        running_store(bot, [&] { p_.store.put_running_behavior(row); bot.running_written = true; });
    }
    // Thôi chạy bot (dừng, mất lease, quarantined, thoát): xóa đúng dòng của worker này.
    void clear_running(Bot& bot) {
        bot.running_due = false;
        if (!bot.running_written) return;
        running_store(bot, [&] { p_.store.clear_running_behavior(bot.record.id, p_.worker_id); bot.running_written = false; });
    }
    template<class F> void running_store(Bot& bot, F&& save) {
        try {
            bot.running_due = !write("running", save);
            if (!bot.running_due) bot.running_fail_logged = false;
        } catch (const std::exception& e) {
            if (!bot.running_fail_logged)
                say(std::cout, bot.journal, "behavior-running=FAIL bot=" + bot.record.id + " reason=" + e.what());
            bot.running_fail_logged = true;
        }
    }
    void report_applied(const Bot& bot) {
        say(std::cout, bot.journal, "behavior-config=APPLIED bot=" + bot.record.id + " sha=" + bot.behavior->sha());
    }
    void report_invalid(const std::string& id, const std::vector<contracts::BehaviorProblem>& problems) {
        auto* journal = journal_of(id);
        for (const auto& p : problems)
            say(std::cout, journal, "behavior-config=INVALID bot=" + id + " origin=" + p.origin + " key=" + p.key +
                                        " reason=" + p.reason);
        if (problems.empty()) say(std::cout, journal, "behavior-config=INVALID bot=" + id + " origin= key= reason=không có config");
    }

    void poll(Bot& bot) {
        if (bot.stopped) return;
        const auto own = right(bot);
        if (own == Right::lost) { bot.connection->end(lost()); return; }
        if (own == Right::unknown) return;               // giữ kết nối, chưa đọc và chưa gửi gì
        const auto now = monotonic_ms();
        try {
            bot.connection->poll(now, [&](const ktmcore::serialization::Frame& frame,
                                          const ktmcore::session::WorldEvent& event) {
                // Gói 104 (tải role) chỉ tới lúc bắt tay; bộ não đã nhận nó qua on_role_loaded, nên chỉ chuyển cho
                // bên nhận khung để kênh xem bắt đầu phiên.
                try {
                    if (!bot.brain_failed && frame.command != 104)
                        with_io(bot, [&](contracts::GameIo& io) { bot.brain->observe(frame, event, io); });
                } catch (const contracts::StoreBusy&) {}   // start đã ghi nhận; nhịp sau bộ não quyết định lại
                if (bot.sink) bot.sink->frame(FrameDirection::server_to_bot, frame.command, frame.body);
            });
        } catch (const std::exception& e) {
            journal_error(bot, "poll", e.what());
            bot.connection->end({contracts::SessionEndCause::bot_fault, e.what(), 0});
        }
    }

    contracts::WorkerBudget budget_of(Bot& bot, const contracts::CoreStateView&) {
        contracts::WorkerBudget budget;
        budget.session = bot.connection->identity();
        budget.policy_revision = 1;
        budget.queued_bytes = bot.connection->queued_bytes();
        budget.max_queued_bytes = std::size_t(from_policy_values(bot.config, "max_queued_bytes", 1048576));
        budget.decision_tokens = 1;
        budget.worker_owns_lease = right(bot) == Right::mine;
        budget.online = bot.connection->phase() == contracts::ConnectionPhase::online;
        budget.policy_allows = bot.policy_allows;
        return budget;
    }
    static int from_policy_values(const std::map<std::string, std::string>& v, const std::string& key, int fallback) {
        auto it = v.find(key);
        if (it == v.end()) return fallback;
        try { return std::stoi(it->second); } catch (...) { return fallback; }
    }

    // Contract thao tác treo (AGENTS.md): bot đã online, trước nhịp đầu của bộ não. Bộ não phán quyết từng ý định của
    // phiên trước theo trạng thái server vừa gửi; worker đóng cái chứng minh được, giữ cái còn lại. Không gửi gói nào.
    // false: chưa làm được (kho bận), nhịp sau thử lại.
    bool settle_open_intents(Bot& bot) {
        try {
            const auto current = bot.connection->identity();
            if (!bot.connection->view().fresh_for(current)) return false;
            const auto at = where(bot);
            const auto place = " map=" + std::to_string(at.map) + " x=" + std::to_string(at.x) + " y=" + std::to_string(at.y) + " ";
            bot.kept.clear();
            for (const auto& intent : p_.store.open_intents(bot.record.id)) {
                using Phase = contracts::RequestPhase;
                const auto& request = intent.request;
                contracts::IntentVerdict verdict{Phase::indeterminate, "reason=no-authority-in-journal"};
                if (request.valid())
                    verdict = with_io(bot, [&](contracts::GameIo& io) { return bot.brain->judge_intent(intent, io); });
                const bool proven = verdict.phase == Phase::confirmed || verdict.phase == Phase::rejected;
                const bool closed = proven && bot.finish({request, verdict.phase, true, true}, current,
                                                         "server state after relogin;" + verdict.evidence, true);
                if (proven && !closed) verdict.evidence = "reason=store-refused;" + verdict.evidence;
                const char* result = !closed ? "unproven" : verdict.phase == Phase::confirmed ? "confirmed" : "rejected";
                say(std::cout, bot.journal, std::string("intent-reconciled=") + (closed ? "CLOSED" : "KEPT") + " id=" + request.intent_id +
                                                " kind=" + request.capability_id + " was=" +
                                                (intent.phase == Phase::pending ? "pending" : "indeterminate") + " result=" + result +
                                                place + verdict.evidence + " replay=0 bot=" + bot.record.id);
                if (!closed) bot.kept += (bot.kept.empty() ? "" : ", ") + request.capability_id + " (" + request.intent_id + ": " + verdict.evidence + ")";
            }
            return true;
        } catch (const contracts::StoreBusy& e) {
            busy("reconcile", e);
            return false;
        } catch (const std::exception& e) {
            // Kho lỗi: bot đứng yên trong game và thử lại; không ảnh hưởng bot khác.
            if (!bot.settle_fail_logged) journal_error(bot, "reconcile", e.what());
            bot.settle_fail_logged = true;
            return false;
        }
    }

    // Đọc trí nhớ của lần chạy trước rồi đưa cho bộ não. false: chưa đọc được, nhịp sau thử lại; bộ não chưa chạy.
    bool recall_memory(Bot& bot) {
        try {
            if (!write("memory", [&] { bot.memory = p_.store.memory(bot.record.id); })) return false;
            with_io(bot, [&](contracts::GameIo& io) { bot.brain->recall(bot.memory, io); });
            bot.memory_fail_logged = false;
            return bot.recalled = true;
        } catch (const std::exception& e) { memory_failed(bot, e.what()); return false; }
    }
    // Ghi phần đã đổi; không đổi thì không chạm kho. Kho bận hay lỗi thì lần sau ghi lại; không dừng bot.
    void save_memory(Bot& bot) {
        if (!bot.recalled) return;
        try {
            auto now = bot.brain->memory();
            for (const auto& [part, text] : bot.memory) now.try_emplace(part);   // phần không còn: ghi rỗng để xóa
            std::erase_if(now, [&](const auto& row) {
                const auto it = bot.memory.find(row.first);
                return it != bot.memory.end() ? it->second == row.second : row.second.empty();
            });
            if (now.empty() || right(bot) != Right::mine) return;
            for (const auto& [part, text] : now) {
                bool held = false;
                if (!write("memory", [&] { held = p_.store.put_memory(bot.record.id, bot.lease, part, text); }) || !held) return;
                if (text.empty()) bot.memory.erase(part); else bot.memory[part] = text;
                bot.memory_fail_logged = false;
            }
        } catch (const std::exception& e) { memory_failed(bot, e.what()); }
    }
    void memory_failed(Bot& bot, const std::string& why) {
        if (!bot.memory_fail_logged) say(std::cout, bot.journal, "brain-memory=FAIL bot=" + bot.record.id + " reason=" + why);
        bot.memory_fail_logged = true;
    }

    // Bộ não ngừng chơi; bot vẫn đứng trong game (nhịp tim vẫn chạy), không đăng nhập lại. Lý do vào log và bảng audit để
    // còn lại sau khi người vận hành gỡ. Ghi kho lỗi thì báo cáo định kỳ (report) ghi lại status.
    void quarantine(Bot& bot, const std::string& reason) {
        if (right(bot) == Right::lost) { bot.connection->end(lost()); return; }   // bộ não hỏng vì mất quyền giữa nhịp (#261)
        bot.brain_failed = true;
        bot.tracer->fault("brain failed: " + reason);
        say(std::cerr, bot.journal, "brain-failed=" + bot.record.id + " reason=" + reason);
        bot.quarantine_due = reason;
        save_quarantine(bot);
        clear_running(bot);
    }
    void save_quarantine(Bot& bot) {
        if (right(bot) == Right::unknown) return;
        try {
            const bool done = bot.fenced || write("quarantine", [&] {
                p_.store.mark_status(bot.record.id, "quarantined");
                std::string intents;
                for (const auto& [id, status] : p_.store.unresolved_intents(bot.record.id)) intents += (intents.empty() ? "" : ",") + json_text(id);
                (void)p_.store.audit("quarantined", bot.record.id, "{\"reason\":" + json_text(bot.quarantine_due) + ",\"worker\":" + json_text(p_.worker_id) +
                                                                       ",\"intents\":[" + intents + "]}");
            });
            if (!done) return;
        } catch (const std::exception& e) {
            journal_error(bot, "quarantine", e.what());
        }
        bot.quarantine_due.clear();
    }

    // ----- Người điều khiển bot (AGENTS.md, mục cùng tên) -----
    using ControlState = contracts::ControlState;
    using ControlCode = contracts::ControlCode;
    static constexpr std::uint64_t transfer_wait_ms = 5000;   // client không trả lời 162 trong chừng này thì session trả lời thay
    static constexpr std::uint64_t drop_notice_ms = 1000;

    // Khóa hạn của tính năng; schema không có (dashboard hoặc cấu hình bản cũ) thì tính năng tắt, không có giá trị dự phòng.
    static bool control_enabled(const Bot& bot) {
        if (!bot.live) return false;
        const auto& schema = bot.live->schema();
        return schema.find("control_yield_ms") && schema.find("control_link_grace_ms") && schema.find("control_idle_ms") &&
               schema.find("reply_ms");
    }
    static std::uint64_t limit(const Bot& bot, const char* key) { return std::uint64_t(bot.live->integer(key)); }

    // Báo trạng thái: key rỗng là mọi người xem, có key là riêng người đó (yêu cầu bị từ chối).
    static void control_notice(Bot& bot, ControlCode code = ControlCode::none, const std::string& key = {}) {
        if (!bot.sink) return;
        const auto at = where(bot);
        contracts::ControlNotice n;
        n.key = key;
        n.state = bot.control.state;
        n.code = code;
        n.holder = bot.control.key;
        n.by = bot.control.by;
        n.linked = bot.control.linked;
        n.map = at.map;
        n.x = at.x;
        n.y = at.y;
        if (control_enabled(bot)) {
            n.yield_ms = bot.live->integer("control_yield_ms");
            n.link_grace_ms = bot.live->integer("control_link_grace_ms");
            n.idle_ms = bot.live->integer("control_idle_ms");
        }
        bot.sink->control_notice(n);
    }
    static void control_line(const Bot& bot, const char* what, const std::string& by, const std::string& rest = {}) {
        say(std::cout, bot.journal, std::string("bot-control=") + what + " bot=" + bot.record.id + " by=" + by + rest);
    }
    static std::string code_field(ControlCode code) { return " code=" + std::string(contracts::control_code_name(code)); }
    static std::string waiting(const Bot& bot) {
        std::string out;
        for (const auto& [id, op] : bot.open_ops) out += (out.empty() ? "" : ",") + op;
        return out.empty() ? "none" : out;
    }
    void refuse(Bot& bot, const std::string& key, const std::string& by, ControlCode code) {
        control_line(bot, "refused", by, code_field(code) + " waiting=none");
        control_notice(bot, code, key);
    }
    // Đang xin mà không giao được: bot chơi tiếp như chưa có gì. Một thông báo chung, vì mọi người đã thấy yielding.
    void stop_yielding(Bot& bot, ControlCode code, bool refused) {
        const auto by = bot.control.by;
        const auto held = waiting(bot);
        bot.control = {};
        if (!bot.brain_failed) bot.brain->yield_control(false);
        if (refused) control_line(bot, "refused", by, code_field(code) + " waiting=" + held);
        else control_line(bot, "bot", by, code_field(code) + " held-ms=0 packets=0 dropped=0 map=" + std::to_string(where(bot).map));
        control_notice(bot, code);
    }
    // Hết lượt: state bot, và dòng log tổng kết.
    void finish_control(Bot& bot, ControlCode code) {
        const auto old = std::exchange(bot.control, {});
        control_line(bot, "bot", old.by, code_field(code) + " held-ms=" + std::to_string(old.since ? monotonic_ms() - old.since : 0) +
                                             " packets=" + std::to_string(old.packets) + " dropped=" + std::to_string(old.dropped) +
                                             " map=" + std::to_string(where(bot).map));
        control_notice(bot, code);
    }
    // Phiên hết hoặc bot được cho dừng: bỏ returning, không gửi thêm gói nào, không gọi control_returned (bộ não này đã xong).
    void end_control(Bot& bot, ControlCode code) {
        if (bot.control.state != ControlState::bot) finish_control(bot, code);
    }
    void start_returning(Bot& bot, ControlCode code) {
        bot.control.state = ControlState::returning;
        bot.control.ending = code;
        control_line(bot, "returning", bot.control.by, code_field(code));
        control_notice(bot, code);
    }

    // Còn thao tác chưa rõ kết quả trong kho không; nullopt: kho bận, chưa biết.
    std::optional<bool> unresolved(Bot& bot) {
        try {
            return !p_.store.unresolved_intents(bot.record.id).empty();
        } catch (const contracts::StoreBusy& e) {
            busy("control", e);
            return {};
        }
    }
    void take_control(Bot& bot, const contracts::ControlRequest& request) {
        auto& c = bot.control;
        if (c.state != ControlState::bot && c.key != request.key) return refuse(bot, request.key, request.by, ControlCode::taken);
        if (c.state != ControlState::bot) {   // nối lại
            const bool back = c.state == ControlState::human && !c.linked;
            c.linked = true;
            c.by = request.by;
            if (c.state == ControlState::human) c.driven = c.settled = false;
            if (back) control_line(bot, "link-back", c.by);
            return control_notice(bot, c.state == ControlState::returning ? c.ending : ControlCode::none);
        }
        bool wanted = !bot.draining;
        try { wanted = wanted && !no_longer_wanted(bot); } catch (const contracts::StoreBusy& e) { busy("control", e); }
        if (!wanted) return refuse(bot, request.key, request.by, ControlCode::stopping);
        if (!bot.online || bot.connection->phase() == contracts::ConnectionPhase::ended)
            return refuse(bot, request.key, request.by, ControlCode::not_in_game);
        if (!control_enabled(bot)) return refuse(bot, request.key, request.by, ControlCode::disabled);
        if (bot.brain_failed && unresolved(bot).value_or(false)) return refuse(bot, request.key, request.by, ControlCode::quarantined);
        c = {};
        c.state = ControlState::yielding;
        c.key = request.key;
        c.by = request.by;
        c.linked = true;
        c.asked_at = monotonic_ms();
        if (!bot.brain_failed) bot.brain->yield_control(true);
        control_line(bot, "yielding", c.by);
        control_notice(bot);
    }
    void relay(Bot& bot, const contracts::ControlRequest& request, std::uint64_t now) {
        auto& c = bot.control;
        // Gói tới trước lúc được giao hoặc sau lúc trả: bỏ, client đã biết qua thông báo trạng thái.
        if (c.state != ControlState::human || request.key != c.key) return;
        const int command = request.packet.size() >= 2 ? request.packet[0] | request.packet[1] << 8 : -1;
        const auto own = right(bot);
        if (own == Right::lost) return;   // vòng sau poll() đóng phiên
        const auto code = own != Right::mine || !bot.policy_allows ? ControlCode::busy : bot.connection->relay(request.packet);
        if (code == ControlCode::none) {
            c.driven = true;
            if (contracts::control_packet_rule(command) != contracts::PacketRule::session_owned) ++c.packets;
            if (!contracts::control_packet_is_automatic(command)) c.input_at = now;
            return;
        }
        ++c.dropped;
        const auto [at, first] = c.told.try_emplace(code, now);
        if (!first && now - at->second < drop_notice_ms) return;
        at->second = now;
        contracts::ControlNotice n;
        n.key = c.key;
        n.packet = true;
        n.command = command;
        n.code = code;
        if (bot.sink) bot.sink->control_notice(n);
    }
    // Mỗi vòng, sau khi FrameTap đọc xong yêu cầu của người xem.
    void control(Bot& bot) {
        if (bot.stopped || !bot.sink) return;
        try {
            auto& c = bot.control;
            for (const auto& request : bot.sink->take_control_requests()) {
                const auto now = monotonic_ms();
                using Kind = contracts::ControlRequest::Kind;
                if (request.kind == Kind::take) { take_control(bot, request); continue; }
                if (c.state == ControlState::bot || request.key != c.key) continue;
                switch (request.kind) {
                case Kind::packet: relay(bot, request, now); break;
                case Kind::give_back:
                    if (c.state == ControlState::yielding) stop_yielding(bot, ControlCode::released, false);
                    else if (c.state == ControlState::human) start_returning(bot, ControlCode::released);
                    break;
                case Kind::lost:
                    if (c.state == ControlState::yielding) { stop_yielding(bot, ControlCode::link_lost, false); break; }
                    if (c.state != ControlState::human || !c.linked) break;
                    c.linked = c.settled = false;
                    c.lost_at = now;
                    control_line(bot, "link-lost", c.by);
                    control_notice(bot);
                    break;
                default: break;
                }
            }
            if (c.state == ControlState::bot || bot.connection->phase() == contracts::ConnectionPhase::ended) return;
            if (right(bot) != Right::mine) return;
            if (c.state == ControlState::yielding) yield(bot);
            else if (c.state == ControlState::human) hold(bot);
            if (c.state == ControlState::returning) give_back(bot);
        } catch (const std::exception& e) {
            journal_error(bot, "control", e.what());
            bot.connection->end({contracts::SessionEndCause::bot_fault, e.what(), 0});
        }
    }
    void yield(Bot& bot) {
        auto& c = bot.control;
        const auto now = monotonic_ms();
        if (bot.draining) return stop_yielding(bot, ControlCode::stopping, true);
        if (!control_enabled(bot)) return stop_yielding(bot, ControlCode::disabled, true);
        const auto open = unresolved(bot);
        if (bot.brain_failed && open.value_or(false)) return stop_yielding(bot, ControlCode::quarantined, true);
        // Bot nghỉ: mọi kết quả đã vào kho, không còn thao tác dở, và đứng yên trong game.
        if (open && !*open && bot.unsaved.empty() && bot.connection->phase() == contracts::ConnectionPhase::online &&
            !bot.connection->transfer_waiting()) {
            c.state = ControlState::human;
            c.since = c.input_at = now;
            control_line(bot, "human", c.by, " waited-ms=" + std::to_string(now - c.asked_at));
            return control_notice(bot);
        }
        if (now - c.asked_at >= limit(bot, "control_yield_ms")) stop_yielding(bot, ControlCode::busy, true);
    }
    void hold(Bot& bot) {
        auto& c = bot.control;
        auto& game = *bot.connection;
        const auto now = monotonic_ms();
        const bool grace_over = !c.linked && now - c.lost_at >= limit(bot, "control_link_grace_ms");
        if (grace_over) return start_returning(bot, ControlCode::link_lost);
        if (now - c.input_at >= limit(bot, "control_idle_ms")) return start_returning(bot, ControlCode::idle);
        const bool transfer = game.transfer_waiting();
        if (!transfer) c.transfer_at = 0;
        else if (!c.transfer_at) c.transfer_at = now;
        if (!c.linked && (!c.settled || transfer)) c.settled = game.settle_control(now, limit(bot, "reply_ms"));
        else if (transfer && now - c.transfer_at >= transfer_wait_ms) (void)game.settle_control(now, limit(bot, "reply_ms"));
        // Client gửi vị trí mỗi 800 ms; lúc nó vắng mặt hoặc còn đang tải map thì worker gửi thay, để server không coi là treo.
        if ((!c.linked || !c.driven) && !transfer && game.phase() == contracts::ConnectionPhase::online && !game.tick_scene(now, wall_ms()))
            game.end({contracts::SessionEndCause::bot_fault, "không gửi được xung vị trí", 0});
    }
    void give_back(Bot& bot) {
        auto& game = *bot.connection;
        if (!game.settle_control(monotonic_ms(), limit(bot, "reply_ms")) || game.phase() != contracts::ConnectionPhase::online) return;
        const auto code = bot.control.ending;
        // Đổi trạng thái trước: từ đây bộ não lại được mở ý định và gửi gói.
        finish_control(bot, code);
        if (bot.brain_failed) return;
        try {
            bot.brain->yield_control(false);
            with_io(bot, [&](contracts::GameIo& io) { bot.brain->control_returned(io); });
        } catch (const std::exception& e) {
            quarantine(bot, std::string("không lập lại được kế hoạch sau khi người điều khiển trả: ") + e.what());
        }
    }

    void tick(Bot& bot) {
        if (bot.control.state == ControlState::human || bot.control.state == ControlState::returning) return;
        if (bot.stopped || bot.brain_failed || bot.connection->phase() != contracts::ConnectionPhase::online) return;
        const auto own = right(bot);
        if (own == Right::lost) { bot.connection->end(lost()); return; }
        if (bot.role_due) return;
        // Kho đang bận mà lease đã hết (chưa biết còn quyền) hoặc sắp hết: một lần ghi trong nhịp chờ tới 75 ms, đủ để hết
        // quyền giữa chừng và gói bị giữ lại.
        if (busy_since_ && std::int64_t(wall_ms()) + 200 >= bot.lease_until) return;
        const auto now = monotonic_ms();
        if (!bot.intents_settled) {
            if (!(bot.intents_settled = settle_open_intents(bot))) return;
            if (!bot.kept.empty()) { quarantine(bot, "thao tác treo chưa chứng minh được kết quả: " + bot.kept); return; }
        }
        if (!bot.recalled && !recall_memory(bot)) return;
        try {
            // Xung vị trí/tầm nhìn bình thường, chỉ khi bộ não không chờ server xác nhận di chuyển.
            if (bot.brain->scene_pulse_allowed()) {
                if (!bot.connection->tick_scene(now, wall_ms())) {
                    bot.connection->end({contracts::SessionEndCause::bot_fault, "không gửi được xung vị trí", 0});
                    return;
                }
            }
            if (!bot.unsaved.empty()) return;            // kết quả trước chưa vào kho: bộ não chưa làm gì mới
            const auto result = with_io(bot, [&](contracts::GameIo& io) { return bot.brain->tick(io); });
            log_activity(bot);
            switch (result) {
            case contracts::TickResult::failed: {
                quarantine(bot, bot.brain->status().reason);
                break;
            }
            default: break;
            }
        } catch (const contracts::StoreBusy&) {          // start đã ghi nhận; bỏ nhịp này của bộ não, chưa gửi gì
        } catch (const std::exception& e) {
            journal_error(bot, "tick", e.what());
            bot.connection->end({contracts::SessionEndCause::bot_fault, e.what(), 0});
        }
    }

    void log_activity(Bot& bot) {
        auto chosen = bot.brain->activity();
        if (bot.activity_known && chosen == bot.activity) return;
        say(std::cout, bot.journal, "activity=" + (chosen.empty() ? std::string("none") : chosen) + " bot=" + bot.record.id);
        bot.activity = std::move(chosen);
        bot.activity_known = true;
    }

    void report(std::uint64_t online) {
        for (auto& [id, bot] : active_) {
            if (right(*bot) != Right::mine) continue;
            const auto phase = bot->connection->phase();
            // Phiên đã kết thúc (không do người vận hành): ra ngoài game, chờ người vận hành tắt rồi bật lại.
            if (phase == contracts::ConnectionPhase::ended) set_status(*bot, "disconnected");
            else if (bot->brain_failed) {
                set_status(*bot, "quarantined");
                clear_running(*bot);
            }
            else if (phase == contracts::ConnectionPhase::online) set_status(*bot, "online");
            // Công tắc trace đọc lại ở đây, không cần đăng nhập lại.
            bot->tracer->enable(trace_on(bot->config));
        }
        p_.traces.flush_all();
        std::cout << "worker-heartbeat=OK active=" << active_.size() << " online=" << online
                  << " pending-auth=" << p_.connections.pending_auth() << "\n" << std::flush;
    }

    int shutdown() {
        std::uint64_t frames = 0, sent = 0, ack = 0;
        for (auto& [id, bot] : active_) {
            const auto& m = bot->connection->metrics();
            frames += m.frames; sent += m.hb_sent; ack += m.hb_ack;
            totals_[id] = {m.hb_sent, m.hb_ack};
            std::cout << "worker-bot=" << id << " role=" << bot->connection->identity().role_id
                      << " frames=" << m.frames << " heartbeat=" << m.hb_sent << "/" << m.hb_ack
                      << " logins=" << m.auth_attempts << "\n";
            if (right(*bot) == Right::lost) bot->connection->end(lost());
            stop(*bot, "bot dừng");
            retire(std::move(bot));
        }
        active_.clear();
        // Kho bận lúc thoát: thử lại một lúc rồi thôi; lease tự hết hạn, thao tác chưa lưu còn treo cho lần bật sau.
        for (const auto until = monotonic_ms() + 2000;;) {
            ++pass_;
            tidy();
            if (closing_.empty() || monotonic_ms() >= until) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        for (const auto& [id, bot] : closing_) say(std::cerr, bot->journal, "worker-exit=INCOMPLETE bot=" + id + " reason=kho bận");
        p_.traces.flush_all();
        if (p_.journal) p_.journal->flush_all();
        if (latency_) {
            latency_->close();
            const auto [lines, dropped] = latency_->counts();
            std::cout << "latency-file=CLOSED lines=" << lines << " dropped=" << dropped << "\n" << std::flush;
        }
        if (s_.min_heartbeat > 0 && peak_online_ > 0)
            for (const auto& [id, stats] : totals_)
                if (stats.second < std::uint64_t(s_.min_heartbeat))
                    throw std::runtime_error("Missing required heartbeat for bot " + id);
        std::cout << "worker-summary=PASS peak-online=" << peak_online_ << " total-frames=" << frames
                  << " heartbeats=" << sent << "/" << ack << "\n" << std::flush;
        return 0;
    }

    WorkerPorts& p_;
    std::string world_;
    Settings s_;
    std::unique_ptr<LatencyLog> latency_;            // trống khi không đặt KTM_BOT_LATENCY_FILE
    Active active_;
    std::map<std::string, std::unique_ptr<Bot>> closing_;   // đã dừng, còn nợ ghi kho
    std::uint64_t pass_ = 0, busy_pass_ = 0;         // nhịp hiện tại; nhịp gần nhất gặp kho bận
    std::uint64_t busy_since_ = 0;                   // lúc bắt đầu đợt bận; 0 là không bận
    std::map<std::string, std::string> rejected_;   // bot có config hành vi sai -> dấu file lúc từ chối
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> totals_;
    std::uint64_t last_admin_ = 0, last_lease_ = 0, last_report_ = 0, last_journal_ = 0, peak_online_ = 0;
};

Settings read_settings() {
    Settings s;
    const char* pass = std::getenv("KTM_BOT_PASSWORD");
    if (!pass || std::strlen(pass) <= 4) throw std::runtime_error("KTM_BOT_PASSWORD required from secret env");
    s.password = pass;
    const char* host = std::getenv("KTM_BOT_HOST");
    s.host = host && *host ? host : "127.0.0.1";
    s.sdk_port = param("KTM_BOT_SDK_PORT", 23870, 1, 65535);
    s.gs_port = param("KTM_BOT_GS_PORT", 23011, 1, 65535);
    s.capacity = param("KTM_BOT_MAX_SESSIONS", 32, 1, 4096);
    s.lease_ttl = param("KTM_BOT_LEASE_TTL_MS", 5000, 1000, 120000);
    s.duration = param("KTM_BOT_RUN_SECONDS", 0, 0, 86400);
    s.min_heartbeat = param("KTM_BOT_MIN_HEARTBEATS", 0, 0, 20);
    s.world_limit = param("KTM_BOT_WORLD_MAX_ONLINE", 100000, 1, 100000);
    s.observe_gameplay = param("KTM_BOT_OBSERVE_GAMEPLAY", 0, 0, 1) != 0;
    if (const char* file = std::getenv("KTM_BOT_LATENCY_FILE")) s.latency_file = file;
    if (!s.latency_file.empty()) s.latency_mb = param("KTM_BOT_LATENCY_MAX_MB", 256, 1, 65536);
    return s;
}

} // namespace

int run(WorkerPorts ports, const std::string& world) {
    alive = 1;
    auto old_int = std::signal(SIGINT, on_signal);
    auto old_term = std::signal(SIGTERM, on_signal);
    int code = 1;
    try {
        if (ports.worker_id.empty()) {
            std::mt19937_64 engine(std::random_device{}());
            ports.worker_id = "wk" + std::to_string(getpid()) + std::to_string(engine() & 0xffff);
        }
        Loop loop(ports, world, read_settings());
        code = loop.run();
    } catch (const std::exception& e) {
        std::cerr << "worker-summary=FAIL reason=" << e.what() << "\n";
        code = 1;
    }
    std::signal(SIGINT, old_int);
    std::signal(SIGTERM, old_term);
    return code;
}

} // namespace ktmbot::worker
