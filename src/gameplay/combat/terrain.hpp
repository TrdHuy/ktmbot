#pragma once
// Lưới va chạm của một map dựng từ contracts::MapInfo, chỉ phần combat cần (đi được, tầm nhìn thẳng).
// Cùng luật với movement::Grid (Obs.txt, ô 20, theo cột); combat giữ bản riêng để không include module anh em.
#include "../../../libs/gametypes/src/contract/game_data.hpp"
#include <ktmcore/gameplay/route.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <vector>

namespace ktmbot::gameplay::combat {
class Terrain {
    using Position=ktmcore::gameplay::Position;
    using Point=ktmcore::gameplay::Point;
    int width_=0,height_=0,side_=0;
    std::vector<std::uint8_t> cells_;
    static constexpr int cell_size=20;
    static int padded(int extent){return int(std::bit_ceil(unsigned((extent-1)/cell_size+1)));}
    static Point cell(Position p){return {int(p.x/cell_size),int(p.y/cell_size)};}
    bool inside(Position p)const{
        return std::isfinite(p.x)&&std::isfinite(p.y)&&p.x>=0&&p.y>=0&&p.x<width_&&p.y<height_;
    }
public:
    static bool usable(const contracts::MapInfo& m){
        return m.cell==20&&m.width>0&&m.height>0&&m.width<=81920&&m.height<=81920&&
            m.cols==padded(m.width)&&m.rows==padded(m.height)&&m.walkable.size()==std::size_t(m.cols)*std::size_t(m.rows);
    }
    explicit Terrain(const contracts::MapInfo& m):width_(m.width),height_(m.height),
        side_(std::max(padded(m.width),padded(m.height))),cells_(std::size_t(side_)*side_,0){
        const int cols=m.cols,rows=m.rows;
        for(int x=0;x<std::min(cols-1,(width_-1)/cell_size+1);++x)
          for(int y=0;y<std::min(rows-1,(height_-1)/cell_size+1);++y)
            if(m.walkable[std::size_t(x)*rows+y]==1)cells_[std::size_t(x)*side_+y]=1;
    }
    bool walkable(Position p)const{
        if(!inside(p))return false;
        auto a=cell(p);return cells_[std::size_t(a.x)*side_+a.y]==1;
    }
    bool clear(Position from,Position to)const{
        if(!walkable(from)||!walkable(to))return false;
        ktmcore::gameplay::Route route(cells_,side_);
        if(route.barrier(cell(from),cell(to)))return false;
        const auto distance=(to-from).length();
        const auto steps=std::max(1,int(std::ceil(distance/2.0f)));
        for(int i=1;i<steps;++i)if(!walkable(from+(to-from)*(float(i)/steps)))return false;
        return true;
    }
    // Đánh được từ from vào to. Như clear, thêm trường hợp quái đứng trong ô bị chặn (#249): server cho quái dừng ở ô đó
    // (StepMove chỉ kiểm ô đích của chặng), còn client lẫn server chỉ xét khoảng cách khi ra đòn
    // (SkillManager_UseSkill.cs:558-600). Đường thẳng được đi vào chính khối cản chứa quái, không được xuyên qua khối khác.
    bool strikes(Position from,Position to)const{
        if(!walkable(from)||walkable(to))return clear(from,to);
        const auto distance=(to-from).length();
        const auto steps=std::max(1,int(std::ceil(distance/2.0f)));
        bool entered=false;
        for(int i=1;i<steps;++i){
            const bool open=walkable(from+(to-from)*(float(i)/steps));
            if(open&&entered)return false;
            if(!open)entered=true;
        }
        return true;
    }
};
} // namespace ktmbot::gameplay::combat
