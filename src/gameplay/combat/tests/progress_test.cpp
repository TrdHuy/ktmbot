// KiemTheMobile#298: máu quái còn xuống thì đánh tới cùng; đánh lâu mà máu không xuống thêm thì đổi con, đổi chỗ, rồi báo hoạt động đổi
// việc, không đứng im. Dựng lại ca thật QA 175, 26/12/2026: quái 418 (111.150 máu) ở map 59, bot ra đòn mỗi 0,9 giây, khoảng 150 máu
// mỗi đòn. Server giả trả lời từng đòn, hồi máu quái mỗi 5 giây (MonsterDeadHelper.cs:204-226) và chỉ gửi quái trong tầm nhìn.
#include "../contract/combat.hpp"
#include "../progress.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <random>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
#define CHECK(ok,why) do{const bool good=(ok);check(good,good?std::string():std::string(why)+"\n"+f.state());}while(0)
namespace {
struct Spot{double x=0,y=0;};
double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}
const std::vector<Spot> fields{{1000,1000},{1000,3000},{3000,1000}};
// Mover giả: đi thẳng 180 đơn vị/giây.
struct Walker final : g::Mover {
    World* w=nullptr;std::vector<g::MoveGoal> goals;bool walk=false,there=false,halt=false;std::uint64_t last=0;
    Spot at()const{const auto& r=w->receiver.world.character.role;return {double(r.number(13)),double(r.number(14))};}
    void put(Spot p){auto& r=w->receiver.world.character.role;r.set(13,I(std::lround(p.x)));r.set(14,I(std::lround(p.y)));}
    bool go(const g::MoveGoal& goal)override{goals.push_back(goal);walk=true;there=false;last=w->now;return true;}
    void cancel()override{if(walk)halt=true;}
    bool walking()const override{return walk;}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo& io)override{
        if(walk){
            const Spot to{double(goals.back().at.x),double(goals.back().at.y)},from=at();
            const double left=gap(from,to),step=0.18*double(io.now_ms-last);
            if(left<=step){put(to);walk=false;there=true;}
            else if(step>=2){put({from.x+(to.x-from.x)*step/left,from.y+(to.y-from.y)*step/left});last=io.now_ms;}
        }
        if(halt)halt=walk=false;
        return walk?c::TickResult::working:c::TickResult::idle;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walk||halt,""};}
};
std::shared_ptr<Data> cave(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(59,0);
    m.width=m.height=4000;m.cols=m.rows=256;m.walkable.assign(256*256,1);d->add_map(6,0);
    c::MonsterSpawn spawn{59,418,35,"Vô Ưu Tử",true,{}};
    for(auto p:fields)spawn.areas.push_back({{int(p.x),int(p.y)},100,1});
    d->monsters.push_back(spawn);d->attack=c::AttackSkill{1,140,0};
    return d;
}
struct Mob{Spot at;double hp=0,full=0,heal=0;bool dead=false;};   // heal: máu hồi mỗi 5 giây
struct Sim {
    Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;std::mt19937 dice{298};
    std::map<I,Mob> mobs;std::map<I,std::vector<std::uint64_t>> casts;   // con nào bị đánh, lúc nào
    std::size_t served=0;std::uint64_t start=0,healed=0,moved=0,still=0,asked=0,longest_fight=0;
    unsigned refused=0;std::string refusal;bool failed=false,wild=false,special=false;double power=150;
    explicit Sim(const std::string& extra="{}"){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(cave(),{m});h->set_behavior_config(fixture::behavior(extra));
        w.bind(59,1000,1000,{},39);start=moved=healed=w.now;
        old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    void mob(I id,Spot at,double hp,double heal){mobs[id]={at,hp,hp,heal};}
    bool ask(){return h->hunt({59,418,0,0,0,"254",special});}
    void world(){   // hồi máu và tầm nhìn: chạy cả khi bot bận việc khác
        for(;w.now-healed>=5000;healed+=5000)for(auto& [id,x]:mobs)if(!x.dead)x.hp=std::min(x.full,x.hp+x.heal);
        auto& seen=w.receiver.world.population.monsters;const Spot me=m.at();
        const bool here=w.receiver.world.character.role.number(12)==59;
        for(auto& [id,x]:mobs){
            if(x.dead||!here||std::abs(me.x-x.at.x)>780||std::abs(me.y-x.at.y)>780){seen.erase(id);continue;}
            if(!seen.contains(id))seen[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(x.at.x)}},{7,{I(x.at.y)}},
                {9,{I(x.hp)}},{11,{I(418)}},{12,{I(2)}}});
            seen[id]->set(9,I(x.hp));
        }
    }
    void step(){   // một nhịp như chính tuyến: hỏi lại hunt() mỗi decision_ms khi Hunter không bận
        world();
        if(!h->status().busy&&w.now>=asked){asked=w.now+750;if(!ask()){++refused;refusal=h->status().reason;}}
        const Spot was=m.at();
        if(w.tick(*h,50)==c::TickResult::failed)failed=true;
        longest_fight=std::max(longest_fight,h->fight_ms(w.now));
        if(gap(was,m.at())>0)moved=w.now;
        for(;served<w.frames.size();++served){
            if(w.frames[served].command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",w.frames[served].body,{1});check(bool(row),"gói đánh");
            I target=0;for(auto& [tag,v]:*row)if(tag==3)target=std::get<I>(v.data);
            auto& x=mobs.at(target);casts[target].push_back(w.now);moved=w.now;
            double hurt=power;if(wild)hurt*=std::uniform_real_distribution<>(0,2)(dice);
            hurt=std::min(std::floor(hurt),x.hp);x.hp-=hurt;x.dead=x.hp<1;
            w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
            w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{target}},{3,{I(hurt>0?4:1)}},{4,{I(hurt)}},{5,{I(x.hp)}}});
        }
        still=std::max(still,w.now-moved);
    }
    template<class F> double until(F&& done,double seconds){
        const auto from=w.now;while(!done()&&!failed&&double(w.now-from)<seconds*1000)step();return double(w.now-from)/1000;}
    void away(double seconds){   // bot bận việc khác (ăn, uống, về thành): Hunter không được gọi, gói server vẫn tới
        for(const auto to=w.now+std::uint64_t(seconds*1000);w.now<to;w.now+=200){world();w.observe(*h,0,{});}
        moved=w.now;}
    std::size_t count(const std::string& text)const{
        const auto log=out.str();std::size_t n=0;for(auto at=log.find(text);at!=std::string::npos;at=log.find(text,at+1))++n;return n;}
    std::string state()const{
        std::ostringstream o;o<<"lúc "<<double(w.now-start)/1000<<" s, lý do: "<<h->status().reason<<", bị từ chối "<<refused<<", đứng im lâu nhất "<<still<<" ms";
        for(const auto& [id,x]:mobs)o<<"\n  quái "<<id<<": máu "<<x.hp<<"/"<<x.full<<", "<<(casts.contains(id)?casts.at(id).size():0)<<" đòn";
        std::istringstream log(out.str());for(std::string line;std::getline(log,line);)
            if(line.find("GIVE-UP")!=std::string::npos||(line.find("BLOCKED")!=std::string::npos&&line.find("cooldown")==std::string::npos))o<<"\n  "<<line;
        return o.str();}
};
void long_fight(){   // Tiêu chí 1: 3000 đòn mới chết, cấu hình mặc định.
    Sim f;f.mob(1,{1060,1000},3000*150,0);
    f.until([&]{return f.mobs[1].dead;},4000);
    CHECK(f.mobs[1].dead&&f.casts[1].size()==3000,"đánh tới khi hạ được");
    CHECK(f.count("GIVE-UP")==0&&f.refused==0&&f.still<=2000,"không bỏ, không đứng im");
}
void outhealed(){   // Tiêu chí 2: quái hồi nhanh bằng sát thương của bot (5 giây khoảng 5,5 đòn).
    Sim f;for(std::size_t i=0;i<fields.size();++i)f.mob(I(i+1),{fields[i].x+60,fields[i].y},111150,900);
    f.until([&]{return f.casts.size()>=2;},300);
    CHECK(f.casts.size()==2,"bỏ con đầu, sang con khác");
    const auto spent=f.casts[1].back()-f.casts[1].front();
    CHECK(spent<=60000&&f.count("main-hunt=GIVE-UP actor=1 monster=418 map=59")==1&&f.count("reason=no-progress\n")==1,
          "đổi con trong một phút, có log lý do: "+std::to_string(spent)+" ms");
    CHECK(f.longest_fight>=60000,"Outfitter kịp thấy trận dài (weak_kill_ms): "+std::to_string(f.longest_fight));
    f.until([&]{return f.refused>0;},600);
    CHECK(f.casts.size()==3&&f.refused==1&&f.refusal.starts_with("no progress on quest monster 418"),"hết chỗ thì báo hoạt động");
    const auto first=f.casts[1].size();
    f.until([&]{return f.casts[1].size()>first;},900);
    CHECK(f.casts[1].size()>first,"hết hạn thì thử lại");
    const auto rest=f.casts[1][first]-f.casts[1][first-1];
    CHECK(rest>=300000,"không quay lại đánh ngay: "+std::to_string(rest));
    f.until([]{return false;},1800);
    CHECK(!f.failed&&f.still<=20000,"nửa giờ sau vẫn không đứng im");
}
void alone(){   // Chỉ có một con: đi tìm con khác trong lúc chờ thử lại, không đứng im.
    Sim f;f.mob(1,{1060,1000},111150,900);f.until([]{return false;},1200);
    CHECK(!f.failed&&f.still<=20000&&f.count("main-hunt=SEARCH")>=3&&f.count("GIVE-UP")>=2,"đi tìm rồi thử lại");
}
void slow(){   // Máu xuống chậm: mỗi giây chỉ xuống khoảng 1/4 sát thương, mỗi đòn từ 0 (né) tới gấp đôi mức thường.
    for(unsigned seed=1;seed<=24;++seed){
        Sim f;f.wild=true;f.dice.seed(seed);f.mob(1,{1060,1000},111150,600);
        f.until([&]{return f.mobs[1].dead;},7200);
        CHECK(f.mobs[1].dead&&f.count("GIVE-UP")==0,"máu xuống chậm vẫn đánh tới cùng, lượt "+std::to_string(seed));
    }
}
void breaks(){   // Bot ngừng tay để ăn, uống, ngồi: phần quái hồi lúc đó không tính là đánh không lại.
    Sim f;f.mob(1,{1060,1000},60000,600);
    for(int i=0;i<200&&!f.mobs[1].dead;++i){f.until([&]{return f.mobs[1].dead;},30);if(!f.mobs[1].dead)f.away(7);}
    CHECK(f.mobs[1].dead&&f.count("GIVE-UP")==0,"nghỉ 7 giây mỗi nửa phút vẫn hạ được");
    // Đi mua đồ ngay trong map: quái hồi đầy, mức thấp cũ không còn là mốc.
    Sim x;x.mob(1,{1060,1000},60000,300);x.until([&]{return x.mobs[1].hp<20000;},1200);x.away(1100);
    check(x.mobs[1].hp==60000,"quái đã hồi đầy");
    x.until([&]{return x.mobs[1].dead;},1200);
    check(x.mobs[1].dead&&x.count("GIVE-UP")==0,"quay lại đánh từ đầu vẫn hạ được\n"+x.state());
}
void vain_breaks(){   // Cứ nghỉ là quái hồi đầy: hunt_max_actions là trần số đòn không tiến triển.
    Sim f("{\"hunt_max_actions\":100}");f.mob(1,{1060,1000},20000,3000);f.mob(2,{1000,3060},20000,3000);
    while(f.casts.size()<2&&f.w.now<1800000){f.until([&]{return f.casts.size()>1;},4);f.away(40);}
    CHECK(f.casts.size()==2&&f.casts[1].size()<=130&&f.count("reason=no-progress-strikes\n")==1,"hết trần thì sang con khác");
}
void back_from_town(){   // Tiêu chí 3: về thành rồi quay lại thì không mang theo số đo và hạn chờ cũ.
    Sim f;f.mob(1,{1060,1000},111150,900);f.until([&]{return f.count("GIVE-UP")==1;},120);
    CHECK(f.count("GIVE-UP")==1,"đã bỏ con duy nhất");
    auto& role=f.w.receiver.world.character.role;f.h->stop();f.until([&]{return !f.m.walk;},30);
    role.set(12,I(6));f.away(20);role.set(12,I(59));f.m.put({1000,1000});
    f.power=400;const auto n=f.casts[1].size();   // đã sắm đồ
    const auto took=f.until([&]{return f.casts[1].size()>n;},60);
    CHECK(took<=5,"quay lại là đánh ngay: "+std::to_string(took)+" s");
    f.until([&]{return f.mobs[1].dead;},900);
    CHECK(f.mobs[1].dead&&f.count("GIVE-UP")==1,"mạnh hơn thì hạ được");
}
void pirate(){   // HuntGoal::special: người gọi tự giới hạn bằng thời gian, Hunter không bỏ.
    Sim f("{\"hunt_max_actions\":10}");f.special=true;f.mob(1,{1060,1000},507800,900);f.mob(2,{1060,1100},507800,900);
    f.until([]{return false;},600);
    CHECK(f.count("GIVE-UP")==0&&f.refused==0&&f.casts.size()==1&&f.casts[1].size()>500,"hải tặc: đánh tiếp");
}
void rules(){
    ktmbot::gameplay::combat::FightProgress p;p.strike(1,1000,1000,300000);
    for(std::uint64_t t=1500;t<=11000;t+=500)p.watch(1,1000,t);
    check(p.find(1)->stalled==10000&&p.stalled(1,10000)&&!p.stalled(1,10001),"đếm thời gian đánh");
    p.watch(1,1000,14000);check(p.find(1)->stalled==10000,"khoảng bot bận việc khác không tính");
    p.watch(1,999,14500);check(p.find(1)->stalled==0&&p.find(1)->strikes==0,"mức thấp mới: đếm lại từ 0");
    p.strike(1,999,14600,300000);p.watch(1,1400,17000);p.watch(1,1300,17500);
    check(p.find(1)->stalled==500,"hồi máu trong một nhịp nghỉ ngắn vẫn là hồi máu");
    p.watch(1,1500,30000);p.watch(1,1190,30500);check(p.find(1)->stalled==0&&p.find(1)->strikes==1,"nghỉ lâu: mốc thấp dời theo phần hồi, trần đòn thì không");
    p.strike(2,50,400000,300000);check(!p.find(1)&&p.find(2),"lâu không đụng tới thì quên");
}
} // namespace
int main(){
    std::ostringstream bad;
    for(const auto& [name,run]:std::initializer_list<std::pair<const char*,void(*)()>>{{"long_fight",long_fight},{"outhealed",outhealed},
        {"alone",alone},{"slow",slow},{"breaks",breaks},{"vain_breaks",vain_breaks},{"back_from_town",back_from_town},{"pirate",pirate},{"rules",rules}})
        try{run();}catch(const std::exception& e){bad<<"combat-progress=FAIL "<<name<<": "<<e.what()<<"\n";}
    if(!bad.str().empty()){std::cerr<<bad.str();return 1;}
    std::cout<<"combat-progress=PASS checks="<<checks<<"\n";return 0;
}
