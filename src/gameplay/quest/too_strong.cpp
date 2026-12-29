// Luật retry của contract/quest.hpp và trạng thái con quái đang phải dừng (KiemTheMobile#298).
#include "too_strong.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>

namespace ktmbot::gameplay::quest {
double expected_rate(const TooStrong& fight,double rate){
    if(fight.why==PowerWhy::forecast||fight.usual<=0)return rate;
    return fight.rate>0?rate*fight.rate/fight.usual:rate-(fight.usual-fight.rate);
}
Retry retry(const GivenUp& x,const PowerState& now){
    if(!now.maxed)return Retry::upgrade;
    if(!x.measured)return Retry::fight;
    if(x.lacking&&!x.refilled&&!now.lacking)return Retry::fight;
    if(std::find(x.tried.begin(),x.tried.end(),now.mark)!=x.tried.end())return Retry::shelve;
    if(now.rate<=0)return now.can_measure?Retry::shelve:Retry::fight;
    const auto rate=expected_rate(x.fight,now.rate);
    return rate>0&&double(x.fight.hp)*1000/rate<=double(x.fight.limit_ms)?Retry::fight:Retry::shelve;
}
std::int64_t short_dps(const TooStrong& fight){
    if(fight.limit_ms==0)return 0;
    return std::max<std::int64_t>(0,std::int64_t(std::ceil(double(fight.hp)*1000/double(fight.limit_ms)-fight.rate)));
}
namespace {
bool defeated(const TooStrong& fight){return fight.why==PowerWhy::defeat;}
// Sát thương còn thiếu để ghi ra. Bot chết khi chưa có số đo nào thì chưa biết thiếu bao nhiêu: 0.
std::int64_t lacks_dps(const TooStrong& fight){return defeated(fight)&&fight.rate==0&&fight.usual==0?0:short_dps(fight);}
std::string why_field(const TooStrong& fight){
    static constexpr const char* names[]={"forecast","slow","healing","limit","defeat"};
    return std::string(" why=")+names[int(fight.why)];
}
// Ô mặc: tên trong log (như gear_slot_priority) và tên cho người đọc.
struct Slot {const char* key;const char* title;};
Slot slot(int id){
    static constexpr Slot names[]={{"head","nón"},{"body","áo"},{"belt","thắt lưng"},{"weapon","vũ khí"},{"foot","giày"},{"cuff","hộ uyển"},
        {"amulet","hộ thân phù"},{"ring","nhẫn"},{"necklace","dây chuyền"},{"pendant","ngọc bội"}};
    return id>=0&&id<int(std::size(names))?names[id]:Slot{"gear","đồ khác"};
}
template<class M> typename M::mapped_type at(const M& all,int key){const auto it=all.find(key);return it==all.end()?typename M::mapped_type{}:it->second;}
template<class M,class F> void each_change(const M& from,const M& to,F&& f){
    auto all=to;all.insert(from.begin(),from.end());
    for(const auto& [key,any]:all)if(at(from,key)!=at(to,key))f(key,at(from,key),at(to,key));
}
} // namespace
std::string how_long(std::uint64_t ms){
    const auto seconds=(ms+999)/1000,minutes=seconds/60,rest=seconds%60;
    std::string out;
    if(minutes)out=std::to_string(minutes)+" phút";
    if(rest||!minutes)out+=(out.empty()?"":" ")+std::to_string(rest)+" giây";
    return out;
}
std::string plain_name(const contracts::GameData& data,const TooStrong& fight){
    for(const auto& s:data.spawns(fight.monster))if(fight.map<=0||s.map==fight.map){
        std::string out;bool tag=false;   // bỏ thẻ màu <color=...>
        for(char ch:s.name){if(ch=='<')tag=true;if(!tag&&ch!='\n'&&ch!='\r')out+=ch;if(ch=='>')tag=false;}
        return out;
    }
    return {};
}

void PowerWall::configure(const contracts::BehaviorConfig& config){
    const std::int64_t now[]={config.integer("hunt_max_kill_ms"),config.integer("hunt_probe_ms"),config.integer("hunt_kill_slack_percent")};
    if(!std::equal(std::begin(now),std::end(now),std::begin(keys_)))clear("config");
    std::copy(std::begin(now),std::end(now),std::begin(keys_));
}
bool PowerWall::set_power(const PowerState& power){
    power_=power;
    if(!stopped())return false;
    switch(retry(given_,power_)){
    case Retry::upgrade:
        if(state_!=State::upgrade)log("UPGRADE"," count="+std::to_string(given_.fight.count)+" lacking="+(power_.lacking?"1":"0")+why_field(given_.fight));
        state_=State::upgrade;return false;
    case Retry::shelve:
        if(state_!=State::shelve){
            const auto& f=given_.fight;
            log("SHELVE"," hp="+std::to_string(f.hp)+" need-ms="+std::to_string(f.need_ms)+" limit-ms="+std::to_string(f.limit_ms)+
                " short-dps="+std::to_string(lacks_dps(f))+" changed="+changed()+" lacking="+(power_.lacking?"1":"0")+why_field(f));
        }
        state_=State::shelve;return false;
    case Retry::fight:break;
    }
    const char* by="stronger";
    if(!given_.measured)by="probe";
    else if(given_.lacking&&!given_.refilled&&!power_.lacking){by="refilled";given_.refilled=true;}
    log("RETRY",std::string(" by=")+by+" changed="+changed());
    state_=State::fight;return true;
}
void PowerWall::refuse(int task,const contracts::GameData& data,const TooStrong& fight){
    if(state_==State::none||task!=task_){given_={};first_=power_.mark;}
    task_=task;name_=plain_name(data,fight);
    given_.fight=fight;given_.lacking=power_.lacking;
    given_.measured=given_.measured||fight.why!=PowerWhy::forecast;
    if(std::find(given_.tried.begin(),given_.tried.end(),power_.mark)==given_.tried.end())given_.tried.push_back(power_.mark);
    state_=State::upgrade;
    log("UPGRADE"," count="+std::to_string(fight.count)+" lacking="+(given_.lacking?"1":"0")+why_field(fight));
}
void PowerWall::follow(int task,bool complete){
    if(state_==State::none)return;
    if(task!=task_)clear("quest-changed");
    else if(complete)clear("killed");
}
void PowerWall::save(Saver& out)const{
    out<<int(state_);if(state_==State::none)return;
    out<<task_<<keys_[0]<<keys_[1]<<keys_[2];quest::save(out,given_.fight);
    out<<given_.tried.size();for(const auto& m:given_.tried)quest::save(out,m);
    out<<given_.lacking<<given_.refilled<<given_.measured;quest::save(out,first_);
}
bool PowerWall::restore(Loader& in,const contracts::GameData& data){
    int state=0,task=0;std::int64_t keys[3]={};GivenUp given;PowerMark first;
    in>>state;if(state==int(State::none))return in.ok();
    in>>task>>keys[0]>>keys[1]>>keys[2];load(in,given.fight);
    for(auto n=in.count();n--&&in.ok();){PowerMark m;load(in,m);given.tried.push_back(std::move(m));}
    in>>given.lacking>>given.refilled>>given.measured;load(in,first);
    if(!in.ok()||state<0||state>int(State::fight))return false;
    if(!std::equal(std::begin(keys),std::end(keys),std::begin(keys_)))return true;
    // Đang nâng hay đã để lại thì xét lại từ bước nâng, để ghi lại dòng trạng thái cho dashboard. Đang đánh dở thì vẫn được đánh.
    state_=State(state)==State::fight?State::fight:State::upgrade;
    task_=task;given_=std::move(given);first_=std::move(first);name_=plain_name(data,given_.fight);
    return true;
}
void PowerWall::clear(const char* reason){
    if(state_==State::none)return;
    log("CLEAR",std::string(" reason=")+reason);
    state_=State::none;given_={};
}
void PowerWall::log(const char* what,const std::string& fields)const{
    std::cout<<"main-power="<<what<<" task="<<task_<<" monster="<<given_.fight.monster<<fields<<" name="<<name_<<"\n"<<std::flush;
}
std::string PowerWall::changed()const{
    std::string out;
    const auto add=[&](const std::string& what){out+=(out.empty()?"":",")+what;};
    const auto item=[](const std::pair<int,int>& x){return std::to_string(x.first)+"+"+std::to_string(x.second);};
    if(first_.level!=power_.mark.level)add("level:"+std::to_string(first_.level)+">"+std::to_string(power_.mark.level));
    each_change(first_.gear,power_.mark.gear,[&](int id,const auto& a,const auto& b){add(std::string(slot(id).key)+":"+item(a)+">"+item(b));});
    each_change(first_.skills,power_.mark.skills,[&](int id,int a,int b){add("skill"+std::to_string(id)+":"+std::to_string(a)+">"+std::to_string(b));});
    return out.empty()?"none":out;
}
std::string PowerWall::raised()const{
    std::string out;
    const auto add=[&](const std::string& what){out+=(out.empty()?"":", ")+what;};
    if(first_.level!=power_.mark.level)add("cấp "+std::to_string(first_.level)+" lên "+std::to_string(power_.mark.level));
    each_change(first_.gear,power_.mark.gear,[&](int id,const auto& a,const auto& b){
        if(a.first==b.first)add(std::string(slot(id).title)+" +"+std::to_string(b.second));
        else add((b.first?"đổi ":"tháo ")+std::string(slot(id).title));
    });
    int skills=0;each_change(first_.skills,power_.mark.skills,[&](int,int a,int b){skills+=b>a;});
    if(skills)add(std::to_string(skills)+" chiêu lên cấp");
    return out.empty()?"Chưa nâng được gì.":"Đã nâng: "+out+".";
}
std::string PowerWall::reason()const{
    const auto& f=given_.fight;
    const auto who=(name_.empty()?"Quái":name_)+" ("+std::to_string(f.monster)+")";
    if(defeated(f)){
        if(state_!=State::shelve)return who+" đã hạ bot. Đang nâng sức mạnh.";
        const auto missing=lacks_dps(f);
        return "Để lại "+who+": đã hạ bot"+(missing?", còn thiếu "+std::to_string(missing)+" sát thương mỗi giây":std::string())+". "+raised()+
            " Cần lên cấp, đồ hoặc cường hóa tốt hơn rồi mới quay lại."+(power_.lacking?" Đang thiếu bình hoặc thức ăn, chưa mua được.":"");
    }
    const auto why=f.need_ms?"cần "+how_long(f.need_ms)+" để hạ, tối đa "+how_long(f.limit_ms):std::string("máu không giảm vì nó hồi nhanh");
    if(state_!=State::shelve)return who+" "+why+". Đang nâng sức mạnh.";
    return "Để lại "+who+": "+why+", còn thiếu "+std::to_string(short_dps(f))+" sát thương mỗi giây. "+raised()+" Làm việc khác, mạnh lên thì quay lại.";
}
} // namespace ktmbot::gameplay::quest
