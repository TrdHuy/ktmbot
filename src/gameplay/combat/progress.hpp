#pragma once
// Đánh một con quái có tiến triển hay không (KiemTheMobile#298). Tiến triển là máu quái xuống tới một mức thấp chưa từng có, do ai
// đánh cũng tính. Chỉ giữ số đo và tính toán: không chọn quái, không log. Quái tự hồi máu theo nhịp nên không xét từng đòn.
#include <cstdint>
#include <map>

namespace ktmbot::gameplay::combat {
class FightProgress {
public:
    struct Mark {
        std::int64_t seen=0,low=0,lowest=0;    // máu ở lần xét trước; mức thấp nhất (đã trừ phần hồi lúc bot bận việc khác); thấp nhất thật
        std::uint64_t at=0,fought=0,stalled=0; // lần xét trước; tổng thời gian đánh; thời gian đánh từ mức thấp gần nhất
        unsigned strikes=0;                    // số lần ra đòn hoặc đi tới quái từ mức thấp nhất thật
    };
private:
    // Hunter được gọi nhiều lần mỗi giây. Lâu hơn mức này là bot đang làm việc khác (ăn, uống, đi, về thành): không tính giờ.
    static constexpr std::uint64_t beat_ms=1000;
    // Server hồi máu quái mỗi 5 giây (MonsterDeadHelper.cs:204-226): nghỉ lâu hơn một nhịp thì phần máu tăng không phải do bot yếu.
    static constexpr std::uint64_t regen_ms=5000;
    std::map<std::int64_t,Mark> marks_;
public:
    void clear(){marks_.clear();}
    void forget(std::int64_t id){marks_.erase(id);}
    [[nodiscard]] const Mark* find(std::int64_t id)const{const auto it=marks_.find(id);return it==marks_.end()?nullptr:&it->second;}
    // Sắp ra đòn hoặc đi tới quái. keep_ms: con lâu hơn mức này không đụng tới thì quên.
    void strike(std::int64_t id,std::int64_t hp,std::uint64_t now,std::uint64_t keep_ms){
        std::erase_if(marks_,[&](const auto& e){return now-e.second.at>keep_ms;});
        ++marks_.try_emplace(id,Mark{hp,hp,hp,now}).first->second.strikes;
    }
    // Bot đang đứng đánh con này; máu theo server. Lúc bot đi lại thì không gọi.
    void watch(std::int64_t id,std::int64_t hp,std::uint64_t now){
        const auto it=marks_.find(id);if(it==marks_.end())return;
        auto& m=it->second;const auto gap=now-m.at;
        if(gap<=beat_ms){m.fought+=gap;m.stalled+=gap;}
        else if(gap>regen_ms&&hp>m.seen)m.low+=hp-m.seen;
        m.at=now;m.seen=hp;
        if(hp<m.low){m.low=hp;m.stalled=0;}
        if(hp<m.lowest){m.lowest=hp;m.strikes=0;}
    }
    // Đã đánh `wait` mà máu không xuống thêm. Trúng, trượt và nhịp hồi làm máu dao động, nên con đã đánh lâu thì chờ thêm tới một
    // phần năm thời gian đã đánh: máu xuống chậm (mỗi giây khoảng 1/4 sát thương) không bị bỏ nhầm.
    [[nodiscard]] bool stalled(std::int64_t id,std::uint64_t wait)const{
        const auto* m=find(id);return m&&m->stalled>=wait&&m->stalled>=m->fought/5;
    }
};
} // namespace ktmbot::gameplay::combat
