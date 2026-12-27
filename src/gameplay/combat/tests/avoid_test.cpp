// KiemTheMobile#308: bãi săn nằm trong tầm tự đánh của hải tặc. Ca thật QA 175, 26/12/2026: nhiệm vụ 361, quái 2132, map 87; hai bot
// vào từ cổng, tới bãi gần nhất (4485, 5724), đứng xa 458 nên lọt vào tầm 600 của hải tặc 3002 và chết 32 lần.
#include "../contract/combat.hpp"
#include "../danger.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
#define CHECK(ok,why) do{const bool good=(ok);check(good,good?std::string():std::string(why)+"\n"+f.state()+"\n"+f.out.str());}while(0)
namespace {
struct Spot{double x=0,y=0;};
double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}
constexpr Spot gate{1727,4661},pirate{3526,5715};
// Monsters.xml của map 87 (dasanguan): sáu bãi 2132 (Radius 300, Num 20) và bốn hải tặc cấp 55 (Radius 100).
const std::vector<Spot> camps{{6301,6153},{4485,5724},{6034,5313},{7500,5378},{7351,4229},{4658,6551}};
const std::vector<std::pair<int,Spot>> pirates{{2999,{680,3120}},{3000,{6286,1691}},{3001,{7103,6809}},{3002,pirate}};
struct Walker final : g::Mover {
    World* w=nullptr;std::vector<g::MoveGoal> goals;bool walk=false,there=false,halt=false;std::uint64_t last=0;
    std::function<bool(Spot)> open=[](Spot){return true;};
    Spot at()const{const auto& r=w->receiver.world.character.role;return {double(r.number(13)),double(r.number(14))};}
    void put(Spot p){auto& r=w->receiver.world.character.role;r.set(13,I(std::lround(p.x)));r.set(14,I(std::lround(p.y)));}
    bool go(const g::MoveGoal& goal)override{
        if(!open({double(goal.at.x),double(goal.at.y)}))return false;
        goals.push_back(goal);walk=true;there=false;last=w->now;return true;}
    void cancel()override{if(walk)halt=true;}
    bool walking()const override{return walk;}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo& io)override{
        if(walk){
            const Spot to{double(goals.back().at.x),double(goals.back().at.y)},from=at();
            const double left=gap(from,to),step=0.33*double(io.now_ms-last);   // cưỡi ngựa: tốc 22
            if(left<=step){put(to);walk=false;there=true;}
            else if(step>=2){put({from.x+(to.x-from.x)*step/left,from.y+(to.y-from.y)*step/left});last=io.now_ms;}
        }
        if(halt){halt=walk=false;return c::TickResult::idle;}
        return walk?c::TickResult::working:c::TickResult::idle;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walk||halt,""};}
};
std::shared_ptr<Data> field(const std::vector<Spot>& areas){
    auto d=std::make_shared<Data>();auto& m=d->add_map(87,45);
    m.width=8200;m.height=7400;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    c::MonsterSpawn quest{87,2132,55,"Thiết Diều Tử",true,{},4000};
    for(auto p:areas)quest.areas.push_back({{int(p.x),int(p.y)},300,20});
    d->monsters.push_back(quest);
    for(auto& [id,p]:pirates)d->monsters.push_back({87,id,55,"Hải tặc",false,{{{int(p.x),int(p.y)},100,1}},507800});
    d->attack=c::AttackSkill{1,520,0};
    return d;
}
struct Sim {
    Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;
    struct Shot{int code;Spot from,mob;};std::vector<Shot> shots;
    std::map<I,std::pair<Spot,int>> all;   // mọi quái trên map: chỗ đứng, mã
    std::size_t seen=0;I bullet=9000;bool plain=false;   // plain: gửi hải tặc với loại 0
    explicit Sim(const std::vector<Spot>& areas=camps,Spot at=gate,g::HuntGoal goal={87,2132,0,0,0,"361"}){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
            {"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(field(areas),{m});h->set_behavior_config(fixture::behavior("{\"hunt_max_kill_ms\":3600000}"));   // quái ở đây 100.000 máu, không chết
        w.bind(87,int(at.x),int(at.y),{},52);
        I id=100;for(auto p:areas)for(int i=0;i<8;++i)all[++id]={{p.x+280*std::cos(i*0.785),p.y+280*std::sin(i*0.785)},2132};
        for(auto& [code,p]:pirates)all[code]={p,code};
        check(h->hunt(goal),"nhận mục tiêu");
        old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    void step(){
        const auto hero=m.at();auto& near=w.receiver.world.population.monsters;
        for(auto& [id,mob]:all){
            const bool view=std::abs(hero.x-mob.first.x)<800&&std::abs(hero.y-mob.first.y)<800;
            if(!view)near.erase(id);
            else if(!near.contains(id))near[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(mob.first.x)}},
                {7,{I(mob.first.y)}},{9,{I(100000)}},{11,{I(mob.second)}},{12,{I(2)}},{17,{I(mob.second==2132||plain?0:4)}}});
            else{near[id]->set(6,I(mob.first.x));near[id]->set(7,I(mob.first.y));}
        }
        check(w.tick(*h,50)!=c::TickResult::failed,"không dừng hẳn\n"+out.str());
        while(seen<w.frames.size()){
            const auto frame=w.frames[seen++];if(frame.command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",frame.body,{1});check(bool(row),"gói đánh");
            I target=0;for(auto& [tag,v]:*row)if(tag==3)target=std::get<I>(v.data);
            const auto from=m.at();shots.push_back({all[target].second,from,all[target].first});
            const I id=++bullet,x=I(from.x),y=I(from.y);auto& mob=*near[target];
            w.now+=60;w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}},{2,{x}},{3,{y}}});
            w.message(*h,45012,"g2_c_create_bullet",{{1,{id}},{2,{I(8)}},{3,{x}},{4,{y}},{5,{x}},{6,{y+100}},{7,{I(-1)}},{8,{I(600)}},{9,{100.0}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
            w.message(*h,45013,"g2_c_bullet_explode",{{1,{id}},{2,{I(8)}},{3,{x}},{4,{y}},{5,{0.0}},{6,{target}}});
            mob.set(9,mob.number(9)-100);
            w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{target}},{3,{I(4)}},{4,{I(100)}},{5,{mob.number(9)}}});
        }
    }
    bool until(std::size_t casts,double seconds){
        const auto end=w.now+std::uint64_t(seconds*1000);while(shots.size()<casts&&w.now<end)step();return shots.size()>=casts;}
    std::size_t count(const std::string& text)const{
        const auto log=out.str();std::size_t n=0;for(auto at=log.find(text);at!=std::string::npos;at=log.find(text,at+1))++n;return n;}
    double danger()const{   // bot đứng đánh gần hải tặc nhất là bao nhiêu
        double least=1e9;for(auto& x:shots)for(auto& [code,p]:pirates)least=std::min(least,gap(x.from,p));return least;}
    std::string state()const{
        std::ostringstream o;o<<"bot ("<<m.at().x<<","<<m.at().y<<") lý do: "<<h->status().reason<<" đòn="<<shots.size()<<" gần hải tặc nhất="<<danger();
        for(auto& x:m.goals)o<<"\n  -> "<<x.at.x<<","<<x.at.y;return o.str();}
};
void ticket_case(){
    Sim f;CHECK(f.until(20,60),"có đánh");
    CHECK(f.danger()>700,"mọi đòn đều đứng ngoài tầm tự đánh");
    CHECK(f.count("main-hunt=AVOID monster=3002 actor=0 map=87 distance=959 skip-x=4485 skip-y=5724 to-x=6034 to-y=5313")==1,"log bãi bỏ và bãi chọn, một lần");
}
void no_safe_camp(){   // Không bãi nào an toàn: chọn bãi xa nhất, không đứng yên.
    Sim f({{3800,5715},{4485,5724}});CHECK(f.until(5,60),"vẫn đánh");
    for(auto& x:f.shots)CHECK(gap(x.mob,{4485,5724})<=290,"đánh quái của bãi xa hơn");
}
void pirate_goal(){   // Mục tiêu chính là hải tặc: không tránh nó.
    // observed_targets bỏ mọi con có MonsterType khác 0, kể cả mục tiêu đặc biệt; ca này chỉ kiểm việc không tránh.
    Sim f(camps,gate,{87,3002,1,0,0,"pirate 6000",true});f.plain=true;
    CHECK(f.until(5,60)&&f.shots[0].code==3002&&f.count("AVOID")==0,"đánh hải tặc 3002");
}
void pirate_comes(){   // Đang đánh thì hải tặc tới sát (20:54:09: cách 82): bỏ bãi, không quay lại, không chạy qua chạy lại.
    Sim f;CHECK(f.until(5,60),"đang đánh");
    const auto first=f.m.at();f.all[3001].first={first.x+80,first.y};
    const auto was=f.shots.size();CHECK(f.until(was+30,90),"đánh tiếp ở bãi khác");
    std::size_t stayed=0;for(std::size_t i=was;i<f.shots.size();++i)stayed+=gap(f.shots[i].from,f.all[3001].first)<=600;
    CHECK(stayed<=1,"rời ngay");
    CHECK(f.count("actor=3001 ")==1,"log con áp sát, một lần");
    const auto moves=f.m.goals.size();(void)f.until(f.shots.size()+100,120);
    CHECK(f.m.goals.size()-moves<=2,"đứng yên đánh ở bãi mới");
}
void nowhere_else(){   // Chỉ có một bãi: đánh tiếp, không đứng yên.
    Sim f({{6034,5313}});CHECK(f.until(5,60),"đang đánh");
    f.all[3001].first={f.m.at().x+80,f.m.at().y};
    const auto was=f.shots.size();CHECK(f.until(was+10,20),"không còn bãi khác thì đánh tiếp");
}
void unreachable(){   // Bãi an toàn không có đường tới: săn ở bãi cũ, không đứng yên.
    Sim f({{4485,5724},{7351,4229}});f.m.open=[](Spot p){return p.x<5000;};
    CHECK(f.until(5,60)&&f.count("main-hunt=AVOID-OFF")==1,"săn như thường");
}
void rule(){
    const std::vector<g::combat::Threat> one{{{0,0},0,1,0}};
    const std::vector<c::SpawnArea> areas{{{1000,0},0,1},{{2000,0},0,1}};
    check(g::combat::safe_distance(one,areas,100)==700&&g::combat::safe_distance(one,areas,5000)==2000,"đủ xa, hoặc bãi xa nhất");
    check(g::combat::clearance({},areas[0])>1e30f,"không có quái tự đánh");
}
}
int main(){try{
    rule();ticket_case();no_safe_camp();pirate_goal();pirate_comes();nowhere_else();unreachable();
    std::cout<<"combat-avoid=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-avoid=FAIL "<<e.what()<<"\n";return 1;}}
