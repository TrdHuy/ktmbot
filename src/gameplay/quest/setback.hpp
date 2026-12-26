#pragma once
// Lần thua của nhiệm vụ săn chính tuyến (AGENTS.md mục "Thua thì mạnh lên rồi mới đánh lại"): nhận ra cái chết, nhớ lần thua, chọn chỗ
// luyện cấp, ghi main-fight=. Không gửi gói, không gọi Hunter. Không phải contract.
#include "contract/quest.hpp"
#include "pirate_fight.hpp"
#include "../../../libs/gametypes/src/contract/behavior_config.hpp"
#include <cmath>
#include <iostream>

namespace ktmbot::gameplay::quest {
class Setback {
    struct Record {
        int task=0,monster=0;
        std::string name;
        std::set<int> home,avoid;              // map có mục tiêu; map không tới luyện cấp
        Condition first;                       // lúc thua lần đầu
        Defeat defeat;
        int losses=0,downs=0;                  // số lần thua; số lần chết ngoài trận với mục tiêu
        bool barred=false,pick=false;          // chưa được đánh lại; phải chọn lại chỗ luyện
        std::optional<TrainingGround> ground;
        std::int64_t ground_level=0;
        std::uint64_t weak_since=0,stopped_at=0,noted_at=0;
        std::string noted;
    };
    std::shared_ptr<const contracts::GameData> data_;
    const Builder& builder_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    Power power_;
    OnFoot on_foot_;
    Lacks lacks_;
    std::optional<Record> record_;
    int lost_=0;
    bool alive_=false,fresh_=true;             // vừa thấy còn sống; chưa thấy sống lần nào từ lúc vào game
    std::optional<std::uint64_t> contact_;     // đòn qua lại gần nhất với quái mục tiêu
    std::string reason_;
    static constexpr std::uint64_t kContactMs=10000,kNoteMs=60000;

    [[nodiscard]] int percent()const{return int(config_->integer("pirate_stronger_percent"));}
    [[nodiscard]] std::uint64_t weak_max()const{return std::uint64_t(config_->integer("pirate_weak_max_ms"));}
    [[nodiscard]] Condition condition(const GameIo& io)const{
        auto c=quest::condition(on_foot_.shape(*io.view.server_state),power_.dps());
        c.lacks=lacks_;c.points_left=builder_.points_pending(io);
        return c;
    }
    static std::string whole(double v){return std::to_string(std::llround(v));}
    static std::string grouped(double v){
        auto out=whole(v);
        for(int at=int(out.size())-3;at>0;at-=3)out.insert(std::size_t(at),".");
        return out;
    }
    static double strength(const Condition& c){return c.dps*double(c.hp_max);}
    [[nodiscard]] double need()const{return record_->defeat.strongest*(1+double(percent())/100);}
    static std::string list(const std::vector<std::pair<bool,const char*>>& parts,const char* none="none",const char* gap=","){
        std::string out;
        for(const auto& [on,text]:parts)if(on)out+=(out.empty()?"":gap)+std::string(text);
        return out.empty()?none:out;
    }
    static std::string missing(const Condition& c){
        return list({{c.lacks.hp_potion,"hp-potion"},{c.lacks.mana,"mana"},{c.lacks.food,"food"},{c.points_left,"points"}});
    }
    struct Tried {bool refill=false,gear=false,enhance=false;std::int64_t level=0;};
    [[nodiscard]] Tried tried(const Condition& now)const{   // đã đổi được gì từ lần thua đầu
        const auto& first=record_->first;
        Tried t;t.refill=record_->defeat.refill_used||rematch({first,0,false},now,percent())==Rematch::again;
        t.level=now.level-first.level;
        for(const auto& [slot,g]:now.gear){
            const auto old=first.gear.find(slot);
            if(old==first.gear.end()||old->second.first!=g.first)t.gear=true;
            else if(old->second.second<g.second)t.enhance=true;
        }
        return t;
    }
    std::ostream& line(const char* what)const{
        return std::cout<<"main-fight="<<what<<" task="<<record_->task<<" monster="<<record_->monster;
    }
    void explain(const Condition& now){
        const auto t=tried(now);const auto levels="lên "+std::to_string(t.level)+" cấp";
        reason_=(record_->stopped_at?"Dừng nhiệm vụ "+std::to_string(record_->task)+": thua ":std::string("Thua "))+record_->name+" ("+std::to_string(record_->monster)+"): "+
            list({{t.refill,"đã bù đủ đồ thiếu"},{t.gear,"đã đổi trang bị"},{t.enhance,"đã cường hóa"},{t.level>0,levels.c_str()}},
                 "chưa mạnh lên được",", ")+"; sức mạnh "+grouped(strength(now))+
            (record_->defeat.strongest>0?", cần "+grouped(need()):", chưa đo được sức lúc thua");
    }
    void lose(const GameIo& io,const char* why,bool training){
        auto& r=*record_;const auto c=condition(io);const int map=int(io.view.server_state->character.role.number(12));
        ++lost_;++r.losses;r.pick=true;
        if(training){
            r.avoid.insert(map);
            if(r.ground)r.avoid.insert(r.ground->map);   // chết trên đường tới đó thì cũng thôi chỗ đó
        }else{
            if(r.losses==1)r.first=c;
            r.defeat.at=c;r.defeat.strongest=std::max(r.defeat.strongest,strength(c));
            r.barred=true;r.weak_since=std::max<std::uint64_t>(io.now_ms,1);r.noted.clear();r.noted_at=0;
        }
        line("LOSE")<<" map="<<map<<" why="<<why<<" attempt="<<r.losses<<" level="<<c.level<<" dps="<<whole(c.dps)<<" hp-max="<<c.hp_max
                    <<" strength="<<whole(strength(c))<<" missing="<<missing(c)<<" name="<<r.name<<"\n"<<std::flush;
        explain(c);
    }
public:
    Setback(std::shared_ptr<const contracts::GameData> data,const Builder& builder):data_(std::move(data)),builder_(builder){}
    // Config mới: hết STOP, xét lại từ đầu; vẫn chưa được đánh lại mục tiêu.
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config){
        config_=std::move(config);
        if(record_&&record_->stopped_at){record_->stopped_at=record_->weak_since=0;record_->pick=true;}
    }
    void set_lacks(const Lacks& lacks){lacks_=lacks;}
    [[nodiscard]] int lost()const{return lost_;}
    [[nodiscard]] bool fresh()const{return fresh_;}
    [[nodiscard]] const std::string& reason()const{return reason_;}
    [[nodiscard]] bool barred(int task)const{return record_&&record_->task==task&&record_->barred;}
    [[nodiscard]] bool stopped()const{return record_&&record_->stopped_at;}
    [[nodiscard]] const std::optional<TrainingGround>& ground()const{return record_->ground;}
    void leave_ground(){if(record_->ground)record_->avoid.insert(record_->ground->map);record_->pick=true;}
    [[nodiscard]] bool may_retry(const GameIo& io)const{return rematch(record_->defeat,condition(io),percent())==Rematch::again;}

    // Nhiệm vụ săn đang dở. Sang nhiệm vụ khác thì quên lần thua của nhiệm vụ cũ.
    void track(int task,int monster,int map){
        if(record_&&record_->task==task)return;
        Record r;r.task=task;r.monster=monster;
        for(const auto& s:data_->spawns(monster)){
            if(r.name.empty())r.name=s.name;
            if(map<=0)r.home.insert(s.map);
        }
        if(map>0)r.home={map};
        r.avoid=r.home;record_=std::move(r);contact_.reset();reason_.clear();
    }
    void blows(int command,const ktmcore::session::WorldEvent& ev,const GameIo& io){
        on_foot_.observe(command,ev,*io.view.server_state,io.now_ms);
        const auto me=io.view.session.role_id;const auto& monsters=io.view.server_state->population.monsters;
        for(const auto& row:ev.combat.hits){
            const auto& h=row.hit;
            if(h.source==me&&h.target!=me&&row.monster)power_.hit(io.now_ms,h.amount,h.target);
            if(!record_||(h.source!=me&&h.target!=me))continue;
            const auto other=monsters.find(h.source==me?h.target:h.source);
            if(other!=monsters.end()&&other->second&&other->second->number(11)==record_->monster)contact_=io.now_ms;
        }
        // Thua khi chưa đo được sức, chưa biết máu lúc không cưỡi: lấy số đầu tiên có được làm mức đã thua.
        if(record_&&record_->losses&&!record_->defeat.at.hp_max)
            record_->defeat.at.hp_max=on_foot_.shape(*io.view.server_state).hp_max;
        if(record_&&record_->losses&&record_->defeat.strongest<=0)
            record_->defeat.strongest=power_.dps()*double(record_->defeat.at.hp_max);
    }
    // Xem ở mỗi gói server: lúc chết Sống sót giữ nhịp nên hoạt động không được tick. hunting: chính tuyến đang được chạy và đang có nhiệm
    // vụ săn dở. true: vừa tính một lần thua.
    bool watch(int command,const GameIo& io,bool hunting){
        const auto& role=io.view.server_state->character.role;
        if(command==104){alive_=false;fresh_=true;}
        if(role.number(16)>0){alive_=true;fresh_=false;return false;}
        const bool died=std::exchange(alive_,false);
        const bool login=!died&&fresh_&&command==50010;   // vào game đã thấy bảng hồi sinh
        if(died||login)fresh_=false;
        if(!hunting||!record_||!(died||login))return false;
        const bool home=record_->home.contains(int(role.number(12)));
        if(login){
            if(!home)return false;
            lose(io,"login",false);return true;
        }
        if(record_->barred){lose(io,"train",true);return true;}
        if(home&&contact_&&io.now_ms-*contact_<=kContactMs){lose(io,"death",false);return true;}
        if(++record_->downs>1){lose(io,"route",false);return true;}
        line("DOWN")<<" map="<<role.number(12)<<" level="<<role.number(5)<<" name="<<record_->name<<"\n"<<std::flush;
        return false;
    }
    // Đang chưa được đánh lại: xét lại sức, chỗ luyện, hết hướng. Chỉ khi nhân vật còn sống.
    void review(const GameIo& io){
        const auto& role=io.view.server_state->character.role;
        if(role.number(16)<=0)return;
        auto& r=*record_;const auto now=std::max<std::uint64_t>(io.now_ms,1);
        const auto c=condition(io);const auto verdict=rematch(r.defeat,c,percent());
        if(verdict==Rematch::again){
            auto spent=r.defeat;spent.refill_used=true;
            const bool stronger=rematch(spent,c,percent())==Rematch::again;
            const auto changed=shape(r.defeat.at).changes(shape(c));
            line("RETRY")<<" by="<<(stronger?"stronger":"refill")<<" changed="<<(changed.empty()?"none":changed)<<"\n"<<std::flush;
            if(!stronger)r.defeat.refill_used=true;
            r.barred=false;r.weak_since=r.stopped_at=0;r.ground.reset();contact_.reset();reason_.clear();
            return;
        }
        if(r.stopped_at){
            if(now-r.stopped_at<weak_max()){explain(c);return;}
            r.stopped_at=r.weak_since=0;r.avoid=r.home;r.pick=true;
        }
        if(!r.weak_since)r.weak_since=now;
        if(r.pick||r.ground_level!=c.level){
            r.pick=false;r.ground_level=c.level;
            r.ground=training_ground(*data_,int(role.number(12)),int(c.level),power_.pace(),r.avoid);
        }
        if(!r.ground||now-r.weak_since>=weak_max()){
            r.stopped_at=now;r.ground.reset();r.noted.clear();r.noted_at=0;
            const auto t=tried(c);
            line("STOP")<<" losses="<<r.losses<<" tried="<<list({{t.refill,"refill"},{t.gear,"gear"},{t.enhance,"enhance"},{t.level>0,"level"}})
                        <<" strength="<<whole(strength(c))<<" need="<<whole(need())<<" for-ms="<<weak_max()<<" name="<<r.name<<"\n"<<std::flush;
            explain(c);return;
        }
        explain(c);
        std::ostringstream note;
        note<<" step="<<(verdict==Rematch::refill?"refill":"grow")<<" missing="<<missing(c)<<" strength="<<whole(strength(c))
            <<" need="<<whole(need())<<" train-map="<<r.ground->map<<" train-monster="<<r.ground->monster;
        if(note.str()==r.noted||(r.noted_at&&now-r.noted_at<kNoteMs))return;
        r.noted=note.str();r.noted_at=now;
        line("WEAK")<<r.noted<<"\n"<<std::flush;
    }
};
} // namespace ktmbot::gameplay::quest
