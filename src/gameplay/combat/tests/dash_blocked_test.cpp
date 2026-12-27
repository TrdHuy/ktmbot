// KiemTheMobile#276, chiêu xông: QA 175, 26/12/2026 02:42:49, ktb01d764f1 map 59, 199 trượt 4 cú liền ở bầy quái 2225.
// Server giả theo mã server:
//  - 199 (Type 1, Form 4): dời nhân vật tới chỗ mục tiêu ngay (KTSkillManager_Logic_Blink.cs:165-250, gói 45016), rồi chiêu con 200
//    (Form 0, đạn 129: bán kính 20, tốc 650, sống 14/18 giây) bắn từ chỗ đứng CŨ về phía mục tiêu (castPos,
//    KTSkillManager_Logic_Action.cs:1016-1035): trúng con gặp sớm nhất trong 20 đơn vị quanh đường bay;
//  - 194 (tầm 80, đạn 127 bán kính 60) bắn từ chỗ đang đứng; đòn thường luôn trúng mục tiêu.
// Khoảng cách giữa các con lấy từ trace: 237,065; 170,294; 317,805; 158,114; 146,986.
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
constexpr int mace=6,blow=194,dash=199,quest=2225;
constexpr I m752=2130776752,m756=2130776756,m757=2130776757,m758=2130776758,m755=2130776755,m157=2130776157,elite=2130788300;
struct Spot{double x=0,y=0;};
double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}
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
        if(halt){halt=walk=false;return c::TickResult::idle;}
        if(!walk)return c::TickResult::idle;
        const Spot to{double(goals.back().at.x),double(goals.back().at.y)},from=at();
        const double left=gap(from,to),step=0.24*double(io.now_ms-last);last=io.now_ms;
        if(left<=step){put(to);walk=false;there=true;}
        else put({from.x+(to.x-from.x)*step/left,from.y+(to.y-from.y)*step/left});
        return c::TickResult::working;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walk||halt,""};}
};
std::shared_ptr<Data> field(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(59,30);
    m.width=m.height=10240;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    d->monsters.push_back({59,quest,35,"Quái",true,{{{6000,3600},300,10},{{8000,5000},300,10}}});
    d->attack=c::AttackSkill{1,140,0};
    auto skill=[&](int id,int require,int weapon,int range){
        c::SkillDef k;k.id=id;k.type=1;k.damage=k.target_enemy=true;k.require_level=require;k.weapon_limit=weapon;
        k.range=range;k.max_level=20;d->skill_list[id]=k;};
    skill(1,0,11,140);skill(mace,0,16,140);skill(blow,10,16,80);skill(dash,30,0,520);
    c::FactionRoute route;route.id=1;route.skills={blow,dash};
    c::FactionDef f;f.id=11;f.routes={route};d->faction_list={f};
    c::ItemDef item;item.id=3727;item.genre=1;item.category=16;d->item_list[3727]=item;
    return d;
}
struct Sim {
    Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;
    struct Shot{I target,struck;int skill;Spot from;std::uint64_t at;};
    std::vector<Shot> shots;std::size_t seen=0;I bullet=9000,stamp=1;bool hog=false;double hop=1;
    explicit Sim(Spot at={6000,3600},const std::string& extra=""){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
            {"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(field(),{m});h->set_behavior_config(fixture::behavior("{\"build_branch\":1"+extra+"}"));
        w.bind(59,int(at.x),int(at.y),{},35,11);cooldown(0);
        check(w.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3727)}},{3,{I(3)}},{4,{I(0)}},{7,{I(0)}},
            {9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"đang cầm chùy");
        check(h->hunt({59,quest,40,0,0,"260"}),"nhận mục tiêu săn");
        old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    void cooldown(I start){   // bảng kỹ năng của server: 199 hồi 5 giây
        s::List rows;for(int id:{1,mace,blow,dash}){
            s::Object row{{2,{I(id)}},{3,{I(1)}}};
            if(id==dash&&start){row.push_back({4,{start}});row.push_back({5,{I(5000)}});}
            rows.push_back(s::Value{std::move(row)});}
        auto& role=w.receiver.world.character.role;
        std::erase_if(role.fields,[](const auto& f){return f.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
    }
    void mob(I id,Spot p,I hp=2990,I code=quest,I kind=0){
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{id}},{6,{I(p.x)}},{7,{I(p.y)}},{9,{hp}},{11,{code}},{12,{I(2)}},{17,{kind}}});
    }
    ktmcore::state::Entity* get(I id){auto& all=w.receiver.world.population.monsters;auto it=all.find(id);return it==all.end()?nullptr:it->second.get();}
    Spot where(I id){auto* e=get(id);return e?Spot{double(e->number(6)),double(e->number(7))}:Spot{-1e6,-1e6};}
    // Con gặp sớm nhất trong `radius` quanh đường bay từ chỗ bắn; con ở ngay chỗ bắn trúng lúc 0 dù ở phía nào.
    I first(Spot from,Spot aim,double radius,double reach){
        const double length=std::max(gap(from,aim),1.0);I id=0;double best=1e9;
        for(auto& [k,e]:w.receiver.world.population.monsters){
            if(!e||e->number(9)<=0)continue;
            const Spot p{double(e->number(6)),double(e->number(7))};
            const double along=((p.x-from.x)*(aim.x-from.x)+(p.y-from.y)*(aim.y-from.y))/length;
            const double off=std::sqrt(std::max(0.0,gap(p,from)*gap(p,from)-along*along));
            double at=1e9;
            if(gap(p,from)<=radius)at=std::max(0.0,along);else if(along>0&&along<=reach&&off<=radius)at=along;
            if(at<best){best=at;id=k;}
        }
        return id;
    }
    void serve(){
        while(seen<w.frames.size()){
            const auto frame=w.frames[seen++];if(frame.command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",frame.body,{1});check(bool(row),"gói đánh");
            I skill=0,target=0;for(auto& [tag,v]:*row){if(tag==1)skill=std::get<I>(v.data);if(tag==3)target=std::get<I>(v.data);}
            const Spot from=m.at(),aim=where(target);
            // hog: Tinh Anh theo sát bot, đứng ngay chỗ bắn và hứng mọi đòn.
            if(auto* e=get(elite);e&&hog){e->set(6,I(from.x)+10);e->set(7,I(from.y));}
            const I victim=hog&&get(elite)?elite:skill==dash?first(from,aim,20,505):skill==blow?first(from,aim,60,89):target;
            shots.push_back({target,victim,int(skill),from,w.now});
            w.now+=60;w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}},{2,{I(from.x)}},{3,{I(from.y)}}});
            if(skill==dash){w.now+=300;m.put({from.x+(aim.x-from.x)*hop,from.y+(aim.y-from.y)*hop});cooldown(++stamp);}   // 45016: WorldProjection::displace ghi vị trí mới
            if(!victim)continue;
            const I id=++bullet;
            w.message(*h,45012,"g2_c_create_bullet",{{1,{id}},{2,{I(129)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{I(from.x)}},
                {6,{I(from.y)+100}},{7,{I(-1)}},{8,{I(650)}},{9,{100.0}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
            w.message(*h,45013,"g2_c_bullet_explode",{{1,{id}},{2,{I(129)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{0.0}},{6,{victim}}});
            auto* e=get(victim);const I damage=std::min<I>(skill==dash?464:150,e->number(9)),hp=e->number(9)-damage;
            w.now+=300;e->set(9,hp);
            w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{victim}},{3,{I(4)}},{4,{damage}},{5,{hp}}});
        }
    }
    void step(){
        check(w.tick(*h,50)!=c::TickResult::failed,"không dừng hẳn\n"+out.str());serve();
        std::erase_if(w.receiver.world.population.monsters,[](const auto& e){return !e.second||e.second->number(9)<=0;});
    }
    template<class F> bool until(F&& done,double seconds){
        const auto end=w.now+std::uint64_t(seconds*1000);while(!done()&&w.now<end)step();return done();}
    bool good(const Shot& x)const{return x.struck!=0&&x.struck==x.target;}
    std::size_t hits()const{return std::size_t(std::count_if(shots.begin(),shots.end(),[&](auto& x){return good(x);}));}
    std::size_t longest()const{std::size_t best=0,run=0;for(auto& x:shots){run=good(x)?0:run+1;best=std::max(best,run);}return best;}
    double first_hit()const{for(auto& x:shots)if(good(x))return double(x.at-shots[0].at)/1000;return -1;}
    std::size_t count(const std::string& text)const{
        const auto log=out.str();std::size_t n=0;for(auto at=log.find(text);at!=std::string::npos;at=log.find(text,at+1))++n;return n;}
    std::string summary()const{
        std::ostringstream o;o<<"lý-do="<<h->status().reason<<" chuỗi="<<longest()<<" trúng-đầu="<<first_hit()<<"s đòn="<<shots.size()<<" trúng="<<hits()<<" chặng="<<m.goals.size()<<" |";
        for(std::size_t i=0;i<shots.size()&&i<9;++i)o<<" "<<shots[i].skill<<":"<<shots[i].target%1000<<"->"<<shots[i].struck%1000;
        return o.str();}
};
void herd(Sim& f,I code){   // con sát chỗ đứng đầu, rồi năm con đúng khoảng cách trong trace
    f.mob(m157,{6010,3608},2990,code);
    f.mob(m752,{6110,3810});f.mob(m756,{6280,3820});f.mob(m757,{6350,4130});f.mob(m758,{6500,4180});f.mob(m755,{6586,4299});
}
void far(Sim& f){for(I i=0;i<5;++i)f.mob(900+i,{7300+130.0*double(i),4500+110.0*double(i%2)});}
void herd_case(){   // Ca thật. Bản 0470fa7 bắn 752, 756, 757, 758, 755, cú sau trúng đích của cú trước: 5 cú trượt, 60 giây trúng 14 đòn.
    for(const bool more:{false,true}){
        Sim f;herd(f,2218);if(more)far(f);
        CHECK(f.until([&]{return f.shots.size()==2;},20),"hai đòn đầu");
        CHECK(f.shots[0].skill==dash&&f.shots[0].target==m752&&f.shots[0].struck==m157,"xông tới 752, con sát chỗ cũ hứng đạn");
        CHECK(f.shots[1].skill==blow&&f.shots[1].target==m752&&f.good(f.shots[1])&&f.shots[1].at-f.shots[0].at<=3000,
              "đánh tiếp ngay con vừa xông tới bằng chiêu tầm gần, không chờ 199 hồi");
        (void)f.until([]{return false;},57);
        CHECK(f.longest()==1&&f.hits()>=52,"đánh trúng đều");
        // Con kế ngoài tầm 80 mà 199 còn hồi thì bước tới dùng 194 (#308; trước đó đứng chờ, trúng 50 đòn), vẫn trong bầy.
        CHECK(std::all_of(f.m.goals.begin(),f.m.goals.end(),[](auto& x){return gap({double(x.at.x),double(x.at.y)},{6300,4000})<600;})&&
              !f.count("main-hunt=RELOCATE"),"không bỏ bãi");
    }
}
void newcomer(){   // Quái nhiệm vụ chen vào chỗ bắn giữa trận: nhắm con hứng đòn thì xông qua lại rồi bỏ bãi. Bản 0470fa7 trúng 22 đòn.
    Sim f({6300,3600});f.mob(m752,{6110,3810});
    CHECK(f.until([&]{return f.shots.size()>=1;},10)&&f.good(f.shots[0]),"cú đầu trúng");
    f.cooldown(0);   // 199 đã hồi: còn hồi thì bot bước tới dùng 194 (#308), không bắn từ chỗ này
    f.m.put({6300,3600});f.mob(m757,{6305,3610});(void)f.until([]{return false;},63);
    CHECK(f.shots[1].target==m752&&f.shots[1].struck==m757&&f.good(f.shots[2])&&f.shots[2].target==m752,"đánh tiếp 752");
    CHECK(f.longest()==1&&f.hits()>=22&&!f.count("main-hunt=RELOCATE"),"không kém bản đang chạy");
}
void target_gone(){   // Xông tới rồi mục tiêu chết ngay: không giữ con đã chết, không đứng yên, không bỏ bãi.
    for(const bool late:{false,true}){
        Sim f;f.mob(m157,{6010,3608});f.mob(m752,{6110,3810});f.get(m157)->set(12,I(1));   // cùng phe: chưa chọn được
        CHECK(f.until([&]{return f.shots.size()==1;},20)&&f.shots[0].struck==m157,"157 hứng đạn");
        f.get(m157)->set(12,I(2));
        if(late)CHECK(f.until([&]{return f.count("main-hunt=BLOCKED")==1;},5),"đã kết luận đòn trượt");
        f.w.receiver.world.population.monsters.erase(m752);
        if(late){   // có con khác gần hơn: vẫn theo luật chung, nhắm con vừa hứng đòn
            f.mob(m756,{6280,3820});
            CHECK(f.until([&]{return f.shots.size()==2;},20)&&f.shots[1].target==m157&&f.good(f.shots[1]),"mục tiêu chết: nhắm con hứng đòn");
        }
        CHECK(f.until([&]{return f.hits()>=5;},25)&&f.longest()==1,"chuyển sang con còn sống và trúng");
        CHECK(!f.count("main-hunt=RELOCATE")&&!f.count("main-hunt=CORNERED"),"không dời");
    }
}
void stopped_short(){   // Vật cản chặn đường xông: bot vẫn sát con hứng đòn, xa mục tiêu, thì theo luật chung.
    Sim f;f.hop=0.1;f.mob(m157,{6010,3608});f.mob(m752,{6110,3810});f.get(m157)->set(12,I(1));
    CHECK(f.until([&]{return f.shots.size()==1;},20)&&f.shots[0].struck==m157,"157 hứng đạn");f.get(m157)->set(12,I(2));
    CHECK(f.until([&]{return f.shots.size()==2;},20)&&f.shots[1].target==m157&&f.good(f.shots[1]),"nhắm con sát bot");
}
void elite_blocks(){   // Tinh Anh hứng đòn: vẫn đủ hunt_blocked_limit thì dời; dời xong đòn đầu lại bị nó chắn thì dời xa thêm ngay.
    for(const std::size_t limit:{3u,1u}){
        Sim f({6000,3600},",\"hunt_blocked_limit\":"+std::to_string(limit));f.hog=true;
        f.mob(elite,{6010,3600},120000,quest,1);f.mob(m752,{6110,3810},20000);f.mob(m756,{6280,3820},20000);
        f.mob(901,{7150,4000},20000);f.mob(902,{7700,4300},20000);f.mob(903,{8900,5200},20000);
        CHECK(f.until([&]{return f.m.goals.size()==1;},40)&&f.shots.size()==limit,"dời sau "+std::to_string(limit)+" đòn");
        for(auto& x:f.shots)CHECK(x.target!=elite,"không nhắm Tinh Anh");
        const Spot to{double(f.m.goals[0].at.x),double(f.m.goals[0].at.y)};const double away=gap(to,f.where(elite));
        CHECK(away>=610&&gap(to,f.where(901))>=200,"chỗ đứng gần nhất ngoài vùng đuổi, không tính quãng vừa xông, cách "+std::to_string(int(away)));
        CHECK(f.until([&]{return f.m.goals.size()==2;},30)&&f.shots.size()==limit+1&&f.count("main-hunt=RELOCATE")==2,
              "đòn đầu ở chỗ mới lại bị nó chắn: dời xa thêm ngay");
    }
}
}
int main(){try{
    herd_case();newcomer();target_gone();stopped_short();elite_blocks();
    std::cout<<"dash-blocked=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"dash-blocked=FAIL "<<e.what()<<"\n";return 1;}}
