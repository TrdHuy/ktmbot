// KiemTheMobile#308: QA 175, 26/12/2026 20:54:02, kttcd55374 (Đường Môn nhánh 1, cấp 52) map 87, quái 2132 cấp 55. Bản cũ đứng cách
// 500 đánh thường 11 giây trên ngựa, xuống ngựa lúc sắp chết, ra một chiêu 69 rồi chết. Server giả: chiêu nhận ngay, nổ trúng mục
// tiêu; 69 hồi 2,5 giây (skill_mintimepercast_v = 45 khung); quái thường đứng yên tới khi bị đánh rồi áp sát tới 60
// (Monster_AI.cs:60-106, KTMonsterAI_ScriptDefault.cs:271).
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
#define CHECK(ok,why) do{const bool good=(ok);check(good,good?std::string():std::string(why)+"\n"+f.summary()+"\n"+f.out.str());}while(0)
namespace {
constexpr int quest=2132,map_id=87;
struct Skill{int id,require,weapon,range;bool foot;I cooldown;bool routed;int cost=0;};
struct Spot{double x=0,y=0;};
double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}
struct Horse final : g::Rider {   // lên, xuống mất 115 ms như log 20:54:13; sau đó khóa 15 giây
    World* w=nullptr;g::Footing foot=g::Footing::ground;std::uint64_t done=0;std::vector<Spot> downs;std::vector<std::uint64_t> at;
    g::Footing footing(const c::GameIo&)const override{return foot;}
    bool worth_mounting(const c::GameIo&,double)const override{return false;}
    bool mount(c::GameIo&)override{return false;}
    bool dismount(c::GameIo& io)override{
        const auto& r=w->receiver.world.character.role;downs.push_back({double(r.number(13)),double(r.number(14))});at.push_back(io.now_ms);
        foot=g::Footing::changing;done=io.now_ms+115;return true;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {foot==g::Footing::changing,""};}
};
struct Walker final : g::Mover {
    World* w=nullptr;Horse* horse=nullptr;std::vector<g::MoveGoal> goals;bool walk=false,there=false,halt=false,wall=false;std::uint64_t last=0;
    Spot at()const{const auto& r=w->receiver.world.character.role;return {double(r.number(13)),double(r.number(14))};}
    bool go(const g::MoveGoal& goal)override{if(wall)return false;goals.push_back(goal);walk=true;there=false;last=w->now;return true;}
    void cancel()override{if(walk)halt=true;}
    bool walking()const override{return walk;}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo& io)override{
        if(halt){halt=walk=false;return c::TickResult::idle;}
        if(!walk)return c::TickResult::idle;
        const Spot to{double(goals.back().at.x),double(goals.back().at.y)},from=at();
        const double left=gap(from,to),step=(horse->foot==g::Footing::mounted?0.33:0.18)*double(io.now_ms-last);last=io.now_ms;
        auto& r=w->receiver.world.character.role;const double part=left<=step?1:step/left;
        r.set(13,I(std::lround(from.x+(to.x-from.x)*part)));r.set(14,I(std::lround(from.y+(to.y-from.y)*part)));
        if(part>=1){walk=false;there=true;}
        return c::TickResult::working;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walk||halt,""};}
};
std::shared_ptr<Data> field(const std::vector<Skill>& skills,int weapon){
    auto d=std::make_shared<Data>();auto& m=d->add_map(map_id,50);
    m.width=m.height=10240;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    d->monsters.push_back({map_id,quest,55,"Quái",true,{{{4000,3000},900,10}}});d->attack=c::AttackSkill{1,140,0};
    c::FactionRoute route;route.id=1;
    for(const auto& x:skills){
        c::SkillDef k;k.id=x.id;k.type=1;k.damage=k.target_enemy=true;k.require_level=x.require;k.weapon_limit=x.weapon;
        k.range=x.range;k.max_level=20;k.horse_limit=x.foot;k.cost_type=1;if(x.cost)k.cost.assign(20,x.cost);d->skill_list[x.id]=k;
        if(x.routed)route.skills.push_back(x.id);
    }
    c::FactionDef f;f.id=3;f.routes={route};d->faction_list={f};
    c::ItemDef item;item.id=3727;item.genre=1;item.category=weapon;d->item_list[3727]=item;
    return d;
}
struct Sim {
    Horse horse;Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;std::vector<Skill> skills;
    struct Shot{int skill;double away;bool riding;std::uint64_t at;};
    std::vector<Shot> shots;std::size_t seen=0;I bullet=9000;std::map<int,I> used;
    Sim(std::vector<Skill> list,int weapon,bool riding,double away):skills(std::move(list)){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
            {"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=horse.w=&w;m.horse=&horse;
        horse.foot=riding?g::Footing::mounted:g::Footing::ground;
        h=g::combat::make_hunter(field(skills,weapon),{m,&horse});h->set_behavior_config(fixture::behavior("{\"build_branch\":1}"));
        w.bind(map_id,4000,3000,{},52,3);table();
        check(w.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3727)}},{3,{I(3)}},{4,{I(0)}},{7,{I(0)}},
            {9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"đang cầm vũ khí");
        check(h->hunt({map_id,quest,40,0,0,"361"}),"nhận mục tiêu săn");
        mob(101,{4000+away,3000});old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    void table(){
        s::List rows;rows.push_back(s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}});
        for(const auto& x:skills){
            s::Object row{{2,{I(x.id)}},{3,{I(1)}}};
            if(used[x.id]){row.push_back({4,{used[x.id]}});row.push_back({5,{x.cooldown}});}
            rows.push_back(s::Value{std::move(row)});}
        auto& role=w.receiver.world.character.role;
        std::erase_if(role.fields,[](const auto& f){return f.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
    }
    void mob(I id,Spot p,I hp=5770){
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{id}},{6,{I(p.x)}},{7,{I(p.y)}},{9,{hp}},{11,{I(quest)}},{12,{I(2)}},{17,{I(0)}}});
    }
    void serve(){
        while(seen<w.frames.size()){
            const auto frame=w.frames[seen++];if(frame.command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",frame.body,{1});check(bool(row),"gói đánh");
            I skill=0,target=0;for(auto& [tag,v]:*row){if(tag==1)skill=std::get<I>(v.data);if(tag==3)target=std::get<I>(v.data);}
            const auto def=*std::find_if(skills.begin(),skills.end(),[&](auto& x){return x.id==skill;});
            auto& e=*w.receiver.world.population.monsters.at(target);const Spot from=m.at(),aim{double(e.number(6)),double(e.number(7))};
            shots.push_back({int(skill),gap(from,aim),horse.foot!=g::Footing::ground,w.now});
            w.now+=60;w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}},{2,{I(from.x)}},{3,{I(from.y)}}});
            if(def.cooldown){used[int(skill)]=I(w.now);table();}
            const I id=++bullet;
            w.message(*h,45012,"g2_c_create_bullet",{{1,{id}},{2,{I(129)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{I(from.x)}},
                {6,{I(from.y)+100}},{7,{I(-1)}},{8,{I(650)}},{9,{100.0}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
            w.message(*h,45013,"g2_c_bullet_explode",{{1,{id}},{2,{I(129)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{0.0}},{6,{target}}});
            const I hp=std::max<I>(0,e.number(9)-150);w.now+=200;e.set(9,hp);
            w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{target}},{3,{I(4)}},{4,{I(150)}},{5,{hp}}});
        }
    }
    void step(){
        if(horse.foot==g::Footing::changing){w.now+=50;if(w.now>=horse.done)horse.foot=g::Footing::ground;return;}   // bộ não chờ Rider
        check(w.tick(*h,50)!=c::TickResult::failed,"không dừng hẳn\n"+out.str());serve();
    }
    void run(std::size_t count,double seconds){
        const auto end=w.now+std::uint64_t(seconds*1000);while(shots.size()<count&&w.now<end)step();}
    std::string summary()const{
        std::ostringstream o;o<<"lý-do="<<h->status().reason<<" chặng="<<m.goals.size()<<" xuống="<<horse.downs.size()<<" |";
        for(const auto& x:shots)o<<" "<<x.skill<<"@"<<int(x.away)<<(x.riding?"ngựa":"")<<"+"<<(x.at-shots[0].at);
        return o.str();}
};
const Skill trap{69,10,22,96,true,2500,true},knife{8,0,22,520,false,0,false};
void trap_case(){   // Ca thật: đang cưỡi, thấy quái cách 900.
    Sim f({trap,knife},22,true,900);f.run(8,30);
    CHECK(f.shots.size()==8&&f.shots[0].skill==69&&f.shots[0].away<=96,"đòn đầu là chiêu chính, trong tầm chiêu chính");
    CHECK(f.horse.downs.size()==1&&4900-f.horse.downs[0].x>=300&&4900-f.horse.downs[0].x<=520,"xuống ngựa một lần, trước khi áp sát quái");
    CHECK(std::none_of(f.shots.begin(),f.shots.end(),[](auto& x){return x.riding;}),"không đánh thường trên ngựa");
    CHECK(f.shots[1].skill==8&&std::count_if(f.shots.begin(),f.shots.end(),[](auto& x){return x.skill==69;})>=3,"chiêu chính hồi thì chen đòn thường");
    for(std::size_t i=1;i<f.shots.size();++i)CHECK(f.shots[i].at-f.shots[i-1].at<=1500,"liền mạch, không đứng chờ chiêu chính hồi");
}
void short_mana(){   // Lúc tới nơi thiếu nội lực cho 69: vẫn xuống ngựa trước đòn đầu; hồi đủ thì dùng 69, không phải xuống giữa trận.
    auto costly=trap;costly.cost=150;
    Sim f({costly,knife},22,true,900);f.run(3,30);
    CHECK(f.shots.size()==3&&f.horse.downs.size()==1&&f.horse.at[0]<f.shots[0].at&&f.shots[2].skill==8,"xuống trước, đánh thường");
    f.w.receiver.world.character.role.set(18,I(200));f.run(6,20);
    CHECK(f.horse.downs.size()==1&&std::any_of(f.shots.begin()+3,f.shots.end(),[](auto& x){return x.skill==69&&x.away<=96;}),"hồi đủ: tới gần dùng 69");
}
void cooling_far(){   // Chiêu chính đang hồi, quái kế ở xa: đánh thường ngay, hồi xong thì áp sát, không đứng xa đánh thường mãi.
    Sim f({trap,knife},22,false,60);f.run(1,10);f.w.receiver.world.population.monsters.clear();f.mob(102,{4400,3000});f.run(6,20);
    CHECK(f.shots.size()==6&&f.shots[0].skill==69&&f.shots[1].skill==8&&f.shots[1].away>300,"đang hồi: đánh thường từ chỗ đứng");
    CHECK(std::any_of(f.shots.begin()+2,f.shots.end(),[](auto& x){return x.skill==69;}),"hồi xong: tới gần dùng chiêu chính");
}
void ranged(){   // Phái đánh xa: chiêu chính tầm 520 thì đánh từ xa, đang hồi cũng không lao vào đánh thường tầm 140.
    for(const I cooldown:{I(0),I(3500)}){
        Sim f({{59,10,23,520,false,cooldown,true},{4,0,23,140,false,0,false}},23,true,450);f.run(5,30);
        CHECK(f.shots.size()==5&&f.m.goals.empty()&&f.horse.downs.empty(),"không đi, không xuống ngựa");
        for(const auto& x:f.shots)CHECK(x.skill==59&&x.away>=440,"chỉ dùng chiêu chính từ xa");
    }
}
void short_filler(){   // Chiêu chính tầm 520 hồi 10 giây (198): tới gần dùng chiêu phái tầm 80, không đứng chờ.
    Sim f({{198,50,16,520,false,10000,true},{194,10,16,80,false,0,true}},16,false,400);f.run(3,20);
    CHECK(f.shots.size()==3&&f.shots[0].skill==198&&f.shots[1].skill==194&&f.shots[1].at-f.shots[0].at<=4000,"chen chiêu tầm gần");
}
void walled(){   // Không tới gần được: đánh bằng chiêu đang trong tầm, không bỏ con quái, không đứng yên.
    Sim f({trap,knife},22,false,400);f.m.wall=true;f.run(4,15);
    CHECK(f.shots.size()==4&&f.shots[3].skill==8&&f.out.str().find("UNREACHABLE")==std::string::npos,"đánh thường từ xa");
}
}
int main(){try{
    trap_case();short_mana();cooling_far();ranged();short_filler();walled();
    std::cout<<"main-skill=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"main-skill=FAIL "<<e.what()<<"\n";return 1;}}
