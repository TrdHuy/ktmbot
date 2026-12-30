// KiemTheMobile#243: mua, mặc, cường hóa nhiều món thì làm xong hết rồi mới quay lại nhiệm vụ. Bộ não và Outfitter thật;
// Buyer, server và hoạt động (mỗi lần được tick là bắt đầu đi tới NPC nhiệm vụ) là bản giả. Chuỗi tái hiện worker.log
// 25/12/2026 13:05:32 (ktte76029c): mua áo 3154, mặc, bỏ đi tới NPC 497, quay lại đúng tiệm 6778 mua nón 3401.
// Mã vật phẩm, NPC, map chỉ là dữ liệu test. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../economy/contract/economy.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
using Log=std::vector<std::string>;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
static s::Value n(I v){return s::Value{v};}
static std::string join(const Log& log){std::string o;for(const auto& x:log)o+=(o.empty()?"":" | ")+x;return o;}

struct Data final : c::GameData {
    std::string sha=std::string(64,'a');std::vector<c::Gate> none;std::map<int,c::MapInfo> maps;
    std::map<int,c::ItemDef> list;std::vector<c::ShopOffer> sales;std::vector<c::NpcService> service;std::vector<c::NpcSpot> spots;
    c::EquipValueTable table;c::AttackSkill attack{1,200,0};
    Data(){
        auto& m=maps[6];m.id=6;m.type="village";m.allow_attack=true;m.width=m.height=640;m.cell=20;m.cols=m.rows=32;m.walkable.assign(32*32,1);
        auto gear=[&](int id,int detail,int shop,int offer,int npc){
            c::ItemDef d;d.id=id;d.genre=1;d.detail=detail;d.category=1;d.level=3;d.value=1;d.price=1;
            c::ItemBasicProp p;p.name="damage_series_resist";p.min={11,-1,-1};p.max={15,-1,-1};d.basic={p};list[id]=d;
            c::ShopOffer o;o.map=6;o.npc=npc;o.shop=o.tab=shop;o.offer=offer;o.item=id;o.price=1;o.currency="silver";o.selections={19};
            sales.push_back(o);
        };
        gear(3154,3,10,228,6778);gear(3401,9,12,478,6778);gear(3144,6,76,1949,6779);   // áo, nón cùng tiệm; phù tiệm khác
        table.type_rate={{1,400},{3,100},{6,150},{9,100}};table.level_rate={{1,100},{3,200}};table.enhance_value={{1,400},{2,400}};
        c::ItemDef mace;mace.id=10;mace.genre=1;mace.detail=1;mace.category=16;mace.level=3;mace.value=100;mace.price=20;list[10]=mace;
        c::ItemDef stone;stone.id=184;stone.genre=18;stone.detail=stone.particular=1;stone.value=360;stone.price=1;list[184]=stone;
        c::NpcService forge;forge.kind=c::NpcServiceKind::enhance;forge.npc=3574;forge.map=6;service={forge};
        spots={{6,3574,{400,400}}};
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{std::vector<c::NpcSpot> o;for(auto& x:spots)if(x.npc==npc)o.push_back(x);return o;}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int item)const override{std::vector<c::ShopOffer> o;for(auto& x:sales)if(x.item==item)o.push_back(x);return o;}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    std::vector<c::NpcService> services(c::NpcServiceKind k)const override{std::vector<c::NpcService> o;for(auto& x:service)if(x.kind==k)o.push_back(x);return o;}
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
    std::vector<c::ItemDef> items()const override{std::vector<c::ItemDef> o;for(auto& [id,d]:list)o.push_back(d);return o;}
    c::EquipValueTable equip_values()const override{return table;}
};

static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& bot_layer){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},
                                     {"bot:bot","bots/bot.json",bot_layer}};
    auto r=c::merge_behavior(schema,layers);
    check(r.ok(),"config hành vi hợp lệ: "+bot_layer);
    return r.config;
}

struct Item { I db,item,slot=-1,forge=0; };
struct Shared {
    std::uint64_t now=1000;
    Log log;
    std::vector<Item> bag;I next_db=100,silver=100000;int slots=60;
    std::uint64_t walk_until=0;
    bool shop_open=true;       // false: Buyer đứng không mãi (NPC không bán, thiếu tiền giữa chừng)
    std::function<void()> on_stall;
};
template<class Base> struct Quiet : Base {
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
};
// Mua mất 1 giây như log (mở tiệm, chọn, mua); thật thì Mover đi tới NPC trước đó.
struct FakeBuyer final : Quiet<g::Buyer> {
    Shared& w;std::optional<g::PurchaseGoal> goal;std::uint64_t done_at=0;explicit FakeBuyer(Shared& x):w(x){}
    bool buy(const g::PurchaseGoal& x)override{goal=x;done_at=w.now+1000;w.log.push_back("tiệm "+std::to_string(x.offer.npc)+" "+std::to_string(x.offer.item));return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{
        if(!goal)return c::TickResult::idle;
        if(!w.shop_open){if(w.on_stall){w.on_stall();w.on_stall=nullptr;}return c::TickResult::working;}
        if(w.now<done_at)return c::TickResult::working;
        w.bag.push_back({w.next_db++,goal->offer.item});w.silver-=goal->offer.price;goal.reset();
        return c::TickResult::done;
    }
    c::CapabilityStatus status()const override{return {goal&&w.shop_open,"Buyer giả"};}
};
struct FakeCrafter final : Quiet<g::Crafter> {
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
// Hoạt động: có lượt là đi 18 giây tới NPC nhiệm vụ, đang đi thì bận.
struct Walker final : Quiet<g::Activity> {
    Shared& w;std::string id_="army";explicit Walker(Shared& x):w(x){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo&)override{
        if(w.now>=w.walk_until){w.walk_until=w.now+18000;w.log.push_back("đi NPC 497");}
        return c::TickResult::working;
    }
    c::CapabilityStatus status()const override{return {w.now<w.walk_until,""};}
};
// Hoạt động mở một ý định loại op, hết giờ thì đóng "chưa rõ" rồi đứng yên, như các con hết giờ mà chơi tiếp.
struct Prober final : Quiet<g::Activity> {
    Shared& w;std::string op,id_="army";std::optional<c::ProtocolRequest> request;bool done=false;
    Prober(Shared& x,std::string o):w(x),op(std::move(o)){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo& io)override{
        if(done)return c::TickResult::idle;
        if(!request){
            request=c::ProtocolRequest{io.view.session,op,"probe-1",io.now_ms+200,true};
            check(io.start(*request,"map=6;x=1;y=2;task=5;item=184;have=0;materials=777*0"),"nhật ký nhận ý định "+op);
        }else if(io.now_ms>=request->deadline_monotonic_ms){
            check(io.finish({*request,c::RequestPhase::indeterminate,false,false},io.view.session,"timed out",false),"đóng chưa rõ "+op);
            done=true;w.log.push_back("hết giờ");
        }
        return c::TickResult::working;
    }
    c::CapabilityStatus status()const override{return {request&&!done,""};}
};
// Hoạt động gửi một gói nhặt (150) rồi đứng yên, như Looter; gói đi qua io.send của bộ não nên vào đồng hồ chung.
struct Picker final : Quiet<g::Activity> {
    Shared& w;std::string id_="army";bool sent=false;explicit Picker(Shared& x):w(x){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo& io)override{if(!std::exchange(sent,true))check(io.send(150,{}),"gửi gói nhặt");return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct Party final : Quiet<g::Capability> {
    unsigned& ticks;explicit Party(unsigned& t):ticks(t){}
    c::TickResult tick(c::GameIo&)override{++ticks;return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct Gifts final : Quiet<g::Capability> {   // quà hằng ngày (KiemTheMobile#386): nhớ các nhịp được hỏi
    Shared& w;std::vector<std::uint64_t>& at;Gifts(Shared& x,std::vector<std::uint64_t>& t):w(x),at(t){}
    c::TickResult tick(c::GameIo&)override{at.push_back(w.now);return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct Rig {
    std::vector<std::uint64_t> gifts;
    Shared w;unsigned party=0;bool server_equips=true;unsigned sits=0;
    std::uint64_t silent_from=0;               // khác 0: từ lúc này không còn nghe server
    // Đồng hồ của server (LastPickUpDropItemTicks): mỗi gói 131, 150 tới lúc nào. delays: {nhịp gửi còn chạy thêm bao lâu trước
    // khi gói rời máy, đường truyền chậm bao lâu} của từng gói theo thứ tự; hết danh sách thì tới ngay.
    std::vector<std::pair<int,int>> delays;std::uint64_t mark=0;unsigned too_fast=0;
    bool arrive(std::uint64_t gap){
        std::pair<int,int> d{};if(!delays.empty()){d=delays.front();delays.erase(delays.begin());}
        w.now+=std::uint64_t(d.first);
        const auto at=w.now+std::uint64_t(d.second);
        if(mark&&at<mark+gap){++too_fast;return false;}
        mark=at;return true;
    }
    int drop_equips=0;                         // số gói 131 kế tiếp server bỏ ("Thao tác quá nhanh!")
    int mute_talks=0;unsigned talks=0;         // số lần bấm NPC kế tiếp server chưa trả lời; tổng số lần bấm
    std::pair<I,I> last_equip{};               // món (db) và vị trí của gói 131 cuối
    std::string open;Log closed,receipts;unsigned refused=0;   // nhật ký như Store: một ý định chưa đóng mỗi lúc
    std::shared_ptr<Data> data=std::make_shared<Data>();
    ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::unique_ptr<FakeBuyer> buyer;std::unique_ptr<c::Brain> brain;
    std::vector<std::pair<int,std::string>> out;std::vector<std::uint64_t> goods_at;
    explicit Rig(const std::string& extra="",const std::string& probe=""){
        schema=*s::build_schema({{"gift","int int int",{}},{"c2_g_lua_npcdialog","int int int gift %text",{}},{"equip_enhance","int *int int",{}},
                                 {"c2_g_sprite_change_action","int int int int long",{}}});
        receiver.context.active=true;
        buyer=std::make_unique<FakeBuyer>(w);
        g::brain_detail::Children k;
        k.outfitter=[this](std::shared_ptr<const c::GameData> d,g::Mover& m,g::Buyer&,g::ClickClock* q){return g::economy::make_outfitter(std::move(d),{m,*buyer,q});};
        k.crafter=[](std::shared_ptr<const c::GameData>,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Crafter>{return std::make_unique<FakeCrafter>();};
        k.army=[this,probe](std::shared_ptr<const c::GameData>,g::quest::Ports)->std::unique_ptr<g::Activity>{if(probe=="nhặt")return std::make_unique<Picker>(w);if(!probe.empty())return std::make_unique<Prober>(w,probe);return std::make_unique<Walker>(w);};
        k.party=[this](std::shared_ptr<const c::GameData>,g::social::Ports)->std::unique_ptr<g::Capability>{return std::make_unique<Party>(party);};
        k.gifts=[this]()->std::unique_ptr<g::Capability>{return std::make_unique<Gifts>(w,gifts);};
        brain=g::brain_detail::make_brain({},data,k);
        brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_order":["army","main_quest"],"food_buy":false,"buy_gear_reserve":0,"buy_gear_basic_reserve":0,"trade_money":"bound_then_silver","sell":false)"+
                                            (extra.empty()?"":","+extra)+"}"));
    }
    void enter(int x=100,int y=100){
        receiver.world.bind({{1,n(17)},{3,n(0)},{4,n(0)},{5,n(35)},{12,n(6)},{13,n(x)},{14,n(y)},{16,n(100)},{17,n(100)},{18,n(100)},{20,n(100)},
            {25,n(w.slots)},{41,n(0)},{7,n(w.silver)},{45,n(0)},{51,n(1)},{10,n(0)},{15,n(0)},{9,n(0)}});
        sync();
    }
    void sync(){
        std::vector<s::Object> rows;
        for(const auto& b:w.bag)rows.push_back({{1,n(b.db)},{2,n(b.item)},{3,n(b.slot)},{4,n(b.forge)},{6,s::Value{std::string("1900-01-01 12:00:00")}},{7,n(0)},
                                                {9,n(1)},{10,n(1)},{11,n(b.db)}});
        check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi giả");
        receiver.world.character.role.set(7,w.silver);
    }
    template<class F> void with(F&& f){
        const c::CoreStateView view{id,&receiver.world,silent_from?silent_from:w.now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){
            if(!open.empty()){++refused;return false;}
            open=r.intent_id;return true;
        };
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            if(o.request.intent_id!=open)return false;
            if(o.phase==c::RequestPhase::indeterminate)return true;      // còn treo, chặn mọi ý định sau
            if(!o.server_observed||!o.postcondition_verified||receipt.empty())return false;
            closed.push_back(o.request.capability_id+(o.phase==c::RequestPhase::confirmed?" confirmed":" rejected"));receipts.push_back(receipt);open.clear();return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> b){out.push_back({command,std::string(b.begin(),b.end())});return true;};
        c::GameIo io{view,budget,receiver,schema,w.now,start,finish,send};
        f(io);
    }
    void observe(int command,const ktmcore::session::WorldEvent& ev={},const std::string& body=""){
        with([&](c::GameIo& io){brain->observe({command,s::Bytes(body.begin(),body.end())},ev,io);});
    }
    void answer_talk(){
        s::Object options;receiver.world.dialog.open({{5,902,{}},{},{},false,{}});
        ktmcore::session::WorldEvent ev;ev.dialog_row=s::Object{{1,n(5)},{2,n(902)},{4,s::Value{options}}};observe(50005,ev);
    }
    void wear(){for(auto& b:w.bag)if(b.db==last_equip.first)b.slot=last_equip.second;sync();observe(131);}
    // Server giả trả lời các gói của nhịp vừa rồi.
    void serve(){
        auto sent=std::move(out);out.clear();
        for(const auto& [command,body]:sent){
            if(command==131){
                goods_at.push_back(w.now);
                std::vector<I> f;std::istringstream in(body);for(std::string x;std::getline(in,x,':');)f.push_back(x.empty()?0:std::stoll(x));
                auto it=std::find_if(w.bag.begin(),w.bag.end(),[&](const Item& b){return b.db==f.at(2);});
                check(it!=w.bag.end(),"131 đúng món trong túi");
                w.log.push_back("mặc "+std::to_string(it->item));
                last_equip={f.at(2),f.at(4)};
                const bool in_time=arrive(1000);
                if(!in_time){}
                else if(drop_equips>0)--drop_equips;
                else if(server_equips)wear();
            }else if(command==150){
                if(arrive(700)){w.log.push_back("nhặt");w.bag.push_back({1,3154});sync();}
            }else if(command==50008){
                ++sits;
            }else if(command==50004){
                ++talks;
                if(mute_talks>0)--mute_talks;else answer_talk();
            }else if(command==50047){
                w.log.push_back("cường hóa");
                for(auto& b:w.bag)if(b.item==10)++b.forge;
                for(int k=0;k<4;++k){auto it=std::find_if(w.bag.begin(),w.bag.end(),[](const Item& b){return b.item==184;});if(it!=w.bag.end())w.bag.erase(it);}
                sync();observe(50047,{},"1");
            }
        }
    }
    // Nhịp 50 ms như worker thật.
    void run(std::uint64_t ms){
        for(const auto end=w.now+ms;w.now<end;){
            w.now+=50;sync();
            with([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không hỏng: "+brain->status().reason);});
            serve();
        }
    }
    bool until(const std::string& what,std::uint64_t ms){
        for(const auto end=w.now+ms;w.now<end;){run(50);if(!w.log.empty()&&w.log.back()==what)return true;}
        return false;
    }
};
static const std::string kWalk="đi NPC 497";

int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: outfit_turn_test <repo>/config\n";return 2;}
    g_config=argv[1];
    {   // Chuỗi trong log: áo, nón cùng tiệm 6778 rồi phù ở 6779, không lần nào đi NPC nhiệm vụ giữa chừng.
        Rig r;r.enter();
        check(r.until(kWalk,20000),"xong hết thì quay lại nhiệm vụ: "+join(r.w.log));
        check(r.w.log==Log{"tiệm 6778 3154","mặc 3154","tiệm 6778 3401","mặc 3401","tiệm 6779 3144","mặc 3144",kWalk},
              "mua và mặc hết rồi mới đi: "+join(r.w.log));
        check(r.goods_at.size()==3&&r.w.now-r.goods_at.back()<=100,"hết việc thì đi ngay, không chờ khoảng giãn");
        const auto shopping=std::ranges::count_if(r.gifts,[&](auto at){return at>1100&&at<=r.goods_at.back();});
        check(!r.gifts.empty()&&shopping==0,"đang mua, mặc dở thì không nhận quà: "+std::to_string(shopping));
        for(std::size_t i=1;i<r.goods_at.size();++i)check(r.goods_at[i]-r.goods_at[i-1]>=1000,"giữ khoảng 1000 ms giữa hai gói túi đồ");
    }
    {   // Túi sẵn nhiều món: mặc liền nhau, cách nhau đủ 1000 ms, không đi đâu giữa chừng.
        Rig r(R"("buy_gear":false)");r.w.bag={{1,3154},{2,3401},{3,3144}};r.enter();
        check(r.until(kWalk,20000)&&r.w.log.size()==4,"mặc ba món rồi mới đi: "+join(r.w.log));
        for(std::size_t i=1;i<r.goods_at.size();++i)check(r.goods_at[i]-r.goods_at[i-1]>=1000,"mặc cách nhau đủ 1000 ms");
    }
    {   // Cường hóa hai lần ở thợ rèn (50047 không thuộc khoảng túi đồ, chỉ chờ decision_ms của Outfitter).
        Rig r(R"("buy_gear":false,"buy_weapon":false,"enhance":true,"enhance_max":2)");
        r.w.bag={{1,10,3}};for(I i=0;i<8;++i)r.w.bag.push_back({50+i,184});
        r.enter(400,400);
        r.receiver.world.population.residents[902]=std::make_shared<ktmcore::state::Entity>(s::Object{{2,n(3574)},{5,n(400)},{6,n(400)}});
        check(r.until(kWalk,20000),"cường hóa xong thì đi: "+join(r.w.log));
        check(r.w.log==Log{"cường hóa","cường hóa",kWalk},"cường hóa liền tại chỗ: "+join(r.w.log));
    }
    {   // Hết tiền sau món đầu: đi làm nhiệm vụ ngay.
        Rig r;r.w.silver=1;r.enter();
        check(r.until(kWalk,20000)&&r.w.log==Log{"tiệm 6778 3154","mặc 3154",kWalk},"hết tiền thì đi: "+join(r.w.log));
        check(r.w.now-r.goods_at.back()<=100,"hết tiền không đứng chờ");
    }
    {   // Túi đầy: không mua, đi ngay.
        Rig r;r.w.slots=1;r.w.bag={{1,184}};r.enter();
        check(r.until(kWalk,1000)&&r.w.log.size()==1,"túi đầy thì đi: "+join(r.w.log));
    }
    {   // KiemTheMobile#277 (ktb01d764f1): mặc giày xong, món kế bị server bỏ vì "Thao tác quá nhanh!". Hết giờ chờ thì đối chiếu
        // với túi đồ của phiên, đóng ý định, mặc lại món đó rồi chơi tiếp.
        Rig r(R"("buy_gear":false,"reply_ms":3000)");r.w.bag={{1,3154},{2,3401},{3,3144}};r.enter();
        for(int i=0;i<200&&r.goods_at.empty();++i)r.run(50);
        r.drop_equips=1;
        check(r.until(kWalk,30000),"chơi tiếp sau khi bị từ chối: "+join(r.w.log)+" / "+join(r.closed));
        check(r.refused==0&&r.open.empty(),"không ý định nào treo hay bị nhật ký từ chối");
        check(r.goods_at.size()==4&&std::all_of(r.w.bag.begin(),r.w.bag.end(),[](const Item& b){return b.slot>=0;}),"thử lại đúng một lần, mặc đủ ba món: "+join(r.w.log));
        check(r.closed==Log{"economy.equip confirmed","economy.equip rejected","economy.equip confirmed","economy.equip confirmed"},"nhật ký: "+join(r.closed));
    }
    {   // ktb01d764f1: gói mặc đầu rời máy 34 ms sau đầu nhịp vì còn ghi kho, gói sau tới cách 0,966 giây nếu tính từ đầu nhịp.
        Rig r(R"("buy_gear":false)");r.w.bag={{1,3154},{2,3401},{3,3144}};r.delays={{34,0}};r.enter();
        check(r.until(kWalk,20000)&&r.too_fast==0&&r.goods_at.size()==3,"không gói nào tới sớm: "+std::to_string(r.too_fast)+", "+join(r.w.log));
    }
    {   // Vừa vào game, nhịp đầu chạy lâu 400 ms.
        Rig r(R"("buy_gear":false)");r.w.bag={{1,3154},{2,3401}};r.delays={{400,0}};r.enter();
        check(r.until(kWalk,20000)&&r.too_fast==0&&r.goods_at.size()==2,"nhịp đầu gửi trễ: "+std::to_string(r.too_fast)+", "+join(r.w.log));
    }
    {   // ktt521c663: nhặt rồi mặc ngay món đó; gói nhặt tới server chậm 117 ms, gói mặc tới ngay.
        Rig r(R"("buy_gear":false)","nhặt");r.delays={{0,117}};r.enter();
        check(r.until("mặc 3154",10000)&&r.w.log==Log{"nhặt","mặc 3154"}&&r.too_fast==0&&r.w.bag.front().slot>=0,"nhặt rồi mặc: "+std::to_string(r.too_fast)+", "+join(r.w.log));
    }
    {   // Gói mặc được làm muộn, sau khi ý định đã đóng: Outfitter xem lại túi, không mặc lần hai.
        Rig r(R"("buy_gear":false,"reply_ms":3000)");r.w.bag={{1,3154}};r.drop_equips=1;r.enter();
        for(int i=0;i<200&&r.closed.empty();++i)r.run(50);
        check(r.closed==Log{"economy.equip rejected"},"đóng khi hết giờ: "+join(r.closed));
        r.wear();
        check(r.until(kWalk,5000)&&r.w.log==Log{"mặc 3154",kWalk}&&r.refused==0,"kết quả tới muộn, không gửi lại: "+join(r.w.log));
    }
    {   // Thợ rèn không trả lời: đóng bằng lý do nói đúng sự thật, chơi tiếp. Hội thoại tới muộn không làm bot thao tác gì.
        Rig r(R"("buy_gear":false,"buy_weapon":false,"enhance":true,"enhance_max":2,"reply_ms":3000)");
        r.w.bag={{1,10,3}};for(I i=0;i<8;++i)r.w.bag.push_back({50+i,184});
        r.mute_talks=1;r.enter(400,400);
        r.receiver.world.population.residents[902]=std::make_shared<ktmcore::state::Entity>(s::Object{{2,n(3574)},{5,n(400)},{6,n(400)}});
        check(r.until(kWalk,20000)&&r.closed==Log{"economy.npc-open rejected"},"NPC im lặng thì đóng rồi chơi tiếp: "+join(r.closed));
        check(r.receipts.back().find("timed-out-no-asset=1")!=std::string::npos&&r.receipts.back().find("ended-with-session")==std::string::npos,"lý do: "+r.receipts.back());
        r.answer_talk();r.run(5000);
        check(r.w.log==Log{kWalk}&&r.talks==1&&r.refused==0&&r.open.empty(),"hội thoại tới muộn: không làm gì thêm: "+join(r.w.log));
    }
    // Phiên còn sống: bộ não chỉ đóng loại đã xét kết quả tới muộn. Đi bộ và các loại khác để con hoặc phiên sau quyết định.
    for(const auto& [op,closes]:std::vector<std::pair<std::string,bool>>{
            {"economy.npc-open",true},{"economy.shop-open",true},{"economy.shop-select",true},{"economy.buy",true},{"economy.craft",true},{"economy.drink",true},{"economy.open",true},
            {"b4.food.use",true},{"b1.potion.use",true},{"b1.loot.take",true},{"b1.recover.sit",true},{"b1.revive.town",true},
            {"main.quest.open",true},{"main.quest.offer",true},{"main.quest.accept",true},{"main.quest.turnin",true},
            {"main.quest.complete",true},{"main.quest.answer",true},{"main.quest.use-item",true},{"build.potential",true},{"build.skills",true},
            {"b1.move",false},{"b1.move.portal",false},{"movement.travel",false},{"b1.combat.cast",false},{"army.accept",false}}){
        Rig r(R"("buy_gear":false)",op);r.enter();
        check(r.until("hết giờ",3000),op+": hết giờ");
        check(r.open.empty()==closes&&r.closed.size()==std::size_t(closes),op+(closes?": phải đóng":": phải giữ treo")+", nhật ký: "+join(r.closed));
        for(const auto& receipt:r.receipts)check(receipt.find("ended-with-session")==std::string::npos,op+": phiên chưa chết: "+receipt);
    }
    {   // Server im lặng từ lúc gửi gói mặc: túi đồ đang có là cũ, không chứng minh được gì, ý định vẫn treo.
        Rig r(R"("buy_gear":false,"reply_ms":3000)");r.w.bag={{1,3154}};r.server_equips=false;r.enter();
        for(int i=0;i<200&&r.goods_at.empty();++i)r.run(50);
        check(r.goods_at.size()==1,"đã gửi gói mặc");
        r.silent_from=r.goods_at.front();
        for(int i=0;i<100;++i)r.run(50);
        check(r.closed.empty()&&!r.open.empty(),"không đóng khi không có bằng chứng: "+join(r.closed));
        r.silent_from=0;r.run(200);
        check(!r.closed.empty()&&r.closed.front()=="economy.equip rejected"&&r.refused==0,"nghe lại server thì đối chiếu, không treo mãi (#283): "+join(r.closed));
    }
    {   // Server bỏ gói mặc mãi: mỗi lần chờ tối đa reply_ms, thử ba lần rồi bỏ món đó trong phiên, làm tiếp rồi đi.
        Rig r(R"("reply_ms":3000)");r.server_equips=false;r.enter();
        check(r.until(kWalk,60000),"bị từ chối thì không kẹt: "+join(r.w.log));
        check(std::count(r.w.log.begin(),r.w.log.end(),"mặc 3154")==3&&r.refused==0,"thử ba lần rồi thôi: "+join(r.w.log));
    }
    {   // NPC không bán (Buyer đứng không mãi): bỏ từng món sau reply_ms cộng nhịp mua, rồi đi; không thử lại món đã bỏ.
        Rig r(R"("reply_ms":3000)");r.w.shop_open=false;r.enter();
        check(r.until(kWalk,40000),"tiệm không bán thì không kẹt: "+join(r.w.log));
        check(r.w.log==Log{"tiệm 6778 3154","tiệm 6778 3401","tiệm 6779 3144",kWalk},"mỗi món thử một lần: "+join(r.w.log));
    }
    {   // Hết tiền giữa lúc mua: bỏ lần mua, đi; có tiền lại (dịp town) thì vẫn mua món đó.
        Rig r(R"("reply_ms":3000)");r.w.shop_open=false;r.w.on_stall=[&]{r.w.silver=0;};r.enter();
        check(r.until(kWalk,10000)&&r.w.log==Log{"tiệm 6778 3154",kWalk},"hết tiền giữa chừng thì đi: "+join(r.w.log));
        r.w.shop_open=true;r.w.silver=1000;
        check(r.until("tiệm 6778 3154",20000),"có tiền lại thì mua tiếp món đó: "+join(r.w.log));
    }
    {   // Không có đường tới thợ rèn: Outfitter còn muốn việc nhưng không giữ lượt, nhiệm vụ vẫn chạy.
        Rig r(R"("buy_gear":false,"buy_weapon":false,"enhance":true)");
        r.w.bag={{1,10,3}};for(I i=0;i<8;++i)r.w.bag.push_back({50+i,184});
        auto& m=r.data->maps.at(6);for(int y=0;y<32;++y)for(int x=14;x<17;++x)m.walkable[std::size_t(y*32+x)]=0;
        r.enter();
        check(r.until(kWalk,2000),"không tới được thợ rèn thì làm nhiệm vụ: "+join(r.w.log));
    }
    {   // Trong lúc giữ lượt, các con đứng trước vẫn được hỏi mỗi nhịp.
        Rig r;r.enter();
        check(r.until("mặc 3154",5000),"mặc áo");r.run(50);
        const auto before=r.party;r.run(500);
        check(r.party-before==10&&r.w.log.back()=="mặc 3154","đang giữ lượt: tổ đội vẫn được tick, chưa làm gì khác");
    }
    {   // Yếu máu lúc đang giữ lượt: sống sót ngồi hồi máu ngay trong khoảng giữ; món kế tiếp phải đợi nó.
        Rig r(R"("sit_entry_settle_ms":0)");r.enter();
        check(r.until("mặc 3154",5000),"mặc áo");r.run(50);
        r.receiver.world.character.role.set(16,10);
        r.run(800);
        check(r.sits==1,"yếu máu: gói ngồi được gửi trong khoảng giữ lượt");
        r.run(3000);
        check(r.w.log.back()=="mặc 3154","đang ngồi hồi: chưa mua nón, chưa đi đâu: "+join(r.w.log));
    }
    std::cout<<"gameplay-outfit-turn=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-outfit-turn=FAIL "<<e.what()<<"\n";return 1;}}
