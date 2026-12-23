// make_looter: không có chính sách nhặt đồ thì không làm gì; chính sách sai thì dừng.
#include "../contract/loot.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;
int main(){try{
    MockMover m;World w;w.bind(6,1,1);
    auto l=g::loot::make_looter(policy(),{m});
    check(w.tick(*l)==c::TickResult::idle&&!l->has_pending_drop()&&w.sent.empty(),"không có ground-loot thì nghỉ");
    auto p=policy();p["ground-loot"]="sai";auto bad=g::loot::make_looter(p,{m});
    check(w.tick(*bad)==c::TickResult::failed,"ground-loot sai thì dừng");
    auto q=policy();q.erase("decision_ms");auto none=g::loot::make_looter(q,{m});
    check(w.tick(*none)==c::TickResult::failed,"thiếu chính sách giới hạn thì dừng");
    std::cout<<"gameplay-loot=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-loot=FAIL "<<e.what()<<"\n";return 1;}}
