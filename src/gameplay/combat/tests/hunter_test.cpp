// make_hunter với Mover giả: quái không ở map hiện tại thì nhờ Mover đi tới vùng quái của map khác.
#include "../contract/combat.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(35);
    d->monsters.push_back({35,2201,5,"Quái",true,{{{300,300},100,5}}});
    d->monsters.push_back({35,2999,9,"Boss",false,{{{200,200},100,1}}});
    return d;
}
int main(){try{
    {
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(6,100,100);
        check(h->hunt({0,2201,2,0,0,"117"}),"nhận mục tiêu săn");
        w.tick(*h);
        check(m.goals.size()==1&&m.goals[0].map==35&&m.goals[0].at.x==300&&m.goals[0].at.y==300,"đi tới vùng quái map khác qua Mover");
        check(m.goals[0].why.starts_with("task=117 monster=2201 return-hunt=1"),"lý do đi giữ mã nhiệm vụ");
        check(w.sent.empty(),"Hunter không tự gửi gói di chuyển");
    }
    {   // Quái đặc biệt (không phải quái thường) không săn được.
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(6,100,100);
        (void)h->hunt({0,2999,1,0,0,"118"});w.tick(*h);
        check(m.goals.empty()&&h->status().reason.find("not reachable")!=std::string::npos,"boss không được chọn");
    }
    {   // Map chỉ định khác map có quái: không thay bằng map khác.
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(6,100,100);
        (void)h->hunt({28,2201,1,0,0,"119"});w.tick(*h);
        check(m.goals.empty(),"map chỉ định được tôn trọng");
    }
    {   // Đang đứng ở map có quái, chưa thấy quái: chờ reply_ms rồi mới đi tới vùng quái.
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(35,100,100);
        (void)h->hunt({35,2201,1,0,0,"120"});w.tick(*h);
        check(m.goals.empty()&&h->status().reason=="waiting for visible quest monsters","chờ quái xuất hiện");
        for(int i=0;i<8&&m.goals.empty();++i)w.tick(*h);
        check(m.goals.size()==1&&m.goals[0].map==35,"hết chờ thì đi tới vùng quái");
    }
    {
        auto p=policy();p["hunt-policy"]="65";MockMover m;World w;auto h=g::combat::make_hunter(p,data(),{m});w.bind(6,1,1);
        check(w.tick(*h)==c::TickResult::failed,"hunt-policy vượt giới hạn");
        MockMover n;auto x=g::combat::make_hunter(policy(),nullptr,{n});check(w.tick(*x)==c::TickResult::failed,"thiếu GameData");
    }
    std::cout<<"gameplay-combat=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-combat=FAIL "<<e.what()<<"\n";return 1;}}
