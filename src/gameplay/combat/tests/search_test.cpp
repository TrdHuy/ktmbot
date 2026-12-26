// KiemTheMobile#297: bãi trống thì tìm quái đi lạc, không đứng chờ lặp lại. Dựng lại ca thật QA 175, 26/12/2026 12:07–12:43:
// bot ktt3132d03, nhiệm vụ 255, quái 419, map 59; bot chỉ đi qua lại giữa hai điểm sinh gần nhau nhất.
// Server giả chỉ gửi quái trong tầm nhìn như server thật: 40 ô 20 đơn vị mỗi phía, tính theo ô, nửa mở
// (KTGlobal.cs:106-111, Global.cs:5713-5719), cập nhật mỗi 200 ms (ClientManager.DoSpriteMapGridMove).
#include "../contract/combat.hpp"
#include "../search.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
#define CHECK(ok,why) do{const bool good=(ok);check(good,good?std::string():std::string(why)+"\n"+f.state()+"\n"+f.out.str());}while(0)
namespace {
struct Spot{double x=0,y=0;};
double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}
// Monsters.xml của map 59 (longhuhuanjing_1), Radius 100, Num 1, Timeslot 20.
const std::vector<Spot> fields{{6859,2669},{7233,2522},{6899,2064}};
constexpr double speed=0.18;   // MoveSpeed 12: 180 đơn vị/giây
// Mover giả: đi thẳng 180 đơn vị/giây trong map 59.
struct Walker final : g::Mover {
    World* w=nullptr;std::vector<g::MoveGoal> goals;std::vector<std::uint64_t> times;
    bool open=true,walk=false,there=false,halt=false;std::uint64_t last=0;unsigned cancels=0,asked=0;
    std::optional<Spot> wall;   // tới đích này thì mỗi chặng chỉ đi được một giây
    Spot at()const{const auto& r=w->receiver.world.character.role;return {double(r.number(13)),double(r.number(14))};}
    void put(Spot p){auto& r=w->receiver.world.character.role;r.set(13,I(std::lround(p.x)));r.set(14,I(std::lround(p.y)));}
    bool go(const g::MoveGoal& goal)override{
        ++asked;if(!open)return false;
        goals.push_back(goal);times.push_back(w->now);walk=true;there=false;last=w->now;return true;}
    void cancel()override{if(walk){halt=true;++cancels;}}
    bool walking()const override{return walk;}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo& io)override{
        if(walk){
            const Spot to{double(goals.back().at.x),double(goals.back().at.y)},from=at();
            const double left=gap(from,to),step=speed*double(io.now_ms-last);
            if(wall&&gap(*wall,to)<1&&io.now_ms-times.back()>=1000)walk=false;
            else if(left<=step){put(to);last=io.now_ms;walk=false;there=true;}
            else if(step>=2){put({from.x+(to.x-from.x)*step/left,from.y+(to.y-from.y)*step/left});last=io.now_ms;}
        }
        if(halt){halt=walk=false;return c::TickResult::idle;}
        return walk?c::TickResult::working:c::TickResult::idle;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walk||halt,""};}
};
std::shared_ptr<Data> cave(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(59,0);
    m.width=8200;m.height=7400;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    c::MonsterSpawn spawn{59,419,35,"<color=green>Vô Sân Tử</color>",true,{}};
    for(auto p:fields)spawn.areas.push_back({{int(p.x),int(p.y)},100,1});
    d->monsters.push_back(spawn);d->attack=c::AttackSkill{1,140,0};
    return d;
}
std::ostringstream report;   // số đo của từng ca, in ở dòng PASS
struct Sim {
    std::shared_ptr<Data> d;Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;
    std::map<I,Spot> alive;std::uint64_t scan=0,start=0;std::vector<std::uint64_t> glance;std::uint64_t longest=0,still=0,moved=0;bool failed=false;
    explicit Sim(Spot at={6859,2669},const std::string& extra="{}",std::shared_ptr<Data> data=cave()):d(std::move(data)){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(d,{m});h->set_behavior_config(fixture::behavior(extra));
        w.bind(59,int(at.x),int(at.y),{},39);start=moved=w.now;glance.assign(fields.size(),w.now);
        check(h->hunt({59,419,3,0,0,"255"}),"nhận nhiệm vụ 255");
        old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    static bool visible(Spot hero,Spot p){
        const auto near=[](double a,double b){const int d=int(b)/20-int(a)/20;return d>=-40&&d<40;};
        return near(hero.x,p.x)&&near(hero.y,p.y);
    }
    void step(std::uint64_t ms=50){
        const Spot was=m.at();const auto r=w.tick(*h,ms);if(r==c::TickResult::failed)failed=true;
        const Spot hero=m.at();
        if(gap(was,hero)>0)moved=w.now;
        still=std::max(still,w.now-moved);
        for(std::size_t i=0;i<fields.size();++i)if(visible(hero,fields[i])){longest=std::max(longest,w.now-glance[i]);glance[i]=w.now;}
        if(w.now<scan)return;
        scan=w.now+200;auto& seen=w.receiver.world.population.monsters;
        std::erase_if(seen,[&](const auto& e){return !alive.contains(e.first)||!visible(hero,alive[e.first]);});
        for(auto& [id,p]:alive)if(!seen.contains(id)&&visible(hero,p))
            seen[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(p.x)}},{7,{I(p.y)}},{9,{I(166750)}},{11,{I(419)}},{12,{I(2)}}});
    }
    bool struck()const{return std::find(w.sent.begin(),w.sent.end(),45009)!=w.sent.end();}
    template<class F> double until(F&& done,double seconds){   // số giây đã trôi
        const auto from=w.now;while(!done()&&!failed&&double(w.now-from)<seconds*1000)step();return double(w.now-from)/1000;}
    std::size_t count(const std::string& text)const{
        const auto log=out.str();std::size_t n=0;for(auto at=log.find(text);at!=std::string::npos;at=log.find(text,at+1))++n;return n;}
    std::string state()const{
        std::ostringstream o;o<<"bot ("<<m.at().x<<","<<m.at().y<<") lúc "<<double(w.now-start)/1000<<" s, chặng "<<m.goals.size()<<", lý do: "<<h->status().reason;
        for(std::size_t i=0;i<m.goals.size();++i)o<<"\n  "<<double(m.times[i]-start)/1000<<" s -> "<<m.goals[i].at.x<<","<<m.goals[i].at.y;return o.str();}
};
void ticket_case(){
    // Cách điểm sinh gần nhất 648 đơn vị, ngoài tầm nhìn từ hai điểm sinh bot cũ đi qua lại: chỉ thấy từ điểm thứ ba.
    Sim f;const Spot lost{6299,1820};f.alive[1]=lost;
    CHECK(std::abs(gap(lost,fields[2])-650)<5&&!Sim::visible(fields[0],lost)&&!Sim::visible(fields[1],lost),"đúng ca của ticket");
    const auto took=f.until([&]{return f.struck();},600);
    CHECK(f.struck()&&took<=180,"quái cách điểm sinh 650: đánh sau "+std::to_string(took)+" s");
    report<<" ticket="<<took;
}
void out_of_every_view(){
    // Đứng ở điểm sinh nào cũng không thấy, đủ bốn phía của bãi.
    for(const Spot lost:{Spot{5900,1700},Spot{6300,3600},Spot{8120,1300},Spot{7000,1150},Spot{8100,3400}}){
        Sim f;f.alive[1]=lost;
        for(auto p:fields)CHECK(!Sim::visible(p,lost)&&gap(p,lost)>=650,"ngoài tầm nhìn từ mọi điểm sinh");
        const auto took=f.until([&]{return f.struck();},600);
        CHECK(f.struck()&&took<=180,"quái ở "+std::to_string(int(lost.x))+","+std::to_string(int(lost.y))+": đánh sau "+std::to_string(took)+" s");
        report<<" far="<<took;
        // Log ghi quái nào, tìm ở đâu, đã tìm bao lâu; lúc thấy cũng ghi.
        CHECK(f.count("main-hunt=SEARCH monster=419 map=59 x=")>=1&&f.count(" seconds=")>=2&&f.count(" task=255 name=Vô Sân Tử\n")>=1,"log chặng tìm");
        CHECK(f.count("main-hunt=FOUND actor=1 monster=419 map=59 x="+std::to_string(int(lost.x)))==1,"log lúc thấy quái");
    }
}
void respawn(){
    // Quái chỉ chết và chờ hồi. after: số giây từ lúc bot tới bãi. Timeslot của quái thường trong config server: 10, 20, ít nhất là 40.
    for(const auto& [after,limit]:{std::pair{5.0,1.5},std::pair{14.0,1.5},std::pair{20.0,4.0},std::pair{29.0,4.0}})for(std::size_t i=0;i<fields.size();++i){
        Sim f;(void)f.until([]{return false;},after);
        f.alive[1]={fields[i].x+30,fields[i].y-20};
        const auto took=f.until([&]{return f.struck()||f.m.walk;},60);
        // Thấy quái thì đi tới đánh ngay: trừ thời gian đi bộ thẳng tới quái.
        const double walk=gap(f.m.at(),f.alive[1])/180;
        const auto rest=f.until([&]{return f.struck();},60);
        CHECK(f.struck()&&took+rest<=limit+walk+1.5,"hồi sau "+std::to_string(after)+" s ở điểm "+std::to_string(i)+": đánh sau "+std::to_string(took+rest)+" s");
        report<<" respawn"<<after<<"="<<took+rest;
        CHECK(f.count("main-hunt=SEARCH")==0,"quái hồi đúng hạn thì chưa rời bãi đi tìm");
    }
    {   // Đang tìm ở xa thì vẫn ghé nhìn lại bãi: hồi rất muộn vẫn gặp.
        Sim f;(void)f.until([]{return false;},120);
        for(std::size_t i=0;i<fields.size();++i)f.alive[I(i+1)]=fields[i];
        const auto took=f.until([&]{return f.struck();},120);
        CHECK(f.struck()&&took<=60,"hồi muộn: đánh sau "+std::to_string(took)+" s");
        report<<" late="<<took;
    }
}
void long_empty(){
    // Bãi trống mãi: tìm rộng dần, luôn quay lại nhìn các điểm sinh, không hết hunt_max_actions, không đứng yên quá 5 phút.
    auto d=cave();auto& grid=d->maps[59].walkable;
    // Tường dọc x 3000-3020 chia đôi map: phía tây không có đường tới, quái lạc sang đó thì chịu.
    for(int y=0;y<512;++y)grid[std::size_t(150)*512+std::size_t(y)]=0;
    Sim f({6859,2669},"{\"hunt_max_actions\":5}",d);
    (void)f.until([]{return false;},1800);
    CHECK(!f.failed&&f.w.sent.empty(),"không dừng hẳn, không gửi đòn");
    double widest=0,before=0;
    for(std::size_t i=0;i<f.m.goals.size();++i){
        const auto& to=f.m.goals[i];const int cx=to.at.x/20,cy=to.at.y/20;
        CHECK(to.map==59,"không rời map");
        CHECK(to.at.x>0&&to.at.y>0&&to.at.x<8200&&to.at.y<7400&&grid[std::size_t(cx)*512+std::size_t(cy)]==1,"đích đi được");
        CHECK(cx>150,"không đi sang phía bị tường chặn "+std::to_string(to.at.x)+","+std::to_string(to.at.y));
        double away=1e9;for(auto p:fields)away=std::min(away,gap(p,{double(to.at.x),double(to.at.y)}));
        if(f.m.times[i]-f.start<120000)before=std::max(before,away);
        widest=std::max(widest,away);
    }
    CHECK(f.m.cancels>0,"quay lại nhìn điểm sinh: thấy rõ là đủ, không đi tới tận nơi");
    CHECK(widest>=3000&&before<=2400,"tìm rộng dần: 2 phút đầu xa nhất "+std::to_string(before)+", cả lượt "+std::to_string(widest));
    CHECK(f.still<=16000,"không đứng một chỗ quá lâu: "+std::to_string(f.still)+" ms");
    CHECK(f.longest<=240000,"điểm sinh nào cũng được nhìn lại, lâu nhất "+std::to_string(f.longest)+" ms");
    report<<" still-ms="<<f.still<<" unseen-ms="<<f.longest;
    CHECK(f.count("bounded hunt action budget exhausted")==0,"đi tìm không tính vào hunt_max_actions");
}
void no_way(){   // Không đi được đâu: báo lý do một lần, không bận rộn tìm đường mỗi nhịp; có đường lại thì đi tiếp.
    Sim f;f.m.open=false;(void)f.until([]{return false;},120);
    CHECK(!f.failed&&f.count("main-quest=BLOCKED reason=no reachable hunt approach")==1&&f.count("main-hunt=SEARCH")==0,"báo không có đường");
    CHECK(f.m.asked<=40,"thử tìm đường mỗi 15 giây, không phải mỗi nhịp: "+std::to_string(f.m.asked));
    f.m.open=true;CHECK(f.until([&]{return !f.m.goals.empty();},60)<=31,"có đường thì đi tiếp");
}
void on_the_way(){   // Quái lọt vào tầm nhìn khi đang đi tìm: dừng và đánh, không đi nốt chặng.
    Sim f;(void)f.until([&]{return f.count("main-hunt=SEARCH")>=1&&f.m.walk;},120);
    CHECK(f.m.walk&&f.count("main-hunt=SEARCH")>=1,"đang đi tìm");
    const auto cancels=f.m.cancels;const Spot here=f.m.at();f.alive[1]={here.x+300,here.y};
    const auto took=f.until([&]{return f.struck();},20);
    CHECK(f.struck()&&f.m.cancels>cancels&&took<=4,"thấy quái giữa đường: đánh sau "+std::to_string(took)+" s");
    CHECK(f.count("main-hunt=FOUND actor=1")==1,"log lúc thấy quái");
}
void scattered(){   // Điểm sinh rải rác khắp map (như quái 2042 ở map 51): quay lại nhìn không được chiếm hết thời gian tìm.
    const std::vector<Spot> far{{700,700},{4000,900},{7500,700},{7400,6700},{4100,6600},{800,6500}};
    auto d=cave();d->monsters[0].areas.clear();
    for(auto p:far)d->monsters[0].areas.push_back({{int(p.x),int(p.y)},100,1});
    {
        Sim f({700,700},"{}",d);(void)f.until([]{return false;},1200);
        const auto field=f.count(" look=field "),spawn=f.count(" look=spawn ");
        CHECK(field>=2*spawn&&spawn>=6,"tìm "+std::to_string(field)+" chỗ mới, quay lại nhìn "+std::to_string(spawn)+" lần");
        for(auto p:far)CHECK(std::any_of(f.m.goals.begin(),f.m.goals.begin()+5,[&](auto& x){return x.at.x==int(p.x)&&x.at.y==int(p.y);})||p.x+p.y==1400,
                             "ghé đủ các điểm sinh trước");
    }
    {   // Điểm sinh gần nhất đi mãi không tới nơi: thử hai lần rồi sang điểm khác.
        Sim f({2000,2500},"{}",d);f.m.wall=far[0];
        (void)f.until([&]{return !f.m.goals.empty()&&(f.m.goals.back().at.x!=700||f.m.goals.back().at.y!=700);},120);
        CHECK(f.m.goals.size()==3,"hai lần không tới thì đi điểm khác");
    }
}
void after_found(){   // Hạ xong quái đi lạc: bãi trống lần sau lại ghé các điểm sinh trước, không tìm tiếp từ chỗ cũ.
    Sim f;f.alive[1]={5900,1700};(void)f.until([&]{return f.struck();},180);
    CHECK(f.struck(),"đã đánh");
    f.alive.clear();const auto searches=f.count("main-hunt=SEARCH"),goals=f.m.goals.size();
    (void)f.until([&]{return f.m.goals.size()>goals;},60);
    CHECK(f.m.goals.size()>goals&&f.count("main-hunt=SEARCH")==searches,"chặng đầu không phải tìm rộng");
    CHECK(gap({double(f.m.goals.back().at.x),double(f.m.goals.back().at.y)},fields[2])<1,"về điểm sinh gần nhất");
}
void rules(){   // Phần tính toán thuần: một nhịp trong tầm nhìn chưa phải đã nhìn rõ; lâu không xét thì nhìn lại từ đầu.
    using P=ktmcore::gameplay::Position;namespace cb=ktmbot::gameplay::combat;
    cb::FieldSearch x;x.begin(59,{P{1000,1000}},{{{1000,1000},100,1}},1000);
    x.look(59,{1600,1000},1200);check(!x.fresh(0),"vừa vào tầm nhìn: server chưa chắc đã gửi quái");
    x.look(59,{1600,1000},2300);check(x.fresh(0),"trong tầm nhìn hơn 1 giây: nhìn rõ");
    x.look(59,{1600,1000},9000);check(!x.fresh(0),"lâu không xét: không biết bot đã ở đâu");
    x.look(59,{1700,1000},9200);x.look(59,{1700,1000},10400);check(!x.fresh(0),"mép vùng quái hiện ra (Radius 100) còn ngoài tầm nhìn");
}
} // namespace
int main(){try{
    ticket_case();out_of_every_view();respawn();long_empty();no_way();on_the_way();scattered();after_found();rules();
    std::cout<<"combat-search=PASS checks="<<checks<<report.str()<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-search=FAIL "<<e.what()<<"\n";return 1;}}
