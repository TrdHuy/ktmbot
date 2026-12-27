#pragma once

    #include "../../../libs/gametypes/src/contract/behavior_config.hpp"
    #include "../../../libs/gametypes/src/contract/connection.hpp"
    #include "../../../libs/gametypes/src/contract/control.hpp"
    #include "../../../libs/gametypes/src/contract/game_data.hpp"
    #include "../../../libs/gametypes/src/contract/game_io.hpp"
    #include "../../../libs/gametypes/src/contract/store.hpp"
    #include "../../../libs/gametypes/src/contract/journal.hpp"
    #include "../../../libs/gametypes/src/contract/trace.hpp"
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
        // Kết nối của bot đóng (đúng một lần mỗi phiên). reason là một trong:
        //   "bot dừng"           người vận hành tắt bot, mất lease hoặc worker thoát;
        //   "bot mất kết nối"     phiên kết thúc vì mạng, server đóng, đăng nhập lỗi hay lỗi phiên; bot ở ngoài game
        //                         (status disconnected) tới khi người vận hành tắt rồi bật lại.
        // Worker không bao giờ tự đăng nhập lại; phiên sau (nếu có) chỉ tới sau lần bật lại trên dashboard.
        virtual void disconnected(const std::string& reason) = 0;
        // ----- Người điều khiển bot (KiemTheMobile#294; AGENTS.md, mục cùng tên) -----
        // Yêu cầu và gói của người xem tới từ lần gọi trước, đúng thứ tự đến. Worker gọi mỗi vòng, sau poll() của FrameTap.
        // Thân mặc định: bên nhận khung không có đường điều khiển.
        [[nodiscard]] virtual std::vector<contracts::ControlRequest> take_control_requests() { return {}; }
        // Báo trạng thái hoặc kết quả cho người xem. Đi cùng hàng đợi với frame(), nên người xem thấy đúng thứ tự.
        virtual void control_notice(const contracts::ControlNotice& notice) { (void)notice; }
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
        // Config hành vi (contract config-hanh-vi, config/README.md). Có thì worker: nạp load(bot) trước khi nhận lease,
        // lỗi thì không chạy bot đó (mark_status "config_invalid", log behavior-config=INVALID); hợp lệ thì
        // brain->set_behavior_config trước nhịp đầu; mỗi giây so stamp(bot), đổi thì nạp lại: hợp lệ thì áp ngay
        // (behavior-config=APPLIED), sai thì giữ bản hợp lệ trước và báo INVALID. nullptr: không có config hành vi (bộ
        // não không nhận set_behavior_config), chỉ cho test không chơi gameplay; không đọc khóa hành vi từ settings.
        // Contract bản config đang chạy (config/README.md, "Bản đang chạy"): khi behavior khác nullptr, worker ghi bản
        // đang áp qua store.put_running_behavior (lúc áp bản đầu, mỗi lần APPLIED, và file_ok = false khi INVALID mà vẫn
        // giữ bản cũ), và store.clear_running_behavior(bot, worker_id) khi thôi chạy bot.
        contracts::BehaviorFiles* behavior = nullptr;
        // Nhật ký hoạt động từng bot (contract nhat-ky-bot, src/worker/AGENTS.md "Nhật ký"). Có thì worker ghi ý định,
        // kết quả, lỗi và giới hạn giữ nhật ký của từng bot; mọi dòng log bot ghi ra stdout vào nhật ký qua gốc
        // worker_app.cpp. nullptr chỉ cho test không cần nhật ký. PR cài đặt: gốc luôn truyền sổ thật.
        contracts::JournalBook* journal = nullptr;
    };
    // Chạy tới khi nhận tín hiệu dừng. world rỗng = mọi world. Trả mã thoát.
    int run(WorkerPorts ports, const std::string& world);
    } // namespace ktmbot::worker
