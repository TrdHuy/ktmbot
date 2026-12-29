// make_buyer (B4): chỉ mua món có trong GameData::offers(), không cần file luật cửa hàng nào. Đi tới NPC qua Mover,
// mở hội thoại, chọn lựa chọn của dịch vụ shop, chờ đúng ShopTab, gửi 128, xác nhận bằng biên nhận, túi và ví.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
using namespace fake;
namespace e=ktmbot::gameplay::economy;

static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(6,"village");d->spots.push_back({6,6782,{200,200}});
    c::ItemDef food;food.id=128;food.genre=17;food.stack=5;food.price=2;d->item_list[128]=food;
    auto offer=[](int shop,int id,int price,const char* currency,int discount=0){
        c::ShopOffer o;o.map=6;o.npc=6782;o.shop=o.tab=shop;o.offer=id;o.item=128;o.price=price;o.currency=currency;
        o.discount=discount;o.selections={31};return o;   // id AddSelection như loader; dây dùng -31
    };
    auto restricted=offer(50,900,0,"bound_silver");restricted.restricted=true;
    d->offer_list={offer(201,821,2,"bound_silver"),offer(21,822,1,"silver"),restricted};
    return d;
}
int main(){try{
    c::ShopOffer want;want.item=128;want.currency="bound_silver";
    {   // Chưa nhận config hành vi: không nhận mua, tick báo lỗi rõ, không gửi gì.
        Mover m;World w;auto b=e::make_buyer(data(),{m});w.bind(6,100,100);
        check(!b->buy({want,1,0,false,"x"}),"chưa có config thì từ chối");
        check(w.tick(*b)==c::TickResult::failed&&b->status().reason.find("set_behavior_config")!=std::string::npos&&w.sent.empty(),
              "chưa có config thì tick failed với lý do");
    }
    {   // Mua thức ăn 128, không file luật cửa hàng: món lấy từ offers(128).
        Mover m;World w;auto b=configured(e::make_buyer(data(),{m}));
        w.bind(6,100,100);
        check(b->buy({want,7,0,false,"supply task=0"}),"có món trong offers thì nhận");
        w.tick(*b);
        check(m.goals.size()==1&&m.goals[0].map==6&&m.goals[0].at.x==200&&w.sent.empty(),"đi tới NPC bán hàng qua Mover");
        w.w().character.role.set(13,200);w.w().character.role.set(14,200);w.npc(900,6782,200,200);
        w.now+=12000;   // quá hạn chờ server ghi lại túi sau đăng nhập
        w.tick(*b,1000);
        check(w.count(50004)==1,"mở hội thoại NPC");
        w.menu(*b,900,{-31,-32});w.tick(*b);w.tick(*b);
        check(w.count(50006)==1,"chọn lựa chọn của dịch vụ shop");
        w.shop(*b,201,0,{{821,128}});w.tick(*b);
        w.tick(*b);
        check(w.count(128)==1&&w.sent.back().body=="17:821:5:201:-1","mua tối đa Stack món mỗi gói, đúng ShopItem");
        check(w.recorded("economy.buy",{"item=128","before-count=0","before-balance=1000","quantity=5","cost=10","money-type=0"}),
              "ghi đủ khóa để đối chiếu lần mua sau khi mất kết nối");
        w.put({goods(31,128,5)});w.w().character.role.set(41,990);
        ktmcore::session::WorldEvent ev;ev.shop_purchase=ktmcore::session::WorldEvent::ShopPurchase{0,990,821};
        w.observe(*b,128,ev);
        check(w.tick(*b)==c::TickResult::working,"còn thiếu 2 món");
        w.tick(*b);
        check(w.count(128)==2&&w.sent.back().body=="17:821:2:201:-1","gói thứ hai mua phần còn thiếu");
        w.put({goods(31,128,5),goods(32,128,2)});w.w().character.role.set(41,986);
        ev.shop_purchase=ktmcore::session::WorldEvent::ShopPurchase{0,986,821};
        w.observe(*b,128,ev);
        check(w.tick(*b)==c::TickResult::done&&b->count_in_bag(128)==7,"đủ số món thì xong");
    }
    {   // Ca thật 25/12 (ktte76029c): vào game còn 3 thức ăn, sống sót mua thêm 2 (đích 5, trần 2 món × 2 = 4).
        // Buyer chưa tick lần nào nên túi của nó rỗng: tính thiếu 5 món (10 > 4) và từ chối "spending limit" mãi.
        Mover m;World w;auto b=configured(e::make_buyer(data(),{m}));w.bind(6,100,100);
        w.put({goods(31,128,3)});
        w.observe(*b,237);   // gói túi đồ của server sau đăng nhập
        check(b->count_in_bag(128)==3,"Buyer biết túi theo gói server dù chưa tick");
        check(b->buy({want,5,4,false,"supply task=192"}),"còn 3, mua thêm 2 trong trần 4 bạc khóa");
        check(!b->buy({want,6,4,false,"supply task=192"}),"thiếu 3 món (6 bạc) vẫn vượt trần 4");
    }
    {   // KiemTheMobile#283: cửa hàng im lặng tới hết hạn thì không dừng bot. Bỏ một lần: mở lại hội thoại. Hai lần liên tiếp: trả idle.
        auto at_shop=[&](Mover& m,World& w){auto b=configured(e::make_buyer(data(),{m}));w.bind(6,200,200);w.npc(900,6782,200,200);w.tick(*b);
            check(b->buy({want,2,0,false,"supply task=0"}),"nhận việc mua");w.now+=12000;w.tick(*b,1000);check(w.count(50004)==1,"mở hội thoại");return b;};
        Mover m;World w;auto b=at_shop(m,w);
        check(w.tick(*b,60000)==c::TickResult::working&&!b->status().busy,"im lặng lần đầu: không dừng");
        w.tick(*b);check(w.count(50004)==2,"mở lại hội thoại");
        w.menu(*b,900,{-31});w.tick(*b);w.tick(*b);check(w.count(50006)==1,"server trả lời: chọn cửa hàng");
        w.shop(*b,201,0,{{821,128}});w.tick(*b);w.tick(*b);check(w.count(128)==1,"gửi lệnh mua");
        // Hàng đã vào túi mà mất biên nhận: hết hạn thì đếm túi, không mua nữa.
        w.put({goods(31,128,2)});w.w().character.role.set(41,996);
        check(w.tick(*b,60000)==c::TickResult::working&&w.tick(*b)==c::TickResult::done&&w.count(128)==1,"mất biên nhận mua: đủ hàng là xong, không mua lần hai");
        Mover n;World x;auto silent=at_shop(n,x);
        check(x.tick(*silent,60000)==c::TickResult::working,"lần một");x.tick(*silent);
        check(x.tick(*silent,60000)==c::TickResult::idle&&x.count(50004)==2&&!silent->status().reason.empty(),"lần hai: trả idle kèm lý do, không failed");
        check(x.tick(*silent)==c::TickResult::idle&&x.count(50004)==2,"mục tiêu đã bỏ");
        check(silent->buy({want,2,0,false,"supply task=0"}),"bên gọi giao lại được");
    }
    {   // 175, 27/12/2026 (ktt3132d03): túi đầy khi mua thuốc. Buyer giữ việc mãi nên Outfitter không được lượt bán đồ, bot đứng im.
        auto at_tab=[&](Mover& m,World& w){auto b=configured(e::make_buyer(data(),{m}));w.bind(6,200,200);w.npc(900,6782,200,200);w.tick(*b);
            check(b->buy({want,2,0,false,"supply task=0"}),"nhận việc mua");w.now+=12000;w.tick(*b,1000);
            w.menu(*b,900,{-31});w.tick(*b);w.tick(*b);w.shop(*b,201,0,{{821,128}});return b;};
        std::vector<s::Object> full;for(int i=0;i<60;++i)full.push_back(goods(1000+i,7000+i,1));
        Mover m;World w;auto b=at_tab(m,w);w.put(full);
        w.tick(*b);
        check(w.tick(*b)==c::TickResult::working&&w.count(128)==0,"vừa thấy túi đầy: chờ, phòng khi túi chưa kịp cập nhật");
        check(b->status().reason.find("insufficient bag slots")!=std::string::npos,"đúng lý do thiếu ô: "+b->status().reason);
        check(w.tick(*b,16000)==c::TickResult::idle&&w.count(128)==0,"quá reply_ms: trả việc cho bên gọi, không failed");
        check(!b->status().busy&&b->status().reason.find("insufficient bag slots")!=std::string::npos,"không bận, còn lý do");
        check(w.tick(*b)==c::TickResult::idle,"mục tiêu đã bỏ");
        // 175, 29/12/2026 (ktt521c663): túi vẫn đầy mà bên gọi giao lại sau supply_retry_ms, bot đi bộ về tiệm rồi tay không quay ra, lặp mãi.
        w.bind(38,100,100);w.put(full);w.observe(*b,237);const auto walks=m.goals.size();
        check(!b->buy({want,2,0,false,"supply task=0"})&&b->status().reason.find("bag still full")!=std::string::npos,"túi vẫn đầy: từ chối ngay, có lý do");
        check(w.tick(*b)==c::TickResult::idle&&m.goals.size()==walks,"không đi tới tiệm");
        // Món đang có đủ số thì không cần ô trống: nhận việc và xong ngay.
        auto stocked=full;stocked.back()=goods(1059,128,2);w.put(stocked);w.observe(*b,237);
        check(b->buy({want,2,0,false,"supply task=0"})&&w.tick(*b)==c::TickResult::done,"đủ món rồi thì xong, dù túi đầy");
        w.put(full);w.observe(*b,237);check(!b->buy({want,2,0,false,"supply task=0"}),"vẫn nhớ túi đầy");
        full.pop_back();w.put(full);w.observe(*b,237);
        check(b->buy({want,2,0,false,"supply task=0"}),"có một ô trống thì bên gọi giao lại được");
        w.tick(*b);check(m.goals.size()==walks+1,"và đi tới tiệm");full.push_back(goods(1059,7059,1));
        // Túi trống lại trước hạn thì mua tiếp như thường.
        Mover n;World x;auto late=at_tab(n,x);x.put(full);x.tick(*late);x.tick(*late);x.put({});
        x.tick(*late);x.tick(*late);check(x.count(128)==1,"túi có chỗ lại trước hạn: mua");
    }
    {   // KiemTheMobile#338: tới cửa hàng thì hết tiền (đủ lúc đi, bị trừ trên đường). Không gửi lệnh mua, trả việc cho bên gọi, không giữ bot đứng im.
        Mover m;World w;auto b=configured(e::make_buyer(data(),{m}));w.bind(6,200,200);w.npc(900,6782,200,200);w.tick(*b);
        check(b->buy({want,2,0,false,"supply task=0"}),"lúc đi còn đủ tiền");w.now+=12000;w.tick(*b,1000);
        w.menu(*b,900,{-31});w.tick(*b);w.tick(*b);w.w().character.role.set(41,1);w.shop(*b,201,0,{{821,128}});
        w.tick(*b);w.tick(*b);
        check(b->status().reason.find("insufficient money")!=std::string::npos,"đúng lý do thiếu tiền: "+b->status().reason);
        check(w.tick(*b,16000)==c::TickResult::idle&&w.count(128)==0&&!b->status().busy,"quá reply_ms: trả việc, không failed, không mua");
        check(w.tick(*b)==c::TickResult::idle,"mục tiêu đã bỏ");
        w.w().character.role.set(41,1000);check(b->buy({want,2,0,false,"supply task=0"}),"có tiền lại thì bên gọi giao lại được");
    }
    {   // Lọc theo tiền và theo trường khác 0 của goal.
        Mover m;World w;auto b=configured(e::make_buyer(data(),{m}));w.bind(6,100,100);
        auto none=want;none.item=9999;check(!b->buy({none,1,0,false,"x"}),"không ai bán thì từ chối");
        auto silver=want;silver.currency="silver";check(b->buy({silver,1,0,false,"x"}),"món bạc có trong offers");
        auto wrong=want;wrong.npc=1;check(!b->buy({wrong,1,0,false,"x"}),"lọc theo NPC");
        auto restricted=want;restricted.offer=900;check(!b->buy({restricted,1,0,false,"x"}),"không mua món restricted");
    }
    {   // Trần chi tiêu: goal.max_spend và khóa buy_max_spend.
        Mover m;World w;auto b=configured(e::make_buyer(data(),{m}),R"("buy_max_spend":5)");
        check(!b->buy({want,3,0,false,"x"}),"3 món 6 bạc khóa vượt buy_max_spend");
        check(b->buy({want,2,0,false,"x"}),"2 món 4 bạc khóa trong buy_max_spend");
        b->set_behavior_config(cfg(R"("buy_max_spend":6)"));
        check(b->buy({want,3,0,false,"x"}),"đổi config lúc chạy: buy_max_spend 6 thì nhận 3 món");
        auto b2=configured(e::make_buyer(data(),{m}));
        check(!b2->buy({want,3,5,false,"x"}),"vượt max_spend của lần mua");
        check(b2->buy({want,2,0,false,"x"}),"trong trần thì nhận");
    }
    std::cout<<"gameplay-economy=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-economy=FAIL "<<e.what()<<"\n";return 1;}}
