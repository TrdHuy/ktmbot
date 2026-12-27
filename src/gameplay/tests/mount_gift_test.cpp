// Ngựa được tặng (KiemTheMobile#287, #304, #305) với bộ não và Outfitter thật: Mã bài +100 % có hạn vào túi giữa phiên, rồi server
// tháo và xóa nó lúc đang cưỡi vì hết hạn. Server giả giữ đúng thứ tự gói và công thức tốc chạy của server thật. Mã ngựa, map chỉ
// là dữ liệu test. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../economy/contract/economy.hpp"
#include "../mount/contract/mount.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <cmath>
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
constexpr int gift=901,quest_horse=900,slot=10;
static const std::string forever="1900-01-01 12:00:00",month="2027-01-25 10:00:00";

struct Data final : c::GameData {
    std::string sha=std::string(64,'a');std::vector<c::Gate> none;c::MapInfo m;std::map<int,c::ItemDef> list;
    explicit Data(int gift_speed){
        m.id=56;m.type="village";m.width=9600;m.height=3200;m.cell=20;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);
        for(auto [id,speed]:{std::pair{quest_horse,30},std::pair{gift,gift_speed}}){
            c::ItemDef d;d.id=id;d.genre=1;d.detail=12;d.level=1;d.ride_speed=speed;d.requirements={{5,1}};list[id]=d;
        }
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{return id==56?&m:nullptr;}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return nullptr;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
    std::vector<c::ItemDef> items()const override{std::vector<c::ItemDef> o;for(const auto& [id,d]:list)o.push_back(d);return o;}
};
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},
        {"bot:bot","bots/bot.json",R"({"activity_army":true,"activity_order":["army","main_quest"],"food_buy":false,"food_eat":false,
          "potion":false,"loot":false,"potential_auto":false,"skill_auto":false})"}};
    auto r=c::merge_behavior(schema,layers);check(r.ok(),"config hành vi hợp lệ");return r.config;
}
// Hoạt động giả: đi tới một điểm qua Mover thật của bộ não.
struct Trip final : g::Activity {
    std::string id_="army";g::quest::Ports ports;std::optional<g::MoveGoal> go;bool arrived=false,busy=false;
    explicit Trip(g::quest::Ports p):ports(p){}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo& io)override{
        if(!go||arrived)return c::TickResult::idle;
        if(!ports.mover.status().busy)check(ports.mover.go(*go),"nhận đích");
        const auto r=ports.mover.tick(io);arrived=ports.mover.arrived();busy=ports.mover.status().busy;return r;
    }
    c::CapabilityStatus status()const override{return {busy,""};}
};
struct Rig {
    std::uint64_t now=1000,last=0,moving=0;bool mute=false;double walked=0;   // walked: quãng server đã đưa nhân vật đi trong chặng này
    Trip* trip=nullptr;std::string open;unsigned refused=0,denied=0;std::vector<std::string> closed;std::vector<int> wire;std::vector<I> worn_asked;
    std::shared_ptr<Data> data;ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::unique_ptr<c::Brain> brain;std::vector<std::pair<int,s::Bytes>> out;
    static s::Object row(I db,I item,I at,const std::string& until){
        return {{1,n(db)},{2,n(item)},{3,n(at)},{4,n(0)},{6,str(until)},{7,n(0)},{9,n(1)},{10,n(1)},{11,n(at<0?db:-1)}};
    }
    explicit Rig(std::vector<s::Object> bag,bool riding=false,int gift_speed=100,I at_login=0):data(std::make_shared<Data>(gift_speed)){
        schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},
            {"sprite_stop_move","int int int long int int",{}},{"g2_c_move_speed_changed","int int",{}},
            {"add_goods_data","int int int int int int int int text int int %text int text int",{{13,{I{-1}}}}}});
        ktmcore::session::install_world_layouts(schema);
        receiver.context.active=true;
        g::brain_detail::Children k;
        k.outfitter=[](std::shared_ptr<const c::GameData> d,g::Mover& m,g::Buyer& b,g::ClickClock* x){return g::economy::make_outfitter(std::move(d),{m,b,x});};
        k.crafter=[](std::shared_ptr<const c::GameData> d,g::Buyer& b,g::ClickClock* c){return g::economy::make_crafter(std::move(d),{b,c});};
        k.army=[this](std::shared_ptr<const c::GameData>,g::quest::Ports p)->std::unique_ptr<g::Activity>{auto a=std::make_unique<Trip>(p);trip=a.get();return a;};
        brain=g::brain_detail::make_brain({},data,k);brain->set_behavior_config(behavior());
        receiver.world.bind({{1,n(17)},{3,n(0)},{4,n(0)},{5,n(5)},{12,n(56)},{13,n(1000)},{14,n(1000)},{16,n(100)},{17,n(100)},{18,n(100)},{19,n(100)},
            {20,n(100)},{21,n(100)},{25,n(60)},{41,n(0)},{7,n(0)},{45,n(0)},{48,n(0)},{50,n(12)},{51,n(1)},{54,s::Value{riding}},{55,n(0)},
            {10,n(0)},{15,n(0)},{9,n(0)},{36,s::Value{s::List{}}}});
        check(receiver.world.goods.storage.replace(0,std::move(bag)),"túi giả");role().set(50,speed(riding));
        with([&](c::GameIo& io){check(brain->role_loaded(io),"tải role");});
        if(at_login)give(at_login,gift,month);   // OnLogin: 130 tới trước 106, Connection phát lại trước on_online
        ktmcore::session::WorldEvent reload;reload.goods.reload=true;   // server ghi lại túi sau khi vào game (237)
        with([&](c::GameIo& io){brain->observe({237,{}},reload,io);});
    }
    ktmcore::state::Entity& role(){return receiver.world.character.role;}
    bool riding(){return g::mount::riding(receiver.world);}
    // db của Mã bài đang mặc, 0 khi không có.
    std::pair<I,int> worn(){
        for(const auto& r:receiver.world.goods.storage.rows(0)){
            I db=0,item=0,at=-1;for(const auto& [k,v]:r)if(const auto* x=std::get_if<I>(&v.data)){if(k==1)db=*x;else if(k==2)item=*x;else if(k==3)at=*x;}
            if(at==slot)return {db,int(item)};
        }
        return {0,0};
    }
    // GameObject_BaseProperties.cs:1549-1556: gốc 10 (KNpcSetting.xml), đồ khác cộng 20 %; phép chia nguyên trên tổng phần trăm.
    I speed(bool on){return 10+10*(20+(on&&worn().second?data->list.at(worn().second).ride_speed:0))/100;}
    template<class F> void with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){if(!open.empty()){++refused;return false;}open=r.intent_id;return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            if(o.request.intent_id!=open)return false;
            if(o.phase==c::RequestPhase::indeterminate)return true;
            if(receipt.empty())return false;
            closed.push_back(o.request.capability_id+(o.phase==c::RequestPhase::confirmed?"+":o.phase==c::RequestPhase::rejected?"-":"~"));open.clear();return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> b){out.push_back({command,s::Bytes(b.begin(),b.end())});wire.push_back(command);return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};f(io);
    }
    void feed(int command,s::Bytes body){
        s::Frame frame{command,std::move(body)};const auto event=receiver.world.receive(frame,schema,true,I(now));
        with([&](c::GameIo& io){brain->observe(frame,event,io);});
    }
    void text(int command,const std::string& t){feed(command,s::Bytes(t.begin(),t.end()));}
    void modify(int type,I db,int at,int count){feed(131,s::encode_direct(std::array<std::int32_t,8>{0,type,int(db),at,0,count,at<0?int(db):-1,0}));}
    void rate(bool on){   // 45019, tới trước 50046
        const auto body=s::encode_message(schema,"g2_c_move_speed_changed",{{1,n(17)},{2,n(speed(on))}});check(bool(body),"gói tốc chạy");feed(45019,*body);
        check(role().number(50)==speed(on),"thẻ 50 theo server");
    }
    // NotifySelfAddGoods (130).
    void give(I db,int item,const std::string& until){
        const auto body=s::encode_message(schema,"add_goods_data",{{1,n(17)},{2,n(db)},{3,n(item)},{4,n(0)},{5,n(1)},{6,n(1)},{7,n(0)},{8,n(1)},
            {9,str(until)},{10,n(100)},{11,n(db)},{12,s::Value{s::Object{}}},{13,n(-1)},{14,str("")},{15,n(0)}});
        check(bool(body),"gói thêm đồ");feed(130,*body);
        check(std::ranges::any_of(receiver.world.goods.storage.rows(0),[&](const auto& r){return std::ranges::any_of(r,[&](const auto& f){
            return f.first==1&&std::get<I>(f.second.data)==db;});}),"ngựa đã vào túi");
    }
    // EquipUnloadMain (KPlayerEquipBody.cs:210-312): gói tháo, tốc chạy, rồi 50046 và mốc 15 giây.
    void take_off(I db){
        const bool was=riding();modify(2,db,-1,1);
        if(was){rate(false);last=now;text(50046,"17:0");}
    }
    void remove(I db){modify(0,db,-1,-1);}   // AbandonItem: Count = -1
    void serve(){
        auto sent=std::move(out);out.clear();
        for(const auto& [command,body]:sent){
            if(command==107){moving=now;walked=0;}
            if(command==413)moving=0;
            if(command==50046){
                if(mute||!worn().first||(last&&now-last<15000)){++denied;continue;}
                last=now;const bool on=!riding();rate(on);text(50046,on?"17:1":"17:0");
            }
            if(command==131){   // "<role>:<thao tác>:<db>:<item>:<vị trí>:..."
                std::istringstream in(std::string(body.begin(),body.end()));std::string part;std::vector<I> f;
                while(f.size()<5&&std::getline(in,part,':'))f.push_back(std::stoll(part));
                check(f.size()==5&&f[1]==1&&f[4]==slot,"gói mặc Mã bài");worn_asked.push_back(f[3]);
                if(const auto old=worn().first)modify(2,old,-1,1);
                modify(1,f[2],slot,1);rate(riding());
            }
        }
        feed(116,{});
    }
    void run(std::uint64_t ms){
        for(const auto end=now+ms;now<end;){
            now+=50;if(moving)walked+=double(role().number(50)*15)*0.05;
            with([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng: "+brain->status().reason);});
            serve();
        }
    }
    void go(int x){trip->arrived=false;trip->go=g::MoveGoal{56,{x,1000},0,"task=1 đi"};}
    std::uint64_t arrive(){const auto from=now;for(int i=0;i<2400&&!trip->arrived;++i)run(50);check(trip->arrived,"tới nơi");return now-from;}
    long count(int command)const{return std::count(wire.begin(),wire.end(),command);}
    void quiet(const std::string& what){check(refused==0&&open.empty(),what+": không ý định nào treo hay bị từ chối");}
};

int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: mount_gift_test <repo>/config\n";return 2;}
    g_config=argv[1];
    std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
    struct Restore{std::streambuf* old;~Restore(){std::cout.rdbuf(old);}} restore{old};
    {   // (a) Được tặng ngựa lúc đang đi bộ: tới nơi là mặc, không lên cấp, không vào lại game; chuyến sau cưỡi.
        Rig r({});r.go(3000);r.run(4000);r.give(50,gift,month);r.arrive();
        r.run(3000);check(r.worn().second==gift&&r.count(131)==1,"mặc trong 3 giây sau khi tới nơi");
        r.go(8000);const auto ms=r.arrive();
        check(r.riding()&&r.count(50046)==1&&r.role().number(50)==22,"cưỡi con được tặng, tốc chạy 22");
        check(ms>=15150&&ms<=15600,"5000 px với 330 px/giây: "+std::to_string(ms)+" ms");r.quiet("được tặng");
    }
    {   // Server tặng ngay lúc đăng nhập (#73, #304): vừa vào game là có trong túi, mặc rồi cưỡi ở chuyến đầu sau đó.
        Rig r({},false,100,50);r.run(3000);check(r.worn().second==gift&&r.count(131)==1,"mặc con được tặng lúc đăng nhập");
        r.go(6000);r.arrive();check(r.riding()&&r.role().number(50)==22,"cưỡi con được tặng lúc đăng nhập");r.quiet("tặng lúc đăng nhập");
    }
    {   // Đang đứng yên: mặc ngay. Có sẵn con chậm đang mặc: đổi sang con nhanh, con chậm ở lại túi.
        Rig r({Rig::row(9,quest_horse,slot,forever)});r.run(5000);check(r.count(131)==0,"chưa có gì để đổi");
        r.give(50,gift,month);r.run(2000);check(r.worn().second==gift,"đổi sang con nhanh trong 2 giây");
        r.run(10000);check(r.count(131)==1&&r.count(129)==0,"không đổi qua đổi lại, không bán con chậm");
    }
    for(int add:{30,50,65,95,100,140}){   // Thời gian đi theo đúng công thức và cách làm tròn của server.
        Rig r({Rig::row(50,gift,slot,month)},true,add);const auto speed=10+10*(20+add)/100;
        check(r.role().number(50)==speed,"công thức");r.go(6000);const auto ms=r.arrive(),want=std::uint64_t(std::ceil(5000.0*1000/(speed*15)));
        check(ms>=want&&ms<=want+150,"+"+std::to_string(add)+" %: "+std::to_string(ms)+" ms, cần "+std::to_string(want));
    }
    {   // (b) Hết hạn lúc đang cưỡi, còn con khác. Xóa tới muộn 2 giây sau khi tháo: con hết hạn nằm trong túi lúc đó.
        Rig r({Rig::row(50,gift,slot,month),Rig::row(9,quest_horse,-1,forever)},true);r.go(6000);r.run(5000);
        const auto before=r.role().number(13);r.take_off(50);r.run(2000);r.remove(50);
        check(!r.riding()&&r.role().number(50)==12&&std::abs(r.role().number(13)-before-360)<=20,"đi tiếp 180 px/giây: "+std::to_string(r.role().number(13)-before));
        r.arrive();
        check(r.count(107)==1&&std::abs(r.walked-5000)<=30,"tới nơi đúng lúc server đưa tới: "+std::to_string(int(r.walked)));
        r.run(3000);check(r.worn().second==quest_horse&&r.worn_asked==std::vector<I>{quest_horse},"mặc con còn lại, không cố mặc lại con hết hạn");
        r.run(15000);r.go(1000);r.arrive();
        check(r.riding()&&r.role().number(50)==15&&r.denied==0,"chuyến sau cưỡi con còn lại, không lệnh nào quá sớm");r.quiet("hết hạn");
    }
    {   // Hết hạn lúc đứng yên, con hết hạn còn trong túi: không mặc lại, kể cả khi server xóa hỏng.
        Rig r({Rig::row(50,gift,slot,month),Rig::row(9,quest_horse,-1,forever)});r.run(3000);r.take_off(50);r.run(20000);
        check(r.worn_asked==std::vector<I>{quest_horse}&&r.worn().second==quest_horse,"mặc con còn lại dù con hết hạn chưa bị xóa");
        r.remove(50);r.run(2000);check(r.count(131)==1,"xóa xong không làm gì thêm");r.quiet("xóa muộn");
    }
    {   // Không còn con nào: đi bộ tiếp tới nơi, chuyến sau cũng đi bộ.
        Rig r({Rig::row(50,gift,slot,month)},true);r.go(6000);r.run(5000);r.take_off(50);r.run(100);r.remove(50);r.arrive();
        check(std::abs(r.walked-5000)<=30&&r.count(107)==1,"đi bộ nốt quãng: "+std::to_string(int(r.walked)));
        r.run(16000);r.go(1000);const auto ms=r.arrive();
        check(r.count(131)==0&&r.count(50046)==0&&ms>=27700&&ms<=28500,"đi bộ: "+std::to_string(ms));r.quiet("hết ngựa");
    }
    {   // Hết hạn đúng lúc đang chờ server cho lên ngựa: hết giờ chờ thì đi bộ, không treo.
        Rig r({Rig::row(50,gift,slot,month)});r.mute=true;r.go(6000);r.run(200);check(r.count(50046)==1,"đã xin lên ngựa");
        r.take_off(50);r.remove(50);r.arrive();
        check(r.closed.front()=="mount.toggle-"&&!r.riding()&&r.count(50046)==1,"đóng ý định, đi bộ tới nơi");r.quiet("hết hạn lúc chờ");
    }
    {   // Người giành quyền (#294) đúng lúc bot đang chờ lên ngựa: server trả lời là nhường xong ngay, không đợi hết giờ chờ. Người
        // xuống ngựa rồi trả lại: bộ não dựng lại thấy đúng là đang đi bộ, qua 15 giây khóa của server thì lại cưỡi được.
        Rig r({Rig::row(50,gift,slot,month)});r.mute=true;r.go(6000);r.run(200);check(r.count(50046)==1&&!r.open.empty(),"đang chờ lên ngựa");
        r.brain->yield_control(true);r.run(200);r.last=r.now;r.rate(true);r.text(50046,"17:1");r.mute=false;r.run(200);
        check(r.open.empty()&&r.closed.back()=="mount.toggle+","nhường xong ngay khi server cho lên ngựa");
        r.run(5000);check(r.count(107)==0&&r.count(50046)==1,"đã nhường thì không đi, không lên xuống ngựa");
        r.run(11000);r.rate(false);r.last=r.now;r.text(50046,"17:0");r.run(16000);
        r.brain->yield_control(false);r.with([&](c::GameIo& io){r.brain->control_returned(io);});
        r.go(6000);r.arrive();check(r.riding()&&r.count(50046)==2&&r.denied==1,"nhận lại: lên ngựa đúng một lần");r.quiet("người điều khiển");
    }
    std::cout.rdbuf(old);
    std::cout<<"gameplay-mount-gift=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-mount-gift=FAIL "<<e.what()<<"\n";return 1;}}
