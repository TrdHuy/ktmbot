// KiemTheMobile#380, trọn vòng: túi 100/100 và hết thức ăn. Bộ não, Sống sót, Outfitter, Buyer, Mover thật với một server giả: bot tới tiệm,
// tay không, đi ghép Huyền Tinh ở Dã Luyện Đại Sư, có ô rồi quay lại mua được thức ăn. Túi và giá trị Huyền Tinh như
// economy/tests/compose_criteria_test.cpp; mã trong test chỉ là dữ liệu giả. Đối số 1: thư mục config/ của repo.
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
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
static s::Value n(I v){return s::Value{v};}
static s::Value str(std::string v){return s::Value{std::move(v)};}
constexpr int village=6,shop_npc=11,forge_npc=6790,food=128,stone=385,junk=7000;
constexpr I shop_actor=901,forge_actor=902,price=50;

struct Data final : c::GameData {
    std::string sha=std::string(64,'a');std::vector<c::Gate> none;c::MapInfo m;std::map<int,c::ItemDef> list;c::EquipValueTable table;
    Data(){
        m.id=village;m.type="village";m.width=9600;m.height=3200;m.cell=20;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);
        const I value[]={100,360,1296,4665,16796,60466};   // cấp 1–6: 183–188 thường, 385–390 khóa
        for(int k=0;k<6;++k)for(auto [first,kind]:{std::pair{183,1},{stone,114}}){
            c::ItemDef x;x.id=first+k;x.genre=18;x.detail=1;x.particular=kind;x.level=k+1;x.value=value[k];x.price=1;list[x.id]=x;
        }
        for(auto [id,detail]:{std::pair{3403,9},{3177,3}}){
            c::ItemDef x;x.id=id;x.genre=1;x.detail=detail;x.category=1;x.level=id==3403?5:6;x.value=1;x.price=20;list[id]=x;
        }
        for(int i=0;i<100;++i){c::ItemDef x;x.id=junk+i;x.genre=18;list[x.id]=x;}
        c::ItemDef f;f.id=food;f.genre=17;f.buff=100020;f.effects={{"lifegrow_v",15,1800000}};f.consumed=true;f.stack=50;list[food]=f;
        table.type_rate={{3,100},{9,100}};table.enhance_value={{1,400},{2,1000},{3,3000},{4,12000},{5,16000},{6,25000},{7,50000}};
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{return id==village?&m:nullptr;}
    std::vector<c::NpcSpot> npcs(int npc)const override{
        if(npc==shop_npc)return {{village,npc,{1500,1000}}};
        if(npc==forge_npc)return {{village,npc,{3000,1000}}};
        return {};
    }
    const std::vector<c::Gate>& gates()const override{return none;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return nullptr;}
    std::vector<c::ShopOffer> offers(int item)const override{
        if(item!=food)return {};
        c::ShopOffer o;o.map=village;o.npc=shop_npc;o.shop=o.tab=201;o.offer=821;o.item=food;o.price=price;o.currency="bound_silver";o.selections={31};
        return {o};
    }
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    std::vector<c::NpcService> services(c::NpcServiceKind k)const override{
        if(k!=c::NpcServiceKind::enhance)return {};
        c::NpcService f;f.kind=k;f.npc=forge_npc;f.map=village;return {f};
    }
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
    std::vector<c::ItemDef> items()const override{std::vector<c::ItemDef> o;for(const auto& [id,d]:list)o.push_back(d);return o;}
    c::EquipValueTable equip_values()const override{return table;}
};
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
// supply_retry_ms một giờ: mua được trong ca này thì chắc chắn không phải nhờ hết giờ chờ. Không dịp mua đồ: chỉ luật "hết sạch ô" cho đi ghép.
static std::shared_ptr<const c::BehaviorConfig> behavior(){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},
        {"bot:bot","bots/bot.json",R"({"activity_army":true,"activity_order":["army","main_quest"],"food_eat":false,"potion":false,"loot":false,
          "potential_auto":false,"skill_auto":false,"equip":false,"sell":false,"enhance":true,"buy_gear_reserve":1000,"buy_gear_occasions":[],
          "supply_retry_ms":3600000})"}};
    auto r=c::merge_behavior(schema,layers);check(r.ok(),"config hành vi hợp lệ");return r.config;
}
// Hoạt động giả: đang săn quái cho một nhiệm vụ. meet: đang có hẹn với đội.
struct Hunt final : g::Activity {
    std::string id_="army";unsigned ticks=0;bool meet=false;
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    bool meeting(const c::GameIo&)const override{return meet;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{g::ActivityFocus f;f.task=228;f.target=c::QuestTarget::kill_monster;return f;}
    c::TickResult tick(c::GameIo&)override{++ticks;return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct Rig {
    std::uint64_t now=1000;std::string open;unsigned refused=0;std::vector<int> wire;Hunt* hunt=nullptr;
    std::shared_ptr<Data> data=std::make_shared<Data>();ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<s::Object> bag;std::unique_ptr<c::Brain> brain;std::vector<std::pair<int,s::Bytes>> out;
    static s::Object row(I db,I item,I count=1,I at=-1,I forge=0){
        return {{1,n(db)},{2,n(item)},{3,n(at)},{4,n(forge)},{6,str("1900-01-01 12:00:00")},{7,n(0)},{9,n(count)},{10,n(1)},{11,n(at<0?db:-1)}};
    }
    static I of(const s::Object& r,int tag){for(const auto& [k,v]:r)if(k==tag)return std::get<I>(v.data);return 0;}
    explicit Rig(bool meet=false){
        schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},{"sprite_stop_move","int int int long int int",{}},
            {"gift","int int int",{}},{"c2_g_lua_npcdialog","int int int gift %text",{}},{"equip_enhance","int *int int",{}},{"crystal_stone_compose","*int int",{}}});
        receiver.context.active=true;
        g::brain_detail::Children k;
        k.outfitter=[](std::shared_ptr<const c::GameData> d,g::Mover& m,g::Buyer& b,g::ClickClock* x){return g::economy::make_outfitter(std::move(d),{m,b,x});};
        k.crafter=[](std::shared_ptr<const c::GameData> d,g::Buyer& b,g::ClickClock* x){return g::economy::make_crafter(std::move(d),{b,x});};
        k.army=[this,meet](std::shared_ptr<const c::GameData>,g::quest::Ports)->std::unique_ptr<g::Activity>{auto a=std::make_unique<Hunt>();hunt=a.get();hunt->meet=meet;return a;};
        brain=g::brain_detail::make_brain({},data,k);brain->set_behavior_config(behavior());
        receiver.world.bind({{1,n(17)},{3,n(0)},{4,n(1)},{5,n(57)},{12,n(village)},{13,n(1000)},{14,n(1000)},{16,n(100)},{17,n(100)},{18,n(100)},{19,n(100)},
            {20,n(100)},{21,n(100)},{25,n(100)},{41,n(380000)},{7,n(1471)},{45,n(3)},{47,n(0)},{48,n(0)},{50,n(12)},{51,n(1)},{54,s::Value{false}},{55,n(0)},
            {10,n(0)},{15,n(0)},{9,n(0)},{36,s::Value{s::List{}}}});
        for(auto [actor,npc,x]:{std::tuple{shop_actor,shop_npc,1500},{forge_actor,forge_npc,3000}})
            receiver.world.population.residents[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,n(actor)},{2,n(npc)},{5,n(x)},{6,n(1000)}});
        // 52 viên cấp 1, 9 cấp 2, 7 cấp 5, 3 cấp 6; mũ +6, áo +3 đang mặc. Thêm món khác cho đủ 100 ô.
        bag={row(1,3403,1,0,6),row(2,3177,1,1,3)};I db=100;
        for(auto [item,count]:{std::pair{stone,52},{stone+1,9},{187,7},{188,3}})for(int i=0;i<count;++i)bag.push_back(row(db++,item));
        put();fill(95);
        with([&](c::GameIo& io){check(brain->role_loaded(io),"tải role");});
        ktmcore::session::WorldEvent reload;reload.goods.reload=true;   // server ghi lại túi sau khi vào game (237)
        see(237,reload);
    }
    ktmcore::state::Entity& role(){return receiver.world.character.role;}
    void put(){check(receiver.world.goods.storage.replace(0,bag),"túi giả");}
    // Nhặt thêm món linh tinh cho đủ chừng đó ô.
    void fill(std::size_t slots){for(int i=int(bag.size());used()<slots;++i)bag.push_back(row(1000+i,junk+i));put();feed(116);}
    std::size_t used()const{return std::size_t(std::count_if(bag.begin(),bag.end(),[](const auto& r){return of(r,3)<0;}));}
    I held(int item)const{I k=0;for(const auto& r:bag)if(of(r,2)==item)k+=of(r,9);return k;}
    template<class F> void with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){if(!open.empty()){++refused;return false;}open=r.intent_id;return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            if(o.request.intent_id!=open)return false;
            if(o.phase==c::RequestPhase::indeterminate)return true;
            if(receipt.empty())return false;
            open.clear();return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> b){out.push_back({command,s::Bytes(b.begin(),b.end())});wire.push_back(command);return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};f(io);
    }
    void see(int command,const ktmcore::session::WorldEvent& ev){with([&](c::GameIo& io){brain->observe({command,{}},ev,io);});}
    void feed(int command,const std::string& text={}){
        s::Frame frame{command,s::Bytes(text.begin(),text.end())};const auto event=receiver.world.receive(frame,schema,true,I(now));
        with([&](c::GameIo& io){brain->observe(frame,event,io);});
    }
    void answer(int command,const s::Bytes& body){
        const std::string text(body.begin(),body.end());
        if(command==50004){
            // Bấm NPC: bot chỉ bấm được người đứng cạnh.
            const I who=role().number(13)<2250?shop_actor:forge_actor;const s::Value label=str("lựa chọn");
            s::Object options;if(who==shop_actor)options.emplace_back(-31,label);
            receiver.world.dialog.open({{5,who,{}},{{-31},{}},{},false,{}});
            ktmcore::session::WorldEvent ev;ev.dialog_row=s::Object{{1,n(5)},{2,n(who)},{4,s::Value{options}}};see(50005,ev);
        }else if(command==50006){
            receiver.world.shop.open({{2,n(201)},{3,s::Value{s::List{s::Value{s::Object{{1,n(821)},{2,n(food)}}}}}},{4,n(0)},{5,n(0)}});see(50032,{});
        }else if(command==128){   // "<role>:<offer>:<số lượng>:..."; ShopManager.BuyItem kiểm ô trống trước.
            std::istringstream in(text);std::string part;std::vector<I> f;while(f.size()<3&&std::getline(in,part,':'))f.push_back(std::stoll(part));
            check(f.size()==3&&f[1]==821&&used()<100,"gói mua đúng món, lúc túi còn ô: "+text);
            bag.push_back(row(2000,food,f[2]));put();role().set(41,role().number(41)-price*f[2]);
            feed(128,"0:"+std::to_string(role().number(41))+":821");
        }else if(command==50048){   // ComposeCrystalStone: xóa mọi viên, thêm một viên khóa, trừ bạc khóa rồi mới trả lời.
            const auto r=s::decode_message(schema,"crystal_stone_compose",body);check(bool(r),"gói ghép");
            I sum=0;std::vector<I> gone;
            for(const auto& [k,v]:*r)if(const auto* ids=std::get_if<s::List>(&v.data))for(const auto& x:*ids)gone.push_back(std::get<I>(x.data));
            std::erase_if(bag,[&](const auto& b){if(!std::ranges::count(gone,of(b,1)))return false;sum+=data->item(int(of(b,2)))->value;return true;});
            check(gone.size()>=2&&sum>0,"ghép các viên đang có");
            bag.push_back(row(3000,stone+3));put();role().set(41,role().number(41)-sum/10);
            feed(50048,"1");
        }
    }
    void run(std::uint64_t ms){
        for(const auto end=now+ms;now<end;){
            now+=50;with([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng: "+brain->status().reason);});
            auto sent=std::move(out);out.clear();for(const auto& [command,body]:sent)answer(command,body);
            feed(116);
        }
    }
    long count(int command)const{return std::count(wire.begin(),wire.end(),command);}
};

int main(int argc,char** argv){
    std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
    try{
        if(argc<2){std::cout.rdbuf(old);std::cerr<<"usage: compose_supply_test <repo>/config\n";return 2;}
        g_config=argv[1];
        const auto at=[&](const std::string& line){return log.str().find(line);};
        {   // Trọn vòng: tiệm (hụt vì túi đầy), dã luyện, ghép, rồi mua được. Sau đó về việc đang làm, không ghép hay mua thêm.
            Rig r;r.run(1000);r.fill(100);check(r.used()==100&&r.held(food)==0,"trên đường tới tiệm thì túi đầy 100/100, hết thức ăn");
            r.run(120000);
            const auto missed=at("main-supply=GIVE-UP item=128 reason=insufficient bag slots"),composed=at("main-outfit=COMPOSED stones="),bought=at("main-supply=BOUGHT item=128");
            check(missed<composed&&composed<bought&&bought!=std::string::npos,"hụt vì túi đầy, ghép, rồi mua được");
            check(r.count(50048)==1&&r.count(50047)==0&&r.count(128)==1,"ghép một lần, không cường hóa, mua một lần");
            check(r.held(food)==5&&r.used()<100,"đủ food_batch món, túi còn ô: "+std::to_string(r.used()));
            check(r.open.empty()&&r.refused==0,"không ý định nào treo hay bị từ chối");
            const auto ticks=r.hunt->ticks;const auto sent=r.wire.size();r.run(10000);
            check(r.hunt->ticks>=ticks+190&&r.wire.size()==sent,"xong thì về việc đang làm, không đi đâu nữa");
        }
        {   // Đang có hẹn với đội: không bỏ đi ghép; hết hẹn thì đi ngay và mua được.
            Rig r(true);r.run(1000);r.fill(100);r.run(60000);check(r.count(50048)==0&&r.held(food)==0&&r.role().number(13)<2000,"có hẹn: không tới dã luyện");
            r.hunt->meet=false;r.run(60000);check(r.count(50048)==1&&r.held(food)==5,"hết hẹn: ghép rồi mua được");
        }
        std::cout.rdbuf(old);std::cout<<"gameplay-compose-supply=PASS checks="<<checks<<"\n";return 0;
    }catch(const std::exception& e){std::cout.rdbuf(old);std::cerr<<"gameplay-compose-supply=FAIL "<<e.what()<<"\n"<<log.str()<<"\n";return 1;}
}
