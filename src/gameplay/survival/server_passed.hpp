#pragma once
// Server đã đi qua một lệnh vừa gửi chưa (KiemTheMobile#283). GameServer xử lý gói của một kết nối lần lượt, trong đúng một luồng
// (TCPManager.UseWorkerPool = false; SocketListener.ProcessReceive chỉ nhận tiếp khi đã xử lý xong; TCPInPacket.WriteData), và lệnh dùng
// thuốc, thức ăn trừ túi xong mới trả về (ItemManager.UseItem). Nên có trả lời cho một gói gửi SAU lệnh thì lệnh đã làm xong hoặc đã bị bỏ.
// Không áp cho vật phẩm có script: script chạy ở luồng khác (KTLuaScript.ExecuteFunctionAsync).
#include <ktmcore/session/batch.hpp>
#include <cstdint>

namespace ktmbot::gameplay::survival {
// Trả lời ping (613, KT_TCPHandler.ProcessCheck) không ghi là của ping nào, nên đếm. ktmcore chỉ gửi ping mới khi ping trước đã được trả
// lời (Timing::sample), nên lúc gửi lệnh có nhiều nhất hai ping dở: một của bot, một của người vừa trả nhân vật. Lần trả lời thứ ba
// chắc chắn là của ping gửi sau lệnh.
// Server làm rơi một trả lời ping thì ktmcore thôi ping tới hết phiên. Khi đó đếm nhịp tim (23, mỗi 60 giây): lần thứ ba chỉ có thể là của
// nhịp gửi trước lệnh nếu server trễ hơn 120 giây.
class ServerPassed {
    static constexpr unsigned replies=3;
    std::int64_t samples_=0;
    unsigned pings_=0,hearts_=0;
public:
    // Gọi ngay trước khi gửi lệnh.
    void arm(const ktmcore::session::Receiver& receiver){samples_=receiver.pulse.timing.samples();pings_=hearts_=0;}
    // Mỗi nhịp. Bộ đếm của ktmcore có thể tăng hơn một cho một trả lời, nên chỉ tính là một mỗi lần thấy nó đổi.
    void tick(const ktmcore::session::Receiver& receiver){
        const auto now=receiver.pulse.timing.samples();
        if(now!=samples_){samples_=now;++pings_;}
    }
    void heart(){++hearts_;}
    [[nodiscard]] bool passed()const{return pings_>=replies||hearts_>=replies;}
};
} // namespace ktmbot::gameplay::survival
