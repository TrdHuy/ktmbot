// Tiêu chí xong của khóa outfit_try_max (KiemTheMobile#277): server không xác nhận gói mặc mà món vẫn trong túi thì gửi lại,
// tối đa số lần này mỗi món trong phiên.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
using namespace fake;
namespace e=ktmbot::gameplay::economy;

int main(){try{
    for(int limit:{1,2,3}){
        auto d=std::make_shared<Data>();
        d->add_map(38,"fight");d->item_list[21]=equip(21,9,0,1,80);d->table.type_rate={{9,100}};d->table.level_rate={{1,100}};
        Mover m;Buyer b;World w;
        auto o=configured(e::make_outfitter(d,{m,b}),R"("buy_gear":false,"buy_weapon":false,"sell":false,"enhance":false,"reply_ms":1000,"outfit_try_max":)"+std::to_string(limit));
        w.bind(38,100,100);w.now+=12000;w.put({goods(4,21)});
        for(int i=0;i<60;++i)check(w.tick(*o)!=c::TickResult::failed,"món không mặc được không làm hỏng Outfitter");
        check(w.count(131)==limit,"outfit_try_max "+std::to_string(limit)+": gửi "+std::to_string(w.count(131))+" lần");
        check(!w.with([&](c::GameIo& io){return o->wants_turn(io);}),"hết lượt thử thì nhả lượt");
    }
    std::cout<<"gameplay-economy-try=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-economy-try=FAIL "<<e.what()<<"\n";return 1;}}
