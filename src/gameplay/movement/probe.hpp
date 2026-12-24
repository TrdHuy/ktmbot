#pragma once
// Hỏi vị trí server ngay trong phiên đang chơi, thay cho đóng socket rồi đăng nhập lại (fresh104), sau khi một đường
// đi đã hết thời gian dự trù. Căn cứ GameServer KiemThe (ktmbot-gs c0f5a92):
// - Server nhận đường đi hợp lệ thì không gửi gì cho chính role: KT_TCPHandler_Moving.cs:167-185 chỉ báo người chơi
//   khác (NotifyOthersMyMoving), ClientManager.cs:551-555 bỏ qua bản thân. Nên bot không thấy vị trí mới của mình.
// - Mọi C107 của chính role, trừ khi role chết (KT_TCPHandler_Moving.cs:72-76), dừng đường đang đi trước mọi kiểm tra
//   khác (:79 KTPlayerStoryBoardEx.Remove) rồi kiểm gốc FromX/FromY (:149-153 SpeedCheatDetector.Validate).
// - Gốc ngoài map là vật cản (Global.cs:1047-1053 InObs: x < 0 trả true), SpeedCheatDetector.cs:60-67 gọi ChangePos
//   với vị trí server rồi bỏ gói; ChangePos (:128-133) gọi ForceChangePosNotifySelfOnly (ClientManager.cs:1212-1227)
//   gửi 161 "role:x:y:hướng" chỉ cho bản thân. ktmcore ghi tọa độ đó vào role (thẻ 13, 14, 15) và báo
//   WorldEvent::relocation.
// Vì gói hỏi dừng đường đang đi, chỉ gửi khi thời gian dự trù của đường đã hết. Không có 161 (role chết, đang chờ
// chuyển map, đang lướt...: :85-138 trả về im lặng) thì người gọi quay về đường cũ (dừng, đăng nhập lại).
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/world.hpp>
#include <cstdint>
#include <optional>

namespace ktmbot::gameplay::movement {

// Gốc (-1, -1): ngoài mọi map nên server luôn trả vị trí của nó, không đụng ngưỡng tin tưởng của SpeedCheatDetector
// (nhánh tin tưởng chỉ ở :85-111, sau nhánh vật cản). Đích là chỗ bot đang đứng theo snapshot, đường đi rỗng.
[[nodiscard]] inline ktmcore::session::Outgoing::Packet position_probe(const ktmcore::serialization::Schema& schema,
                                                                      std::int64_t role,std::int64_t x,std::int64_t y){
    return ktmcore::session::Outgoing{schema,role,true}.move(-1,-1,x,y,"");
}

// Một lần hỏi cho một chặng: gửi một lần, nhận đúng 161 của chính role đến sau lúc gửi.
class PositionProbe {
    std::uint64_t deadline_=0;
    bool sent_=false;
    std::optional<ktmcore::state::Relocation> answer_;
public:
    void reset(){deadline_=0;sent_=false;answer_.reset();}
    void sent(std::uint64_t deadline){sent_=true;deadline_=deadline;answer_.reset();}
    [[nodiscard]] bool was_sent()const{return sent_;}
    [[nodiscard]] bool expired(std::uint64_t now)const{return sent_&&!answer_&&now>=deadline_;}
    [[nodiscard]] const std::optional<ktmcore::state::Relocation>& answer()const{return answer_;}
    // 161 trước lúc gửi (server từ chối gốc của chính đường đi) không phải câu trả lời: chặng vẫn chờ hết thời gian.
    bool observe(const ktmcore::state::Relocation& r,std::int64_t role){
        if(!sent_||answer_||r.id!=role)return false;
        answer_=r;return true;
    }
};
} // namespace ktmbot::gameplay::movement
