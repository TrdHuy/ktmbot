// Tốc chạy đổi giữa một chặng (server gỡ ngựa hết hạn, KiemTheMobile#287): phần còn lại đi với tốc mới, không gửi C107 mới, và
// tới nơi đúng lúc server đưa nhân vật tới (KTStoryBoardLogic.cs:129).
#include "../contract/movement.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
using namespace t;
namespace g=ktmbot::gameplay;

struct Fixture {
    World w;std::unique_ptr<g::Mover> m;std::shared_ptr<Data> d=std::make_shared<Data>();double length=0;
    explicit Fixture(I speed,I stamina=100,bool wall=false){
        auto schema=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},{"sprite_stop_move","int int int long int int",{}}});
        check(bool(schema),"schema");w.schema=*schema;w.receiver.context.active=true;
        auto& a=d->add_map(51);a.width=9600;a.height=3200;a.cols=512;a.rows=256;a.walkable.assign(512*256,1);
        if(wall)for(int x=100;x<104;++x)for(int y=0;y<90;++y)a.walkable[std::size_t(x*256+y)]=0;   // phải vòng xuống dưới
        w.receiver.world.bind({{1,{I(17)}},{5,{I(21)}},{12,{I(51)}},{13,{I(1000)}},{14,{I(1000)}},{15,{I(0)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{stamina}},{21,{I(100)}},{50,{speed}},{51,{I(1)}}});
        m=g::movement::make_mover(d);m->set_behavior_config(fixture::behavior("{}"));
        check(m->go({51,{4600,1000},0,"xa"}),"nhận đích");w.tick(*m,50);
    }
    ktmcore::state::Entity& role(){return w.receiver.world.character.role;}
    // Đi tới nơi; đổi tốc theo lịch (ms từ lúc gửi C107 -> tốc). Trả số ms; length là quãng server đưa đi trong lúc đó.
    std::uint64_t run(std::vector<std::pair<std::uint64_t,I>> plan,bool slow=false){
        std::uint64_t at=0;double x=double(role().number(13)),y=double(role().number(14));
        while(!m->arrived()&&at<200000){
            for(auto [when,speed]:plan)if(when==at)role().set(50,speed);
            const double step=double(role().number(50)*15/(slow?2:1))*0.05;
            w.tick(*m,50);at+=50;length+=step;
            const double nx=double(role().number(13)),ny=double(role().number(14));
            check(std::hypot(nx-x,ny-y)<=22*15*0.05+3,"không nhảy vị trí lúc "+std::to_string(at)+" ms");x=nx;y=ny;
        }
        check(m->arrived()&&role().number(13)==4600&&role().number(14)==1000,"tới đúng đích");
        check(std::count(w.sent.begin(),w.sent.end(),107)==1&&w.confirmed==1&&w.outcomes.size()==1,"một C107, một ý định confirmed");
        return at;
    }
};
int main(){try{
    {Fixture f(22);const auto ms=f.run({});check(ms>=10900&&ms<=11000,"3600 px với 330 px/giây: "+std::to_string(ms));}
    {   // 5 giây × 330 = 1650 px, còn 1950 px × 180 = 10,83 giây.
        Fixture f(22);const auto ms=f.run({{5000,12}});check(ms>=15800&&ms<=15950,"mất ngựa giữa đường: "+std::to_string(ms));
        check(f.w.receipts[0].find(";speed=12;velocity=180;elapsed-ms="+std::to_string(ms))!=std::string::npos,"biên nhận ghi tốc cuối và cả thời gian: "+f.w.receipts[0]);
    }
    {Fixture f(12);const auto ms=f.run({{5000,22}});check(ms>=13150&&ms<=13300,"nhanh lên giữa đường: "+std::to_string(ms));}
    {   // Server gỡ hết chỉ số rồi cộng lại (ClearAllEffecEquipBody, AttackAllEquipBody): tốc xuống 10 rồi 12.
        Fixture f(22);f.run({{3000,10},{3050,12},{6000,0},{6050,12}});check(std::abs(f.length-3600)<=30,"nhiều lần đổi, bỏ qua tốc 0: "+std::to_string(f.length));
    }
    {Fixture f(22,3);f.run({{5000,12}},true);check(std::abs(f.length-3600)<=30,"cạn thể lực: vẫn chia 2: "+std::to_string(f.length));}
    {   // Đường gấp khúc: đổi tốc trước, giữa và sau chỗ rẽ.
        Fixture straight(12,100,true);const auto slow=straight.run({});check(slow>21000,"đường vòng dài hơn đường thẳng: "+std::to_string(slow));
        Fixture f(22,100,true);f.run({{2000,12},{5000,22},{8000,12}});
        check(std::abs(f.length-straight.length)<=40,"cùng quãng đường: "+std::to_string(f.length)+" và "+std::to_string(straight.length));
    }
    std::cout<<"movement-mount-speed=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"movement-mount-speed=FAIL "<<e.what()<<"\n";return 1;}}
