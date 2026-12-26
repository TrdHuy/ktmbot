#pragma once
// Phần đo và nhớ trận đánh của Hải Tặc, không gửi gói: sức mạnh đo được, số liệu một trận, các lần thua. Luật ở AGENTS.md mục
// "Hải Tặc", phần "Khi thua". Power, Shape dùng chung với chính tuyến (setback.hpp). Không phải contract.
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include "contract/quest.hpp"
#include "observed.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::quest {
// Sát thương mỗi giây của bot lên quái, trên tối đa 5 phút giao tranh gần nhất. Hai đòn cách nhau quá 10 giây thì khoảng
// giữa không phải giao tranh. n đòn chỉ có n - 1 khoảng, nên thời gian tính thêm một khoảng trung bình cho mỗi đòn đầu.
class Power {
    struct Blow {std::uint64_t gap=0;std::int64_t damage=0;bool next=false;};   // next: đòn đầu vào con kế tiếp
    std::deque<Blow> blows_;
    std::uint64_t last_=0,gaps_ms_=0,gaps_=0,between_ms_=0,between_=0;
    std::set<std::int64_t> seen_;                     // các con đã đánh trong đợt giao tranh này
    std::int64_t damage_=0;
    static constexpr std::uint64_t window_ms=300000,pause_ms=10000;
public:
    void hit(std::uint64_t now,std::int64_t damage,std::int64_t target=0){
        if(damage<=0)return;
        if(now>last_+pause_ms)seen_.clear();
        const bool fresh=target&&seen_.insert(target).second&&seen_.size()>1;
        damage_+=damage;
        if(!blows_.empty()&&now==last_){blows_.back().damage+=damage;return;}   // nhiều đòn trong một gói
        const auto gap=!blows_.empty()&&now>last_&&now-last_<=pause_ms?now-last_:0;
        last_=now;blows_.push_back({gap,damage,fresh&&gap>0});
        if(gap){gaps_ms_+=gap;++gaps_;}
        if(blows_.back().next){between_ms_+=gap;++between_;}
        while(gaps_ms_>window_ms){
            const auto& old=blows_.front();
            damage_-=old.damage;gaps_ms_-=old.gap;if(old.gap)--gaps_;
            if(old.next){between_ms_-=old.gap;--between_;}
            blows_.pop_front();
        }
    }
    // Thời gian giao tranh đã đo; 0 khi chưa đủ hai đòn liền nhau.
    [[nodiscard]] std::uint64_t measured_ms()const{return gaps_?gaps_ms_*blows_.size()/gaps_:0;}
    [[nodiscard]] double dps()const{const auto ms=measured_ms();return ms?double(damage_)*1000/double(ms):0;}
    [[nodiscard]] Pace pace()const{return {dps(),between_?double(between_ms_)/1000/double(between_):0};}
};

// Những thứ làm bot mạnh lên, để biết lần đánh lại khác lần thua ở đâu.
struct Shape {
    std::int64_t level=0,hp_max=0;
    std::map<std::int64_t,std::pair<std::int64_t,std::int64_t>> gear;   // ô mặc -> (mã món, cấp cường hóa)
    static Shape of(const ktmcore::session::World& world){
        Shape s;s.level=world.character.role.number(5);s.hp_max=world.character.role.number(17);
        // GoodsData: 2 GoodsID, 3 Using (ô mặc, -1 là trong túi), 4 Forge_level.
        for(const auto& row:world.goods.storage.rows(0)){
            const auto slot=wire::number(row,3,-1);
            if(slot>=0)s.gear[slot]={wire::number(row,2),wire::number(row,4)};
        }
        return s;
    }
    static std::string item(const std::pair<std::int64_t,std::int64_t>& g){return std::to_string(g.first)+"+"+std::to_string(g.second);}
    [[nodiscard]] std::string gear_text()const{
        std::string out;
        for(const auto& [slot,g]:gear)out+=(out.empty()?"":",")+item(g);
        return out;
    }
    // "level:50>51,hp-max:100>125,gear3:3727+0>3727+2"; rỗng khi không có gì đổi.
    [[nodiscard]] std::string changes(const Shape& now)const{
        std::string out;
        const auto add=[&](const std::string& name,const std::string& a,const std::string& b){
            if(a!=b)out+=(out.empty()?"":",")+name+":"+a+">"+b;
        };
        add("level",std::to_string(level),std::to_string(now.level));
        add("hp-max",std::to_string(hp_max),std::to_string(now.hp_max));
        auto slots=gear;slots.insert(now.gear.begin(),now.gear.end());
        const auto worn=[](const Shape& s,std::int64_t slot){const auto it=s.gear.find(slot);return it==s.gear.end()?std::string("-"):item(it->second);};
        for(const auto& [slot,g]:slots)add("gear"+std::to_string(slot),worn(*this,slot),worn(now,slot));
        return out;
    }
};

// Server đang báo nhân vật cưỡi: thẻ 54, kiểu bool (như mount::riding; module này không include được mount).
inline bool riding(const ktmcore::state::Entity& who){const auto* on=wire::get<bool>(who.fields,54);return on&&*on;}

// Sức lúc không cưỡi (AGENTS.md mục "So máu lúc không cưỡi"): thú cưỡi cộng máu chỉ khi đang cưỡi, mà bot xuống ngựa để đánh.
class OnFoot {
    Shape last_,before_;          // hai số thấy gần nhất lúc không cưỡi
    std::uint64_t since_=0;
    bool mounted_=false;          // đang cưỡi, hoặc vừa xuống mà server chưa báo máu tối đa mới (166 tới sau 50046)
    static bool alike(const Shape& a,const Shape& b){return a.level==b.level&&a.gear==b.gear;}
public:
    // Gọi ở mỗi gói server.
    void observe(int command,const ktmcore::session::WorldEvent& ev,const ktmcore::session::World& world,std::uint64_t now){
        if(command==104)*this={};
        if(riding(world.character.role)){
            // Lên ngựa thì ngược lại: server cộng máu trước rồi mới báo cưỡi. Số vừa đổi ngay trước đó không đáng tin.
            if(!mounted_&&now-since_<1000)last_=before_;
            mounted_=true;return;
        }
        if(command!=166&&command!=104)return;
        if(mounted_&&!ev.close_revival)return;   // 166 của người khác
        mounted_=false;
        auto seen=Shape::of(world);
        if(alike(seen,last_)&&seen.hp_max==last_.hp_max)return;
        before_=std::exchange(last_,std::move(seen));since_=now;
    }
    // Cấp và đồ hiện tại; hp_max là máu tối đa lúc không cưỡi, 0 khi chưa biết với cấp và đồ này.
    [[nodiscard]] Shape shape(const ktmcore::session::World& world)const{
        auto s=Shape::of(world);
        if(mounted_||riding(world.character.role))s.hp_max=alike(s,last_)?last_.hp_max:0;
        return s;
    }
};

// Sức cho rematch. size: số người cùng đánh, dps và máu đều nhân lên.
inline Condition condition(const Shape& s,double dps,int size=1){
    Condition c;c.level=s.level;c.hp_max=s.hp_max*size;c.gear=s.gear;c.dps=dps*size;return c;
}
inline Shape shape(const Condition& c){return {c.level,c.hp_max,c.gear};}

// Một trận: từ đòn đầu của bot trúng hải tặc của nhiệm vụ.
struct Fight {
    int task=0,monster=0;
    std::int64_t actor=-1,hp_start=0,hp_left=0;
    std::uint64_t start=0;
    std::int64_t dealt=0,taken=0,taken_max=0,taken_other=0;
    std::uint64_t dead_at=0,gone_at=0;   // thấy hải tặc chết; không còn thấy hải tặc
};

struct Loss {
    int task=0,monster=0,min_level=0,max_level=0,size=1;
    Shape shape;
    double strength=0;
    std::int64_t team_hp=0;   // tổng máu tối đa của những người cùng đánh
    std::string line;   // số liệu đã ghi ở pirate=LOSE, để ghi lại khi hết hướng
};

// Đội đi săn đang gom hoặc đang đi, của riêng bot này. Bảng đội là của server (Squad::view).
struct Outing {
    bool gathering=false,formed=false,engaged=false,down=false,dead=false,missed=false,witnessed=false;
    int need=0,size=0,present=-1;
    unsigned spots=0;              // số chỗ chờ đã đi thử
    std::int64_t quest_db=0;       // nhiệm vụ cả đội nhận chung
    std::uint64_t until=0,formed_at=0,accept_by=0,next_accept=0,travel_since=0,rally_since=0,engaged_at=0,wipe_since=0,alone_since=0;
    std::map<std::int64_t,std::int64_t> hp_max;   // máu tối đa thấy gần nhất của từng người
};
// Số người cần. damage: để hạ xong trong pirate_fight_goal_ms. loss: để khác hẳn lần thua.
struct Need {
    int damage=1,loss=1;
    std::int64_t max_hp=0;
    double dps=0;
    [[nodiscard]] int size()const{return std::max(damage,loss);}
};
} // namespace ktmbot::gameplay::quest
