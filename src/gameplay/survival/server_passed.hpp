#pragma once
// Server đã đi qua một lệnh vừa gửi chưa (KiemTheMobile#283). GameServer xử lý gói của một kết nối lần lượt, trong đúng một luồng
// (TCPManager.UseWorkerPool = false; SocketListener.ProcessReceive chỉ nhận tiếp khi đã xử lý xong; TCPInPacket.WriteData), và lệnh dùng
// thuốc, thức ăn trừ túi xong mới trả về (ItemManager.UseItem). Nên có trả lời cho một gói gửi SAU lệnh thì lệnh đã làm xong hoặc đã bị bỏ.
// Không áp cho vật phẩm có script: script chạy ở luồng khác (KTLuaScript.ExecuteFunctionAsync).
#include <ktmcore/session/batch.hpp>
#include <cstdint>
#include <optional>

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
// Hỏi lại cả túi (237, ProcessSpriteResetBagCmd) khi server đã đi qua lệnh mà túi bot thấy còn nguyên: gói báo trừ món (131) có thể đã mất
// (SendBuffer.CanSend2). Dùng chung cho thức ăn và bình. Không mang qua `previous`: bản mới hỏi lại.
class BagQuery {
    std::uint64_t sent_=0,answered_=0;   // số lần đã hỏi; giá trị của sent_ lúc có trả lời gần nhất
    std::uint64_t asked_at_=0,next_at_=0;
    unsigned waits_=0;                   // số lần hỏi liên tiếp chưa có trả lời
public:
    using Need=std::optional<std::uint64_t>;   // mỗi lệnh muộn một mốc; rỗng: lệnh đó chưa cần hỏi
    // Có túi do server gửi sau một lần hỏi mà lần hỏi đó sau khi server đi qua lệnh. Lần hỏi ngay trong nhịp này tính là sau.
    [[nodiscard]] bool known(Need& need,std::uint64_t now){
        if(!need)need=sent_&&asked_at_==now?sent_-1:sent_;
        return answered_>*need;
    }
    [[nodiscard]] bool due(std::uint64_t now)const{return now>=next_at_;}
    // Chưa có trả lời thì lần sau hỏi lại, mỗi lần chờ thêm một reply_ms.
    void asked(std::uint64_t now,std::uint64_t reply_ms){++sent_;asked_at_=now;next_at_=now+reply_ms*++waits_;}
    // Gói 237 vừa tới. Chỉ tính khi đang chờ trả lời.
    bool answer(){
        if(answered_==sent_)return false;
        answered_=sent_;waits_=0;next_at_=0;return true;
    }
    [[nodiscard]] std::uint64_t times()const{return sent_;}
};
} // namespace ktmbot::gameplay::survival
