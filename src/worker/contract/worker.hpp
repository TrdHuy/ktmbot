#pragma once

    #include "../../contract/connection.hpp"
    #include "../../contract/game_data.hpp"
    #include "../../contract/game_io.hpp"
    #include "../../contract/store.hpp"
    #include "../../contract/trace.hpp"
    #include <cstdint>
    #include <functional>
    #include <map>
    #include <memory>
    #include <span>
    #include <string>
    #include <vector>

    namespace ktmbot::worker {
    // Dựng bộ não cho một bot từ bản ghi và cấu hình hiệu lực của nó.
    using BrainFactory = std::function<std::unique_ptr<contracts::Brain>(
        const contracts::BotRecord& bot, const std::map<std::string, contracts::ConfigValue>& effective)>;

    // Bên nhận khung (port của worker, architecture §8 quy tắc 8). Worker không biết ai nhận:
    // gốc src/ cắm vào đây, ví dụ kênh xem. Không có bên nhận thì worker chạy như cũ.
    enum class FrameDirection : std::uint8_t {
        server_to_bot = 0,  // khung server gửi bot, sau khi worker đã xử lý
        bot_to_server = 1   // khung bot đã gửi thành công, đã bỏ lớp XOR
    };
    // Một bot. Mọi hàm không chặn, không ném lỗi ra ngoài; worker gọi trong vòng lặp của nó.
    class FrameSink {
    public:
        virtual ~FrameSink() = default;
        // Mọi khung đi qua kết nối của bot, cả trước khi vào game. Bên nhận tự lọc.
        virtual void frame(FrameDirection direction, int command, std::span<const std::uint8_t> body) = 0;
        // Kết nối của bot đóng. reason là một trong:
        //   "bot dừng"           dừng chủ động (lệnh dừng, mất lease); bot không quay lại phiên này;
        //   "bot vào lại phiên"   worker chủ động đăng nhập lại (nạp lại map), sẽ có phiên mới ngay;
        //   "bot mất kết nối"     lỗi mạng hoặc server đóng; worker có thể kết nối lại.
        virtual void disconnected(const std::string& reason) = 0;
    };
    class FrameTap {
    public:
        virtual ~FrameTap() = default;
        // Gọi một lần khi worker nhận bot. Trả nullptr = không nhận khung của bot này.
        [[nodiscard]] virtual std::unique_ptr<FrameSink> open(const std::string& bot_id) = 0;
        // Worker gọi mỗi vòng lặp; không chặn.
        virtual void poll() = 0;
    };

    struct WorkerPorts {
        contracts::Store& store;
        contracts::ConnectionPool& connections;
        BrainFactory brain;
        contracts::TraceBook& traces;
        std::string worker_id;
        FrameTap* frames = nullptr;  // bên nhận khung; nullptr = không có
    };
    // Chạy tới khi nhận tín hiệu dừng. world rỗng = mọi world. Trả mã thoát.
    int run(WorkerPorts ports, const std::string& world);
    // Tạm thời, tới khi run(ports, world) được cài đặt ở đợt dời worker: vòng worker hiện có
    // (daemon) nhận args của ktmbot-worker, bên nhận khung (nullptr = không có) và dữ liệu game. Xóa khi run() xong.
    // data: dữ liệu game gốc đã nạp; worker tra quái, NPC, map, cổng từ đây thay cho file sinh sẵn.
    int run_daemon(const std::vector<std::string>& args, FrameTap* frames,
                   std::shared_ptr<const contracts::GameData> data);
    // Bản cũ đọc file sinh sẵn trong KTM_BOT_MAIN_QUEST_DIR. PR cài đặt gamedata xóa bản này cùng lúc
    // gốc chuyển sang bản có data; không thêm người gọi mới.
    int run_daemon(const std::vector<std::string>& args, FrameTap* frames);
    } // namespace ktmbot::worker
