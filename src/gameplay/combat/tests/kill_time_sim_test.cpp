// Tối đa 2 phút một con quái (KiemTheMobile#298) khi chơi thật: quái hồi máu theo nhịp server, sát thương lúc trúng lúc né, bot nghỉ giữa
// trận, Tinh Anh lẫn trong quái thường. Dựng theo ca QA 175, 26/12/2026: quái 418 (111.150 máu) ở map 59, bot ra đòn mỗi 0,9 giây, khoảng
// 150 máu mỗi đòn. Server giả trả lời từng đòn, hồi máu quái mỗi 5 giây (MonsterDeadHelper.cs:204-226) và chỉ gửi quái trong tầm nhìn.
#include "../contract/combat.hpp"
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
std::shared_ptr<Data> cave(I config_hp){
    auto d=std::make_shared<Data>();auto& m=d->add_map(59,0);
    m.width=m.height=4000;m.cols=m.rows=256;m.walkable.assign(256*256,1);d->add_map(6,0);
    c::MonsterSpawn spawn{59,418,35,"Vô Ưu Tử",true,{}};
    for(auto p:fields)spawn.areas.push_back({{int(p.x),int(p.y)},100,1});
    spawn.max_hp=config_hp;d->monsters.push_back(spawn);d->attack=c::AttackSkill{1,140,0};
    return d;
}
struct Mob{Spot at;double hp=0,full=0,heal=0;bool dead=false;};   // heal: máu hồi mỗi 5 giây
struct Sim {
    Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;std::mt19937 dice{298};
    std::map<I,Mob> mobs;std::map<I,std::vector<std::uint64_t>> casts;   // con nào bị đánh, lúc nào
    std::size_t served=0;std::uint64_t start=0,healed=0,moved=0,still=0,asked=0;
    unsigned refused=0;std::string refusal;bool failed=false,wild=false,special=false;double power=150;
    explicit Sim(const std::string& extra="{}",I config_hp=0){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(cave(config_hp),{m});h->set_behavior_config(fixture::behavior(extra));
        w.bind(59,1000,1000,{},39);start=moved=healed=w.now;
        old=std::cout.rdbuf(out.rdbuf());
    }
    double spent(I id)const{const auto& c=casts.at(id);return double(c.back()-c.front())/1000;}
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
            if(line.find("main-power=")!=std::string::npos||(line.find("BLOCKED")!=std::string::npos&&line.find("cooldown")==std::string::npos))o<<"\n  "<<line;
        return o.str();}
};
void outhealed(){   // Ba con cùng loại, con nào cũng hồi nhanh bằng sát thương: dừng sớm, và không sang đánh con kế bên.
    Sim f;for(std::size_t i=0;i<fields.size();++i)f.mob(I(i+1),{fields[i].x+60,fields[i].y},111150,900);
    f.until([&]{return f.refused>0;},120);
    CHECK(f.refused&&f.casts.size()==1&&f.spent(1)<=32,"dừng trong khoảng 20 giây, đã đánh "+std::to_string(f.spent(1)));
    CHECK(f.count("main-power=REFUSE task=254 monster=418 map=59 why=")==1&&f.h->too_strong()&&!f.h->status().busy,"ghi log một lần, trả quyền cho hoạt động");
    const auto hits=f.casts[1].size();f.until([]{return false;},900);
    CHECK(!f.failed&&f.casts[1].size()==hits&&f.casts.size()==1,"chờ 15 phút không phải lý do để đánh lại");
}
void slow(){   // Con vừa sức: khoảng 90 giây một con, mỗi đòn từ 0 (né) tới gấp đôi mức thường. Bỏ nhầm là mất trắng.
    for(unsigned seed=1;seed<=24;++seed){
        Sim f;f.wild=true;f.dice.seed(seed);f.mob(1,{1060,1000},12000,100);
        f.until([&]{return f.mobs[1].dead||f.refused;},300);
        CHECK(f.mobs[1].dead&&f.count("main-power=")==0,"sát thương thất thường vẫn đánh hết, lượt "+std::to_string(seed));
    }
}
void breaks(){   // Ăn, uống, ngồi giữa trận: nghỉ không bị tính là đánh không lại, mà cũng không làm mới được 2 phút.
    Sim f;f.mob(1,{1060,1000},10000,60);
    for(int i=0;i<20&&!f.mobs[1].dead;++i){f.until([&]{return f.mobs[1].dead;},30);if(!f.mobs[1].dead)f.away(7);}
    CHECK(f.mobs[1].dead&&f.count("main-power=")==0,"nghỉ 7 giây mỗi nửa phút vẫn hạ được");
    Sim x;x.mob(1,{1060,1000},100000,3000);double fought=0;   // cứ nghỉ là quái hồi đầy
    while(!x.refused&&fought<600){x.until([&]{return x.refused>0;},12);fought+=12;if(!x.refused)x.away(40);}
    check(x.refused&&fought<=150,"cộng dồn các lần đánh cùng một con, đã đánh "+std::to_string(fought)+"\n"+x.state());
}
void elites(){   // Tinh Anh cùng mã quái, máu nhiều hơn config: chỉ bỏ con đó, đánh con thường.
    Sim f("{}",5000);f.mob(1,{1060,1000},111150,0);f.mob(2,{1000,3060},5000,0);
    f.until([&]{return f.mobs[2].dead;},300);
    CHECK(f.mobs[2].dead&&f.refused==0&&f.count("main-power=SKIP task=254 actor=1 monster=418")==1&&f.count("main-power=REFUSE")==0,"bỏ một con, không bỏ cả loại");
    const auto hits=f.casts[1].size();f.until([]{return false;},120);
    CHECK(f.casts[1].size()==hits&&!f.failed,"không quay lại con Tinh Anh đó");
}
void stronger(){   // Lên cấp, đánh mạnh hơn: được đo lại và hạ được.
    Sim f;f.mob(1,{1060,1000},30000,0);f.until([&]{return f.refused>0;},120);
    CHECK(f.refused==1,"30.000 máu, 3 phút: quá sức");
    f.w.receiver.world.character.role.set(5,40);f.power=400;const auto hits=f.casts[1].size();
    f.until([&]{return f.mobs[1].dead;},150);
    CHECK(f.mobs[1].dead&&f.casts[1].size()>hits&&f.count("main-power=REFUSE")==1,"mạnh lên: tự đánh lại và hạ được");
}
void pirate(){   // HuntGoal::special: người gọi tự giới hạn bằng thời gian, Hunter không bỏ.
    Sim f;f.special=true;f.mob(1,{1060,1000},507800,900);
    f.until([]{return false;},600);
    CHECK(f.count("main-power=")==0&&f.refused==0&&f.casts[1].size()>500,"hải tặc: đánh tiếp");
}
} // namespace
int main(){
    std::ostringstream bad;
    for(const auto& [name,run]:std::initializer_list<std::pair<const char*,void(*)()>>{{"outhealed",outhealed},{"slow",slow},{"breaks",breaks},
        {"elites",elites},{"stronger",stronger},{"pirate",pirate}})
        try{run();}catch(const std::exception& e){bad<<"combat-kill-time-sim=FAIL "<<name<<": "<<e.what()<<"\n";}
    if(!bad.str().empty()){std::cerr<<bad.str();return 1;}
    std::cout<<"combat-kill-time-sim=PASS checks="<<checks<<"\n";return 0;
}
