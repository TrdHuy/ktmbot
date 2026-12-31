// Luồng gói tin của luyện nghề, chế đồ Nghĩa Quân (KiemTheMobile#331): uống bình, mở rương, chế sẵn, luyện nghề, từ chối đúng câu, đổi bạc rồi
// mua, bán rương thừa, và tắt army_craft thì như cũ. World, bảng gói của ktmcore; server giả trả lời đúng thứ tự gói thật.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
#include <algorithm>
#include <functional>
#include <sstream>
using namespace fake;
namespace e=ktmbot::gameplay::economy;

static const std::string kOn=R"("army_craft":true,"craft_allow_cost":true,"trade_money":"bound_then_silver","buy_gear_reserve":1000,"buy_gear_basic_reserve":20,"sell_free_slots":5,"army_recheck_ms":60000)";
constexpr I kDay=86400000;

static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6,"village");
    auto item=[&](int id,int stack){c::ItemDef i;i.id=id;i.genre=18;i.stack=stack;i.price=1;d->item_list[id]=i;return &d->item_list[id];};
    item(265,10);item(275,10);item(266,10);item(2204,100);item(2214,100);item(2205,100);item(2215,100);
    item(301,1)->opens={265,10};item(311,1)->opens={275,10};item(302,1)->opens={266,10};
    item(16001,20)->energy={10,0,0};item(16005,20)->energy={0,10,0};item(508,20)->energy={500,0,2};
    auto recipe=[&](int id,int skill,int level,int cost,c::ItemCount in,int out){
        c::RecipeDef r;r.id=id;r.skill=skill;r.skill_level=level;r.cost=cost;r.exp=100;r.make_ms=1000;r.materials={in};r.products={{out,100,1}};d->recipe_list.push_back(r);
    };
    recipe(11,1,1,5,{2204,1},2214);recipe(1296,6,1,5,{2214,1},301);recipe(1306,7,1,5,{2214,1},311);
    recipe(12,1,1,40,{2205,1},2215);recipe(1297,6,20,40,{2215,1},302);
    for(auto [id,name,gene]:{std::tuple{1,"Khoáng",1},{6,"Vũ khí",0},{7,"Phòng cụ",0}}){c::LifeSkillDef x;x.id=id;x.name=name;x.gene=gene;d->life_skill_list.push_back(x);}
    for(int raw:{2204,2205}){c::ShopOffer o;o.map=6;o.npc=700;o.shop=o.tab=9;o.offer=raw;o.item=raw;o.price=50;o.currency="silver";d->offer_list.push_back(o);}
    c::ShopOffer coin;coin.map=6;coin.npc=700;coin.shop=coin.tab=9;coin.offer=1;coin.item=2204;coin.price=1;coin.currency="coin";d->offer_list.push_back(coin);
    item(335,1)->random_box={6,0,0};item(336,1)->random_box={1,2,0};item(338,1)->repute={30,2};item(339,1)->repute={60,0};
    for(int box:{301,302,311,335,336}){c::NpcService v;v.kind=c::NpcServiceKind::consume;v.item=box;v.selections={1};d->service_list.push_back(v);}
    auto quest=[&](int id,int need){c::QuestDef q;q.id=id;q.kind=int(c::QuestKind::army);q.min_level=20;q.max_level=150;q.target=c::QuestTarget::crafting;q.target_count=2;q.target_items={{need,2}};d->quest_list[id]=q;};
    quest(7378,265);quest(7382,275);
    return d;
}
struct Clicks final : g::ClickClock {
    std::uint64_t next=0;int used=0;
    bool ready(std::uint64_t now)const override{return now>=next;}
    void note(std::uint64_t now)override{++used;next=now+500;}
};
static std::string log(const std::function<void()>& f){
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    try{f();}catch(...){std::cout.rdbuf(old);throw;}
    std::cout.rdbuf(old);return out.str();
}
static bool has(const std::string& text,const std::string& part){return text.find(part)!=std::string::npos;}

// Bot với server giả: túi theo mã món, dùng vật phẩm, chế, mua đều đổi túi và điểm rồi báo gói như server.
struct Bot {
    std::shared_ptr<Data> d;Buyer buyer;Clicks clicks;World w;std::unique_ptr<g::Crafter> crafter;
    std::map<int,int> bag;std::map<int,int> used;std::map<int,int> skills;
    I gather=0,make=0,silver=0,slots=60;
    int per_day=2,gives=0;I repute=0,faction=3;bool uses=true;std::size_t seen=0,bought=0;std::string text;
    explicit Bot(std::shared_ptr<Data> data_=data(),const std::string& extra=kOn):d(std::move(data_)),crafter(configured(e::make_crafter(d,{buyer,&clicks}),extra)){
        auto schema=s::build_schema({{"cs_spr_use_goods","int *int",{}},{"gift","int int int",{}},{"c2_g_lua_item_dialog","int int int int gift %text",{}}});
        check(bool(schema),"bảng gói thử");w.schema=*schema;
    }
    void enter(){
        s::Object life;for(auto [id,lv]:skills)life.push_back({id,s::Value{s::Object{{1,n(id)},{2,n(lv)},{3,n(0)}}}});
        w.bind(6,100,100,50,1,1,0,slots,0,silver,life);stats();sync();w.now+=20000;frame(130);
    }
    void stats(){auto& r=w.w().character.role;r.set(22,gather);r.set(23,make);r.set(7,silver);r.set(4,faction);}
    void sync(){
        std::vector<s::Object> rows;I db=1000;
        for(auto [id,k]:bag){
            const int stack=std::max(d->item(id)->stack,1);
            for(int left=k;left>0;left-=stack)rows.push_back(goods(db+=1,id,std::min(left,stack)));
        }
        w.put(std::move(rows));
    }
    I item_of(I db){for(const auto& row:w.w().goods.storage.rows(0)){I a=0,b=0;for(auto& [k,v]:row)if(auto* x=std::get_if<I>(&v.data)){if(k==1)a=*x;if(k==2)b=*x;}if(a==db)return b;}return 0;}
    void take(int id,int k=1){if((bag[id]-=k)<=0)bag.erase(id);}
    void frame(int cmd,std::string body={}){text+=log([&]{w.observe(*crafter,cmd,{},std::move(body));});}
    void day(I ticks){
        const s::Schema schema{{"heart",{{"int","int","long","long"},{}}}};
        const auto body=s::encode_message(schema,"heart",{{1,n(17)},{2,n(1)},{3,n(ticks)},{4,n(0)}});check(bool(body),"gói nhịp tim");
        frame(23,std::string(body->begin(),body->end()));
    }
    void server(){
        for(;seen<w.sent.size();++seen){
            const auto f=w.sent[seen];const s::Bytes body(f.body.begin(),f.body.end());
            if(f.command==160){
                const auto m=s::decode_message(w.schema,"cs_spr_use_goods",body,{1,2});check(bool(m),"gói dùng vật phẩm");
                const auto db=std::get<I>(std::get<s::List>((*m)[1].second.data)[0].data);const int id=int(item_of(db));
                const auto* i=d->item(id);check(i,"dùng món có trong túi");
                if(!uses)continue;
                if(i->repute.points>0){
                    if(i->repute.per_day&&used[id]>=i->repute.per_day)continue;
                    ++used[id];repute+=i->repute.points;take(id);sync();frame(130);
                }else if(i->energy.gather+i->energy.make>0){
                    if(i->energy.per_day&&used[id]>=per_day)continue;
                    ++used[id];take(id);gather+=i->energy.gather;make+=i->energy.make;stats();sync();frame(130);
                }else if(i->opens.item||i->random_box.free_slots){
                    w.w().dialog.open({{5,0,ktmcore::protocol::ItemIdentity{id,db}},{-1,-2},{},false,{}});
                    ktmcore::session::WorldEvent ev;s::Object options{{-1,s::Value{std::string("Ta đồng ý")}},{-2,s::Value{std::string("Ta suy nghĩ đã")}}};
                    ev.dialog_row=s::Object{{1,n(5)},{2,n(id)},{3,n(db)},{5,s::Value{options}}};
                    text+=log([&]{w.observe(*crafter,50030,ev);});
                }
            }else if(f.command==50031){
                const auto m=s::decode_message(w.schema,"c2_g_lua_item_dialog",body,{1,2,3,4});check(bool(m),"gói chọn");
                const int id=int(std::get<I>((*m)[1].second.data));I choice=0;for(auto& [k,v]:*m)if(k==4)choice=std::get<I>(v.data);
                check(choice==-1,"mở rương bằng lựa chọn 1, gửi "+std::to_string(choice));
                take(id);if(const auto* i=d->item(id);i->opens.item)bag[i->opens.item]+=i->opens.count;else if(gives)++bag[gives];
                sync();frame(130);frame(50033);
            }else if(f.command==50058){
                const int id=std::stoi(f.body);
                for(const auto& r:d->recipe_list)if(r.id==id){
                    auto& pool=r.skill==1?gather:make;check(pool>=r.cost,"server không cho chế khi thiếu điểm");pool-=r.cost;
                    for(const auto& x:r.materials){check(bag[x.item]>=x.count,"đủ nguyên liệu");take(x.item,x.count);}
                    ++bag[r.products[0].item];
                }
                stats();sync();frame(130);frame(50059,f.body+":1:5");
            }else check(false,"gói lạ "+std::to_string(f.command));
        }
        if(bought<buyer.goals.size()){
            const auto& o=buyer.goals.back();check(o.offer.currency=="silver"||o.offer.currency=="bound_silver","chỉ mua bằng bạc");
            const int k=o.count-bag[o.offer.item];silver-=I(k)*o.offer.price;check(silver>=0,"không tiêu quá số bạc");
            bag[o.offer.item]=o.count;bought=buyer.goals.size();stats();sync();buyer.next=c::TickResult::done;   // Crafter thấy ở nhịp sau, sau khi túi đã đổi
        }
    }
    c::TickResult tick(){server();c::TickResult r{};const bool delivered=buyer.next==c::TickResult::done;text+=log([&]{r=w.tick(*crafter);});
        if(delivered)buyer.next=c::TickResult::working;
        server();return r;}
    bool spare(){bool r=false;text+=log([&]{r=w.with([&](c::GameIo& io){return crafter->spare_work(io);});});return r;}
    bool craft(int item,int count){bool r=false;text+=log([&]{r=crafter->craft({item,count,"army"});});return r;}
    std::string why(){return crafter->status().reason;}
    c::TickResult run(int limit=200){for(int i=0;i<limit;++i)if(auto r=tick();r!=c::TickResult::working)return r;return c::TickResult::working;}
    // Làm hết việc lúc rảnh, như hoạt động farm gọi.
    int idle(int rounds=400){int k=0;while(k<rounds&&spare()){++k;const auto r=run();check(r==c::TickResult::done||r==c::TickResult::idle,"việc lúc rảnh không bao giờ báo lỗi: "+why()+"\n"+text);}return k;}
};

static void drink(){
    Bot b;b.bag={{16001,3},{16005,2}};b.enter();
    check(b.spare()&&b.run()==c::TickResult::done,"uống hết bình");
    check(b.gather==30&&b.make==20&&b.bag.empty()&&b.clicks.used==5,"mỗi lần một bình, theo nhịp chung");
    check(b.w.recorded("economy.drink",{"item=16005","before-count=1"}),"ghi ý định uống");
    check(has(b.text,"craft=DRINK item=16001 gather=10 make=0 today=3 limit=0")&&has(b.text,"craft=POINTS gather=30 make=20 skills="),"nhật ký uống và điểm: "+b.text);
}
static void daily(){
    Bot b;b.bag={{508,6}};b.enter();b.day(10*kDay+5);
    b.idle();check(b.bag[508]==4&&b.w.count(160)==2,"bình có trần: dừng đúng 2 bình");
    b.day(11*kDay-1);b.idle();check(b.w.count(160)==2,"cùng ngày: không uống nữa");
    b.used.clear();b.day(11*kDay);b.idle();check(b.bag[508]==2&&b.w.count(160)==4,"sang ngày máy chủ: uống tiếp 2 bình");
    // Bot khởi động lại giữa ngày thì đếm từ 0: server không trừ bình nữa, thôi tới ngày hôm sau.
    Bot x;x.bag={{508,3}};x.used={{508,2}};x.enter();x.day(10*kDay);x.idle();
    check(x.bag[508]==3&&x.w.count(160)==1,"server không cho uống: thử một lần rồi thôi");
    x.used.clear();x.day(11*kDay);x.idle();check(x.bag[508]==1,"hôm sau uống lại được");
}
static void open(){
    Bot b;b.bag={{301,1}};b.enter();
    check(b.craft(265,2)&&b.run()==c::TickResult::done&&b.bag[265]==10&&!b.bag.contains(301),"có rương trong túi thì mở, không chế");
    check(b.w.count(160)==1&&b.w.count(50031)==1&&b.w.count(50058)==0,"dùng rương rồi chọn một lần");
    check(b.w.recorded("economy.open",{"item=301","before-count=1","got=265","got-before=0"})&&has(b.text,"craft=OPEN item=301 got=265 count=10"),"ghi ý định và nhật ký mở");
    Bot x;x.bag={{301,1}};x.uses=false;x.enter();
    check(x.craft(265,2)&&x.run()==c::TickResult::failed&&x.w.count(160)==2,"server không mở: thử lại một lần rồi thôi");
}
static void stock(){
    Bot b;b.gather=b.make=100;b.silver=5000;b.enter();
    b.idle(2);check(b.bag[265]==10&&b.bag[275]==10,"chế sẵn mỗi món một lượt");
    check(b.gather==90&&b.make==90&&b.silver==4900,"tốn đúng điểm và bạc");
    check(has(b.text,"craft=STOCK item=265 count=2")&&!has(b.text,"craft=PRACTICE"),"nhật ký chế sẵn");
    check(!b.spare(),"đủ món, đủ nghề: không luyện thêm");
}
static std::shared_ptr<Data> tier2(){auto d=data();auto q=d->quest_list[7378];q.id=7379;q.target_items={{266,2}};d->quest_list[7379]=q;return d;}
static void practice(){
    Bot b(tier2());b.gather=b.make=30;b.silver=5000;b.bag={{265,2},{275,2}};b.enter();
    check(b.idle()==6&&b.gather==0&&b.make==0&&b.bag[301]==6,"luyện nghề 6 bằng rương 301 tới khi hết điểm");
    check(has(b.text,"craft=PRACTICE skill=6 level=1 recipe=1296")&&has(b.text,"craft=WAIT reason=points need=5 have=0"),"nhật ký luyện và chờ điểm: "+b.text);
    Bot full(tier2());full.gather=full.make=30;full.silver=5000;full.bag={{265,2},{275,2}};full.slots=7;full.enter();   // 2 món, còn 5 ô
    check(!full.spare()&&full.w.sent.empty()&&has(full.text,"craft=WAIT reason=slots need=6 have=5"),"thiếu ô thì không luyện: "+full.text);
    full.slots=8;full.enter();check(full.spare(),"đủ ô thì luyện");
}
static void refuse(){
    auto said=[](Bot& b,int item,const std::string& want){
        check(!b.craft(item,2),"từ chối: "+want);check(b.why()==want,"đúng câu: "+b.why());check(b.w.sent.empty()&&b.buyer.goals.empty(),"không gửi gì");
    };
    {Bot b;b.skills={{1,20},{6,20}};b.gather=40;b.make=12;b.silver=5000;b.enter();said(b,266,"thiếu hoạt lực: cần 40, có 12");}
    {Bot b;b.skills={{1,20},{6,20}};b.gather=1;b.make=40;b.silver=5000;b.enter();said(b,266,"thiếu tinh lực: cần 40, có 1");}
    {Bot b;b.skills={{6,14}};b.gather=b.make=99;b.silver=5000;b.enter();said(b,266,"cần nghề Vũ khí cấp 20, đang 14");check(has(b.text,"craft=WAIT reason=skill need=20 have=14"),"nhật ký thiếu nghề");}
    {Bot b;b.gather=b.make=99;b.silver=20;b.enter();said(b,265,"thiếu 50 bạc thường");check(b.crafter->silver_short()==0,"nhiệm vụ không tự xin đổi bạc");}
    {Bot b;b.gather=b.make=99;b.silver=70;b.enter();check(b.craft(265,2)&&b.run()==c::TickResult::done,"làm nhiệm vụ chỉ giữ buy_gear_basic_reserve");}
    {   // Thiếu điểm mà có bình thì uống đúng loại trước.
        Bot b;b.bag={{16001,1},{16005,1}};b.gather=5;b.silver=5000;b.enter();
        check(b.craft(265,2)&&b.run()==c::TickResult::done&&b.bag[265]==10,"uống rồi chế");
        check(b.bag.contains(16001)&&!b.bag.contains(16005),"chỉ uống bình hoạt lực đang cần");
    }
}
// Thiếu bạc thường: Crafter báo số thiếu, Outfitter đổi ở Chủ Thương Hội, Crafter mua. Không gói nào dùng đồng.
static void silver(){
    auto d=data();c::QuestDef firm;firm.id=9001;firm.kind=int(c::QuestKind::firm);firm.accept_npc=800;d->quest_list[9001]=firm;
    d->spots={{6,800,{100,100}}};
    const auto extra=kOn+R"(,"mount_exchange":true,"mount_exchange_prestige_keep":20)";
    Bot b(d,extra);b.gather=b.make=100;b.silver=400;b.enter();
    check(!b.spare()&&b.crafter->silver_short()==650&&has(b.text,"craft=WAIT reason=silver need=1050 have=400"),"lúc rảnh giữ buy_gear_reserve, báo thiếu 650: "+b.text);
    Mover m;Buyer shop;World w;auto o=configured(e::make_outfitter(d,{m,shop}),extra);
    w.bind(6,100,100,50,1,1,0,60,30000,400);w.w().character.role.set(47,25);w.put({});w.npc(55,800,100,100);w.now+=20000;
    w.tick(*o);check(w.sent.empty(),"chưa có tín hiệu thiếu bạc: không đổi");
    g::OutfitSignals signal;signal.craft_silver=b.crafter->silver_short();o->set_signals(signal);
    w.w().character.role.set(5,51);w.tick(*o);
    for(auto [menu,choice]:std::vector<std::pair<std::vector<I>,I>>{{{1,2,2525,5,4},5},{{100,200,300,400,500,4},100}}){
        w.menu(*o,55,menu);const auto want=w.w().dialog_reply(w.schema,{5,55,{}},choice,-1);check(bool(want),"gói mẫu");
        w.tick(*o);w.tick(*o);check(w.sent.back().body==std::string(want->body.begin(),want->body.end()),"chọn đúng "+std::to_string(choice));
    }
    check(w.recorded("economy.exchange",{"amount=10000","before-silver=400"}),"đổi một phần 10.000");
    w.w().character.role.set(7,10400);w.w().character.role.set(41,20000);
    const auto text=log([&]{w.tick(*o);});check(has(text,"main-outfit=EXCHANGED amount=10000"),"nhật ký đổi bạc: "+text);
    // Đổi bạc xong thì mua trong cùng phiên, cả hai đều chọn lựa chọn ở lượt thứ hai: mã ý định vẫn phải khác nhau.
    d->offer_list[0].selections={31};d->spots.push_back({6,700,{100,100}});w.npc(56,700,100,100);
    auto real=configured(e::make_buyer(d,{m}),extra);w.observe(*real,130);w.now+=20000;
    check(real->buy({d->offer_list[0],1,0,true,"x"}),"Buyer thật nhận mua");w.tick(*real);
    w.menu(*real,56,{-31});w.tick(*real);w.tick(*real);
    int selects=0;for(const auto& row:w.started)selects+=row.starts_with("economy.shop-select;");
    check(selects==2,"Outfitter chọn một lần, Buyer chọn một lần: "+std::to_string(selects));
    auto ids=w.ids;std::sort(ids.begin(),ids.end());check(std::adjacent_find(ids.begin(),ids.end())==ids.end(),"mã ý định không trùng");
    b.silver=10400;b.stats();b.frame(130);check(b.crafter->silver_short()==0,"đủ bạc: thôi báo thiếu");
    b.idle(2);check(b.bag[265]==10&&b.buyer.goals.size()==2,"mua nguyên liệu rồi chế");
    for(const auto& goal:b.buyer.goals)check(goal.offer.currency=="silver","mua bằng bạc thường, không bằng đồng");
}
static void no_exchange(){
    auto d=data();c::QuestDef firm;firm.id=9001;firm.kind=int(c::QuestKind::firm);firm.accept_npc=800;d->quest_list[9001]=firm;d->spots={{6,800,{100,100}}};
    for(const auto& off:{std::string(R"("army_craft":false)"),kOn+R"(,"mount_exchange":false)",kOn+R"(,"mount_exchange_prestige_keep":25)"}){
        Mover m;Buyer shop;World w;auto o=configured(e::make_outfitter(d,{m,shop}),off);
        w.bind(6,100,100,50,1,1,0,60,30000,400);w.w().character.role.set(47,25);w.put({});w.npc(55,800,100,100);w.now+=20000;
        g::OutfitSignals signal;signal.craft_silver=650;o->set_signals(signal);
        for(int i=0;i<4;++i)w.tick(*o);
        check(w.started.empty(),"không đổi bạc: "+off);
    }
    // Giữ uy danh đủ mức nhận nhiệm vụ Thương Hội (KiemTheMobile#388): 25 uy danh, mức vào 25, đổi một phần là tụt.
    for(const bool on:{true,false}){
        d->firm_def=c::FirmDef{50,25,40,{}};
        Mover m;Buyer shop;World w;auto o=configured(e::make_outfitter(d,{m,shop}),kOn+R"(,"mount_exchange":true,"mount_exchange_prestige_keep":20,"activity_firm":)"+(on?"true":"false"));
        w.bind(6,100,100,50,1,1,0,60,30000,400);w.w().character.role.set(47,25);w.put({});w.npc(55,800,100,100);w.now+=20000;
        g::OutfitSignals signal;signal.craft_silver=650;o->set_signals(signal);w.w().character.role.set(5,51);
        for(int i=0;i<4;++i)w.tick(*o);
        check(w.sent.empty()==on,on?"bật Thương Hội: giữ 25 uy danh":"tắt: chỉ giữ 20");
    }
}
// Rương luyện nghề thừa bán như đồ thừa khi túi sắp đầy; tắt army_craft thì không đụng.
static void sell(){
    const auto d=data();
    int slots=0;
    auto sold=[&](const std::string& extra){
        Mover m;Buyer shop;World w;auto o=configured(e::make_outfitter(d,{m,shop}),extra+R"(,"sell":true,"sell_where":"here")");
        g::OutfitSignals signal;signal.bag_slots=slots;o->set_signals(signal);
        w.bind(6,100,100,50,1,1,0,8,0,0);w.put({goods(1,265,2),goods(2,301),goods(3,301),goods(4,311),goods(5,2214,9)});w.now+=20000;
        for(int i=0;i<8;++i){
            w.tick(*o);
            if(w.count(129)==1)w.put({goods(1,265,2),goods(3,301),goods(4,311),goods(5,2214,9)});
            if(w.count(129)==2)w.put({goods(1,265,2),goods(4,311),goods(5,2214,9)});
        }
        std::vector<std::string> out;for(const auto& f:w.sent)if(f.command==129)out.push_back(f.body);return out;
    };
    check(sold(kOn)==std::vector<std::string>{"17:2","17:3"},"đủ món 265: bán cả hai rương 301, giữ rương 311 và nguyên liệu");
    check(sold(R"("army_craft":false,"sell_free_slots":5)").empty(),"tắt army_craft: không bán rương");
    check(sold(kOn+R"(,"sell_free_slots":0)").empty(),"chưa sắp đầy: chưa bán");
    slots=5;check(sold(kOn+R"(,"sell_free_slots":0)").size()==2,"hoạt động đang chờ dọn túi (KiemTheMobile#388): bán ngay");
}
// Lệnh bài, rương ngẫu nhiên (KiemTheMobile#438).
static void reward(){
    {   // Tắt army_craft vẫn làm. Lệnh bài trước, rương sau; rương ra lệnh bài thì dùng luôn.
        Bot b(data(),R"("army_craft":false)");b.gives=339;b.bag={{335,2},{339,1}};b.enter();b.day(10*kDay);
        check(b.spare()&&b.run()==c::TickResult::done,"làm hết việc: "+b.text);
        check(b.bag.empty()&&b.repute==180&&b.w.count(160)==5&&b.w.count(50031)==2,"hết túi, đủ danh vọng");
        check(b.text.find("reward=TOKEN item=339 points=60 today=1 limit=0")<b.text.find("reward=OPEN item=335 left=1"),"lệnh bài trước: "+b.text);
        check(std::any_of(b.w.started.begin(),b.w.started.end(),[](const auto& x){return x.starts_with("economy.reward;")&&has(x,"item=335;before-count=2");}),"ghi ý định");
        check(!b.spare(),"hết việc");
    }
    {   // Bạc: túi không có thêm món nào, rương mất là xong.
        Bot b;b.bag={{335,1}};b.enter();b.idle();check(b.bag.empty()&&has(b.text,"reward=OPEN item=335 left=0"),"rương ra bạc");
    }
    {   // Server đòi 6 ô trống.
        Bot b;b.slots=6;b.bag={{335,1}};b.enter();
        check(!b.spare()&&b.w.sent.empty()&&has(b.text,"reward=SKIP item=335 reason=slots left=1 free=5"),"thiếu ô thì để đó: "+b.text);
        const auto before=b.text.size();check(!b.spare()&&b.text.size()==before,"không ghi lặp");
        b.slots=7;b.enter();check(b.spare(),"đủ ô thì mở");
    }
    {   // Trần mỗi ngày của lệnh bài và của rương, sang ngày làm tiếp.
        Bot b;b.bag={{336,3},{338,3}};b.enter();b.day(10*kDay);b.idle();
        check(b.bag[336]==1&&b.bag[338]==1&&b.w.count(160)==4&&has(b.text,"reward=SKIP item=338 reason=limit"),"dừng đúng trần: "+b.text);
        b.used.clear();b.day(11*kDay);b.idle();check(b.bag.empty(),"hôm sau dùng nốt");
    }
    {   // Trần mỗi tuần.
        auto d=data();d->item_list[336].random_box={1,0,1};
        Bot b(d);b.bag={{336,2}};b.enter();b.day(10*kDay);b.idle();check(b.bag[336]==1,"một rương mỗi tuần");
        b.day(13*kDay);b.idle();check(b.bag[336]==1,"cùng tuần: chưa mở");
        b.day(14*kDay);b.idle();check(!b.bag.contains(336),"sang tuần: mở tiếp");
    }
    {   // Server không dùng: một lần rồi thôi tới hôm sau, không báo hỏng.
        Bot b;b.uses=false;b.bag={{335,2},{338,1}};b.enter();b.day(10*kDay);b.idle();
        check(b.w.count(160)==2&&!b.spare()&&has(b.text,"reward=SKIP item=335 reason=refused"),"mỗi món thử một lần: "+b.text);
        b.uses=true;b.day(11*kDay);b.idle();check(b.bag.empty(),"hôm sau thử lại được");
    }
    {   // Giữ lệnh bài phải nộp cho Thương Hội (KiemTheMobile#388): chỉ dùng phần dư; tắt hoạt động thì dùng hết.
        auto d=data();d->firm_def=c::FirmDef{40,50,40,{}};
        c::QuestDef q;q.id=8010;q.kind=int(c::QuestKind::firm);q.min_level=40;q.target=c::QuestTarget::transfer_item;q.target_count=3;q.target_items={{339,3}};d->quest_list[8010]=q;
        Bot b(d,R"("army_craft":false,"activity_firm":true)");b.bag={{339,4}};b.enter();b.day(10*kDay);b.idle();
        check(b.bag[339]==3&&has(b.text,"reward=SKIP item=339 reason=firm"),"giữ ba cái: "+b.text);
        Bot off(d,R"("army_craft":false,"activity_firm":false)");off.bag={{339,4}};off.enter();off.day(10*kDay);off.idle();check(off.bag.empty(),"tắt Thương Hội: dùng hết");
    }
    {   // Chưa vào phái thì chưa dùng lệnh bài; tắt khóa thì để nguyên.
        Bot b;b.faction=0;b.bag={{338,1}};b.enter();check(!b.spare(),"chưa vào phái");
        Bot off(data(),kOn+R"(,"use_rewards":false)");off.bag={{335,1},{338,1}};off.enter();check(!off.spare()&&off.w.sent.empty(),"tắt use_rewards");
    }
}
// army_craft tắt: đúng như trước. Không uống, không mở, không việc lúc rảnh; chế thì theo luật cũ, câu cũ.
static void off(){
    for(const auto& extra:{std::string(),kOn+R"(,"craft_allow_cost":false)"}){
        Bot b(data(),extra);b.bag={{16001,3},{301,1},{2214,5}};b.gather=b.make=100;b.silver=5000;b.enter();b.day(10*kDay);
        check(!b.spare()&&b.crafter->silver_short()==0,"không có việc lúc rảnh");
        for(int i=0;i<5;++i)check(b.tick()==c::TickResult::idle,"đứng yên");
        check(!b.craft(265,2)&&b.why()=="no recipe for item 265 at current life skill level","không mở rương, câu cũ: "+b.why());
        check(b.w.sent.empty()&&!has(b.text,"craft=POINTS"),"không gửi gì");
    }
    Bot b(data(),"");b.bag={{2214,1}};b.enter();   // craft_allow_cost mặc định bật, 0 điểm: vẫn gửi như trước, server quyết
    check(b.craft(301,1),"tắt army_craft: không kiểm điểm trước");
    log([&]{b.w.tick(*b.crafter);b.w.tick(*b.crafter);});check(b.w.count(50058)==1,"gửi 50058 như trước");
}
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"drink",&drink},{"daily",&daily},{"open",&open},{"stock",&stock},{"practice",&practice},{"refuse",&refuse},
                         {"silver",&silver},{"no-exchange",&no_exchange},{"sell",&sell},{"reward",&reward},{"off",&off}})
        try{run();std::cout<<"craft-flow "<<name<<"=PASS\n";}
        catch(const std::exception& x){++bad;std::cerr<<"craft-flow "<<name<<"=FAIL "<<x.what()<<"\n";}
    std::cout<<"craft-flow checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
