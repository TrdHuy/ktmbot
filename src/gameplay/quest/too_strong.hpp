#pragma once
// Con quái một nhiệm vụ đang phải dừng vì quá sức (KiemTheMobile#298, AGENTS.md mục "Quái quá sức"). Không phải contract: chính tuyến và
// Nghĩa Quân cùng dùng. Luật khi nào đánh lại là retry() trong contract/quest.hpp; lớp này nhớ trạng thái, ghi log và soạn câu cho người đọc.
#include "contract/quest.hpp"
#include "saved.hpp"
#include <optional>
#include <string>

namespace ktmbot::gameplay::quest {
// "2 phút 40 giây", làm tròn lên giây.
[[nodiscard]] std::string how_long(std::uint64_t ms);
// Tên quái trong GameData, bỏ thẻ màu.
[[nodiscard]] std::string plain_name(const contracts::GameData& data,const TooStrong& fight);
class PowerWall {
public:
    // Đổi một trong ba khóa của luật 2 phút thì quên con đã để lại.
    void configure(const contracts::BehaviorConfig& config);
    // Bộ não đưa mỗi nhịp; xét lại con đang dừng. true: vừa được đánh lại.
    bool set_power(const PowerState& power);
    // Hunter vừa từ chối con quái của nhiệm vụ này.
    void refuse(int task,const contracts::GameData& data,const TooStrong& fight);
    // Nhiệm vụ task không còn là việc đang dở (task 0: không có việc nào), hoặc đã đủ mục tiêu.
    void follow(int task,bool complete);
    // Trí nhớ qua lần khởi động lại. restore gọi sau configure; khóa của luật đã đổi thì bỏ con đã để lại.
    void save(Saver& out)const;
    [[nodiscard]] bool restore(Loader& in,const contracts::GameData& data);
    [[nodiscard]] int task()const{return state_==State::none?0:task_;}
    [[nodiscard]] bool stopped()const{return state_==State::upgrade||state_==State::shelve;}
    [[nodiscard]] bool upgrading()const{return state_==State::upgrade;}
    [[nodiscard]] bool trial(int task)const{return state_==State::fight&&task==task_;}
    [[nodiscard]] std::optional<TooStrong> need()const{return stopped()?std::optional(given_.fight):std::nullopt;}
    [[nodiscard]] std::string reason()const;
    // Đã nâng hết cỡ, đã đo thật mà vẫn quá sức: con đang để lại. nullptr khi không có.
    [[nodiscard]] const TooStrong* shelved()const{return state_==State::shelve?&given_.fight:nullptr;}
    [[nodiscard]] const std::string& name()const{return name_;}
private:
    enum class State {none,upgrade,shelve,fight};
    void clear(const char* reason);
    void log(const char* what,const std::string& fields)const;
    [[nodiscard]] std::string changed()const;   // log: đã nâng gì từ lần bị từ chối đầu tiên
    [[nodiscard]] std::string raised()const;    // như trên, cho người đọc
    State state_=State::none;
    int task_=0;
    std::string name_;
    GivenUp given_;
    PowerMark first_;     // tình trạng sức mạnh ở lần bị từ chối đầu tiên
    PowerState power_;
    std::int64_t keys_[3]={-1,-1,-1};
};
} // namespace ktmbot::gameplay::quest
