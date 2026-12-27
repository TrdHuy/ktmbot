#pragma once
// Đo sát thương thật của từng chiêu (hunt_skill_order = measured; AGENTS.md combat, "Dùng hết chiêu đã học"). Số đo giữ qua nhiều con quái.
#include "contract/combat.hpp"
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::combat {
class SkillMeter {
    struct Hit {std::int64_t actor=0,damage=0;};
    std::map<int,std::vector<Hit>> hits_;           // cũ trước, tối đa kSkillSamples đòn mỗi chiêu
    std::optional<PowerMark> mark_;
    std::optional<std::pair<std::int64_t,int>> last_;   // quái, chiêu của đòn vừa đóng
    std::map<std::int64_t,int> poisoner_;               // quái -> chiêu đã làm nó trúng độc
    bool changed_=true;
public:
    // Đổi đồ thì mọi chiêu đo lại. Đổi cấp một chiêu tấn công thì chỉ chiêu đó; chiêu bị động, bổ trợ đổi cấp thì chiêu nào cũng bị ảnh hưởng.
    void sync(const contracts::GameData& data,const PowerMark& now){
        if(mark_&&mark_->gear==now.gear&&mark_->skills==now.skills)return;
        changed_=true;
        if(mark_){
            bool all=mark_->gear!=now.gear;
            const auto differs=[&](const auto& from,const auto& to){
                for(const auto& [id,level]:from){
                    const auto it=to.find(id);if(it!=to.end()&&it->second==level)continue;
                    const auto* def=data.skill(id);
                    if(def&&def->damage&&def->target_enemy)hits_.erase(id);else all=true;
                }};
            differs(mark_->skills,now.skills);differs(now.skills,mark_->skills);
            if(all)hits_.clear();
        }
        mark_=now;
    }
    void record(int skill,std::int64_t actor,std::int64_t damage){
        auto& hits=hits_[skill];hits.push_back({actor,damage});
        if(hits.size()>kSkillSamples)hits.erase(hits.begin());
        changed_=true;
    }
    // Đòn vừa đóng: máu tới muộn trên con đó tính cho chiêu này. skill 0: không biết của chiêu nào.
    void closed(std::int64_t actor,int skill){if(skill)last_=std::pair{actor,skill};else last_.reset();}
    void poisoned(std::int64_t actor,int skill){if(poisoner_.size()>64)poisoner_.clear();poisoner_[actor]=skill;}
    [[nodiscard]] int last(std::int64_t actor)const{return last_&&last_->first==actor?last_->second:0;}
    // Máu mình lấy thêm sau khi đòn đã đóng (nhịp độc, đạn bay sau, bẫy): cộng vào đòn gần nhất của chiêu đã gây ra trên con đó.
    void late(std::int64_t actor,std::int64_t damage,bool poison){
        if(damage<=0)return;
        const auto by=poisoner_.find(actor);
        const int skill=poison&&by!=poisoner_.end()?by->second:last(actor);
        const auto it=hits_.find(skill);
        if(!skill||it==hits_.end())return;
        for(auto hit=it->second.rbegin();hit!=it->second.rend();++hit)if(hit->actor==actor){hit->damage+=damage;changed_=true;return;}
    }
    [[nodiscard]] std::vector<int> order(const std::vector<int>& skills)const{
        std::map<int,std::vector<std::int64_t>> all;
        for(const auto& [skill,hits]:hits_)for(const auto& h:hits)all[skill].push_back(h.damage);
        return order_by_damage(skills,all);
    }
    // Trung bình mỗi đòn; nullopt khi chưa đủ kSkillSamples đòn.
    [[nodiscard]] std::optional<std::int64_t> average(int skill)const{
        const auto it=hits_.find(skill);
        if(it==hits_.end()||it->second.size()<kSkillSamples)return {};
        std::int64_t sum=0;for(const auto& h:it->second)sum+=h.damage;
        return sum/std::int64_t(it->second.size());
    }
    // Trung bình và số đòn đang có, kể cả khi chưa đủ kSkillSamples đòn (bảng kỹ năng, #340); nullopt khi chưa đo đòn nào.
    [[nodiscard]] std::optional<std::pair<std::int64_t,std::size_t>> measured(int skill)const{
        const auto it=hits_.find(skill);
        if(it==hits_.end()||it->second.empty())return {};
        std::int64_t sum=0;for(const auto& h:it->second)sum+=h.damage;
        return std::pair{sum/std::int64_t(it->second.size()),it->second.size()};
    }
    // Số đo hoặc danh sách chiêu đã đổi từ lần hỏi trước.
    bool changed(){return std::exchange(changed_,false);}
};
} // namespace ktmbot::gameplay::combat
