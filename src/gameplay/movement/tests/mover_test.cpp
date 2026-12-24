// make_mover: nhận mục tiêu, kiểm tới được qua cổng đủ cấp, đã ở đích thì xong ngay.
#include "../contract/movement.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(35,9);d->add_map(40);
    d->gate_list.push_back({6,7,{300,100},60,35,{100,100}});
    return d;
}
int main(){try{
    {
        World w;auto m=g::movement::make_mover(policy(),data());w.bind(6,100,100);
        check(!m->go({77,{1,1},0,"x"}),"map không có lưới thì từ chối");
        check(m->go({6,{105,100},0,"task=1 npc=2"}),"cùng map nhận");
        check(w.tick(*m)==c::TickResult::done&&m->arrived()&&w.sent.empty(),"đã trong sai số tới nơi: xong, không gửi");
        check(!m->go({40,{100,100},0,"x"}),"không có cổng tới map 40");
        check(!m->go({35,{100,100},0,"x"}),"cấp 5 chưa vào được map cấp 9");
        w.bind(6,100,100,{},9);w.tick(*m);
        check(m->go({35,{100,100},0,"x"}),"đủ cấp thì tới được qua cổng");
    }
    {
        auto p=policy();p["arrival_tolerance"]="abc";World w;auto m=g::movement::make_mover(p,data());w.bind(6,1,1);
        check(w.tick(*m)==c::TickResult::failed&&!m->go({6,{1,1},0,""}),"chính sách sai thì dừng");
        auto q=policy();q["movement-recovery"]="limit 0 1 1";auto n=g::movement::make_mover(q,data());
        check(w.tick(*n)==c::TickResult::failed,"movement-recovery sai thì dừng");
        auto ok=policy();ok["movement-recovery"]="limit 2 15000 250";auto j=g::movement::make_mover(ok,data());
        check(w.tick(*j)==c::TickResult::idle,"movement-recovery hợp lệ");
        auto none=g::movement::make_mover(policy(),nullptr);check(w.tick(*none)==c::TickResult::failed,"thiếu GameData");
    }
    std::cout<<"gameplay-movement=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-movement=FAIL "<<e.what()<<"\n";return 1;}}
