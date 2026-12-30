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
std::shared_ptr<Data> field(const std::vector<Spot>& areas,const std::map<int,int>& seeks){
    auto d=std::make_shared<Data>();d->seeks=seeks;auto& m=d->add_map(87,45);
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
    std::size_t seen=0;I bullet=9000;
    explicit Sim(const std::vector<Spot>& areas=camps,Spot at=gate,g::HuntGoal goal={87,2132,0,0,0,"361"},const std::map<int,int>& seeks={}){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
            {"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(field(areas,seeks),{m});h->set_behavior_config(fixture::behavior("{\"hunt_max_kill_ms\":3600000}"));   // quái ở đây 100.000 máu, không chết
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
                {7,{I(mob.first.y)}},{9,{I(100000)}},{11,{I(mob.second)}},{12,{I(2)}},{17,{I(mob.second==2132?0:4)}}});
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
    Sim f(camps,gate,{87,3002,1,0,0,"pirate 6000",true});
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
// ----- Tầm đuổi của từng con (KiemTheMobile#322, AGENTS.md mục cùng tên). Hải tặc 3002 cách bãi (4485, 5724) 959. -----
const g::HuntGoal quest361{87,2132,0,0,0,"361"};
bool only(const Sim& f,Spot camp,std::size_t from=0){
    return f.shots.size()>from&&std::all_of(f.shots.begin()+std::ptrdiff_t(from),f.shots.end(),[&](auto& x){return gap(x.mob,camp)<=290;});}
void seek_all_600(){   // Mọi con 600, ghi tường minh: y như ca thật ở trên.
    Sim f(camps,gate,quest361,{{2132,600},{2999,600},{3000,600},{3001,600},{3002,600}});CHECK(f.until(20,60),"có đánh");
    CHECK(f.count("main-hunt=AVOID monster=3002 actor=0 map=87 distance=959 skip-x=4485 skip-y=5724 to-x=6034 to-y=5313")==1,"cùng bãi bỏ, cùng bãi chọn");
}
void seek_short(){   // Tầm 300: bãi cách 1474 đã an toàn (300 + 520 + góc bãi). Tầm 600 thì chưa.
    const std::vector<Spot> two{{5000,5715},{6034,5313}};
    {Sim f(two,gate,quest361,{{3002,300}});CHECK(f.until(10,60)&&only(f,two[0])&&f.count("AVOID")==0,"tầm 300: đánh ở bãi gần");}
    {Sim f(two);CHECK(f.until(10,60)&&f.count("skip-x=5000 skip-y=5715 to-x=6034 to-y=5313")==1,"tầm 600: sang bãi xa");}
}
void seek_long(){   // Tầm 2000: bãi (6034, 5313) cách 2540 không còn an toàn.
    Sim f(camps,gate,quest361,{{3002,2000}});CHECK(f.until(10,90)&&f.count("skip-x=6034 skip-y=5313 to-x=7351 to-y=4229")==1,"sang bãi ngoài tầm 2000");
    for(auto& x:f.shots)CHECK(gap(x.from,pirate)>2000,"mọi đòn đều đứng ngoài tầm 2000");
}
void seek_zero(){   // Tầm 0: đứng yên, không tự đánh, nên không phải con cần tránh.
    Sim f(camps,gate,quest361,{{3002,0}});CHECK(f.until(10,60)&&only(f,{4485,5724})&&f.count("AVOID")==0,"đánh ở bãi gần nhất");
}
void seek_huge(){   // Tầm phủ cả map: không bãi nào an toàn. Vẫn đánh, không đứng yên.
    Sim f(camps,gate,quest361,{{3002,2000000000}});CHECK(f.until(10,90),"vẫn đánh");
}
void seek_best(){   // Không bãi nào an toàn: so phần dư sau khi trừ tầm từng con, không so khoảng cách. Bãi đầu cách con tầm 300 1300, bãi sau cách con tầm 1200 1500.
    const std::vector<Spot> two{{4826,5715},{5603,6809}};
    Sim f(two,gate,quest361,{{3002,300},{3001,1200}});CHECK(f.until(10,60)&&only(f,two[0]),"chọn bãi dư nhiều hơn");
}
void seek_live(){   // Con tự đánh tới gần lúc đang đánh: xét theo tầm của nó.
    for(const auto& [range,away,leave]:{std::tuple{300,400,false},{750,700,true}}){
        Sim f(camps,gate,quest361,{{3001,range}});CHECK(f.until(5,60),"đang đánh");
        const auto at=f.m.at();f.all[3001].first={at.x-away,at.y};const auto moves=f.m.goals.size(),was=f.shots.size();
        CHECK(f.until(was+30,90),"đánh tiếp");
        const bool left=f.m.goals.size()>moves&&gap(f.shots.back().from,f.all[3001].first)>range;
        CHECK(left==leave,"tầm "+std::to_string(range)+", cách "+std::to_string(away)+(leave?": rời bãi":": đánh tiếp tại chỗ"));
    }
}
void seek_two_live(){   // Hai con cùng tới, tầm 300 và 760, con tầm ngắn được xét trước: chỗ đã nhớ của nó không che con kia.
    const std::vector<Spot> three{{3000,6500},{4700,6500},{3000,4500}};
    Sim f(three,{1700,6500},quest361,{{2999,300},{3000,760},{3001,0},{3002,0}});CHECK(f.until(5,60)&&only(f,three[0]),"đang đánh");
    const auto at=f.m.at();f.all[2999].first={at.x+200,at.y};f.all[3000].first={at.x+700,at.y};const auto was=f.shots.size();
    CHECK(f.until(was+20,90)&&gap(f.shots.back().mob,three[2])<=290,"sang bãi ngoài tầm cả hai");
}
void seek_unknown(){   // Con đang thấy mang mã không có trong danh mục: dùng tầm xa nhất trong các quái của map, ghi log một lần.
    Sim f(camps,gate,quest361,{{4444,-1},{2999,650}});CHECK(f.until(5,60),"đang đánh");
    const auto at=f.m.at();f.all[4444]={{at.x-400,at.y},4444};const auto was=f.shots.size();
    CHECK(f.until(was+20,90)&&gap(f.shots.back().from,f.all[4444].first)>650,"rời bãi");
    CHECK(f.count("main-hunt=SEEK-UNKNOWN monster=4444 map=87 use=650")==1,"log một lần");
}
// Mọi con 600 thì chọn y như công thức trước KiemTheMobile#322 (chép nguyên ở đây): một số 600 chung, so khoảng cách.
void same_as_before(){
    using Position=ktmcore::gameplay::Position;
    unsigned seed=322;const auto pick=[&](int most){seed=seed*1103515245u+12345u;return int((seed>>8)%unsigned(most));};
    unsigned open=0,none=0;
    for(int round=0;round<20000;++round){
        Data d;const int ranges[]{140,458,520,900};const float range=float(ranges[pick(4)]);
        for(int i=1+pick(5);i>0;--i)d.monsters.push_back({87,2999+i,55,"",false,{{{pick(8200),pick(7400)},pick(300),1}},1});
        std::vector<c::SpawnArea> areas;for(int i=1+pick(6);i>0;--i)areas.push_back({{pick(8200),pick(7400)},pick(400),20});
        const auto threats=g::combat::threats_of(d,87);
        const auto old=[&](Position p){float least=1e30f;for(const auto& s:d.monsters)for(const auto& a:s.areas)
            least=std::min(least,(p-Position{float(a.at.x),float(a.at.y)}).length()-g::combat::corner(a.radius));return least;};
        const auto old_area=[&](const c::SpawnArea& a){return old({float(a.at.x),float(a.at.y)})-g::combat::corner(a.radius);};
        float was=-1e30f;for(const auto& a:areas)was=std::max(was,old_area(a));
        was=std::min(was,600+range);
        const float now=g::combat::safe_margin(threats,areas,range);(was==600+range?open:none)++;
        for(const auto& a:areas)check((old_area(a)<was)==(g::combat::margin(threats,a)<now),"cùng bãi được giữ, vòng "+std::to_string(round));
        for(int i=0;i<4;++i){const Position p{float(pick(8200)),float(pick(7400))};
            check((old(p)>=std::min(600.f,was))==(g::combat::margin(threats,p)>=std::min(0.f,now))&&(old(p)<600+range)==(g::combat::margin(threats,p)<range),
                  "cùng chỗ được coi là an toàn, vòng "+std::to_string(round));}
    }
    check(open>1000&&none>1000,"có cả lúc còn bãi an toàn và lúc không");
}
void rule(){
    const std::vector<g::combat::Threat> one{{{0,0},0,1,0,600}};
    const std::vector<c::SpawnArea> areas{{{1000,0},0,1},{{2000,0},0,1}};
    check(g::combat::safe_margin(one,areas,100)==100&&g::combat::safe_margin(one,areas,5000)==1400,"đủ xa, hoặc bãi xa nhất");
    check(g::combat::margin({},areas[0])>1e30f,"không có quái tự đánh");
}
}
int main(){try{
    rule();same_as_before();ticket_case();no_safe_camp();pirate_goal();pirate_comes();nowhere_else();unreachable();
    seek_all_600();seek_short();seek_long();seek_zero();seek_huge();seek_best();seek_live();seek_two_live();seek_unknown();
    std::cout<<"combat-avoid=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-avoid=FAIL "<<e.what()<<"\n";return 1;}}
