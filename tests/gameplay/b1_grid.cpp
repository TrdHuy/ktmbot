#include "../../src/gameplay/movement/grid.hpp"
#include <stdexcept>
#include <iostream>
namespace m=ktmbot::gameplay::movement;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){
    try{
        // 70 x 130 units -> 4 x 8 padded rectangular, with last row/col excluded.
        std::vector<std::uint8_t> raw(32,1);
        raw[1*8+1]=0;raw[1*8+2]=2;
        auto g=std::make_shared<const m::Grid>(70,130,raw);
        check(g->walkable({10,10}),"walkable");
        check(!g->walkable({30,30})&&!g->walkable({30,50}),"only byte 1 is walkable");
        check(!g->walkable({60,10})&&!g->walkable({10,130}),"last padded column/world boundary");
        check(!g->clear({10,30},{50,30}),"blocked direct segment");
        auto t=m::terrain(g,1000);
        auto j=t.navigation.journey({10,30},{50,30},{10,30});
        check(j.path&&j.path->size()>2,"core route around obstacle");
        for(std::size_t i=1;i<j.path->size();++i)check(t.segment_clear(j.path->at(i-1),j.path->at(i)),"route collision");
        // Every offset inside connected cells has a route, not only cell centers.
        std::vector<std::uint8_t> field(32*32,1);
        for(int x=5;x<12;++x)for(int y=6;y<9;++y)field[std::size_t(x)*32+y]=0;
        const auto open=std::make_shared<const m::Grid>(400,400,field);
        const auto around=m::terrain(open,10000);
        const int offsets[]={0,10,19};
        check(open->walkable({199,119}),"reachable goal fixture");
        for(int x=1;x<18;++x)for(int y=1;y<18;++y)for(int dx:offsets)for(int dy:offsets){
            const ktmcore::gameplay::Position a{float(x*20+dx),float(y*20+dy)},b{199,119};
            if(!open->walkable(a))continue;
            for(auto [from,to]:{std::pair{a,b},std::pair{b,a}}){
                auto leg=around.navigation.journey(from,to,from);
                check(leg.path&&leg.path->size()>1,"off-center endpoint has no route");
                check((leg.path->front()-from).length()==0&&(leg.path->back()-to).length()==0,"exact endpoints");
                for(std::size_t i=1;i<leg.path->size();++i)
                    check(around.segment_clear(leg.path->at(i-1),leg.path->at(i)),"off-center route collision");
            }
        }
        // Ca chạy thật map 38: đường dài vòng qua tường vượt ngân sách search_limit trên lưới mịn. Tìm trên lưới thô
        // rồi nối các đoạn mịn trong ngân sách; mọi đoạn vẫn không xuyên vật cản.
        {
            std::vector<std::uint8_t> big(128*128,1);
            for(int y=0;y<100;++y)for(int x=63;x<65;++x)big[std::size_t(x)*128+y]=0;   // tường, chừa khe ở dưới
            const auto wall=std::make_shared<const m::Grid>(2560,2560,big);
            const ktmcore::gameplay::Position a{210,210},b{2350,210};
            check(!wall->fine(a,b,300),"lưới mịn vượt ngân sách nhỏ");
            const auto j=wall->journey(a,b,300);
            check(j.path&&j.path->size()>2&&(j.path->front()-a).length()==0&&(j.path->back()-b).length()==0,"đường qua lưới thô");
            for(std::size_t i=1;i<j.path->size();++i)check(wall->clear(j.path->at(i-1),j.path->at(i)),"đường qua lưới thô không xuyên tường");
            std::vector<std::uint8_t> closed=big;
            for(int y=0;y<128;++y)for(int x=63;x<65;++x)closed[std::size_t(x)*128+y]=0;
            const auto shut=std::make_shared<const m::Grid>(2560,2560,closed);
            check(!shut->journey(a,b,300).path,"tường kín thì không có đường");
        }
        // Ca nghiệm thu chung map 55 (QA 24/12/2026): từ điểm vào (7147, 5891) tới NPC 18 (1213, 3492) có đường (vùng đi
        // được 75402 ô) mà search_limit 200000 vẫn báo không có. Đường rắn: ngân sách bằng số ô trống phải đủ.
        {
            const int side=64;std::vector<std::uint8_t> maze(side*side,1);
            for(int y=2;y<side-1;y+=4){const bool left=(y/4)%2;for(int x=0;x<side;++x)if(left?x>1:x<side-2)maze[std::size_t(x)*side+y]=0;}
            const auto snake=std::make_shared<const m::Grid>(1280,1280,maze);
            int open=0;
            for(int x=0;x<side-1;++x)for(int y=0;y<side-1;++y)open+=snake->walkable({float(x*20+10),float(y*20+10)});
            const ktmcore::gameplay::Position a{30,10},b{30,1230};
            const auto leg=snake->fine(a,b,open);
            check(leg&&leg->size()>2,"đường rắn: ngân sách bằng số ô trống là đủ (không duyệt lại ô)");
            for(std::size_t i=1;i<leg->size();++i)check(snake->clear(leg->at(i-1),leg->at(i)),"đường rắn không xuyên tường");
        }
        bool bad=false;try{m::Grid x(70,130,{1,1});}catch(const std::invalid_argument&){bad=true;}
        check(bad,"reject wrong size");
        std::cout<<"b1-grid=PASS (source-format fixtures; not a live map)\n";return 0;
    }catch(const std::exception& e){std::cerr<<"b1-grid=FAIL "<<e.what()<<"\n";return 1;}
}
