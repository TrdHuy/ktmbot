#pragma once
// Bãi quái trống (KiemTheMobile#297): nhớ chỗ nào đã nhìn mà không thấy quái, chọn chỗ đi xem kế tiếp như người chơi: ghé
// từng điểm sinh, rồi tìm rộng dần quanh bãi, thỉnh thoảng quay lại nhìn các điểm sinh. Chỉ giữ trạng thái và tính toán:
// không đi, không log. Điểm sinh và ô đi được lấy từ GameData.
#include "terrain.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::combat {
class FieldSearch {
    using Position=ktmcore::gameplay::Position;
public:
    struct Look { std::size_t id=0;Position at;bool spawn=false;float away=0; };   // away: cách điểm sinh gần nhất
private:
    // Server gửi quái trong 40 ô 20 đơn vị mỗi phía quanh ô của nhân vật (KTGlobal.cs:106-111 RadarHalfWidth/Height,
    // Global.cs:5713-5719); phía dương thiếu một ô vì khoảng nửa mở. Luật của server, không phải ngưỡng hành vi của bot.
    static constexpr int cell=20;
    static constexpr float view=40*cell,sure=view-cell;
    // Server xét lại tầm nhìn mỗi 200 ms theo vị trí của nó, chậm hơn vị trí bot tin tới 200 ms (ClientManager.DoSpriteMapGridMove,
    // KTPlayerStoryBoardEx_Timer.cs:26): ở trong tầm nhìn liền 1 giây mà không có gói quái thì chắc chắn không có quái.
    static constexpr std::uint64_t settle_ms=1000,gap_ms=5000;
    static constexpr int patch=10;   // cạnh một ô tìm: 10 ô lưới = 1/4 tầm nhìn
    struct Spot {
        Position at;bool spawn=false;float reach=0,away=0;
        std::uint64_t since=0,seen=0,watched=0;   // vào tầm nhìn từ; nhìn rõ lần cuối; tổng thời gian trong tầm nhìn
        unsigned tries=0;bool done=false;         // done: đã xem (hoặc không tới được) trong lượt này
        int ring()const{return int(away/view);}
    };
    int map_=0;
    std::vector<Spot> spots_;              // các điểm sinh trước, rồi các ô tìm (chỉ có khi đang tìm rộng)
    std::vector<std::size_t> glance_;      // điểm sinh cần nhìn lại
    std::vector<Position> stands_;         // chỗ đã đứng chờ trong lượt này
    std::uint64_t started_=0,last_=0;
    std::uint64_t tour_from_=0,tour_to_=0;   // lần quay lại nhìn các điểm sinh gần nhất: bắt đầu, xong
    bool wide_=false,looked_=false;
    static float length(Position a,Position b){return (a-b).length();}
    static bool covers(const Spot& s,Position from){return std::abs(from.x-s.at.x)<=s.reach&&std::abs(from.y-s.at.y)<=s.reach;}
    void see(Spot& s,Position here,std::uint64_t now,std::uint64_t elapsed){
        if(!covers(s,here)){s.since=0;return;}
        if(s.since)s.watched+=elapsed;else s.since=now;
        if(now-s.since>=settle_ms){s.seen=now;if(!s.spawn)s.done=true;}
    }
    // Các ô tìm: mỗi mảng patch x patch ô lưới tới được từ from góp một điểm, là ô tới được gần giữa mảng nhất.
    void spread(const contracts::MapInfo& info,const Terrain& grid,Position from){
        const int cols=(info.width-1)/cell+1,rows=(info.height-1)/cell+1;
        const auto center=[](int x,int y){return Position{float(x*cell+cell/2),float(y*cell+cell/2)};};
        std::vector<std::uint8_t> reached(std::size_t(cols)*std::size_t(rows),0);
        std::vector<std::pair<int,int>> open;
        const auto enter=[&](int x,int y){
            if(x<0||y<0||x>=cols||y>=rows||!grid.walkable(center(x,y)))return;
            if(auto& r=reached[std::size_t(x)*std::size_t(rows)+std::size_t(y)];!r){r=1;open.emplace_back(x,y);}
        };
        enter(int(from.x)/cell,int(from.y)/cell);
        for(std::size_t i=0;i<open.size();++i){
            const auto [x,y]=open[i];enter(x-1,y);enter(x+1,y);enter(x,y-1);enter(x,y+1);
        }
        const auto spawns=spots_.size();
        for(int px=0;px<cols;px+=patch)for(int py=0;py<rows;py+=patch){
            std::optional<Position> best;const auto middle=center(px+patch/2,py+patch/2);
            for(int x=px;x<std::min(px+patch,cols);++x)for(int y=py;y<std::min(py+patch,rows);++y)
                if(reached[std::size_t(x)*std::size_t(rows)+std::size_t(y)]&&(!best||length(center(x,y),middle)<length(*best,middle)))best=center(x,y);
            if(!best)continue;
            Spot s;s.at=*best;s.reach=sure-patch*cell;   // cả mảng nằm trong tầm nhìn, điểm ở góc nào của mảng cũng vậy
            s.away=std::numeric_limits<float>::max();
            for(std::size_t i=0;i<spawns;++i)s.away=std::min(s.away,length(spots_[i].at,s.at));
            spots_.push_back(s);
        }
    }
    std::optional<Look> nearest(const std::vector<std::size_t>& ids,Position here)const{
        std::optional<Look> best;
        for(auto i:ids)if(!best||length(spots_[i].at,here)<length(best->at,here))best=Look{i,spots_[i].at,spots_[i].spawn,spots_[i].away};
        return best;
    }
public:
    void reset(){*this={};}
    [[nodiscard]] bool active()const{return started_!=0;}
    [[nodiscard]] bool wide()const{return wide_;}   // đã xem hết các điểm sinh, đang tìm rộng
    [[nodiscard]] std::uint64_t seconds(std::uint64_t now)const{return started_&&now>started_?(now-started_)/1000:0;}
    // Bãi vừa trống ở map này; đang tìm rồi thì giữ nguyên.
    void begin(int map,const std::vector<Position>& spawns,const std::vector<contracts::SpawnArea>& areas,std::uint64_t now){
        if(started_&&map_==map)return;
        reset();map_=map;started_=last_=now;
        for(const auto& p:spawns){
            int radius=0;
            for(const auto& a:areas)if(float(a.at.x)==p.x&&float(a.at.y)==p.y)radius=std::max(radius,a.radius);
            Spot s;s.at=p;s.spawn=true;s.seen=now;
            s.reach=std::max(sure-float(radius),sure/2);   // thấy cả vùng quái hiện ra, không chỉ tâm
            spots_.push_back(s);
        }
    }
    // Bot đang đứng ở here và không thấy quái nhiệm vụ nào.
    void look(int map,Position here,std::uint64_t now){
        if(!started_||map!=map_||now<=last_)return;
        const auto elapsed=now-last_;last_=now;
        for(auto& s:spots_){if(elapsed>gap_ms)s.since=0;see(s,here,now,elapsed);}   // lâu không xét: không biết bot đã ở đâu
    }
    // Đã đứng chờ xong ở đây.
    void waited(Position here,float tolerance){
        bool stood=false;
        for(auto& s:spots_)if(s.spawn&&length(s.at,here)<=tolerance)s.done=stood=true;
        if(stood)stands_.push_back(here);
    }
    [[nodiscard]] bool fresh(std::size_t id)const{return id<spots_.size()&&spots_[id].since&&spots_[id].seen==last_;}   // đang nhìn rõ
    // Điểm sinh chưa ghé, gần trước. Điểm đã nằm trong tầm nhìn đủ hai lần thời gian chờ thì không cần tới tận nơi.
    [[nodiscard]] std::vector<Look> unvisited(Position here,float tolerance,std::uint64_t wait)const{
        std::vector<Look> out;
        for(std::size_t i=0;!wide_&&i<spots_.size();++i){
            const auto& s=spots_[i];
            if(!s.done&&s.watched<2*wait&&length(s.at,here)>tolerance)out.push_back({i,s.at,true,0});
        }
        std::stable_sort(out.begin(),out.end(),[&](const auto& a,const auto& b){return length(a.at,here)<length(b.at,here);});
        return out;
    }
    // Chỗ kế tiếp khi đã ghé hết điểm sinh. avoid: chỗ để sau cùng trong cùng một vòng. nullopt: đã xem hết map, bắt đầu lượt mới.
    template<class Avoid> std::optional<Look> next(const contracts::MapInfo& info,const Terrain& grid,Position here,
                                                   std::uint64_t now,std::uint64_t wait,Avoid&& avoid){
        if(!wide_){
            wide_=true;
            const auto root=grid.walkable(here)||spots_.empty()?here:spots_.front().at;
            spread(info,grid,root);
            for(auto& s:spots_)if(!s.spawn){
                see(s,here,now,0);
                s.done=std::any_of(stands_.begin(),stands_.end(),[&](auto p){return covers(s,p);});
            }
        }
        const Spot* best=nullptr;std::size_t id=0;
        const auto before=[&](const Spot& a,const Spot& b){
            if(a.ring()!=b.ring())return a.ring()<b.ring();
            if(const bool x=avoid(a.at),y=avoid(b.at);x!=y)return y;
            return length(a.at,here)<length(b.at,here);
        };
        for(std::size_t i=0;i<spots_.size();++i)if(const auto& s=spots_[i];!s.spawn&&!s.done&&(!best||before(s,*best))){best=&s;id=i;}
        if(!best){   // xem hết map tới được: lượt mới, ghé lại từng điểm sinh
            std::erase_if(spots_,[](const Spot& s){return !s.spawn;});
            for(auto& s:spots_){s.done=false;s.tries=0;s.watched=0;}
            glance_.clear();stands_.clear();wide_=looked_=false;tour_from_=tour_to_=0;
            return {};
        }
        // Quái có thể vừa hồi: điểm sinh lâu không nhìn thì quay lại nhìn, tìm càng xa thì càng thưa. Giữa hai lần quay lại
        // xem thêm ít nhất một chỗ mới và ít nhất bằng thời gian lần trước đã tốn, để bãi rải rác nhiều điểm sinh vẫn tìm tiếp được.
        if(glance_.empty()&&looked_&&now-tour_to_>=tour_to_-tour_from_){
            for(std::size_t i=0;i<spots_.size();++i)
                if(spots_[i].spawn&&now-spots_[i].seen>=wait*std::uint64_t(best->ring()+1)){glance_.push_back(i);spots_[i].done=false;}
            if(!glance_.empty()){looked_=false;tour_from_=now;}
        }
        if(!glance_.empty()){
            std::erase_if(glance_,[&](std::size_t i){return spots_[i].done||fresh(i);});
            if(auto look=nearest(glance_,here))return look;
            tour_to_=now;
        }
        return Look{id,best->at,false,best->away};
    }
    // Đã đi (hoặc không đi được) tới chỗ này. Điểm sinh đi hai lần không tới nơi thì thôi trong lượt này.
    void went(const Look& look,bool ok){
        if(look.id>=spots_.size())return;
        auto& s=spots_[look.id];
        if(!ok||!s.spawn||wide_||++s.tries>=2)s.done=true;
        if(ok&&!s.spawn)looked_=true;
    }
};
} // namespace ktmbot::gameplay::combat
