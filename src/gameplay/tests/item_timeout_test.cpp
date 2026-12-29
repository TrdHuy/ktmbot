// KiemTheMobile#283: server bỏ im lặng lệnh dùng vật phẩm (160). Bộ não và Sống sót thật; gói server đi qua World thật của
// ktmcore. Server giả theo đúng hai nhánh im lặng đã thấy trên 175:
//   - nhân vật bị khống chế (ItemManager.UseItem, IsCanDoLogic; ktt3f74187 05:06:17, ktt521c663 05:07:39 ngày 26/12/2026);
//   - cách lần bấm trước dưới 500 ms (LastClickDialog; hai ca ngày 24/12/2026: nhận nhiệm vụ rồi ăn sau khoảng 0,4 giây).
// Mã vật phẩm, map chỉ là dữ liệu test. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../economy/contract/economy.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <ktmcore/session/pulse.hpp>
#include <algorithm>
#include <array>
#include <deque>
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
constexpr int food=128,bottle=100,mana=101;
constexpr I food_buff=100020,food_ms=1800000;

struct Data final : c::GameData {
    std::string sha=std::string(64,'a');std::vector<c::Gate> none;std::map<int,c::MapInfo> maps;std::map<int,c::ItemDef> list;
    Data(){
        auto& m=maps[56];m.id=56;m.type="fight";m.allow_attack=true;m.width=m.height=640;m.cell=20;m.cols=m.rows=32;m.walkable.assign(32*32,1);
        auto medicine=[&](int id,int buff,std::vector<c::ItemEffect> effects){
            c::ItemDef d;d.id=id;d.genre=17;d.buff=buff;d.effects=std::move(effects);d.consumed=true;d.stack=50;list[id]=d;};
        medicine(food,int(food_buff),{{"lifegrow_v",15,food_ms}});medicine(bottle,100021,{{"lifepotion_v",100,5000}});
        medicine(mana,100022,{{"manapotion_v",100,5000}});
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return nullptr;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
    std::vector<c::ItemDef> items()const override{std::vector<c::ItemDef> o;for(auto& [id,d]:list)o.push_back(d);return o;}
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
template<class Base> struct Quiet : Base {
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
};
struct QuietOutfit final : Quiet<g::Outfitter> {
    void set_signals(const g::OutfitSignals&)override{}
    bool wants_turn(const c::GameIo&)const override{return false;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct QuietCrafter final : Quiet<g::Crafter> {
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
// Hoạt động đang săn quái cho nhiệm vụ 228. reply: nhịp tới thì trả lời hội thoại (50006), như lúc nhận nhiệm vụ.
struct Hunt final : Quiet<g::Activity> {
    std::string id_="army";unsigned ticks=0;bool hunting=true,reply=false;
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{
        if(!hunting)return {};
        return g::ActivityFocus{228,c::QuestTarget::kill_monster,0,false,33};
    }
    c::TickResult tick(c::GameIo& io)override{
        ++ticks;
        if(std::exchange(reply,false)){check(io.send(50006,{}),"gửi trả lời hội thoại");hunting=true;}
        return c::TickResult::idle;
    }
    c::CapabilityStatus status()const override{return {false,""};}
};
struct Rig {
    std::uint64_t now=1000;
    std::map<int,I> bag;Hunt* hunt=nullptr;
    bool controlled=false,mute=false;                 // server: đang bị khống chế; bỏ mọi lệnh
    std::uint64_t click=0;                             // LastClickDialog
    std::uint64_t slow_ms=0,due=0;I slow_db=0;         // khác 0: server làm lệnh kế tiếp muộn chừng đó
    std::uint64_t stall=0;                             // tới lúc này server chưa xử lý gói nào
    std::deque<std::pair<int,s::Bytes>> inbox;         // server xử lý lần lượt: gói sau chờ gói trước xong
    bool lose_packets=false;unsigned sorts=0,lose_sorts=0,lost_sorts=0;   // đường truyền nghẽn: server làm xong mà mọi gói báo bị bỏ; số lần được hỏi cả túi, số lần trả lời bị bỏ
    bool lose_count=false;std::vector<std::uint64_t> asks;   // chỉ mất gói trừ món (131), hiệu ứng vẫn tới; lúc server nhận từng lần hỏi cả túi
    bool lose_pings=false;std::uint64_t beat=0;unsigned pings=0;   // không trả lời ping nữa; nhịp tim 60 giây; số ping đã trả lời
    std::vector<std::uint64_t> uses;unsigned dropped=0,eaten=0,refused=0;bool lose_receipts=false;
    std::string open;Log closed,receipts;              // nhật ký như Store: một ý định chưa đóng mỗi lúc
    std::shared_ptr<Data> data=std::make_shared<Data>();
    ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::unique_ptr<c::Brain> brain;std::vector<std::pair<int,s::Bytes>> out;
    explicit Rig(std::map<int,I> items,const std::string& extra=""):bag(std::move(items)){
        schema=*s::build_schema({{"cs_spr_use_goods","int *int",{}},{"g2_c_sprite_buff","int int int long long int int text",{}},
                                 {"g2_c_sprite_series_state","int int float int int int",{}},
                                 {"sprite_life_change_data","int int int int int int int",{}}});
        receiver.context.active=true;receiver.pulse.timing.enter(I(now));
        g::brain_detail::Children k;
        k.outfitter=[](std::shared_ptr<const c::GameData>,g::Mover&,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Outfitter>{return std::make_unique<QuietOutfit>();};
        k.crafter=[](std::shared_ptr<const c::GameData>,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Crafter>{return std::make_unique<QuietCrafter>();};
        k.army=[this](std::shared_ptr<const c::GameData>,g::quest::Ports)->std::unique_ptr<g::Activity>{auto a=std::make_unique<Hunt>();hunt=a.get();return a;};
        brain=g::brain_detail::make_brain({},data,k);
        brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_order":["army","main_quest"],"food_buy":false,"loot":false,"reply_ms":3000,"potion_reply_ms":3000)"+
                                            (extra.empty()?"":","+extra)+"}"));
        receiver.world.bind({{1,n(17)},{3,n(0)},{4,n(0)},{5,n(35)},{12,n(56)},{13,n(100)},{14,n(100)},{16,n(100)},{17,n(100)},{18,n(100)},{19,n(100)},
            {20,n(100)},{21,n(100)},{25,n(60)},{41,n(0)},{7,n(0)},{45,n(0)},{51,n(1)},{10,n(0)},{15,n(0)},{9,n(0)},{36,s::Value{s::List{}}}});
        std::vector<s::Object> rows;
        for(const auto& [item,count]:bag)rows.push_back({{1,n(9000+item)},{2,n(item)},{3,n(-1)},{4,n(0)},{7,n(0)},{9,n(count)},{10,n(1)},{11,n(item)}});
        check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi giả");
        // Server ghi lại túi (237) sau khi bot đã vào game, tức sau nhịp đầu: thấy gói này thì Sống sót thôi chờ túi.
        hunt->hunting=false;with([&](c::GameIo& io){(void)brain->tick(io);});hunt->hunting=true;
        ktmcore::session::WorldEvent reload;reload.goods.reload=true;
        with([&](c::GameIo& io){brain->observe({237,{}},reload,io);});
    }
    template<class F> void with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){
            if(!open.empty()){++refused;return false;}
            open=r.intent_id;return true;
        };
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            if(o.request.intent_id!=open)return false;
            if(o.phase==c::RequestPhase::indeterminate)return true;
            if(!o.server_observed||!o.postcondition_verified||receipt.empty())return false;
            closed.push_back(o.phase==c::RequestPhase::confirmed?"confirmed":"rejected");receipts.push_back(receipt);open.clear();return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> b){out.push_back({command,s::Bytes(b.begin(),b.end())});return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        f(io);
    }
    void feed(int command,s::Bytes body){
        s::Frame frame{command,std::move(body)};
        const auto event=receiver.world.receive(frame,schema,true,I(now));
        with([&](c::GameIo& io){brain->observe(frame,event,io);});
    }
    void message(int command,std::string_view layout,const s::Object& values){
        auto body=s::encode_message(schema,layout,values);check(bool(body),"gói server thử");feed(command,std::move(*body));
    }
    // 45021 như NotifySpriteSeriesState: thêm (kèm số giây) hoặc xóa trạng thái của một nhân vật.
    void state(I key,bool on,double seconds=0,I role=17){
        message(45021,"g2_c_sprite_series_state",{{1,n(role)},{2,n(key)},{3,s::Value{seconds}},{4,n(on?1:0)}});
    }
    void write_bag(I shift){
        std::vector<s::Object> rows;
        for(const auto& [id,count]:bag)if(count)rows.push_back({{1,n(9000+id)},{2,n(id)},{3,n(-1)},{4,n(0)},{7,n(0)},{9,n(count)},{10,n(1)},{11,n(id+shift)}});
        check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi server ghi lại");
    }
    // Server gửi cả túi (237, ResetBagAllGoods): xếp lại ô nên vị trí đổi, mã riêng và số món giữ nguyên.
    void send_bag(){
        write_bag(I(++sorts));
        ktmcore::session::WorldEvent reload;reload.goods.reload=true;
        with([&](c::GameIo& io){brain->observe({237,{}},reload,io);});
    }
    void consume(I db){
        const int item=int(db-9000);auto& left=bag.at(item);
        check(left>0,"server còn món để trừ");--left;++eaten;
        if(lose_packets)return;                             // túi của bot vẫn là bản cũ
        if(lose_receipts){                                  // túi và hiệu ứng đã đổi mà bot không nhận gói nào
            write_bag(I(sorts));
            return;
        }
        if(!lose_count)feed(131,s::encode_direct(std::array<std::int32_t,8>{0,3,int(db),-1,0,int(left),item+int(sorts),0}));
        if(item==food)message(45015,"g2_c_sprite_buff",{{1,n(17)},{2,n(food_buff)},{4,n(1)},{5,n(food_ms)},{6,n(1)},{7,n(1)}});
        else message(166,"sprite_life_change_data",{{1,n(17)},{2,n(90)},{3,n(100)},{4,n(100)},{5,n(100)},{6,n(100)},{7,n(100)}});
    }
    void serve(){
        for(auto& packet:out)inbox.push_back(std::move(packet));
        out.clear();
        if(now<stall||now<due)return;
        if(due){due=0;consume(slow_db);}
        while(!inbox.empty()){
            const auto [command,body]=std::move(inbox.front());inbox.pop_front();
            if(command==613&&!lose_pings){receiver.pulse.timing.received(613,I(now));++pings;}
            if(command==23)feed(23,{});
            if(command!=160&&command!=50006&&command!=237)continue;
            const bool soon=click&&now-click<500;
            if(command==237){                               // ProcessSpriteResetBagCmd: chung mốc 500 ms với dùng vật phẩm
                check(body==s::Bytes{'1','7'},"gói 237 mang mã nhân vật");
                asks.push_back(now);
                if(soon)continue;
                click=now;if(lose_sorts){--lose_sorts;++lost_sorts;continue;}
                send_bag();continue;
            }
            if(command==160)uses.push_back(now);
            if(soon){++dropped;continue;}                   // KT_TCPHandler_NPCAndItem.cs:660-668, 345-350
            click=now;
            if(command==50006)continue;
            if(controlled||mute){++dropped;continue;}       // ItemManager.cs:2827
            const auto request=s::decode_message(schema,"cs_spr_use_goods",body,{1});check(bool(request),"gói 160");
            I db=0;for(const auto& [tag,value]:*request)if(tag==2)db=std::get<I>(std::get<s::List>(value.data).at(0).data);
            if(slow_ms){due=now+std::exchange(slow_ms,0);slow_db=db;return;}
            consume(db);
        }
    }
    bool human=false;                                  // người đang điều khiển: bộ não không có nhịp nào, vẫn thấy mọi gói
    void run(std::uint64_t ms){
        for(const auto end=now+ms;now<end;){
            now+=50;
            // Worker gửi 112, 613 bằng chính ktmcore, chỉ khi bộ não cho phép (run.cpp); nhịp tim thì luôn gửi.
            if(brain->scene_pulse_allowed())
                (void)receiver.pulse.position({17,56,100,100,{},true,false},{I(now),I(now),I(now)},false,
                    [&](int command,std::span<const std::uint8_t> b){out.push_back({command,s::Bytes(b.begin(),b.end())});return true;});
            if(now>=beat){beat=now+60000;out.push_back({23,{}});}
            if(!human)with([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng: "+brain->status().reason);});
            serve();
        }
    }
    // Như worker: bot nhường khi không còn thao tác dở, người giữ nhân vật ms, rồi trả.
    void play_by_hand(std::uint64_t ms){
        brain->yield_control(true);
        for(int i=0;i<400&&!open.empty();++i)run(50);
        check(open.empty(),"nhường được cho người");
        human=true;run(ms);human=false;
        brain->yield_control(false);with([&](c::GameIo& io){brain->control_returned(io);});
    }
    void until_use(std::size_t count){for(int i=0;i<400&&uses.size()<count;++i)run(50);check(uses.size()>=count,"đã gửi lệnh dùng vật phẩm lần "+std::to_string(count));}
    void quiet(const std::string& what){check(refused==0&&open.empty(),what+": không ý định nào treo hay bị nhật ký từ chối");}
};

int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: item_timeout_test <repo>/config\n";return 2;}
    g_config=argv[1];
    std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
    struct Restore{std::streambuf* old;~Restore(){std::cout.rdbuf(old);}} restore{old};
    {   // Ca thật: server bỏ lệnh ăn, không gói nào trả lời. Hết hạn thì đối chiếu túi, ăn lại, vẫn trong phiên đó.
        Rig r({{food,3}});r.controlled=true;r.until_use(1);
        r.controlled=false;r.run(12000);
        check(r.closed==Log{"rejected","confirmed"},"bỏ lần đầu, ăn lại được: "+join(r.closed));
        check(r.receipts[0].find("why=no server reply before deadline")!=std::string::npos&&r.receipts[0].find("count-after=3;consumed=0")!=std::string::npos,"biên nhận: "+r.receipts[0]);
        check(r.uses.size()==2&&r.uses[1]-r.uses[0]>=3000&&r.eaten==1&&r.bag[food]==2,"ăn đúng một món");
        r.quiet("ăn lại");
        const auto before=r.hunt->ticks;r.run(1000);check(r.hunt->ticks>before,"đánh tiếp");
    }
    for(int kind:{2,6,10,12,13,14,15,18}){   // IsCanDoLogic: thọ thương, choáng, tê liệt, đóng băng, hỗn loạn, đẩy lui, kéo, phù không
        Rig r({{food,3}});r.controlled=true;r.state(kind,true,1.0);
        r.run(500);check(r.uses.empty(),"đang bị khống chế "+std::to_string(kind)+": chưa ăn");
        r.controlled=false;r.state(kind,false);r.run(1500);
        check(r.uses.size()==1&&r.dropped==0&&r.closed==Log{"confirmed"},"hết khống chế: ăn, không lệnh nào bị bỏ");
    }
    {   // Mất gói gỡ: hết thời gian server báo thì coi như hết.
        Rig r({{food,3}});r.state(6,true,1.0);r.run(900);check(r.uses.empty(),"chưa hết 1 giây");
        r.run(1500);check(r.uses.size()==1,"hết thời gian thì ăn");
    }
    {   // Trạng thái không chặn dùng vật phẩm (làm chậm 4, bất động 9), hoặc của nhân vật khác.
        for(int kind:{4,9}){Rig r({{food,3}});r.state(kind,true,30.0);r.run(1500);check(r.uses.size()==1,"trạng thái "+std::to_string(kind)+" không chặn ăn");}
        Rig r({{food,3}});r.receiver.world.character.peers[99]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,n(99)}});
        r.state(6,true,30.0,99);r.run(1500);check(r.uses.size()==1,"người khác bị choáng: vẫn ăn");
    }
    {   // Nhận nhiệm vụ (50006) rồi ăn: server chỉ nhận hai lần bấm cách nhau 500 ms.
        Rig r({{food,3}});r.hunt->hunting=false;r.run(1000);
        check(r.uses.empty(),"chưa săn thì chưa ăn");
        r.hunt->reply=true;r.run(3000);
        check(r.uses.size()==1&&r.dropped==0&&r.closed==Log{"confirmed"},"ăn sau khi nhận nhiệm vụ không bị bỏ: "+join(r.closed));
    }
    {   // Đã ăn mà không nhận được gói nào: túi mất một món là đã ăn, không ghi là bị từ chối.
        Rig r({{food,3}});r.lose_receipts=true;r.until_use(1);r.run(3200);
        check(r.closed==Log{"confirmed"}&&r.eaten==1&&r.receipts[0].find("count-after=2;consumed=1")!=std::string::npos,"mất biên nhận: "+join(r.closed));
        r.quiet("mất biên nhận");
    }
    for(std::uint64_t slow:{3400,9000,25000}){   // Server làm muộn hơn cả hạn chờ: vẫn đúng một món, trong lúc chờ vẫn đánh.
        Rig r({{food,5}});r.slow_ms=slow;r.until_use(1);r.run(3200);
        const auto before=r.hunt->ticks;r.run(slow-3300);
        check(slow<9000||r.hunt->ticks>before+(slow-3300)/50/2,"làm muộn "+std::to_string(slow)+": vẫn đánh trong lúc chờ");
        r.run(20000);
        check(r.eaten==1&&r.uses.size()==1&&r.bag[food]==4,"làm muộn "+std::to_string(slow)+": ăn "+std::to_string(r.eaten));
        r.quiet("làm muộn");
    }
    {   // Trả lời của ping gửi TRƯỚC lệnh ăn không chứng minh gì: server trả lời ping đó rồi mới làm lệnh ăn, rất muộn.
        Rig r({{food,5}});r.hunt->hunting=false;
        for(int i=0;i<400&&std::none_of(r.inbox.begin(),r.inbox.end(),[](const auto& p){return p.first==613;});++i){r.stall=r.now+100;r.run(50);}
        r.stall=r.now+4500;r.slow_ms=9000;r.hunt->hunting=true;r.run(1500);
        const auto count=[&](int command){return std::count_if(r.inbox.begin(),r.inbox.end(),[&](const auto& p){return p.first==command;});};
        check(count(613)==1&&count(160)==1,"một ping dở, rồi lệnh ăn");
        const auto answered=r.pings;r.run(4000);
        check(r.pings==answered+1&&r.eaten==0&&r.closed==Log{"rejected"},"đã có trả lời ping cũ, lệnh ăn chưa làm");
        r.run(30000);check(r.eaten==1&&r.uses.size()==1&&r.bag[food]==4,"ping cũ: ăn "+std::to_string(r.eaten));
    }
    {   // Server làm rơi trả lời ping (ktmcore thôi ping) rồi bỏ lệnh ăn: nhịp tim thay thế, vẫn ăn lại được.
        Rig r({{food,3}});r.lose_pings=true;r.controlled=true;r.until_use(1);r.controlled=false;
        r.run(100000);check(r.uses.size()==1,"chưa đủ ba nhịp tim thì chưa ăn lại");
        r.run(100000);check(r.uses.size()==2&&r.eaten==1&&r.closed==Log{"rejected","confirmed"},"đủ ba nhịp tim: ăn lại");
    }
    {   // Server bỏ mãi: không dừng, thưa dần, và giữa các lần bot vẫn đánh.
        Rig r({{food,3}});r.mute=true;r.run(60000);
        check(r.uses.size()>=3&&r.uses.size()<=6&&std::count(r.closed.begin(),r.closed.end(),"confirmed")==0,"thử lại có giới hạn: "+std::to_string(r.uses.size()));
        for(std::size_t i=2;i<r.uses.size();++i)check(r.uses[i]-r.uses[i-1]>r.uses[i-1]-r.uses[i-2]+2000,"lần sau nghỉ lâu hơn lần trước");
        check(r.hunt->ticks>400,"vẫn đánh giữa các lần ăn: "+std::to_string(r.hunt->ticks));
        r.mute=false;r.run(30000);check(r.closed.back()=="confirmed"&&r.bag[food]==2,"server nhận lại thì ăn được");
        r.quiet("bỏ mãi");
    }
    {   // Bình máu cùng đường: bỏ im lặng thì uống lại; đang bị khống chế thì chưa uống.
        Rig r({{bottle,3}},R"("food_eat":false)");r.receiver.world.character.role.set(16,20);r.controlled=true;r.until_use(1);
        r.controlled=false;r.until_use(2);r.run(200);
        check(r.closed==Log{"rejected","confirmed"}&&r.bag[bottle]==2,"bình: bỏ lần đầu, uống lại được: "+join(r.closed));
        r.quiet("bình");
        Rig held({{bottle,3}},R"("food_eat":false)");held.receiver.world.character.role.set(16,20);held.state(6,true,1.0);held.run(800);
        check(held.uses.empty(),"choáng: chưa uống");held.state(6,false);held.run(1000);check(held.uses.size()==1,"hết choáng: uống");
    }
    {   // Bình làm muộn hơn cả hạn chờ: đúng một bình. Máu vẫn thấp lúc bình vừa có tác dụng thì cũng chưa uống bình nữa.
        Rig r({{bottle,3}},R"("food_eat":false)");r.receiver.world.character.role.set(16,20);r.slow_ms=9000;r.until_use(1);
        for(int i=0;i<400&&!r.eaten;++i)r.run(50);
        check(r.eaten==1&&r.uses.size()==1,"bình làm muộn: chưa uống bình thứ hai");
        r.receiver.world.character.role.set(16,20);r.run(4500);
        check(r.eaten==1&&r.uses.size()==1,"bình muộn còn tác dụng 5 giây: chưa uống nữa");
        r.run(3000);check(r.uses.size()==2,"hết tác dụng mà máu thấp: uống tiếp");
    }
    {   // Bình nội lực (#283): bỏ im lặng thì uống lại; đang bị khống chế thì chưa uống; bỏ mãi vẫn không dừng.
        const std::string only=R"("food_eat":false,"potion_mp_percent":50)";
        Rig r({{mana,3}},only);r.receiver.world.character.role.set(18,20);r.controlled=true;r.until_use(1);
        r.controlled=false;r.until_use(2);r.run(200);
        check(r.closed==Log{"rejected","confirmed"}&&r.bag[mana]==2,"bình nội lực: bỏ lần đầu, uống lại được: "+join(r.closed));
        r.quiet("bình nội lực");
        Rig held({{mana,3}},only);held.receiver.world.character.role.set(18,20);held.state(6,true,1.0);held.run(800);
        check(held.uses.empty(),"choáng: chưa uống nội lực");held.state(6,false);held.run(1000);check(held.uses.size()==1,"hết choáng: uống nội lực");
        Rig deaf({{mana,3}},only);deaf.receiver.world.character.role.set(18,20);deaf.mute=true;deaf.run(60000);
        check(deaf.uses.size()>=2&&deaf.bag[mana]==3&&std::count(deaf.closed.begin(),deaf.closed.end(),"confirmed")==0,"server bỏ mãi: "+std::to_string(deaf.uses.size()));
        const auto before=deaf.hunt->ticks;deaf.run(5000);check(deaf.hunt->ticks>before,"vẫn đánh");
    }
    // Contract "Không ăn, uống thừa dù một món" (AGENTS.md survival).
    {   // Mất gói trừ túi và gói hiệu ứng: hỏi lại cả túi rồi mới kết luận. Đã ăn thì no tới hết thời gian của món.
        Rig r({{food,5}});r.lose_packets=true;r.until_use(1);r.run(3000);r.lose_packets=false;
        const auto before=r.hunt->ticks;r.run(40000);
        check(r.eaten==1&&r.uses.size()==1&&r.bag[food]==4,"mất gói báo: ăn "+std::to_string(r.eaten));
        check(r.sorts==1,"hỏi cả túi đúng một lần: "+std::to_string(r.sorts));
        check(r.hunt->ticks>before+400,"vẫn đánh trong lúc chờ");
        r.quiet("mất gói báo");
        r.play_by_hand(1000);r.run(20000);check(r.uses.size()==1,"người trả nhân vật: vẫn nhớ là đang no");
        r.run(std::uint64_t(food_ms));check(r.uses.size()==2&&r.eaten==2,"hết thời gian của món thì ăn tiếp");
    }
    {   // Trả lời cả túi cũng mất: hỏi lại, chưa có túi mới thì chưa ăn. Server đã bỏ lệnh thì ăn lại đúng một món.
        Rig r({{food,5}});r.lose_sorts=2;r.controlled=true;r.until_use(1);r.controlled=false;
        for(int i=0;i<2400&&!r.sorts;++i){check(r.uses.size()==1,"chưa có túi mới thì chưa ăn lại");r.run(50);}
        check(r.sorts==1&&r.lost_sorts==2,"hỏi lại tới khi có trả lời");
        r.run(10000);check(r.uses.size()==2&&r.eaten==1&&r.bag[food]==4&&r.closed==Log{"rejected","confirmed"},"server bỏ lệnh: ăn lại một món");
    }
    {   // Gói 237 tới khi server chưa đi qua lệnh ăn (như người vừa bấm "Sắp xếp túi") không chứng minh gì.
        Rig r({{food,5}});r.slow_ms=9000;r.until_use(1);r.run(3500);r.send_bag();r.run(30000);
        check(r.eaten==1&&r.uses.size()==1,"túi tới sớm: ăn "+std::to_string(r.eaten));
    }
    for(std::uint64_t slow:{5000,9000,25000}){   // Người lấy rồi trả nhân vật trong lúc bot chờ lệnh ăn làm muộn.
        Rig r({{food,5}});r.slow_ms=slow;r.until_use(1);r.run(3200);r.play_by_hand(1000);r.run(slow+20000);
        check(r.eaten==1&&r.uses.size()==1&&r.bag[food]==4,"trả nhân vật, làm muộn "+std::to_string(slow)+": ăn "+std::to_string(r.eaten));
        r.quiet("trả nhân vật");
    }
    {   // Cả hai ca cùng lúc: mất gói báo, đã hỏi cả túi mà chưa có trả lời thì người lấy nhân vật. Bộ não phát lại 237 cho con mới: không phải trả lời.
        Rig r({{food,5}});r.lose_packets=true;r.lose_sorts=1;r.until_use(1);
        for(int i=0;i<400&&!r.lost_sorts;++i)r.run(50);
        check(r.lost_sorts==1,"đã hỏi cả túi");
        r.play_by_hand(1000);r.run(40000);
        check(r.eaten==1&&r.uses.size()==1&&r.sorts>=1,"mất gói báo rồi trả nhân vật: ăn "+std::to_string(r.eaten));
    }
    {   // Server bỏ lệnh ăn rồi người lấy và trả nhân vật: vẫn ăn lại được.
        Rig r({{food,5}});r.controlled=true;r.until_use(1);r.controlled=false;r.run(3200);r.play_by_hand(1000);r.run(30000);
        check(r.uses.size()==2&&r.eaten==1&&r.bag[food]==4,"không nhịn ăn mãi");
    }
    {   // Bình: mất gói báo thì hỏi cả túi, và chờ hết tác dụng rồi mới uống tiếp.
        Rig r({{bottle,3}},R"("food_eat":false)");r.receiver.world.character.role.set(16,20);r.lose_packets=true;r.until_use(1);r.run(3000);r.lose_packets=false;
        for(int i=0;i<800&&!r.sorts;++i)r.run(50);
        check(r.sorts==1&&r.uses.size()==1,"bình: hỏi cả túi trước khi uống lại");
        r.run(4500);check(r.uses.size()==1,"bình đã uống còn tác dụng 5 giây");
        r.run(5000);check(r.uses.size()==2&&r.eaten==2&&r.bag[bottle]==1,"hết tác dụng mà máu thấp: uống tiếp");
    }
    {   // Bình làm muộn, người lấy rồi trả nhân vật: đúng một bình tới khi hết tác dụng.
        Rig r({{bottle,3}},R"("food_eat":false)");r.receiver.world.character.role.set(16,20);r.slow_ms=9000;r.until_use(1);r.run(3200);r.play_by_hand(1000);
        for(int i=0;i<400&&!r.eaten;++i)r.run(50);
        check(r.eaten==1&&r.uses.size()==1,"trả nhân vật: chưa uống bình thứ hai");
        r.receiver.world.character.role.set(16,20);r.run(4500);check(r.uses.size()==1,"bình muộn còn tác dụng");
    }
    // Ca của PR cài đặt.
    {   // Chỉ mất gói trừ món, hiệu ứng vẫn tới: trước đây lần ăn sau thấy số món không khớp rồi bộ não dừng hẳn.
        Rig r({{food,5}});r.lose_count=true;r.until_use(1);r.run(3000);r.lose_count=false;r.run(20000);
        check(r.sorts==1&&r.asks.size()==1&&r.uses.size()==1,"mất 131: hỏi cả túi một lần");
        for(auto& [tag,value]:r.receiver.world.character.role.fields)if(tag==36)value=s::Value{s::List{}};
        r.run(5000);   // hiệu ứng thật hết: theo hiệu ứng thật, không nhịn thêm
        check(r.uses.size()==2&&r.eaten==2&&r.bag[food]==3&&r.closed.back()=="confirmed","ăn tiếp được, số món khớp lại");
        r.quiet("mất 131");
        Rig b({{bottle,3}},R"("food_eat":false)");b.receiver.world.character.role.set(16,20);b.lose_count=true;b.until_use(1);b.run(3000);b.lose_count=false;
        for(int i=0;i<800&&!b.sorts;++i)b.run(50);
        b.run(6000);b.receiver.world.character.role.set(16,20);b.run(3000);
        check(b.sorts==1&&b.uses.size()==2&&b.eaten==2&&b.bag[bottle]==1&&b.closed.back()=="confirmed","bình mất 131: uống tiếp được");
    }
    {   // Không bao giờ có trả lời: không ăn, hỏi thưa dần, vẫn đánh, vẫn uống bình khi máu thấp.
        Rig r({{food,5},{bottle,5}});r.lose_packets=true;r.lose_sorts=1000000;r.until_use(1);r.run(3000);r.lose_packets=false;
        const auto before=r.hunt->ticks;r.run(600000);
        check(r.sorts==0&&r.eaten==1&&r.uses.size()==1,"không có trả lời: không ăn thêm");
        check(r.asks.size()>=5&&r.asks.size()<=20,"hỏi có giới hạn: "+std::to_string(r.asks.size()));
        for(std::size_t i=1;i<r.asks.size();++i)check(r.asks[i]-r.asks[i-1]>=3000*i,"lần hỏi sau cách xa hơn");
        check(r.hunt->ticks-before>600000/50*9/10,"vẫn đánh: "+std::to_string(r.hunt->ticks-before));
        r.receiver.world.character.role.set(16,20);r.run(3000);
        check(r.uses.size()==2&&r.bag[bottle]==4&&r.closed.back()=="confirmed","máu thấp vẫn uống bình");
        r.quiet("không có trả lời");
        const auto used=r.uses.size();r.lose_sorts=0;r.run(120000);
        check(r.sorts==1&&r.uses.size()==used,"có trả lời thì thôi hỏi, vẫn nhớ là đang no");
    }
    {   // Chưa biết bình nội lực đã uống chưa thì chỉ không uống bình nội lực; máu thấp vẫn uống bình máu.
        Rig r({{mana,3},{bottle,3}},R"("food_eat":false,"potion_mp_percent":50)");r.receiver.world.character.role.set(18,20);
        r.lose_packets=true;r.lose_sorts=1000000;r.until_use(1);r.run(3200);r.lose_packets=false;
        r.receiver.world.character.role.set(16,20);r.run(3000);
        check(r.bag[mana]==2&&r.bag[bottle]==2,"bình máu không bị lệnh nội lực chặn");
    }
    for(std::uint64_t slow:{5000,9000}){   // Lệnh ăn làm muộn có tác dụng đúng lúc đang chờ một bình: không phải biên nhận mâu thuẫn.
        Rig r({{food,5},{bottle,5}});r.slow_ms=slow;r.until_use(1);r.run(3200);
        r.receiver.world.character.role.set(16,20);r.run(slow+20000);
        check(r.bag[food]==4&&r.eaten>=2&&r.eaten<=5,"ăn muộn lúc chờ bình "+std::to_string(slow)+": ăn "+std::to_string(5-r.bag[food]));
        r.quiet("ăn muộn lúc chờ bình");
    }
    std::cout.rdbuf(old);
    std::cout<<"gameplay-item-timeout=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-item-timeout=FAIL "<<e.what()<<"\n";return 1;}}
