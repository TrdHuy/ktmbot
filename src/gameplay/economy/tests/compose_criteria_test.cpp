// Tiêu chí xong của contract ghép Huyền Tinh (KiemTheMobile#380, economy/AGENTS.md mục "Ghép Huyền Tinh"). Giá trị Huyền Tinh, bảng cường hóa
// và túi chép từ config server và DB của QA 175 ngày 29/12/2026; mã trong test không phải danh sách bot dùng.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
#include <algorithm>
#include <numeric>
#include <sstream>
using namespace fake;
namespace e=ktmbot::gameplay::economy;

static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(1,"village");d->add_map(87,"fight");d->gate_list={{87,1,{50,50},10,1,{60,60}}};
    const I value[]={100,360,1296,4665,16796,60466};   // cấp 1–6: 183–188 thường, 385–390 khóa
    for(int k=0;k<6;++k)for(auto [first,kind]:{std::pair{183,1},{385,114}}){
        c::ItemDef x;x.id=first+k;x.genre=18;x.detail=1;x.particular=kind;x.level=k+1;x.value=value[k];x.price=1;d->item_list[x.id]=x;
    }
    d->item_list[3403]=equip(3403,9,1,5,1);d->item_list[3177]=equip(3177,3,1,6,1);   // mũ, áo
    for(int i=0;i<60;++i){c::ItemDef junk;junk.id=7000+i;junk.genre=18;d->item_list[junk.id]=junk;}
    d->table.type_rate={{3,100},{9,100}};
    d->table.enhance_value={{1,400},{2,1000},{3,3000},{4,12000},{5,16000},{6,25000},{7,50000}};
    c::NpcService forge;forge.kind=c::NpcServiceKind::enhance;forge.npc=6790;forge.map=1;d->service_list={forge};
    d->spots={{1,6790,{400,400}}};
    return d;
}
static std::string only(const std::string& extra=""){
    return R"("equip":false,"sell":false,"enhance":true,"buy_gear_reserve":1000)"+(extra.empty()?"":","+extra);
}
// Túi của ktt521c663: 52 viên cấp 1, 9 viên cấp 2, 7 viên cấp 5, 3 viên cấp 6; mũ +6, áo +3. Thêm món khác cho đủ `used` ô.
static std::vector<s::Object> stuck(int used,int level1=52,I armor=3){
    std::vector<s::Object> rows{goods(1,3403,1,0,6),goods(2,3177,1,1,armor)};
    I db=100;auto add=[&](int item,int n){for(int i=0;i<n;++i)rows.push_back(goods(db++,item,1,-1,0,0));};
    add(385,level1);add(386,9);add(187,7);add(188,3);
    for(int i=0;int(rows.size())<used+2;++i)rows.push_back(goods(db++,7000+i));
    return rows;
}
static bool wants(World& w,g::Outfitter& o){return w.with([&](c::GameIo& io){return o.wants_turn(io);});}
static void layout(World& w){w.schema=*s::build_schema({{"c2_g_lua_npcdialog","int int int gift %text",{}},{"gift","int int int",{}},
    {"equip_enhance","int *int int",{}},{"crystal_stone_compose","*int int",{}}});}
static void at(World& w,int map,int x,int y,I bound=380000){layout(w);w.bind(map,x,y,57,3,1,0,100,bound,1471);w.now+=12000;w.npc(902,6790,400,400);}
// Đứng cạnh dã luyện: mở hội thoại rồi gửi gói tiếp theo.
static void talk(World& w,g::Outfitter& o){w.tick(o);w.menu(o,902,{});w.tick(o);w.tick(o);}

int main(){try{
    const auto d=data();
    {   // Báo giá đúng công thức server.
        const auto q=e::compose_quote(*d,std::vector<int>(46,385));
        check(q&&q->money==460&&q->low==185&&q->high==186&&q->high_percent==98,"46 viên cấp 1: 460 bạc, 98 % ra cấp 4, còn lại cấp 3");
        const auto exact=e::compose_quote(*d,{385,184,385,385,385,385,385,385,385,385});   // 9*100 + 360 = 1260
        check(exact&&exact->low==184&&exact->high==185&&exact->high_percent==96,"trộn viên khóa và thường: "+std::to_string(exact?exact->high_percent:-1));
        const auto same=e::compose_quote(*d,{386});check(same&&same->low==184&&same->high_percent==0,"đúng giá trị một viên: chắc chắn ra viên đó");
        check(!e::compose_quote(*d,{})&&!e::compose_quote(*d,{385,3403})&&!e::compose_quote(*d,{385,999}),"rỗng, lẫn món khác: không ghép");
        check(!e::compose_quote(*d,{188,188}),"từ cấp cao nhất: server không ghép");
    }
    {   // Chọn viên: nhiều ô nhất, viên ra không vượt 120 % của bước đang chờ.
        std::vector<e::CrystalSlot> bag;I db=1;
        for(auto [item,n]:{std::pair{188,3},{187,7},{386,9},{385,52}})for(int i=0;i<n;++i)bag.push_back({db++,item});
        const auto pick=e::crystals_to_compose(*d,bag,10800);
        check(pick.size()==46&&pick.front()==20&&std::is_sorted(pick.begin(),pick.end()),"46 viên cấp 1 (4.600 < 4.665): "+std::to_string(pick.size()));
        const auto high=e::crystals_to_compose(*d,bag,14400);
        I sum=0;for(auto x:high)sum+=d->item(bag[std::size_t(x-1)].item)->value;
        check(high.size()==61&&sum==8440,"bước 14.400 nhận viên cấp 5 (116 %): ghép hết viên nhỏ, không đụng viên cấp 5, 6");
        check(e::crystals_to_compose(*d,{{1,385}},10800).empty()&&e::crystals_to_compose(*d,{{1,186},{2,186}},10800).empty(),
              "một viên, hoặc toàn viên bằng viên trần: không ghép");
        check(e::crystals_to_compose(*d,bag,50).empty()&&e::crystals_to_compose(*d,{},10800).empty(),"bước quá rẻ hoặc không có viên: không ghép");
    }
    {   // Ca thật: túi 98/100, đứng cạnh dã luyện. Không cường hóa được món nào thì ghép.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only());at(w,1,400,400);
        w.put(stuck(98));talk(w,*o);
        check(w.count(50048)==1&&w.count(50047)==0,"gửi 50048, không gửi cường hóa");
        std::string dbs;for(int i=0;i<46;++i)dbs+=(i?"|":"")+std::to_string(100+i);
        const auto key="stone-dbs="+dbs;
        check(w.recorded("economy.compose",{"stones=46","money-type=0","before-balance=380000",key.c_str()}),"nhật ký ghi ví và từng viên: "+w.started.back());
        // Server xóa 46 viên, thêm một viên cấp 4: còn thừa ô, thôi ghép.
        auto after=stuck(98);std::erase_if(after,[](const s::Object& r){const auto db=std::get<I>(r[0].second.data);return db>=100&&db<146;});
        after.push_back(goods(900,186));w.put(after);w.w().character.role.set(41,379540);
        std::ostringstream said;auto* old=std::cout.rdbuf(said.rdbuf());w.observe(*o,50048,{},"1");w.tick(*o);std::cout.rdbuf(old);
        check(said.str().find("main-outfit=COMPOSED stones=46 money=460\n")!=std::string::npos,"ghi nhật ký: "+said.str());
        w.now+=60000;check(!wants(w,*o),"túi còn thừa ô thì không ghép nữa");
    }
    {   // Đủ đá để cường hóa thì cường hóa, không ghép.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only());at(w,1,400,400);
        w.put(stuck(99,76));talk(w,*o);check(w.count(50047)==1&&w.count(50048)==0,"76 viên cấp 1 và 9 viên cấp 2 (100 %): cường hóa trước");
    }
    {   // Ghép xong nhặt thêm thì lên được +4: hai viên cấp 4, một cấp 3, một cấp 2 là 101 %.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only());at(w,1,400,400);
        w.put({goods(1,3403,1,0,6),goods(2,3177,1,1,3),goods(10,186),goods(11,186),goods(12,185),goods(13,386)});
        talk(w,*o);check(w.recorded("economy.enhance",{"db=2","stones=4"}),"viên đã ghép dùng được cho bước đang kẹt");
    }
    {   // Điều kiện: ô trống, công tắc, tiền công.
        auto turn=[&](int used,const std::string& extra,I bound=380000,I silver=1471){
            Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(extra));at(w,1,400,400,bound);w.w().character.role.set(7,silver);
            w.put(stuck(used));return wants(w,*o);};
        check(turn(96,"")&&!turn(95,""),"chỉ ghép khi còn ít hơn sell_free_slots (5) ô trống");
        check(turn(95,R"("sell_free_slots":10)"),"theo sell_free_slots");
        check(!turn(98,R"("enhance":false)"),"enhance tắt: không ghép");
        check(!turn(98,"",1459,0)&&turn(98,"",1460,0),"tiền công 460 chỉ lấy từ bạc dư sau buy_gear_reserve 1000");
        check(turn(98,"",0,1471)&&!turn(98,R"("trade_money":"bound")",0,1471),"hết bạc khóa: dùng bạc thường khi trade_money cho");
    }
    {   // Ở bãi: còn ô thì không bỏ việc đi ghép; hết sạch ô thì đi, kể cả khi không có dịp.
        const std::string calm=R"("buy_gear_occasions":[])";
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(calm));at(w,87,100,100);
        w.put(stuck(98));check(!wants(w,*o),"còn hai ô: chưa đi");
        w.put(stuck(100));w.observe(*o,237);check(wants(w,*o),"hết ô: đi ghép");
        w.tick(*o);check(m.goals.size()==1&&m.goals[0].map==1,"tới dã luyện gần nhất");
        World x;Mover n;auto far=configured(e::make_outfitter(d,{n,b}),only(calm+R"(,"buy_gear_max_hops":0)"));at(x,87,100,100);
        x.put(stuck(100));check(!wants(x,*far),"dã luyện ngoài buy_gear_max_hops: không đi");
    }
    {   // Ghép chỉ để trống ô, không phải nâng sức mạnh: không giữ bot lại vì "còn nâng được".
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(R"("buy_gear_occasions":["weak"])"));at(w,87,100,100);
        w.put(stuck(98));(void)wants(w,*o);
        check(w.with([&](c::GameIo& io){return o->maxed(io);}),"maxed vẫn đúng khi chỉ còn việc ghép");
    }
    for(const char* answer:{"0",""}){   // Server từ chối hoặc im lặng: thôi tới phiên sau, bot không dừng.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only());at(w,1,400,400);
        w.put(stuck(98));talk(w,*o);check(w.count(50048)==1,"đã gửi");
        if(*answer){w.observe(*o,50048,{},answer);w.tick(*o);}else w.tick(*o,60000);
        w.now+=60000;check(!wants(w,*o)&&w.tick(*o)!=c::TickResult::failed&&w.count(50048)==1,std::string("không gửi lại sau trả lời \"")+answer+"\"");
        // Cường hóa vẫn chạy.
        w.put(stuck(99,76));w.observe(*o,237);check(wants(w,*o),"đủ đá thì vẫn cường hóa");
    }
#ifdef KTMBOT_COMPOSE_HUNGRY_CRITERIA
    {   // Thiếu thức ăn mà túi hết sạch ô: vẫn trả tiền công ghép. Còn ô, có hẹn, hoặc bạc dư không đủ thì không.
        struct Case{int used=100;bool appointment=false;I bound=380000,silver=1471;int level1=52;};
        auto sent=[&](Case k,int command=50048){
            Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only());at(w,1,400,400,k.bound);w.w().character.role.set(7,k.silver);
            g::OutfitSignals hungry;hungry.supplies_short=true;hungry.appointment=k.appointment;o->set_signals(hungry);
            w.put(stuck(k.used,k.level1));talk(w,*o);
            if(w.count(50048))check(w.recorded("economy.compose",{k.bound>=1460?"money-type=0":"money-type=1"}),"bạc khóa trước, rồi bạc thường");
            return w.count(command);};
        check(sent({})==1,"túi 100/100, thiếu thức ăn: ghép");
        check(sent({.used=99})==0,"còn một ô để mua thức ăn: giữ tiền như cũ");
        check(sent({.appointment=true})==0,"có hẹn với đội: không bỏ đi ghép");
        check(sent({.bound=1459,.silver=1459})==0&&sent({.bound=1460,.silver=0})==1&&sent({.bound=1459,.silver=1460})==1,"vẫn giữ buy_gear_reserve ở từng ví");
        check(sent({.level1=76},50047)==0&&sent({.level1=76})==1,"cường hóa vẫn bị khóa; đủ đá cường hóa cũng ghép để có ô");
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(R"("buy_gear_occasions":[])"));at(w,87,100,100);
        g::OutfitSignals hungry;hungry.supplies_short=true;hungry.appointment=true;o->set_signals(hungry);
        w.put(stuck(100));check(!wants(w,*o),"ở bãi, đang có hẹn: ở lại");
        hungry.appointment=false;o->set_signals(hungry);check(wants(w,*o),"hết hẹn: đi ghép ngay, không chờ nhịp tính lại");
        w.tick(*o);check(m.goals.size()==1&&m.goals[0].map==1,"tới dã luyện");
    }
#endif
    std::cout<<"compose_criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"compose_criteria=FAIL "<<ex.what()<<"\n";return 1;}}
