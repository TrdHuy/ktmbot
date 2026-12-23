// make_buyer: chỉ mua theo luật cửa hàng đã duyệt, đi tới NPC qua Mover, đếm túi từ World.
#include "../contract/economy.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;
static const std::string sha(64,'e');
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->npc_spots.push_back({6,6782,{200,200}});return d;
}
int main(){try{
    c::ShopOffer offer;offer.map=6;offer.npc=6782;offer.item=128;offer.currency="bound_silver";
    {
        MockMover m;World w;auto b=g::economy::make_buyer(policy(),data(),{m});
        check(!b->buy({offer,5,0,false,"task=1"}),"không có luật đã duyệt thì không mua");
        check(w.tick(*b)==c::TickResult::idle,"không có việc");
    }
    {
        auto p=policy();p["food-shop"]="6 6782 128 821 201 -31 1 50 0 "+sha+" \"Thực phẩm\"\n";
        MockMover m;World w;auto b=g::economy::make_buyer(p,data(),{m});w.bind(6,100,100);
        check(b->buy({offer,5,0,false,"supply task=0"}),"có luật thì nhận");
        w.tick(*b);
        check(m.goals.size()==1&&m.goals[0].map==6&&m.goals[0].at.x==200&&w.sent.empty(),"đi tới NPC bán hàng qua Mover");
        offer.currency="silver";check(!b->buy({offer,5,0,false,"x"}),"tiền khác không có luật");
        check(!b->buy({offer,5,0,true,"supply task=0"}),"allow_silver chỉ cho bạc thay bạc khóa, không ngược lại");
        offer.currency="bound_silver";check(b->buy({offer,5,0,true,"supply task=0"}),"bạc khóa vẫn có luật");
        w.tick(*b);check(b->count_in_bag(128)==0,"túi trống thì đếm 0");
    }
    {
        auto p=policy();p["quest-shop"]="6 6782 128 0 201 -31 1 100 "+sha+" \"x\"\n";
        MockMover m;World w;auto b=g::economy::make_buyer(p,data(),{m});
        check(w.tick(*b)==c::TickResult::failed,"luật sai thì dừng");
    }
    std::cout<<"gameplay-economy=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-economy=FAIL "<<e.what()<<"\n";return 1;}}
