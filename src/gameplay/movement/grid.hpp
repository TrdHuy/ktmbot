#pragma once
#include "planner.hpp"
#include <ktmcore/gameplay/route.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace ktmbot::gameplay::movement {
// Source format: GameServer Program.InitGameMapsAndMonsters -> Obs.xml MapWidth/Height,
// GameMap.LoadObstruction: 20-unit cells, individually power-of-two padded dimensions,
// x-major byte[,] (Utils.FromBytes). NodeGrid.isWalkable requires value == 1.
// Host verifies actual resource provenance before constructing this immutable adapter.
class Grid {
    using Position=ktmcore::gameplay::Position;
    using Point=ktmcore::gameplay::Point;
    using Route=ktmcore::gameplay::Route;
    using Journey=ktmcore::gameplay::Journey;
    int width_,height_,side_;
    std::vector<std::uint8_t> cells_;
    static constexpr int cell_size=20;
    static int padded(int extent){
        if(extent<=0||extent>81920)throw std::invalid_argument("map extent outside supported grid budget");
        return int(std::bit_ceil(unsigned((extent-1)/cell_size+1)));
    }
    static Point cell(Position p){return {int(p.x/cell_size),int(p.y/cell_size)};}
    static Position center(Point p){return Position{float(p.x*cell_size+cell_size/2),float(p.y*cell_size+cell_size/2)};}
    bool inside(Position p)const{
        return std::isfinite(p.x)&&std::isfinite(p.y)&&p.x>=0&&p.y>=0&&p.x<width_&&p.y<height_;
    }
public:
    Grid(int width,int height,std::vector<std::uint8_t> bytes)
      :width_(width),height_(height),side_(std::max(padded(width),padded(height))),
       cells_(std::size_t(side_)*side_,0){
        const int cols=padded(width),rows=padded(height);
        if(bytes.size()!=std::size_t(cols)*rows)throw std::invalid_argument("wrong Obs.txt padded size");
        // The server also excludes the final padded row/column via GetUpperBound.
        for(int x=0;x<std::min(cols-1,(width-1)/cell_size+1);++x)
          for(int y=0;y<std::min(rows-1,(height-1)/cell_size+1);++y)
            if(bytes[std::size_t(x)*rows+y]==1)cells_[std::size_t(x)*side_+y]=1;
    }
    static std::shared_ptr<const Grid> load(int width,int height,const std::filesystem::path& path){
        const auto expected=std::size_t(padded(width))*padded(height);
        if(std::filesystem::file_size(path)!=expected)throw std::runtime_error("unexpected collision file size");
        std::ifstream file(path,std::ios::binary);
        std::vector<std::uint8_t> bytes(expected);
        if(!file.read(reinterpret_cast<char*>(bytes.data()),static_cast<std::streamsize>(expected)))
            throw std::runtime_error("collision file read failed");
        return std::make_shared<const Grid>(width,height,std::move(bytes));
    }
    // Vùng quái tự đánh (KiemTheMobile#308).
    struct Zone { Position at;float radius=0; };
    // Lưới này với các vùng bị coi như vật cản.
    Grid without(const std::vector<Zone>& zones)const{
        Grid g=*this;
        for(const auto& z:zones){
            const auto low=cell({std::max(0.f,z.at.x-z.radius),std::max(0.f,z.at.y-z.radius)}),high=cell(z.at+Position{z.radius,z.radius});
            for(int x=low.x;x<=std::min(high.x,side_-1);++x)for(int y=low.y;y<=std::min(high.y,side_-1);++y)
                if((center({x,y})-z.at).length()<z.radius)g.cells_[std::size_t(x)*side_+y]=0;
        }
        return g;
    }
    static bool enters(const std::vector<Position>& path,const Zone& z){
        for(std::size_t i=1;i<path.size();++i){
            const auto a=path[i-1],d=path[i]-a,to=z.at-a;const float square=d.x*d.x+d.y*d.y;
            const float t=square>0?std::clamp((to.x*d.x+to.y*d.y)/square,0.f,1.f):0;
            if((a+d*t-z.at).length()<z.radius)return true;
        }
        return false;
    }
    bool walkable(Position p)const{
        if(!inside(p))return false;
        auto a=cell(p);return cells_[std::size_t(a.x)*side_+a.y]==1;
    }
    bool clear(Position from,Position to)const{
        if(!walkable(from)||!walkable(to))return false;
        Route route(cells_,side_);
        if(route.barrier(cell(from),cell(to)))return false;
        // Actual endpoint coordinates need not be cell centers. Conservatively
        // sample the real segment; do not trust an extrapolated origin or endpoint.
        const auto distance=(to-from).length();
        const auto steps=std::max(1,int(std::ceil(distance/2.0f)));
        for(int i=1;i<steps;++i)if(!walkable(from+(to-from)*(float(i)/steps)))return false;
        return true;
    }
    // Đường trên lưới mịn với ngân sách search_limit nút; nullopt khi không tìm được trong ngân sách.
    std::optional<std::vector<Position>> fine(Position from,Position to,int search_limit)const{
        if(clear(from,to))return std::vector<Position>{from,to};
        Route route(cells_,side_);
        // Không mở lại ô đã đóng: mỗi ô duyệt nhiều nhất một lần, nên search_limit là số ô của vùng tìm. Ước lượng
        // của configure_scene gấp đôi khoảng cách (estimate = 2) nên khi được mở lại, A* duyệt lại cùng ô nhiều lần:
        // ca nghiệm thu chung map 55 cần hơn 1000000 lượt dù vùng đi được chỉ 75402 ô, bot đứng yên ở điểm vào map.
        route.configure_scene();route.limit=search_limit;route.diagonal=false;route.reopen=false;
        std::vector<Point> cells;   // mọi ô của đường trước khi rút gọn, từ đích về gốc
        route.debug_path=true;route.visit=[&](const ktmcore::gameplay::RouteVisit& v){if(v.kind==32)cells.push_back(v.cell);};
        const auto nodes=route.find(cell(from),cell(to));
        if(nodes.size()<2)return std::nullopt;
        std::reverse(cells.begin(),cells.end());
        // Route::find proves center-to-center segments, while the real endpoints
        // can be anywhere inside their cells. When that offset makes the first or
        // last segment clip an obstacle, travel through the endpoint's own center.
        std::vector<Position> points{from};
        const auto first=nodes.size()>2?center(nodes[1]):to;
        if(!clear(from,first))points.push_back(center(nodes.front()));
        for(std::size_t i=1;i+1<nodes.size();++i)points.push_back(center(nodes[i]));
        if(!clear(points.back(),to))points.push_back(center(nodes.back()));
        points.push_back(to);
        // Đoạn rút gọn sượt góc vật cản: simplify kiểm barrier theo chiều từ đích về, clear kiểm theo chiều đi và lấy mẫu dày hơn, nên hai
        // bên có thể lệch nhau. Đoạn đó đi lại theo đúng các ô của đường, chỉ bỏ ô khi clear cho đi thẳng. Trước đây cả đường bị bỏ: từ mọi
        // chỗ phía đông map 28 không có đường tới cổng sang map 6.
        std::vector<Position> path{points.front()};
        for(std::size_t i=1;i<points.size();++i){
            if(!clear(points[i-1],points[i])){
                const auto a=std::find(cells.begin(),cells.end(),cell(points[i-1])),b=std::find(a,cells.end(),cell(points[i]));
                if(b==cells.end())return std::nullopt;
                for(auto it=a;it!=b;++it)
                    if(it!=a&&!clear(path.back(),it+1==b?points[i]:center(*(it+1))))path.push_back(center(*it));
                if(!clear(path.back(),points[i]))return std::nullopt;
            }
            path.push_back(points[i]);
        }
        return path;
    }
    // Đường dài vượt ngân sách search_limit trên lưới mịn (ca chạy thật map 38: 100000 nút không đủ từ giữa bãi về
    // cổng): tìm trước trên lưới thô coarse x coarse ô (ô thô đi được khi ô mịn ở tâm đi được), rồi nối các đoạn
    // mịn giữa các điểm ngoặt của đường thô, mỗi đoạn vẫn trong ngân sách search_limit. Đoạn nào hỏng thì không có
    // đường, như trước. Mọi đoạn vẫn qua clear() nên không đi xuyên vật cản. Thử lưới thô chặt (mọi ô mịn đi được)
    // trước, rồi lưới thô theo ô tâm (qua được hành lang hẹp hơn một ô thô).
    static constexpr int coarse=8;
    // whole: ô thô đi được khi mọi ô mịn trong ô đó đi được (không bỏ sót tường mỏng); không thì chỉ xét ô mịn ở tâm.
    std::optional<std::vector<Position>> layered(Position from,Position to,int search_limit,bool whole)const{
        const int side=side_/coarse;
        if(side<2)return std::nullopt;
        const auto hub=[](Point c){return Point{c.x*coarse+coarse/2,c.y*coarse+coarse/2};};
        std::vector<std::uint8_t> cells(std::size_t(side)*side,0);
        for(int x=0;x<side;++x)for(int y=0;y<side;++y){
            const auto f=hub({x,y});
            bool open=cells_[std::size_t(f.x)*side_+f.y]==1;
            if(whole)for(int dx=0;dx<coarse&&open;++dx)for(int dy=0;dy<coarse&&open;++dy)
                open=cells_[std::size_t(x*coarse+dx)*side_+y*coarse+dy]==1;
            cells[std::size_t(x)*side+y]=open;
        }
        const auto a=cell(from),b=cell(to);
        const Point ca{a.x/coarse,a.y/coarse},cb{b.x/coarse,b.y/coarse};
        // Ô thô chứa điểm đầu/cuối luôn coi là đi được: đoạn mịn đầu và cuối đi từ chính điểm đó.
        cells[std::size_t(ca.x)*side+ca.y]=1;cells[std::size_t(cb.x)*side+cb.y]=1;
        Route route(cells,side);
        route.configure_scene();route.limit=search_limit;route.diagonal=false;route.reopen=false;
        const auto nodes=route.find(ca,cb);
        if(nodes.size()<2)return std::nullopt;
        std::vector<Position> stops;
        for(std::size_t i=1;i+1<nodes.size();++i)stops.push_back(center(hub(nodes[i])));
        stops.push_back(to);
        std::vector<Position> points{from};
        auto here=from;
        for(std::size_t i=0;i<stops.size();++i){
            if(i+1<stops.size()&&clear(here,stops[i+1]))continue;   // đi thẳng được tới điểm sau: bỏ điểm này
            const auto leg=fine(here,stops[i],search_limit);
            if(!leg)return std::nullopt;
            points.insert(points.end(),leg->begin()+1,leg->end());
            here=stops[i];
        }
        return points;
    }
    Journey journey(Position from,Position to,int search_limit)const{
        Journey result{from,to,{}};
        if(!walkable(from)||!walkable(to)||search_limit<=0)return result;
        auto path=fine(from,to,search_limit);
        if(!path)path=layered(from,to,search_limit,true);
        if(!path)path=layered(from,to,search_limit,false);
        if(path)result.path=std::move(*path);
        return result;
    }
};
// Đường tránh các vùng quái tự đánh, khi đường thường đi qua chúng và đường vòng không quá detour_most lần. Vùng chứa chỗ đứng hoặc đích thì
// không tránh: đã ở trong đó, hoặc phải tới đó.
inline constexpr double detour_most=2;
inline ktmcore::gameplay::Journey safer_journey(const Grid& grid,std::vector<Grid::Zone> zones,ktmcore::gameplay::Position from,
                                               ktmcore::gameplay::Position to,int search_limit,std::size_t max_waypoints){
    auto plain=grid.journey(from,to,search_limit);
    if(!plain.path)return plain;
    std::erase_if(zones,[&](const auto& z){return (from-z.at).length()<=z.radius||(to-z.at).length()<=z.radius;});
    if(std::none_of(zones.begin(),zones.end(),[&](const auto& z){return Grid::enters(*plain.path,z);}))return plain;
    const auto length=[](const auto& path){double sum=0;for(std::size_t i=1;i<path.size();++i)sum+=(path[i]-path[i-1]).length();return sum;};
    auto around=grid.without(zones).journey(from,to,search_limit);
    return around.path&&around.path->size()<=max_waypoints&&length(*around.path)<=detour_most*length(*plain.path)?around:plain;
}
inline Terrain terrain(std::shared_ptr<const Grid> grid,int search_limit){
    if(!grid||search_limit<=0)throw std::invalid_argument("invalid route adapter");
    Terrain t;
    t.navigation.walkable=[grid](auto p){return grid->walkable(p);};
    t.navigation.journey=[grid,search_limit](auto from,auto to,auto){return grid->journey(from,to,search_limit);};
    t.segment_clear=[grid](auto a,auto b){return grid->clear(a,b);};
    return t;
}
}
