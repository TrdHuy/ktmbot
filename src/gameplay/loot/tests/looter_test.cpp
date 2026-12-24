// make_looter (B4): nhặt mọi món rơi của mình mà GameData biết, không cần file luật duyệt tay map x vật phẩm.
#include "../contract/loot.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
using namespace t;
namespace g=ktmbot::gameplay;
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    // Món rơi ở map 38 không nằm trong luật nhặt đồ cũ (chỉ có 501 ở map 35).
    c::ItemDef stuff;stuff.id=2950;stuff.genre=18;stuff.stack=10;d->item_list[2950]=stuff;
    return d;
}
static void pack(World& w,I owner,I item,I auto_id){
    auto raw=s::encode_message(w.schema,"new_goods_pack_data",{{1,{owner}},{2,{auto_id}},{3,{I(110)}},{4,{I(100)}},
        {5,{item}},{6,{I(12345)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
    check(bool(raw),"gói rơi đồ 147");
    (void)w.receiver.world.receive({147,*raw},w.schema,true,I(w.now));
}
int main(){try{
    {
        MockMover m;World w;w.bind(6,1,1);
        auto l=g::loot::make_looter(policy(),{m});
        check(w.tick(*l)==c::TickResult::idle&&!l->has_pending_drop()&&w.sent.empty(),"không có GameData thì nghỉ");
        auto q=policy();q.erase("decision_ms");auto none=g::loot::make_looter(q,{m,data()});
        check(w.tick(*none)==c::TickResult::failed,"thiếu chính sách giới hạn thì dừng");
        auto p=policy();p["loot_gap_ms"]="499";auto bad=g::loot::make_looter(p,{m,data()});
        check(w.tick(*bad)==c::TickResult::failed,"khoảng cách nhặt dưới 500 ms thì dừng");
    }
    {   // Món rơi của mình ở map 38, có ItemDef: nhặt (gửi 150).
        MockMover m;World w;
        auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        w.bind(38,100,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));   // sức chứa túi
        check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
        auto l=g::loot::make_looter(policy(),{m,data()});
        check(w.tick(*l)==c::TickResult::idle,"chưa có đồ rơi thì nghỉ");
        check(w.receiver.world.items.contains(2950),"danh mục vật phẩm của core nạp từ GameData");
        pack(w,99,2950,300);   // của người khác: không nhặt
        w.receiver.world.items.insert(4444);
        pack(w,17,4444,302);   // GameData không biết: không nhặt
        pack(w,17,2950,301);
        for(int i=0;i<10&&std::count(w.sent.begin(),w.sent.end(),150)==0;++i)w.tick(*l);
        check(std::count(w.sent.begin(),w.sent.end(),150)==1,"nhặt món GameData biết, không cần luật map x vật phẩm");
        check(l->has_pending_drop(),"đang chờ server xác nhận nhặt");
    }
    {   // Ca chạy thật nhiệm vụ 139: Mover không tới được đồ rơi (không có đường) thì bỏ món đó, không đòi đi mãi.
        MockMover m;World w;
        auto schema=s::build_schema({{"new_goods_pack_data","int int int int int long int text int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        w.bind(38,600,100);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(100));
        check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
        auto l=g::loot::make_looter(policy(),{m,data()});
        (void)w.tick(*l);
        pack(w,17,2950,301);   // ở (110, 100), cách bot 490: phải đi tới
        c::TickResult last=c::TickResult::working;
        for(int i=0;i<10;++i)last=w.tick(*l);
        check(m.goals.size()==1&&m.goals[0].at.x==110&&m.goals[0].at.y==100,"đi tới đồ rơi đúng một lần");
        check(last==c::TickResult::idle&&!l->has_pending_drop()&&w.sent.empty(),"Mover không tới được: bỏ món, nhường bộ não");
    }
    std::cout<<"gameplay-loot=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-loot=FAIL "<<e.what()<<"\n";return 1;}}
