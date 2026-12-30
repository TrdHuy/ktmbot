// make_crafter (B4) với GameData, GameIo, Buyer giả: nhiệm vụ chế (TaskType 10) gửi 50058 đúng công thức, chờ 50059,
// xong khi túi có đủ vật phẩm; thiếu nguyên liệu không chế được thì mua qua Buyer; không có công thức thì từ chối.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
using namespace fake;
namespace e=ktmbot::gameplay::economy;

static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(6,"village");
    auto recipe=[](int id,int skill,int level,int cost,std::vector<c::ItemCount> in,std::vector<c::RecipeDef::Product> out){
        c::RecipeDef r;r.id=id;r.skill=skill;r.skill_level=level;r.cost=cost;r.make_ms=1000;r.materials=std::move(in);r.products=std::move(out);return r;
    };
    d->recipe_list={recipe(1291,6,1,0,{{2385,1}},{{3787,100,0}})};
    c::ShopOffer o;o.map=6;o.npc=6782;o.shop=o.tab=201;o.offer=7;o.item=2385;o.price=3;o.currency="bound_silver";
    d->offer_list={o};
    return d;
}
int main(){try{
    {   // Đủ nguyên liệu: gửi 50058 "1291", 50059 về, túi có 3787 thì xong.
        Buyer b;World w;auto cr=configured(e::make_crafter(data(),{b}));
        w.bind(6,100,100,12,11,1,0,60,1000,0,s::Object{{6,s::Value{s::Object{{1,n(6)},{2,n(1)},{3,n(0)}}}}});
        w.put({goods(9,2385)});
        w.tick(*cr);
        check(cr->craft({3787,1,"nhiệm vụ 150"}),"có công thức và đủ nguyên liệu thì nhận");
        w.tick(*cr);
        check(w.count(50058)==1&&w.sent.back().body=="1291","gửi 50058 đúng mã công thức");
        check(w.recorded("economy.craft",{"item=3787","have=0","materials=2385*1"}),"ghi số nguyên liệu trước khi chế");
        w.put({goods(10,3787)});
        w.observe(*cr,50059,{},"6:1:5");
        check(w.tick(*cr)==c::TickResult::working,"50059 về: xác nhận rồi chờ một nhịp");
        check(w.tick(*cr)==c::TickResult::done&&cr->count_in_bag(3787)==1,"túi có 3787 thì xong");
    }
    {   // Ca chạy thật nhiệm vụ 144: nguyên liệu là phần thưởng nhiệm vụ trước, Crafter chưa từng được tick. craft() phải
        // xét túi mới nhất (cập nhật khi nhận gói), không phải túi rỗng lúc khởi tạo.
        Buyer b;World w;
        w.bind(6,100,100,12,11,1,0,60,1000,0,s::Object{{6,s::Value{s::Object{{1,n(6)},{2,n(1)},{3,n(0)}}}}});
        w.put({goods(9,2385)});
        auto none=data();none->offer_list.clear();
        auto bare=configured(e::make_crafter(none,{b}));
        w.observe(*bare,130,{},"");
        check(bare->craft({3787,1,"nhiệm vụ 144"}),"nguyên liệu đã có trong túi (không bán ở đâu) thì nhận dù chưa tick");
    }
    {   // Thiếu nguyên liệu không chế được: mua qua Buyer món có trong offers().
        Buyer b;World w;auto cr=configured(e::make_crafter(data(),{b}));
        w.bind(6,100,100);w.put({});w.tick(*cr);
        check(cr->craft({3787,2,"nhiệm vụ 150"}),"nguyên liệu bán được thì nhận");
        w.tick(*cr);
        check(b.goals.size()==1&&b.goals[0].offer.item==2385&&b.goals[0].count==2&&w.sent.empty(),"mua 2 nguyên liệu trước");
    }
    {   // KiemTheMobile#283: 50059 không tới. Túi còn nguyên thì chế lại; sản phẩm đã vào túi thì xong, không chế lần hai. Buyer bỏ lần
        // mua (cửa hàng im lặng) thì chờ rồi mua lại. Không ca nào dừng bot.
        Buyer b;World w;auto cr=configured(e::make_crafter(data(),{b}));
        w.bind(6,100,100,12,11,1,0,60,1000,0,s::Object{{6,s::Value{s::Object{{1,n(6)},{2,n(1)},{3,n(0)}}}}});
        w.put({goods(9,2385)});w.tick(*cr);check(cr->craft({3787,1,"x"}),"nhận");w.tick(*cr);
        check(w.tick(*cr,600000)==c::TickResult::working&&!cr->status().busy,"hết hạn: không dừng");
        w.tick(*cr);check(w.count(50058)==2,"nguyên liệu còn nguyên: chế lại");
        w.put({goods(10,3787)});
        check(w.tick(*cr,600000)==c::TickResult::working,"hết hạn lần hai");
        check(w.tick(*cr,600000)==c::TickResult::done&&w.count(50058)==2,"đã có sản phẩm: xong");
        Buyer q;World x;auto buying=configured(e::make_crafter(data(),{q}));x.bind(6,100,100);x.put({});x.tick(*buying);
        check(buying->craft({3787,1,"x"}),"nhận");x.tick(*buying);check(q.goals.size()==1,"mua nguyên liệu");
        q.next=c::TickResult::idle;check(x.tick(*buying)==c::TickResult::working,"Buyer bỏ lần mua: không dừng");
        x.tick(*buying,60000);check(q.goals.size()==2,"mua lại");
    }
    {   // Mua hỏng giữa chừng: Crafter hỏng thì không còn "đang bận", nếu không bộ não vào trận sẽ tick nó và dừng cả bot.
        Buyer b;World w;auto cr=configured(e::make_crafter(data(),{b}));w.bind(6,100,100);w.put({});w.tick(*cr);
        check(cr->craft({3787,1,"x"}),"nhận");w.tick(*cr);check(cr->status().busy,"đang mua nguyên liệu");
        b.next=c::TickResult::failed;
        check(w.tick(*cr)==c::TickResult::failed&&!cr->status().busy,"mua hỏng: không giữ cờ bận");
    }
    {   // Không có công thức ra vật phẩm: từ chối.
        Buyer b;World w;auto cr=configured(e::make_crafter(data(),{b}));
        w.bind(6,100,100);w.tick(*cr);
        check(!cr->craft({9999,1,"x"})&&!cr->status().reason.empty(),"không có công thức thì từ chối và ghi lý do");
    }
    {   // Server từ chối công thức (50059 "-1"): dừng việc với lý do.
        Buyer b;World w;auto cr=configured(e::make_crafter(data(),{b}));
        w.bind(6,100,100);w.put({goods(9,2385)});w.tick(*cr);
        check(cr->craft({3787,1,"x"}),"nhận");
        w.tick(*cr);w.observe(*cr,50059,{},"-1");
        check(w.tick(*cr)==c::TickResult::failed&&!cr->status().busy,"server từ chối thì dừng, không gửi lại");
        check(w.count(50058)==1,"không gửi lại 50058");
    }
    {   // Chưa nhận config hành vi: không nhận việc chế, tick failed.
        Buyer b;World w;auto cr=e::make_crafter(data(),{b});
        w.bind(6,100,100);w.put({goods(9,2385)});
        check(!cr->craft({3787,1,"x"}),"chưa có config thì từ chối");
        check(w.tick(*cr)==c::TickResult::failed&&w.sent.empty(),"chưa có config thì tick failed");
    }
    {   // craft_allow_cost: tắt thì không dùng công thức tốn hoạt lực/tinh lực, bật thì dùng.
        auto costly=data();costly->recipe_list[0].cost=5;
        const s::Object life{{6,s::Value{s::Object{{1,n(6)},{2,n(1)},{3,n(0)}}}}};
        Buyer b;World w;w.bind(6,100,100,12,11,1,0,60,1000,0,life);w.put({goods(9,2385)});
        auto off=configured(e::make_crafter(costly,{b}),R"("craft_allow_cost":false)");
        w.tick(*off);
        check(!off->craft({3787,1,"x"}),"craft_allow_cost tắt: công thức tốn hoạt lực không được dùng");
        auto on=configured(e::make_crafter(costly,{b}),R"("craft_allow_cost":true)");
        w.tick(*on);
        check(on->craft({3787,1,"x"}),"craft_allow_cost bật: nhận");
        w.tick(*on);
        check(w.count(50058)==1&&w.sent.back().body=="1291","craft_allow_cost bật: gửi 50058");
    }
    {   // trade_money: nguyên liệu chỉ bán bằng bạc thường; bound thì không mua được, bound_then_silver thì mua.
        auto silver=data();silver->offer_list[0].currency="silver";
        Buyer b;World w;w.bind(6,100,100);w.put({});
        auto bound=configured(e::make_crafter(silver,{b}),R"("trade_money":"bound")");
        w.tick(*bound);
        check(!bound->craft({3787,1,"x"}),"trade_money bound: nguyên liệu bán bằng bạc thường thì từ chối");
        auto both=configured(e::make_crafter(silver,{b}),R"("trade_money":"bound_then_silver")");
        w.tick(*both);
        check(both->craft({3787,1,"x"}),"bound_then_silver: nhận");
        w.tick(*both);
        check(b.goals.size()==1&&b.goals[0].offer.item==2385&&b.goals[0].allow_silver,"giao Buyer mua bằng cả bạc thường");
    }
    std::cout<<"economy-crafter=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"economy-crafter=FAIL "<<ex.what()<<"\n";return 1;}}
