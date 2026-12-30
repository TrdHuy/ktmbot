// Tiêu chí xong của contract trí nhớ qua lần khởi động lại cho kho (KiemTheMobile#363, AGENTS.md mục cùng tên).
// Chỉ dùng contract (open_store, Store); kết nối SQLite thứ hai để giữ khóa ghi và dựng kho đời cũ.
#include "../contract/persistence.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <sqlite3.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>

namespace c = ktmbot::contracts;
using Parts = std::map<std::string, std::string>;
static void req(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
struct Raw {
    sqlite3* db = nullptr;
    explicit Raw(const std::string& path) { req(sqlite3_open(path.c_str(), &db) == SQLITE_OK, "mở kết nối thứ hai"); }
    ~Raw() { sqlite3_close(db); }
    void exec(const char* sql) { req(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK, sql); }
};

int main() {
    const auto dir = std::filesystem::temp_directory_path() / ("ktmbot-memory-" + std::to_string(::getpid()));
    std::filesystem::create_directory(dir);
    const auto path = (dir / "bots.sqlite").string();
    int code = 0;
    try {
        const std::string text = "1 5:Đổi\n' \" 0.5 .";
        {
            auto store = ktmbot::persistence::open_store(path);
            for (const char* id : {"b1", "b2"}) store->register_bot({id, "qa", "default", id, "eco"});
            req(store->memory("b1").empty() && store->memory("nobody").empty(), "chưa có gì: rỗng");
            const auto a = store->acquire("b1", "wk1", 60000, 100), b = store->acquire("b2", "wk1", 60000, 100);
            const auto audits = store->audit_count();
            req(store->put_memory("b1", a, "pirate", text) && store->put_memory("b1", a, "main_quest", "1") &&
                store->put_memory("b2", b, "pirate", "của b2"), "ghi được");
            req(store->memory("b1") == Parts{{"main_quest", "1"}, {"pirate", text}} && store->memory("b2") == Parts{{"pirate", "của b2"}},
                "đúng từng byte, mỗi bot riêng, mỗi phần riêng");
            req(store->put_memory("b1", a, "main_quest", "2") && store->memory("b1").at("main_quest") == "2", "ghi đè một phần");
            req(store->put_memory("b1", a, "main_quest", "") && store->put_memory("b1", a, "main_quest", "") &&
                store->memory("b1") == Parts{{"pirate", text}}, "rỗng thì xóa phần đó, xóa hai lần không lỗi");
            req(store->audit_count() == audits, "không ghi audit");
            {   // Kho bận: báo StoreBusy, chưa ghi gì, vẫn đọc được.
                Raw other(path); other.exec("BEGIN IMMEDIATE");
                bool busy = false;
                try { (void)store->put_memory("b1", a, "pirate", "x"); } catch (const c::StoreBusy&) { busy = true; }
                req(busy && store->memory("b1").at("pirate") == text, "kho bận: StoreBusy, giữ bản cũ");
                other.exec("ROLLBACK");
            }
            store->release("b1", a);
            req(!store->put_memory("b1", a, "pirate", "cũ") && store->memory("b1").at("pirate") == text, "đã trả lease: không ghi được");
            const auto next = store->acquire("b1", "wk2", 60000, 100);
            req(!store->put_memory("b1", a, "pirate", "cũ") && !store->put_memory("b1", a, "pirate", ""), "worker cũ: không ghi, không xóa được");
            req(store->memory("b1").at("pirate") == text && store->put_memory("b1", next, "pirate", "mới"), "worker đang giữ: đọc và ghi được");
        }
        {
            auto again = ktmbot::persistence::open_store(path);
            req(again->memory("b1") == Parts{{"pirate", "mới"}}, "còn sau khi mở lại kho");
        }
        { Raw old(path); old.exec("DROP TABLE bot_memory"); }
        {   // Kho đời cũ chưa có bảng: mở là dùng được, bot cũ còn nguyên.
            auto store = ktmbot::persistence::open_store(path);
            req(bool(store->bot("b1")) && store->memory("b1").empty(), "kho cũ: chưa nhớ gì");
            req(store->put_memory("b2", store->acquire("b2", "wk1", 60000, 100), "pirate", "1"), "kho cũ: ghi được");
        }
        {   // Nâng cấp tại chỗ: bản cũ đang mở kho và ghi liên tục thì bản mới vẫn mở được, bản cũ không gặp lỗi nào.
            Raw old(path); old.exec("PRAGMA foreign_keys=ON"); old.exec("DROP TABLE bot_memory");
            sqlite3_busy_timeout(old.db, 3000);
            sqlite3_stmt* ready = nullptr;   // câu lệnh bản cũ đã chuẩn bị từ trước khi có bảng mới
            req(sqlite3_prepare_v2(old.db, "UPDATE bots SET updated_at=updated_at+1 WHERE id='b1'", -1, &ready, nullptr) == SQLITE_OK, "câu lệnh cũ");
            std::atomic<bool> stop{false}, failed{false};
            std::atomic<int> writes{0};
            std::thread writer([&] { while (!stop) { if (sqlite3_step(ready) != SQLITE_DONE) failed = true; sqlite3_reset(ready); ++writes; std::this_thread::sleep_for(std::chrono::milliseconds(1)); } });
            while (writes < 5 && !failed) std::this_thread::yield();
            try {
                auto manager = ktmbot::persistence::open_store(path), worker = ktmbot::persistence::open_store(path);
                stop = true; writer.join();
                const auto lease = worker->acquire("b1", "wk2", 60000, 100);
                req(!failed, "bản cũ ghi được suốt lúc nâng cấp");
                req(lease.granted && worker->put_memory("b1", lease, "pirate", "sau nâng cấp"), "worker mới ghi");
                req(worker->put_memory("b2", worker->acquire("b2", "wk1", 60000, 100), "pirate", "của b2"), "ghi cho bot sắp xóa");
                req(manager->memory("b1") == Parts{{"pirate", "sau nâng cấp"}}, "kết nối khác đọc được ngay");
            } catch (...) { stop = true; if (writer.joinable()) writer.join(); sqlite3_finalize(ready); throw; }
            sqlite3_finalize(ready);
            // Lùi bản: bản cũ vẫn ghi, xóa bot như thường; lên lại thì trí nhớ còn, bot đã xóa thì trí nhớ mất theo.
            old.exec("UPDATE bots SET desired='offline'");
            old.exec("DELETE FROM leases WHERE bot_id='b2'"); old.exec("DELETE FROM bots WHERE id='b2'");
            auto again = ktmbot::persistence::open_store(path);
            req(again->memory("b1") == Parts{{"pirate", "sau nâng cấp"}} && again->memory("b2").empty(), "lùi bản rồi lên lại");
        }
        std::cout << "persistence-memory-criteria=PASS\n";
    } catch (const std::exception& e) { std::cerr << "persistence-memory-criteria=FAIL " << e.what() << "\n"; code = 1; }
    std::filesystem::remove_all(dir);
    return code;
}
