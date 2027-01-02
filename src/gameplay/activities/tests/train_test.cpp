// Hoạt động "train" (KiemTheMobile#331, AGENTS.md mục "Farm quái") với Hunter, Looter, Mover, Crafter giả: từng lý do đổi bãi, đủ bình, sang ngày,
// việc của Crafter, nhường hoạt động khác, log và câu trạng thái. Số máu, cấp, bình chép từ config server thật, chỉ là dữ liệu test.
#include "../contract/train.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
namespace a=ktmbot::gameplay::activities;
namespace {
constexpr I day_ms=86400000;
struct Farm final : c::GameData {
    Data base;std::map<int,c::ItemDef> list;c::EnergyDrop drop{500,1000,10,{{0,{16001,16005}}}};
    std::vector<c::NpcService> travels;
    const std::string& source_sha()const override{return base.sha;}
    const c::MapInfo* map(int id)const override{return base.map(id);}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return base.gate_list;}
    std::vector<c::MonsterSpawn> spawns(int m)const override{return base.spawns(m);}
    std::optional<int> seek_range(int)const override{return 600;}   // KiemTheMobile#322: như dữ liệu server
    std::vector<c::MonsterSpawn> map_spawns(int m)const override{return base.map_spawns(m);}
    std::vector<c::NpcService> services(c::NpcServiceKind k)const override{return k==c::NpcServiceKind::travel?travels:std::vector<c::NpcService>{};}
    const c::AttackSkill* basic_attack()const override{return base.basic_attack();}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
    c::EnergyDrop energy_drop()const override{return drop;}
};
// Thôn 6 nối với map 15 (quái cấp 15), 45, 55. Mỗi map ba bãi 20 con.
std::shared_ptr<Farm> world(){
    auto d=std::make_shared<Farm>();d->base.add_map(6).allow_attack=false;
    for(auto [level,hp]:{std::pair{15,615},{45,4210},{55,5770}}){
        d->base.add_map(level);
        d->base.gate_list.push_back({6,level,{100,100},50,level,{100,100}});d->base.gate_list.push_back({level,1,{100,100},50,6,{100,100}});
        c::MonsterSpawn m;m.map=level;m.monster=1000+level;m.level=level;m.name="Quái";m.ordinary=true;m.max_hp=hp;
        for(int x:{100,300,500})m.areas.push_back({{x,300},40,20});
        d->base.monsters.push_back(m);
    }
    for(int id:{16001,16005}){c::ItemDef i;i.id=id;(id==16001?i.energy.gather:i.energy.make)=10;d->list[id]=i;}
    return d;
}
struct FakeHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;g::HuntTally t;std::uint64_t fight=0;bool busy=false,accept=true,on=false;unsigned ticks=0,stops=0;
    std::optional<g::TooStrong> strong;c::TickResult answer=c::TickResult::working;
    bool hunt(const g::HuntGoal& x)override{if(!accept)return false;goals.push_back(x);t={};on=true;answer=c::TickResult::working;return true;}
    void stop()override{++stops;if(!busy)on=false;}
    std::optional<g::TooStrong> too_strong()const override{return strong;}
    g::HuntTally tally()const override{return t;}
    std::uint64_t fight_ms(std::uint64_t)const override{return fight;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo&)override{++ticks;return answer;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {busy,"hunter"};}
};
struct FakeLooter final : g::Looter {
    std::map<int,int> count;
    bool has_pending_drop()const override{return false;}
    int dropped(int item)const override{auto it=count.find(item);return it==count.end()?0:it->second;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct FakeCrafter final : g::Crafter {
    int jobs=0,left=0;unsigned asked=0,ticks=0;bool fails=false;   // jobs: số việc còn; left: số nhịp còn của việc đang làm
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    bool spare_work(const c::GameIo&)override{++asked;if(!jobs)return false;--jobs;left=3;return true;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo&)override{++ticks;if(fails){left=0;return c::TickResult::failed;}if(left&&--left)return c::TickResult::working;return c::TickResult::done;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {left>0,"crafter"};}
};
struct Log { std::ostringstream text;std::streambuf* old;Log():old(std::cout.rdbuf(text.rdbuf())){}~Log(){std::cout.rdbuf(old);}
    int count(const std::string& what)const{int n=0;const auto all=text.str();for(auto i=all.find(what);i!=all.npos;i=all.find(what,i+1))++n;return n;} };
struct Rig {
    std::shared_ptr<Farm> d;MockMover mover;FakeHunter hunter;FakeLooter looter;FakeCrafter crafter;World w;Log log;g::PowerState power;
    std::unique_ptr<g::Activity> train;
    explicit Rig(double rate=478,std::shared_ptr<Farm> data=world(),const std::string& cfg="{}"):d(std::move(data)){
        w.bind(6,100,100,{},55);w.receiver.world.character.role.set(9,1000);
        train=a::make_train(d,{mover,hunter,looter,&crafter});train->set_behavior_config(fixture::behavior(cfg));
        power.mark.level=55;power.rate=rate;train->set_power(power);train->set_active(true);
    }
    c::TickResult tick(int n=1){auto r=c::TickResult::idle;for(int i=0;i<n;++i){train->set_power(power);r=w.tick(*train);}return r;}
    bool ready(){return w.with([&](c::GameIo& io){return train->ready(io);});}
    void heart(I ms){
        const auto schema=s::build_schema({{"heart","int int long",{}}});
        const auto body=s::encode_message(*schema,"heart",{{1,{I(17)}},{2,{I(1)}},{3,{ms}}});check(bool(body),"nhịp tim");
        w.with([&](c::GameIo& io){train->observe({23,*body},{},io);return 0;});
    }
    void at(int map,int x,int y){auto& r=w.receiver.world.character.role;r.set(12,map);r.set(13,x);r.set(14,y);}
    void arrive(){const auto& x=goal();at(x.map,d->map_spawns(x.map)[0].areas[std::size_t(x.area)].at.x,300);}
    const g::HuntGoal& goal()const{check(!hunter.goals.empty(),"đã giao Hunter");return hunter.goals.back();}
    std::string spot()const{return std::to_string(goal().map)+"/"+std::to_string(goal().area)+(goal().elite?"E":"N");}
    void peer(I id,int x){w.receiver.world.character.peers[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{12,{w.receiver.world.character.role.number(12)}},{13,{I(x)}},{14,{I(300)}}});}
};
void start(){
    Rig r;check(r.ready(),"có bãi vừa sức: sẵn sàng");
    r.crafter.jobs=2;
    for(int i=0;i<20&&r.hunter.goals.empty();++i)(void)r.tick();
    check(r.crafter.ticks==6&&r.crafter.asked==3,"làm hết việc của Crafter rồi mới ra bãi");
    check(r.spot()=="15/2E"&&r.goal().monster==1015&&r.goal().kills==0,"bot 478: Tinh Anh cấp 15, bãi thứ role 17 chia dư 3");
    check(r.log.count("train=SPOT map=15 monster=1015 level=15 area=2 mode=elite rate=478 reason=start\n")==1,"log SPOT\n"+r.log.text.str());
    check(r.train->status().reason=="Farm Tinh Anh ở map 15 (quái cấp 15), bình hôm nay 0/10","câu trạng thái: "+r.train->status().reason);
    const auto f=r.train->focus();check(f&&f->task==0&&f->target==c::QuestTarget::kill_monster&&!f->ready,"Sống sót biết đang săn, không phải nhiệm vụ");
    check(!r.train->power_need(),"farm không bao giờ báo thiếu sức");
    const auto ticks=r.hunter.ticks;(void)r.tick(5);check(r.hunter.ticks==ticks+5&&r.hunter.goals.size()==1,"cứ thế đánh, không giao lại");
}
void craft_first(){
    {   Rig r;r.crafter.jobs=1000;(void)r.tick(50);
        check(r.hunter.goals.empty()&&r.train->status().reason.find("làm nghề")!=std::string::npos,"còn việc thì chưa ra bãi");
        r.train->set_active(false);check(r.train->status().busy,"đang chế dở");(void)r.tick(5);
        check(!r.train->status().busy&&r.hunter.goals.empty(),"tắt: xong việc đang chế thì thôi");}
    {   Rig r;r.crafter.jobs=1;r.crafter.fails=true;(void)r.tick(4);check(r.hunter.goals.size()==1,"Crafter hỏng thì vẫn đi farm");}
}
void yield(){
    Rig r;(void)r.tick(2);r.hunter.fight=5000;r.hunter.busy=true;
    r.train->set_active(false);check(r.train->status().busy,"đang đánh dở một con");
    const auto ticks=r.hunter.ticks;(void)r.tick(3);
    check(r.hunter.ticks==ticks+3&&r.train->status().busy&&r.hunter.stops==0,"đánh nốt con đang đánh");
    r.hunter.fight=0;(void)r.tick();check(r.hunter.stops==1&&r.train->status().busy,"con đó chết: thôi, đòn cuối còn chờ server");
    r.hunter.busy=false;(void)r.tick();
    check(!r.train->status().busy&&!r.hunter.on&&!r.train->focus(),"đóng xong thì hết bận");
    const auto after=r.hunter.ticks;(void)r.tick(5);check(r.hunter.ticks==after,"tắt rồi thì không làm gì thêm");
    r.train->set_active(true);(void)r.tick(2);check(r.hunter.goals.size()==2&&r.log.count("reason=start")==2,"bật lại thì chọn bãi lại từ đầu");
    {   // Con nhiều máu: nhường tối đa 10 giây rồi bỏ, kể cả máu nó còn (KiemTheMobile#524).
        Rig big;(void)big.tick(2);big.hunter.fight=60000;big.train->set_active(false);
        (void)big.tick();big.w.now+=9000;(void)big.tick();check(big.hunter.stops==0&&big.train->status().busy,"chưa đủ 10 giây: đánh tiếp");
        big.hunter.busy=true;big.w.now+=1500;(void)big.tick();check(big.hunter.stops==1&&big.train->status().busy,"đủ 10 giây: thôi, chờ đòn cuối");
        big.hunter.busy=false;(void)big.tick();check(!big.train->status().busy&&!big.hunter.on,"hết bận dù con đó chưa chết");
        big.train->set_active(true);(void)big.tick(2);big.hunter.fight=60000;big.train->set_active(false);(void)big.tick();
        check(big.train->status().busy&&big.hunter.stops==2,"lần nhường sau đếm lại từ đầu");
    }
    Rig walk;(void)walk.tick(2);walk.hunter.busy=walk.mover.walk=true;walk.train->set_active(false);(void)walk.tick();
    check(walk.mover.cancels>0,"đang đi bộ tới bãi thì dừng ngay, không đi hết đường");
}
void held(){
    Rig r;(void)r.tick(2);r.hunter.t.held=1;(void)r.tick(2);
    check(r.spot()=="15/1E"&&r.log.count("area=1 mode=elite rate=478 reason=held")==1,"con quá sức chiếm bãi: sang bãi khác cùng cấp\n"+r.log.text.str());
    r.hunter.t.held=1;(void)r.tick(2);r.hunter.t.held=1;(void)r.tick(2);
    check(r.goal().map==55&&!r.goal().elite,"mọi bãi cấp 15 bị chiếm: đánh quái thường");
    r.power.mark.level=56;(void)r.tick(3);
    check(r.spot()=="15/2E"&&r.log.count("reason=power")==1,"mạnh lên: quên các bãi bị chiếm, quay lại farm Tinh Anh");
    Rig full;full.d->drop={};for(int i=0;i<3;++i){(void)full.tick(2);full.hunter.t.held=1;}
    for(int i=0;i<4;++i)(void)full.tick(2);
    const auto n=full.hunter.goals.size();full.hunter.t.held=1;(void)full.tick(5);
    check(full.goal().map==55&&full.hunter.goals.size()==n,"cấp 55 bị chiếm hết: quay lại một bãi rồi ở yên đó");
}
void no_elite(){
    Rig r;(void)r.tick(2);r.hunter.t.normal=50;(void)r.tick();check(r.hunter.goals.size()==1,"50 con: chưa bỏ");
    r.hunter.t.elite=1;(void)r.tick();r.hunter.t.normal=100;(void)r.tick();check(r.hunter.goals.size()==1,"có Tinh Anh ra thì đếm lại từ đó");
    r.hunter.t.normal=101;(void)r.tick(2);check(r.spot()=="15/1E"&&r.log.count("reason=no-elite")==1,"51 con không ra gì: bỏ bãi");
    r.hunter.t.held=1;(void)r.tick(2);r.hunter.t.held=1;(void)r.tick(2);check(r.goal().map==55,"bãi đó bị tránh");
    Rig n(70);(void)n.tick(2);check(!n.goal().elite,"bot yếu đánh quái thường");n.hunter.t.normal=500;(void)n.tick(2);
    check(n.hunter.goals.size()==1,"đánh quái thường thì không đợi Tinh Anh");
}
void others(){
    {   Rig r;(void)r.tick(2);r.arrive();r.hunter.t.others=1;r.peer(99,500);(void)r.tick(2);
        check(r.spot()=="15/1E"&&r.log.count("reason=others")==1,"có người đang đánh sẵn: đi bãi khác, dù mã bot nhỏ hơn");}
    {   Rig r;(void)r.tick(2);r.hunter.t.others=1;(void)r.tick(2);check(r.hunter.goals.size()==1,"chưa tới bãi thì chưa xét");}
    {   Rig r;(void)r.tick(2);r.arrive();(void)r.tick();r.peer(99,500);r.hunter.t.others=1;(void)r.tick(3);
        check(r.hunter.goals.size()==1,"tới cùng lúc: bot mã nhỏ hơn ở lại");}
    {   Rig r;(void)r.tick(2);r.arrive();(void)r.tick();r.peer(5,500);r.hunter.t.others=1;(void)r.tick(3);
        check(r.hunter.goals.size()==2,"tới cùng lúc: bot mã lớn hơn đi");}
    {   Rig r;(void)r.tick(2);r.arrive();(void)r.tick(25);r.peer(5,500);r.hunter.t.others=1;(void)r.tick(3);
        check(r.hunter.goals.size()==1,"đang farm mà có người tới sau: ở lại");}
}
void unreachable(){
    Rig r;(void)r.tick(2);r.hunter.answer=c::TickResult::idle;(void)r.tick(3);
    check(r.spot()=="15/1E"&&r.log.count("reason=unreachable")==1,"Hunter thôi vì không tới được: bãi khác");
    // Quá sức cả loại quái: không thử từng bãi của nó.
    Rig s(70);(void)s.tick(2);check(s.goal().map==55,"quái thường cấp 55");
    s.hunter.strong=g::TooStrong{55,1055};s.hunter.answer=c::TickResult::idle;(void)s.tick(2);s.hunter.strong.reset();
    check(s.goal().map==45&&s.log.count("train=SPOT")==2,"đổi loại quái ngay");
    // Tránh hết thì nghỉ 10 phút, rồi xem lại.
    Rig e;e.hunter.accept=false;for(int i=0;i<40;++i)(void)e.tick();
    check(!e.ready()&&e.log.count("train=IDLE")==1&&e.log.count("train=SPOT")==9,"không bãi nào tới được: thôi, log một lần");
    e.w.now+=600000;check(!e.ready()&&e.log.count("train=IDLE")==2,"10 phút sau xem lại một lần");
    e.w.now+=3600000;check(e.ready(),"hết hạn tránh thì lại sẵn sàng");
}
void pirates(){   // KiemTheMobile#421: chọn bãi mà không nhìn hải tặc đứng cạnh.
    const auto foe=[](Farm& d,int map,int x){d.base.monsters.push_back({map,3000,55,"Hải tặc",false,{{{x,300},100,1}},507800});};
    {   auto d=world();d->drop={};auto& far=d->base.monsters[2];check(far.map==55,"bãi cấp 55");far.areas[0].at.x=2000;foe(*d,55,500);
        Rig r(478,d);(void)r.tick(2);check(r.spot()=="55/0N","chỉ còn bãi ngoài tầm hải tặc, dù role 17 chia dư 3 là bãi 2: "+r.spot());}
    {   auto d=world();d->drop={};foe(*d,55,300);Rig r(478,d);(void)r.tick(2);check(r.goal().map==45,"cả ba bãi trong tầm: loại quái khác");}
    {   auto d=world();d->drop={};for(int map:{15,45,55})foe(*d,map,300);Rig r(478,d);check(r.ready(),"không bãi nào ngoài tầm: vẫn farm");(void)r.tick(2);check(r.goal().map==55,"chọn như cũ");}
}
void deaths(){
    Rig r;r.d->drop={};auto n=std::make_unique<Rig>(478,r.d);(void)n->tick(2);check(n->goal().map==55,"quái thường cấp 55");
    auto& role=n->w.receiver.world.character.role;
    for(int i=0;i<3;++i){
        check(n->goal().map==55,"chưa đủ số lần chết thì ở lại");
        role.set(16,0);n->w.with([&](c::GameIo& io){n->train->observe({166,{}},{},io);n->train->observe({166,{}},{},io);return 0;});
        role.set(16,100);n->w.with([&](c::GameIo& io){n->train->observe({166,{}},{},io);return 0;});
        (void)n->tick(2);
    }
    check(n->goal().map==45&&n->log.count("reason=deaths")==1,"chết 3 lần trong 10 phút: xuống quái cấp thấp hơn");
    n->power.mark.skills[1]=2;(void)n->tick(3);check(n->goal().map==55,"mạnh lên thì thử lại cấp cũ");
}
void bottles(){
    Rig r;(void)r.tick(2);r.looter.count[16001]=4;(void)r.tick();
    check(r.log.count("bottles=4 limit=10")==1,"có bình thì ghi STATE ngay");
    r.heart(10*day_ms+1000);r.looter.count[16005]=5;(void)r.tick();
    check(r.train->status().reason.find("9/10")!=std::string::npos,"bình rơi trước nhịp tim đầu tiên vẫn là của hôm nay: "+r.train->status().reason);
    r.looter.count[2950]=7;r.hunter.fight=1000;r.looter.count[16005]=6;(void)r.tick(3);
    check(r.hunter.goals.size()==1,"đủ bình lúc đang đánh: đánh nốt con đó");
    r.hunter.fight=0;(void)r.tick(3);
    check(r.goal().map==55&&!r.goal().elite&&r.log.count("mode=normal rate=478 reason=capped")==1,"đủ bình: chuyển sang quái thường");
    check(r.train->status().reason=="Farm quái cấp 55 lấy kinh nghiệm, hôm nay đã đủ bình","câu trạng thái: "+r.train->status().reason);
    check(r.crafter.asked==2,"đổi bãi thì hỏi lại việc của Crafter");
    r.heart(11*day_ms-1);(void)r.tick(3);check(r.hunter.goals.size()==2,"chưa sang ngày");
    r.heart(11*day_ms);(void)r.tick(3);
    check(r.goal().map==15&&r.goal().elite&&r.log.count("reason=new-day")==1,"sang ngày theo giờ máy chủ: farm Tinh Anh lại");
    check(r.train->status().reason.find("0/10")!=std::string::npos,"đếm lại từ 0");
    Rig quiet;quiet.d->drop={};Rig none(478,quiet.d);(void)none.tick(2);
    check(!none.goal().elite&&none.train->status().reason=="Farm quái cấp 55 lấy kinh nghiệm","server chưa có luật rơi: coi như luôn đủ bình");
}
void power(){
    Rig r;(void)r.tick(2);r.power.rate=335;(void)r.tick(5);check(r.hunter.goals.size()==1,"tốc độ đo nhích xuống: không đổi bãi");
    r.power.mark.gear[3]={100,5};r.power.rate=0;(void)r.tick(3);
    check(r.goal().map==55&&!r.goal().elite&&r.log.count("rate=0 reason=power")==1,"đổi đồ: số đo cũ bỏ, ra bãi cấp bot để đo lại");
    r.power.rate=478;(void)r.tick(3);check(r.goal().map==15&&r.goal().elite,"có số đo thì chọn lại");
    r.power.mark.level=56;(void)r.tick(3);check(r.hunter.goals.size()==3,"mạnh lên mà vẫn là quái đó, cách đánh đó: ở lại");
}
void state(){
    Rig r;(void)r.tick(2);r.w.receiver.world.character.role.set(9,1250);r.hunter.t.normal=3;(void)r.tick();
    check(r.log.count("train=STATE")==0,"con thường không ghi từng con");
    (void)r.tick(100);check(r.log.count("train=STATE map=15 area=2 normal=3 elite=0 leader=0 bottles=0 limit=10 exp=250\n")==1,"mỗi 60 giây một dòng\n"+r.log.text.str());
    r.hunter.t.elite=1;(void)r.tick();check(r.log.count("elite=1 leader=0")==1,"hạ Tinh Anh thì ghi ngay");
}
void reach(){
    auto d=world();d->base.maps[15].copy_scene=true;Rig a1(478,d);(void)a1.tick(2);check(a1.goal().map!=15,"không vào phụ bản");
    d=world();d->base.maps[343].copy_scene=true;Rig in(478,d);for(int map:{343,1641}){in.at(map,100,100);check(!in.ready()&&in.log.count("train=IDLE")==0,"phụ bản, chiến trường không có đường ra: chưa kết luận hết bãi");}
    in.at(6,100,100);check(in.ready(),"vừa ra khỏi phụ bản là có bãi ngay");
    d=world();d->base.maps[55].level=60;d->drop={};Rig b(478,d);(void)b.tick(2);check(b.goal().map==45,"map đòi cấp cao hơn thì không chọn");
    d=world();d->base.gate_list.clear();Rig none(478,d);check(!none.ready(),"không đường nào ra bãi: không sẵn sàng");
    c::NpcService x;x.kind=c::NpcServiceKind::travel;x.npc=5;x.map=6;x.to_map=45;d->travels={x};Rig n(478,d);check(n.ready(),"đi bằng NPC dịch chuyển");
    (void)n.tick(2);check(n.goal().map==45,"tới map đó");
    Rig off(478,d,R"({"route_travel":false})");check(!off.ready(),"tắt route_travel thì thôi");
}
} // namespace
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"start",&start},{"craft_first",&craft_first},{"yield",&yield},{"held",&held},{"no_elite",&no_elite},{"others",&others},
            {"unreachable",&unreachable},{"pirates",&pirates},{"deaths",&deaths},{"bottles",&bottles},{"power",&power},{"state",&state},{"reach",&reach}})
        try{run();std::cout<<"train "<<name<<"=PASS\n";}catch(const std::exception& e){++bad;std::cerr<<"train "<<name<<"=FAIL "<<e.what()<<"\n";}
    std::cout<<"gameplay-train checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
