#pragma once
// Phần đo và nhớ trận đánh của Hải Tặc, không gửi gói: sức mạnh đo được, số liệu một trận, các lần thua. Luật ở AGENTS.md mục
// "Hải Tặc", phần "Khi thua". Không phải contract.
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include "observed.hpp"
#include <algorithm>
#include <climits>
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
// Sát thương mỗi giây của bot lên quái thường (không gồm hải tặc), trên tối đa 5 phút giao tranh gần nhất. Hai đòn cách nhau quá 10 giây thì khoảng
// giữa không phải giao tranh. n đòn chỉ có n - 1 khoảng, nên thời gian tính thêm một khoảng trung bình cho mỗi đòn đầu.
class Power {
    struct Blow {std::uint64_t gap=0;std::int64_t damage=0;};
    std::deque<Blow> blows_;
    std::uint64_t last_=0,gaps_ms_=0,gaps_=0;
    std::int64_t damage_=0;
    static constexpr std::uint64_t window_ms=300000,pause_ms=10000,enough_ms=60000;
public:
    void hit(std::uint64_t now,std::int64_t damage){
        if(damage<=0)return;
        damage_+=damage;
        if(!blows_.empty()&&now==last_){blows_.back().damage+=damage;return;}   // nhiều đòn trong một gói
        const auto gap=!blows_.empty()&&now>last_&&now-last_<=pause_ms?now-last_:0;
        last_=now;blows_.push_back({gap,damage});
        if(gap){gaps_ms_+=gap;++gaps_;}
        while(gaps_ms_>window_ms){
            const auto& old=blows_.front();
            damage_-=old.damage;gaps_ms_-=old.gap;if(old.gap)--gaps_;
            blows_.pop_front();
        }
    }
    // Thời gian giao tranh đã đo; 0 khi chưa đủ hai đòn liền nhau.
    [[nodiscard]] std::uint64_t measured_ms()const{return gaps_?gaps_ms_*blows_.size()/gaps_:0;}
    // Số thường ngày; 0 khi chưa đủ 60 giây giao tranh để kết luận.
    [[nodiscard]] double usual()const{const auto ms=measured_ms();return ms>=enough_ms?double(damage_)*1000/double(ms):0;}
};

// Những thứ làm bot mạnh lên, để biết lần đánh lại khác lần thua ở đâu. Cấp và đồ là của bot; máu tối đa server gửi (RoleData 17) thì
// gộp cả phần cộng tạm của ngựa đang cưỡi (KItem.AttachRiderEffect) và buff, nên luôn đi kèm effects lúc đo.
struct Shape {
    static constexpr std::int64_t horse_slot=10;   // emEQUIPPOS_HORSE: chỉ cộng lúc cưỡi
    using Effects=std::set<std::pair<std::int64_t,std::int64_t>>;
    std::int64_t level=0,hp_max=0;
    Effects effects;   // tình trạng tạm thời: (mã, cấp) từng buff; đang cưỡi ngựa là {0,0}
    std::map<std::int64_t,std::pair<std::int64_t,std::int64_t>> gear;   // ô mặc -> (mã món, cấp cường hóa)
    static Shape of(const ktmcore::session::World& world){
        Shape s;s.level=world.character.role.number(5);s.hp_max=world.character.role.number(17);
        // GoodsData: 2 GoodsID, 3 Using (ô mặc, -1 là trong túi), 4 Forge_level.
        for(const auto& row:world.goods.storage.rows(0)){
            const auto slot=wire::number(row,3,-1);
            if(slot>=0)s.gear[slot]={wire::number(row,2),wire::number(row,4)};
        }
        const auto& fields=world.character.role.fields;
        if(const auto* on=wire::get<bool>(fields,54);on&&*on)s.effects.insert({0,0});
        if(const auto* buffs=wire::get<wire::List>(fields,36))for(const auto& v:*buffs)   // BufferData: 1 mã, 4 cấp
            if(const auto* row=std::get_if<wire::Object>(&v.data))s.effects.insert({wire::number(*row,1),wire::number(*row,4)});
        return s;
    }
    static std::string item(const std::pair<std::int64_t,std::int64_t>& g){return std::to_string(g.first)+"+"+std::to_string(g.second);}
    [[nodiscard]] std::string gear_text()const{
        std::string out;
        for(const auto& [slot,g]:gear)out+=(out.empty()?"":",")+item(g);
        return out;
    }
    // "level:50>51,hp-max:100>125,gear3:3727+0>3727+2"; rỗng khi không có gì đổi. hp là máu tối đa đo lại trong đúng tình trạng tạm
    // thời của this; tăng mới là mạnh lên.
    [[nodiscard]] std::string changes(const Shape& now,std::int64_t hp)const{
        std::string out;
        const auto add=[&](const std::string& name,const std::string& a,const std::string& b){
            if(a!=b)out+=(out.empty()?"":",")+name+":"+a+">"+b;
        };
        add("level",std::to_string(level),std::to_string(now.level));
        if(hp>hp_max)add("hp-max",std::to_string(hp_max),std::to_string(hp));
        auto slots=gear;slots.insert(now.gear.begin(),now.gear.end());slots.erase(horse_slot);
        const auto worn=[](const Shape& s,std::int64_t slot){const auto it=s.gear.find(slot);return it==s.gear.end()?std::string("-"):item(it->second);};
        for(const auto& [slot,g]:slots)add("gear"+std::to_string(slot),worn(*this,slot),worn(now,slot));
        return out;
    }
};

// Một trận: từ đòn trúng đầu tiên giữa bot và hải tặc của nhiệm vụ, bên nào đánh trước cũng tính.
struct Fight {
    int task=0,monster=0;
    std::int64_t actor=-1,hp_start=0,hp_left=0;
    std::uint64_t start=0,last=0;   // đòn trúng đầu tiên, gần nhất giữa hai bên
    double usual=0;                 // dps thường ngày ngay trước trận; 0: chưa đo được
    std::int64_t dealt=0,taken=0,taken_max=0,taken_other=0;
    std::uint64_t dead_at=0,gone_at=0;   // thấy hải tặc chết; không còn thấy hải tặc
    std::int64_t hp_max=0;Shape::Effects effects;   // máu tối đa và tình trạng tạm thời của bot ở đòn gần nhất lúc còn sống
};

struct Loss {
    int task=0,monster=0,min_level=0,max_level=0,size=1;
    Shape shape;
    double strength=0;
    TooStrong fight;   // rate: dps của trận; usual: dps thường ngày lúc đó; 0: chưa có (AGENTS.md "Tính sức theo trận đã thua")
    // Chưa đủ số đo thì số thường ngày đầu tiên có được thay cho phần còn thiếu.
    void settle(double usual){
        if(fight.usual>0||usual<=0)return;
        fight.usual=usual;if(fight.rate<=0)fight.rate=usual;
        rate_strength();
    }
    void rate_strength(){strength=fight.rate*size*double(team_hp);}
    std::int64_t team_hp=0;   // tổng máu tối đa của những người cùng đánh
    std::string line;   // số liệu đã ghi ở pirate=LOSE, để ghi lại khi hết hướng
    // Máu tối đa đo lại sau khi thua. hp_same: đúng tình trạng tạm thời lúc thua, hơn lúc thua là bot có thêm máu thật. hp_plain: không có
    // trợ lực nào mà lúc thua không có, để tính strength; mất một buff trừ máu thì số này tăng nên không dùng để kết luận "đã đổi".
    std::int64_t hp_same=0,hp_plain=0;
    void measure(const Shape& now){
        if(now.hp_max<=0)return;
        if(now.effects==shape.effects)hp_same=now.hp_max;
        if(std::includes(shape.effects.begin(),shape.effects.end(),now.effects.begin(),now.effects.end()))hp_plain=now.hp_max;
    }
    [[nodiscard]] std::string changes(const Shape& now)const{return shape.changes(now,hp_same);}
};

// Đội đi săn đang gom hoặc đang đi, của riêng bot này. Bảng đội là của server (Squad::view).
struct Outing {
    bool gathering=false,formed=false,engaged=false,down=false,dead=false,missed=false,witnessed=false;
    bool declined=false,led=false,handed=false,errand=false;   // đã không nhận dẫn; nhịp trước đang là đội trưởng; đã xin nhường; đang đi mua giữa chuyến
    std::int64_t leader=0;std::uint64_t leader_at=0,hand_since=0;   // đội trưởng đang thấy, từ lúc nào; bắt đầu nhường
    int need=0,size=0,present=-1;
    int members=0;                 // số người trong đội ở nhịp gần nhất; size là số người lúc vào trận
    unsigned spots=0;              // số chỗ chờ đã đi thử
    std::int64_t quest_db=0;       // nhiệm vụ cả đội nhận chung
    std::uint64_t until=0,formed_at=0,shrunk_at=0,accept_by=0,next_accept=0,travel_since=0,rally_since=0,engaged_at=0,wipe_since=0,alone_since=0;
    // shrunk_at: lúc gần nhất thấy có người rời đội
    std::map<std::int64_t,std::int64_t> hp_max;   // máu tối đa thấy gần nhất của từng người
};
// Số người cần. damage: để hạ xong trong pirate_fight_goal_ms. loss: để khác hẳn lần thua.
struct Need {
    int damage=1,loss=1;
    std::int64_t max_hp=0;
    double dps=0;
    int cap=INT_MAX;   // chưa thua với đủ 6 người thì không đòi hơn 6
    [[nodiscard]] int size()const{return std::min(cap,std::max(damage,loss));}
};
} // namespace ktmbot::gameplay::quest
