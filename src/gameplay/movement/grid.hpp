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
    Journey journey(Position from,Position to,int search_limit)const{
        Journey result{from,to,{}};
        if(!walkable(from)||!walkable(to)||search_limit<=0)return result;
        if(clear(from,to)){result.path=std::vector<Position>{from,to};return result;}
        Route route(cells_,side_);
        route.configure_scene();route.limit=search_limit;route.diagonal=false;
        const auto nodes=route.find(cell(from),cell(to));
        if(nodes.size()<2)return result;
        const auto center=[](Point p){
            return Position{float(p.x*cell_size+cell_size/2),float(p.y*cell_size+cell_size/2)};
        };
        // Route::find proves center-to-center segments, while the real endpoints
        // can be anywhere inside their cells. When that offset makes the first or
        // last segment clip an obstacle, travel through the endpoint's own center.
        std::vector<Position> points{from};
        const auto first=nodes.size()>2?center(nodes[1]):to;
        if(!clear(from,first))points.push_back(center(nodes.front()));
        for(std::size_t i=1;i+1<nodes.size();++i)points.push_back(center(nodes[i]));
        if(!clear(points.back(),to))points.push_back(center(nodes.back()));
        points.push_back(to);
        for(std::size_t i=1;i<points.size();++i)if(!clear(points[i-1],points[i]))return result;
        result.path=std::move(points);return result;
    }
};
inline Terrain terrain(std::shared_ptr<const Grid> grid,int search_limit){
    if(!grid||search_limit<=0)throw std::invalid_argument("invalid route adapter");
    Terrain t;
    t.navigation.walkable=[grid](auto p){return grid->walkable(p);};
    t.navigation.journey=[grid,search_limit](auto from,auto to,auto){return grid->journey(from,to,search_limit);};
    t.segment_clear=[grid](auto a,auto b){return grid->clear(a,b);};
    return t;
}
}
