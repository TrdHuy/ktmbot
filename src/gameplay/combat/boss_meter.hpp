#pragma once
// Máu mỗi giây do riêng bot gây ra vào quái không thường (KiemTheMobile#387, Hunter::boss_rate, AGENTS.md mục "Đánh trong phụ bản").
#include <cstdint>

namespace ktmbot::gameplay::combat {
class BossMeter {
    std::int64_t actor_=0,lost_=0,first_=0;std::uint64_t from_=0,last_=0;double rate_=0;
public:
    // Một dòng sát thương của mình (kể cả né: 0). Bỏ máu của dòng đầu, vì thời gian đo bắt đầu từ chính nó.
    // Đổi con, hoặc nghỉ quá rest_ms (chết, bị đưa đi, đi mua đồ): đo một đoạn mới. Đoạn chưa đủ probe_ms thì giữ số cũ.
    void hit(std::int64_t actor,std::int64_t amount,std::uint64_t now,std::uint64_t probe_ms,std::uint64_t rest_ms){
        if(actor!=actor_||now>last_+rest_ms){actor_=actor;first_=amount;lost_=0;from_=last_=now;return;}
        lost_+=amount;last_=now;
        if(now>from_&&now-from_>=probe_ms)rate_=double(lost_)*1000/double(now-from_);
    }
    // Trùm đang đánh đã chết hoặc biến mất. Chưa có số nào thì lấy luôn đoạn ngắn này, không thì bot càng mạnh càng không bao giờ có số.
    // Tính cả dòng đầu, cộng một giây cho đòn đầu.
    void ended(){
        if(rate_<=0&&actor_!=0)rate_=double(first_+lost_)*1000/double(last_-from_+1000);
        actor_=0;
    }
    void new_session(){actor_=0;}   // mã quái chỉ đúng trong một phiên; số đo gần nhất vẫn giữ
    [[nodiscard]] std::int64_t actor()const{return actor_;}
    [[nodiscard]] double rate()const{return rate_;}
};
} // namespace ktmbot::gameplay::combat
