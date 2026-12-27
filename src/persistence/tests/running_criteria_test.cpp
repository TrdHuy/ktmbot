// Tiêu chí xong của PR cài đặt persistence (contract bản config đang chạy, config/README.md "Bản đang chạy"). Chỉ build
// khi bật -DKTMBOT_RUNNING_CONFIG_CRITERIA=ON; PR cài đặt bỏ cờ cho test này. Chỉ dùng contract: open_store và Store.
#include "../contract/persistence.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace c = ktmbot::contracts;
static void req(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }

int main() {
    const auto path = std::filesystem::temp_directory_path() / ("ktmbot-running-" + std::to_string(::getpid()) + ".sqlite");
    std::filesystem::remove(path);
    try {
        const std::string values = R"({"potion_hp_percent":{"value":90,"origin":"bot:bot01"}})";
        const std::string sha(64, 'a');
        {
            auto store = ktmbot::persistence::open_store(path.string());
            store->register_bot({"bot01", "qa", "helpers", "qaacc01", "eco"});
            req(!store->running_behavior("bot01"), "chưa có bản đang chạy");
            store->put_running_behavior({"bot01", "wk1", sha, values, 1000, 1000, true, "[]"});
            auto row = store->running_behavior("bot01");
            req(row && row->bot == "bot01" && row->worker == "wk1" && row->sha == sha && row->values == values &&
                row->applied_ms == 1000 && row->checked_ms == 1000 && row->file_ok && row->problems == "[]",
                "đọc lại đúng mọi trường");
            const std::string problems = R"([{"origin":"bot:bot01","key":"potion_hp_percent","reason":"sai"}])";
            store->put_running_behavior({"bot01", "wk1", sha, values, 1000, 2000, false, problems});
            row = store->running_behavior("bot01");
            req(row && !row->file_ok && row->problems == problems && row->checked_ms == 2000 && row->applied_ms == 1000,
                "ghi đè cùng bot (mỗi bot một dòng)");
            const auto audits = store->audit_count();
            store->put_running_behavior({"bot01", "wk1", sha, values, 1000, 3000, true, "[]"});
            req(store->audit_count() == audits, "không ghi audit");
            store->clear_running_behavior("bot01", "wk2");
            req(bool(store->running_behavior("bot01")), "worker khác không xóa được dòng của wk1");
        }
        {
            auto again = ktmbot::persistence::open_store(path.string());
            auto row = again->running_behavior("bot01");
            req(row && row->checked_ms == 3000 && row->file_ok, "còn sau khi mở lại file");
            again->clear_running_behavior("bot01", "wk1");
            req(!again->running_behavior("bot01"), "đúng worker thì xóa");
            again->clear_running_behavior("bot01", "wk1");   // không có dòng: không lỗi
            req(!again->running_behavior("nobody"), "bot lạ: nullopt");
        }
    } catch (const std::exception& e) {
        std::cerr << "persistence-running-criteria=FAIL " << e.what() << "\n";
        std::filesystem::remove(path);
        return 1;
    }
    std::filesystem::remove(path);
    std::cout << "persistence-running-criteria=PASS\n";
    return 0;
}
