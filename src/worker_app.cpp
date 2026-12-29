// File lắp ráp của gốc src/ cho ktmbot-worker (architecture §8 quy tắc 8).
// Đây là nơi duy nhất thấy contract của các module con cùng lúc: mở kho (persistence), dựng pool kết nối
// (session), sổ trace (observability), bộ não (gameplay) và kênh xem (viewer), nạp dữ liệu game
// (libs/gametypes), rồi đưa tất cả vào worker::run qua WorkerPorts. Các module con không biết nhau.
#include "contract/app.hpp"
#include "../libs/gametypes/src/contract/behavior_config.hpp"
#include "../libs/gametypes/src/contract/gamedata.hpp"
#include "gameplay/contract/gameplay.hpp"
#include "observability/contract/observability.hpp"
#include "persistence/contract/persistence.hpp"
#include "session/contract/session.hpp"
#include "viewer/contract/viewer.hpp"
#include "worker/contract/worker.hpp"
#include <curl/curl.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot {
namespace {

viewer::Direction to_viewer(worker::FrameDirection direction) {
    return direction == worker::FrameDirection::bot_to_server ? viewer::Direction::bot_to_server
                                                               : viewer::Direction::server_to_bot;
}

// Adapter: một bot của worker -> BotFeed của viewer.
class FeedSink final : public worker::FrameSink {
public:
    explicit FeedSink(std::unique_ptr<viewer::BotFeed> feed) : feed_(std::move(feed)) {}
    void frame(worker::FrameDirection direction, int command, std::span<const std::uint8_t> body) override {
        feed_->frame(to_viewer(direction), command, body);
    }
    void disconnected(const std::string& reason) override { feed_->disconnected(reason); }
    std::vector<contracts::ControlRequest> take_control_requests() override { return feed_->take_control_requests(); }
    void control_notice(const contracts::ControlNotice& notice) override { feed_->control_notice(notice); }

private:
    std::unique_ptr<viewer::BotFeed> feed_;
};

// Adapter: FrameTap của worker -> FeedHub của viewer.
class HubTap final : public worker::FrameTap {
public:
    explicit HubTap(std::unique_ptr<viewer::FeedHub> hub) : hub_(std::move(hub)) {}
    std::unique_ptr<worker::FrameSink> open(const std::string& bot_id) override {
        auto feed = hub_->open(bot_id);
        return feed ? std::make_unique<FeedSink>(std::move(feed)) : nullptr;
    }
    void poll() override { hub_->poll(0); }
    std::uint16_t port() const { return hub_->port(); }

private:
    std::unique_ptr<viewer::FeedHub> hub_;
};

// Một hub cho mỗi worker, chỉ nghe loopback. KTM_BOT_VIEWER=0 để tắt; lỗi mở hub thì bot vẫn chạy.
std::unique_ptr<HubTap> make_viewer_tap() {
    const char* toggle = std::getenv("KTM_BOT_VIEWER");
    if (toggle && std::string(toggle) == "0") return nullptr;
    try {
        viewer::FeedOptions options;
        // Khóa chung với dashboard để nhận yêu cầu điều khiển bot; không đặt thì tính năng tắt. Không ghi log.
        if (const char* key = std::getenv("KTM_BOT_CONTROL_KEY")) options.control_key = key;
        auto tap = std::make_unique<HubTap>(viewer::make_feed_hub(options));
        std::cout << "viewer-port=" << tap->port() << "\n" << std::flush;
        return tap;
    } catch (const std::exception& e) {
        std::cerr << "viewer=OFF reason=" << e.what() << "\n";
        return nullptr;
    }
}

// Nạp dữ liệu game từ thư mục resources/Config của server (KTM_BOT_GAME_CONFIG). Không đặt biến thì
// worker chạy không có dữ liệu game (không bật được chính tuyến). Đặt mà nạp lỗi thì ném lỗi.
// Không in đường dẫn: chỉ số map, SHA và thời gian.
std::shared_ptr<const contracts::GameData> load_game_data() {
    const char* root = std::getenv("KTM_BOT_GAME_CONFIG");
    if (!root || !*root) {
        std::cout << "game-data=OFF reason=KTM_BOT_GAME_CONFIG chưa đặt\n" << std::flush;
        return nullptr;
    }
    const auto begin = std::chrono::steady_clock::now();
    std::string error;
    auto data = gamedata::load_game_data(root, error);
    if (!data) throw std::runtime_error("nạp dữ liệu game thất bại: " + error);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    // Contract không liệt kê map, nên đếm bằng cách dò theo mã (MapConfig.xml dùng mã nhỏ).
    int maps = 0;
    for (int id = 0; id <= 100'000; ++id) maps += data->map(id) != nullptr;
    std::cout << "game-data=PASS maps=" << maps << " sha=" << data->source_sha() << " ms=" << ms << "\n" << std::flush;
    return data;
}

int env_int(const char* key, int fallback, int min, int max) {
    const char* raw = std::getenv(key);
    if (!raw || !*raw) return fallback;
    int v = 0;
    try { v = std::stoi(raw); } catch (...) { throw std::runtime_error(std::string(key) + " is not a number"); }
    if (v < min || v > max) throw std::runtime_error(std::string(key) + " out of range");
    return v;
}
std::string env_text(const char* key, std::string fallback = {}) {
    const char* raw = std::getenv(key);
    return raw && *raw ? std::string(raw) : fallback;
}

// Bot đang được phục vụ trên luồng này (đặt quanh mỗi lần worker gọi bộ não), để gắn dòng log cho bot.
struct CurrentBot {
    const std::string* id = nullptr;
    contracts::BotTracer* tracer = nullptr;
    contracts::BotJournal* journal = nullptr;   // nhật ký hoạt động của bot (contract nhat-ky-bot)
};
thread_local CurrentBot current_bot;
class BotScope {
public:
    BotScope(const std::string& id, contracts::BotTracer* tracer, contracts::BotJournal* journal)
        : previous_(current_bot) { current_bot = {&id, tracer, journal}; }
    ~BotScope() { current_bot = previous_; }
    BotScope(const BotScope&) = delete;
    BotScope& operator=(const BotScope&) = delete;

private:
    CurrentBot previous_;
};

std::string local_stamp() {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    const std::time_t seconds = ms / 1000;
    std::tm parts{};
    localtime_r(&seconds, &parts);
    char day[32], zone[8], out[48];
    std::strftime(day, sizeof day, "%Y-%m-%dT%H:%M:%S", &parts);
    std::strftime(zone, sizeof zone, "%z", &parts);
    std::snprintf(out, sizeof out, "%s.%03d%s", day, int(ms % 1000), zone);
    return out;
}

// Mỗi dòng log kết thúc bằng " at=<giờ>" và, khi đang phục vụ một bot, " bot=<id>"; dòng đó cũng vào
// trace của bot (loại "log") và nhật ký của bot (phân loại bằng classify_journal_line, trừ dòng phiên worker đã ghi
// thẳng). Dashboard đọc hậu tố này để gắn dòng cho bot; tiền tố dòng giữ nguyên.
class LogStamp final : public std::streambuf {
public:
    explicit LogStamp(std::ostream& stream) : stream_(stream), target_(stream.rdbuf(this)) {}
    ~LogStamp() override {
        if (!line_.empty()) finish();
        target_->pubsync();
        stream_.rdbuf(target_);
    }
    LogStamp(const LogStamp&) = delete;
    LogStamp& operator=(const LogStamp&) = delete;

protected:
    int_type overflow(int_type value) override {
        if (traits_type::eq_int_type(value, traits_type::eof())) return traits_type::not_eof(value);
        const char c = traits_type::to_char_type(value);
        if (c == '\n') finish();
        else line_.push_back(c);
        return value;
    }
    std::streamsize xsputn(const char* data, std::streamsize count) override {
        std::string_view rest(data, std::size_t(count));
        for (auto end = rest.find('\n'); end != rest.npos; end = rest.find('\n')) {
            line_.append(rest.substr(0, end));
            finish();
            rest.remove_prefix(end + 1);
        }
        line_.append(rest);
        return count;
    }
    int sync() override { return target_->pubsync(); }

private:
    void finish() {
        std::string line;
        line.swap(line_);
        if (current_bot.tracer) current_bot.tracer->add("log", line);
        // Nhật ký có thể in "journal=FAIL" ra chính luồng này: dòng đó không quay lại nhật ký.
        if (current_bot.journal && !in_journal_ && !contracts::journal_line_owned_by_worker(line)) {
            in_journal_ = true;
            const auto entry = contracts::classify_journal_line(line);
            current_bot.journal->record(entry.kind, entry.event, entry.text);
            in_journal_ = false;
        }
        line.append(" at=").append(local_stamp());
        if (current_bot.id) line.append(" bot=").append(*current_bot.id);
        line.push_back('\n');
        target_->sputn(line.data(), std::streamsize(line.size()));
    }
    static inline thread_local bool in_journal_ = false;
    std::ostream& stream_;
    std::streambuf* target_;
    std::string line_;
};

// Adapter: bọc bộ não của một bot, đặt BotScope quanh mỗi lần worker gọi vào để log của gameplay
// mang bot=<id>. Không thêm luật chơi. Mọi hàm ảo của Brain phải được chuyển tiếp ở đây, kể cả hàm có thân mặc định trong
// contract: thiếu thì worker nhận hàm mặc định mà không báo lỗi biên dịch (KiemTheMobile#250; tests/scoped_brain_test.cpp).
class ScopedBrain final : public contracts::Brain {
public:
    ScopedBrain(std::string id, contracts::BotTracer* tracer, contracts::BotJournal* journal,
                std::unique_ptr<contracts::Brain> inner)
        : id_(std::move(id)), tracer_(tracer), journal_(journal), inner_(std::move(inner)) {}
    contracts::TickResult tick(contracts::GameIo& io) override { auto s = scope(); return inner_->tick(io); }
    void observe(const ktmcore::serialization::Frame& frame, const ktmcore::session::WorldEvent& event,
                 const contracts::GameIo& io) override { auto s = scope(); inner_->observe(frame, event, io); }
    void interrupted(const contracts::FinishIntent& finish) override { auto s = scope(); inner_->interrupted(finish); }
    [[nodiscard]] contracts::CapabilityStatus status() const override { auto s = scope(); return inner_->status(); }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config) override {
        auto s = scope();
        inner_->set_behavior_config(std::move(config));
    }
    [[nodiscard]] std::string activity() const override { auto s = scope(); return inner_->activity(); }
    [[nodiscard]] bool scene_pulse_allowed() const override { auto s = scope(); return inner_->scene_pulse_allowed(); }
    [[nodiscard]] bool role_loaded(const contracts::GameIo& io) override { auto s = scope(); return inner_->role_loaded(io); }
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry() const override { auto s = scope(); return inner_->region_entry(); }
    [[nodiscard]] bool region_entered(const contracts::GameIo& io) override { auto s = scope(); return inner_->region_entered(io); }
    [[nodiscard]] contracts::IntentVerdict judge_intent(const contracts::OpenIntent& intent, const contracts::GameIo& io) const override {
        auto s = scope();
        return inner_->judge_intent(intent, io);
    }
    [[nodiscard]] std::map<std::string, std::string> memory() const override { auto s = scope(); return inner_->memory(); }
    void recall(const std::map<std::string, std::string>& saved, const contracts::GameIo& io) override { auto s = scope(); inner_->recall(saved, io); }
    void yield_control(bool yielding) override { auto s = scope(); inner_->yield_control(yielding); }
    void control_returned(const contracts::GameIo& io) override { auto s = scope(); inner_->control_returned(io); }
    void socket_closed(const contracts::SessionIdentity& old, std::uint64_t now_ms,
                       const contracts::FinishIntent& finish) override {
        auto s = scope();
        inner_->socket_closed(old, now_ms, finish);
    }

private:
    // Trả theo giá trị (C++17 bảo đảm không chép), sống tới hết câu lệnh gọi bộ não.
    [[nodiscard]] BotScope scope() const { return BotScope(id_, tracer_, journal_); }
    std::string id_;
    contracts::BotTracer* tracer_;
    contracts::BotJournal* journal_;
    std::unique_ptr<contracts::Brain> inner_;
};

// Bộ não khi chưa bật lối chơi (chưa nạp GameData: KTM_BOT_GAME_CONFIG chưa đặt), như đường cũ không có làn gameplay:
// bot chỉ vào thế giới, giữ nhịp tim và xung vị trí, không gửi gói gameplay nào.
class OnlineOnlyBrain final : public contracts::Brain {
public:
    contracts::TickResult tick(contracts::GameIo&) override { return contracts::TickResult::idle; }
    void observe(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&,
                 const contracts::GameIo&) override {}
    void interrupted(const contracts::FinishIntent&) override {}
    [[nodiscard]] contracts::CapabilityStatus status() const override { return {}; }
    [[nodiscard]] std::string activity() const override { return {}; }
    [[nodiscard]] bool scene_pulse_allowed() const override { return true; }
    [[nodiscard]] bool role_loaded(const contracts::GameIo&) override { return true; }
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry() const override { return {}; }
    [[nodiscard]] bool region_entered(const contracts::GameIo&) override { return false; }
    void socket_closed(const contracts::SessionIdentity&, std::uint64_t, const contracts::FinishIntent&) override {}
};

// Cờ QA của đường cũ (run_daemon) mà worker mới không có: báo rõ thay vì lặng lẽ chạy kịch bản khác.
void reject_old_qa_flags() {
    static constexpr const char* removed[] = {"KTM_BOT_QA_MOVE_DIR", "KTM_BOT_QA_DROP_TURN_IN_RECEIPT",
        "KTM_BOT_QA_DROP_PORTAL_RECEIPT", "KTM_BOT_PARTY_DIR", "KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS",
        "KTM_BOT_TRACE_LINES"};
    for (const char* key : removed)
        if (const char* v = std::getenv(key); v && *v && std::string(v) != "0")
            throw std::runtime_error(std::string(key) + " chưa hỗ trợ ở worker mới (đường cũ run_daemon đã xóa)");
}

// Mở thư mục config hành vi (KTM_BOT_BEHAVIOR_DIR, không đặt thì <botstore>.behavior). Schema hoặc default sai thì
// ném lỗi: không có giá trị dự phòng trong code.
std::unique_ptr<contracts::BehaviorFiles> open_behavior(const std::string& store_path) {
    const auto dir = env_text("KTM_BOT_BEHAVIOR_DIR", store_path + ".behavior");
    std::vector<contracts::BehaviorProblem> problems;
    auto files = contracts::open_behavior_files(dir, problems);
    if (!files) {
        for (const auto& p : problems)
            std::cout << "behavior-config=INVALID origin=" << p.origin << " key=" << p.key << " reason=" << p.reason << "\n";
        std::cout << std::flush;
        throw std::runtime_error("behavior-config " +
                                 (problems.empty() ? std::string("không mở được ") + dir : problems.front().reason));
    }
    std::cout << "behavior-files=PASS dir=" << dir << " keys=" << files->schema().keys.size()
              << " schema_sha=" << files->schema().sha << "\n" << std::flush;
    return files;
}

class CurlGlobal {
public:
    CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
    ~CurlGlobal() { curl_global_cleanup(); }
};

}  // namespace

// args giữ nguyên argv của chương trình (args[0] là tên chương trình): ktmbot-worker <botstore.sqlite> [world].
int contracts::run_worker(const std::vector<std::string>& args) {
    LogStamp stamp_out(std::cout), stamp_err(std::cerr);
    CurlGlobal curl;
    std::unique_ptr<contracts::Store> store;
    std::unique_ptr<contracts::TraceBook> traces;
    std::unique_ptr<contracts::JournalBook> journals;
    std::unique_ptr<contracts::ConnectionPool> connections;
    std::unique_ptr<contracts::BehaviorFiles> behavior;
    std::shared_ptr<const contracts::GameData> data;
    bool gameplay_on = false;
    std::string world;
    try {
        if (args.size() < 2 || args.size() > 3) throw std::runtime_error("usage: ktmbot-worker <botstore.sqlite> [world]");
        world = args.size() == 3 ? args[2] : "qa";
        reject_old_qa_flags();
        behavior = open_behavior(args[1]);
        data = load_game_data();
        if (data) {
            // Như đường cũ: lối chơi chỉ chạy ở world QA cô lập qua loopback, có quan sát gameplay. Bật tắt từng hoạt
            // động và mọi ngưỡng lấy từ config hành vi của bot (activity_main_quest, activity_order...).
            if (env_int("KTM_BOT_OBSERVE_GAMEPLAY", 0, 0, 1) != 1 || env_text("KTM_BOT_HOST", "127.0.0.1") != "127.0.0.1" ||
                world != "qa")
                throw std::runtime_error("experimental mainline dispatch requires isolated QA, verified resources and no fault fixture");
            gameplay_on = true;
            std::cout << "gameplay=ON game_sha=" << data->source_sha() << "\n" << std::flush;
        } else {
            std::cout << "gameplay=OFF reason=KTM_BOT_GAME_CONFIG chưa đặt\n" << std::flush;
        }
        store = persistence::open_store(args[1]);
        observability::TraceOptions trace_options;
        trace_options.dir = env_text("KTM_BOT_TRACE_DIR", args[1] + ".trace");
        trace_options.max_bytes_per_bot = std::size_t(env_int("KTM_BOT_TRACE_MAX_MB", 16, 1, 4096)) * 1024 * 1024;
        traces = observability::make_trace_book(trace_options);
        // Nhật ký từng bot (contract nhat-ky-bot): luôn ghi; giữ bao lâu, bao nhiêu do config hành vi của bot.
        journals = observability::make_journal_book({env_text("KTM_BOT_JOURNAL_DIR", args[1] + ".journal")});
        connections = session::make_connection_pool(std::size_t(env_int("KTM_BOT_MAX_AUTH", 8, 1, 256)));
    } catch (const std::exception& e) {
        std::cerr << "worker-summary=FAIL reason=" << e.what() << "\n";
        return 1;
    }
    auto tap = make_viewer_tap();
    auto& book = *traces;
    auto& journal_book = *journals;
    worker::BrainFactory brain = [&book, &journal_book, data, gameplay_on](
        const contracts::BotRecord& bot, const std::map<std::string, contracts::ConfigValue>& effective)
        -> std::unique_ptr<contracts::Brain> {
        auto* tracer = &book.bot(bot.id);
        auto* journal = &journal_book.bot(bot.id);    // worker đã che mật khẩu trước khi gọi factory
        BotScope scope(bot.id, tracer, journal);
        std::unique_ptr<contracts::Brain> inner;
        if (gameplay_on) inner = gameplay::make_brain(gameplay::BrainConfig{bot, effective}, data);
        else inner = std::make_unique<OnlineOnlyBrain>();
        return std::make_unique<ScopedBrain>(bot.id, tracer, journal, std::move(inner));
    };
    return worker::run(worker::WorkerPorts{*store, *connections, std::move(brain), *traces, {}, tap.get(), behavior.get(),
                                           journals.get()},
                       world);
}

}  // namespace ktmbot
