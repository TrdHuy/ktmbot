// Tiêu chí KiemTheMobile#276: một con quái bám sát chắn hết đòn (contract ở src/gameplay/combat/AGENTS.md, mục "Quái chắn đòn").
// Dựng lại ca thật QA 175, 25/12/2026 22:20:45–22:22:22: bot ktt391b118 đứng (2762,3049) map 38, Tinh Anh 2130787940 ở
// (2796,3097), chiêu 175. Chỗ đứng của bốn quái nhiệm vụ chưa đo được: đặt trên đúng hướng đạn bay trong gói 45012.
// Server giả tính đòn trúng con nào như server thật:
//  - chiêu 175 (Form 0, đạn 117: ExplodeRadius 30, ExplodeRadiusAddTimes 1, không xuyên): trúng con gặp sớm nhất trong 60
//    đơn vị quanh đường bay; con trong 60 quanh chỗ bắn thì trúng ngay lúc 0, dù ở phía nào (KTBulletManager_Core.cs:195-269);
//  - đòn thường (Form 1, đạn đứng yên tại chỗ mục tiêu): luôn trúng mục tiêu (KTSkillManager_Logic_Action.cs:386-402);
//  - quái cận chiến đuổi tới cách mục tiêu 60 (KTMonsterAI_ScriptDefault.cs:271), cách chỗ ở SeekRange (ít nhất 500) thì bỏ
//    đuổi về chỗ cũ (Monster_AI.cs:143-174).
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
// Xét điều kiện trước rồi mới dựng thông báo, để thông báo có nhật ký và trạng thái lúc hỏng.
#define CHECK(ok,why) do{const bool good=(ok);check(good,good?std::string():std::string(why)+"\n"+f.state()+"\n"+f.out.str());}while(0)
namespace {
constexpr I elite=2130787940,m371=2130773371,m372=2130773372,m375=2130773375,m378=2130773378;
constexpr int bolt=175,swing=3;
struct Spot{double x=0,y=0;};
double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}
// Mover giả: đi thẳng 240 đơn vị/giây; open=false thì không đi được đâu cả.
struct Walker final : g::Mover {
    World* w=nullptr;std::vector<g::MoveGoal> goals;bool open=true,walk=false,there=false,halt=false;std::uint64_t last=0;
    Spot at()const{const auto& r=w->receiver.world.character.role;return {double(r.number(13)),double(r.number(14))};}
    void put(Spot p){auto& r=w->receiver.world.character.role;r.set(13,I(std::lround(p.x)));r.set(14,I(std::lround(p.y)));}
    bool go(const g::MoveGoal& goal)override{if(!open)return false;goals.push_back(goal);walk=true;there=false;last=w->now;return true;}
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
std::shared_ptr<Data> field(bool single=false,int seek=600){   // single: chỉ có bãi đang đứng
    auto d=std::make_shared<Data>();auto& m=d->add_map(38,10);
    m.width=8000;m.height=7200;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    // Ba bãi của quái 2203 ở map 38 (MapConfig/zhendongmuyuan/Monsters.xml).
    d->seeks[2203]=seek;
    d->monsters.push_back({38,2203,15,"Cường Tặc",true,{{{4114,4254},300,20},{{4780,3496},300,20},{{2715,3076},300,20}}});
    if(single)d->monsters.back().areas={{{2715,3076},300,20}};
    d->attack=c::AttackSkill{1,140,0};
    auto skill=[](int id,int type,int require,int weapon,int range){
        c::SkillDef k;k.id=id;k.type=type;k.damage=k.target_enemy=true;k.require_level=require;k.weapon_limit=weapon;
        k.range=range;k.max_level=20;return k;};
    d->skill_list={{1,skill(1,5,0,11,140)},{swing,skill(swing,5,0,13,140)},{bolt,skill(bolt,5,10,13,520)}};
    c::FactionRoute blade;blade.id=1;blade.skills={bolt};
    c::FactionDef f;f.id=10;f.routes={blade};d->faction_list={f};
    c::ItemDef sword;sword.id=3001;sword.genre=1;sword.category=13;d->item_list[3001]=sword;
    return d;
}
struct Sim {
    Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;
    struct Shot{I target,struck;int skill;Spot from;std::uint64_t at;};
    struct Dead{I id;Spot spot;std::uint64_t at;};std::vector<Dead> dead;
    std::vector<Shot> shots;std::size_t seen=0;I bullet=9000;
    double leash=600;Spot home{2796,3097};bool returning=false,follows=true,lie=false,shield=false;I power=56;std::uint64_t beat=0;
    bool whiff=false;   // đòn không trúng ai
    int dodges=0;   // chừng này đòn thường kế tiếp bị né
    explicit Sim(const std::string& extra="",std::vector<int> learned={1,swing,bolt},bool single=false,int seek=600){
        leash=seek;
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
            {"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(field(single,seek),{m});h->set_behavior_config(fixture::behavior("{\"build_branch\":1"+extra+"}"));
        w.bind(38,2762,3049,{},12,10);
        auto& role=w.receiver.world.character.role;
        s::List rows;for(int id:learned)rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(1)}}}});
        std::erase_if(role.fields,[](const auto& f){return f.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
        check(w.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3001)}},{3,{I(3)}},{4,{I(0)}},{7,{I(0)}},
            {9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"túi đồ thử");
        mob(elite,{2796,3097},24600,1);
        // Hướng đạn bay trong ticket, kéo dài tới 300 đơn vị để con này không che con kia.
        mob(m371,{2713,3345},615);mob(m372,{2936,3292},615);mob(m375,{2564,3274},615);mob(m378,{2870,3328},615);
        check(h->hunt({38,2203,20,0,0,"139"}),"nhận nhiệm vụ 139");
        old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    void mob(I id,Spot p,I hp,I kind=0,I code=2203){
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{id}},{6,{I(p.x)}},{7,{I(p.y)}},{9,{hp}},{11,{code}},{12,{I(2)}},{17,{kind}}});
    }
    void move(I id,Spot p){auto* e=get(id);e->set(6,I(p.x));e->set(7,I(p.y));}
    ktmcore::state::Entity* get(I id){
        auto& all=w.receiver.world.population.monsters;auto it=all.find(id);return it==all.end()?nullptr:it->second.get();}
    Spot where(I id){auto* e=get(id);return e?Spot{double(e->number(6)),double(e->number(7))}:Spot{-1e6,-1e6};}
    bool logged(const std::string& text)const{return out.str().find(text)!=std::string::npos;}
    std::size_t count(const std::string& text)const{
        const auto log=out.str();std::size_t n=0;for(auto at=log.find(text);at!=std::string::npos;at=log.find(text,at+1))++n;return n;}
    void chase(){   // Tinh Anh bám bot tới cách 59, bỏ đuổi khi cách chỗ ở quá leash
        auto* e=get(elite);if(!e||!follows)return;
        const Spot me=where(elite),hero=m.at();
        if(gap(me,home)<=10)returning=false;
        if(gap(me,home)>=leash)returning=true;
        const Spot to=returning?home:hero;const double left=gap(me,to)-(returning?0:59);
        if(left<=0||(!returning&&gap(hero,home)>leash+600))return;
        const double step=std::min(left,0.24*50)/gap(me,to);
        e->set(6,I(std::lround(me.x+(to.x-me.x)*step)));e->set(7,I(std::lround(me.y+(to.y-me.y)*step)));
    }
    I struck(int skill,I target){
        const Spot from=m.at(),aim=where(target);
        if(whiff)return 0;
        if(shield)return elite;   // con chắn hứng mọi đòn
        if(skill!=bolt)return target;
        if(lie&&gap(from,where(elite))<=60)return elite;
        const double length=gap(from,aim);I first=0;double best=1e9;
        for(auto& [id,e]:w.receiver.world.population.monsters){
            if(!e||e->number(9)<=0)continue;
            const Spot p{double(e->number(6)),double(e->number(7))};
            const double along=((p.x-from.x)*(aim.x-from.x)+(p.y-from.y)*(aim.y-from.y))/std::max(length,1.0);
            const double off=std::sqrt(std::max(0.0,gap(p,from)*gap(p,from)-along*along));
            double t=1e9;
            if(gap(p,from)<=60)t=std::max(0.0,off<=60&&along>0?along:0.0);
            else if(along>0&&along<=500&&off<=60)t=along;
            if(t<best||(t==best&&id==target)){best=t;first=id;}
        }
        return first;
    }
    void serve(){
        while(seen<w.frames.size()){
            const auto frame=w.frames[seen++];if(frame.command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",frame.body,{1});check(bool(row),"gói đánh");
            I skill=0,target=0;for(auto& [tag,v]:*row){if(tag==1)skill=std::get<I>(v.data);if(tag==3)target=std::get<I>(v.data);}
            const I victim=struck(int(skill),target);const Spot from=m.at();
            shots.push_back({target,victim,int(skill),from,w.now});
            w.now+=60;
            w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}},{2,{I(from.x)}},{3,{I(from.y)}}});
            if(!victim)continue;
            const I id=++bullet;
            w.message(*h,45012,"g2_c_create_bullet",{{1,{id}},{2,{I(117)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{I(from.x)}},
                {6,{I(from.y)+100}},{7,{I(-1)}},{8,{I(600)}},{9,{100.0}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
            w.message(*h,45013,"g2_c_bullet_explode",{{1,{id}},{2,{I(117)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{0.0}},{6,{victim}}});
            const bool dodge=skill!=bolt&&dodges>0;dodges-=dodge;
            auto* e=get(victim);const I damage=dodge?0:std::min<I>(skill==bolt?power:15,e->number(9)),hp=e->number(9)-damage;
            w.now+=300;e->set(9,hp);
            w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{victim}},{3,{I(dodge?1:4)}},{4,{damage}},{5,{hp}}});
        }
    }
    std::string state(){
        const auto at=m.at(),e=where(elite);std::ostringstream o;
        o<<"bot ("<<at.x<<","<<at.y<<") Tinh Anh ("<<e.x<<","<<e.y<<") lý do: "<<h->status().reason<<" busy="<<h->status().busy<<" đi="<<m.walk<<m.halt<<m.there<<" chặng="<<m.goals.size()<<" lúc="<<w.now<<" gói="<<w.frames.size();return o.str();}
    void step(){
        check(w.tick(*h,50)!=c::TickResult::failed,"không dừng hẳn\n"+out.str());serve();
        for(;beat+50<=w.now;beat=beat?beat+50:w.now)chase();
        // Quái thường chết thì 10 giây sau hồi sinh ở chỗ cũ (Timeslot trong Monsters.xml).
        auto& all=w.receiver.world.population.monsters;
        for(auto it=all.begin();it!=all.end();){
            if(it->first!=elite&&it->second&&it->second->number(9)<=0){
                dead.push_back({it->first,{double(it->second->number(6)),double(it->second->number(7))},w.now+10000});it=all.erase(it);
            }else ++it;
        }
        std::erase_if(dead,[&](const Dead& x){if(w.now<x.at)return false;mob(x.id,x.spot,615);return true;});
    }
    template<class F> bool until(F&& done,double seconds){
        const auto end=w.now+std::uint64_t(seconds*1000);while(!done()&&w.now<end)step();return done();}
    bool quest(const Shot& x)const{return x.struck!=0&&x.struck==x.target;}
    bool ask(){return h->hunt({38,2203,20,0,0,"139"});}
    // Mọi bãi đều bị chắn: thôi ra đòn, nói rõ lý do, không coi là quái quá sức.
    bool resting(){return logged("main-hunt=REST monster=2203")&&!ask()&&!h->too_strong()&&!logged("main-power=")&&
        h->status().reason.find("vì bị quái Cường Tặc 2203 chắn ở map 38 (")!=std::string::npos;}
    std::size_t hits()const{return std::size_t(std::count_if(shots.begin(),shots.end(),[&](auto& x){return quest(x);}));}
    std::size_t longest_blocked()const{
        std::size_t best=0,run=0;for(auto& x:shots){run=quest(x)?0:run+1;best=std::max(best,run);}return best;}
};
void ticket_case(){   // Ca thật: sau 3 đòn bị chắn thì rời xa Tinh Anh, rồi đánh trúng quái nhiệm vụ.
    Sim f;f.mob(2130773390,{3480,3250},615);f.mob(2130773391,{3560,3190},615);   // quái cùng bãi, xa hơn (ca thật: 894 đơn vị)
    CHECK(f.until([&]{return f.shots.size()==3;},20),"ba đòn đầu");
    for(auto& x:f.shots)CHECK(x.struck==elite,"Tinh Anh cách 59 hứng mọi hướng");
    CHECK(f.shots[0].target!=f.shots[1].target&&f.shots[1].target!=f.shots[2].target,"mỗi đòn bị chắn vẫn đổi mục tiêu");
    CHECK(f.until([&]{return !f.m.goals.empty();},4)&&f.shots.size()==3,"đòn thứ ba bị chắn: dời ngay, không bắn thêm");
    const Spot to{double(f.m.goals[0].at.x),double(f.m.goals[0].at.y)};
    CHECK(gap(to,f.where(elite))>=658,"chỗ mới cách con chắn ít nhất tầm quái chịu đuổi cộng khoảng nó với tới");
    CHECK(f.logged("main-hunt=BLOCKED actor=2130787940 monster=2203")&&f.logged("casts=3/3")&&
          f.logged("main-hunt=RELOCATE from=2130787940"),"log con chắn và lúc dời");
    CHECK(f.until([&]{return f.hits()>=1;},15),"tới chỗ mới thì đánh trúng quái nhiệm vụ");
    (void)f.until([]{return false;},90);
    CHECK(f.longest_blocked()<=5,"không quá 5 đòn trúng con khác liên tiếp");
    CHECK(f.hits()>=20,"90 giây sau vẫn đánh trúng đều, được "+std::to_string(f.hits()));
    CHECK(f.count("main-hunt=RELOCATE")<=2,"không chạy qua lại");
    CHECK(!f.logged("main-hunt=FOCUS actor=2130787940"),"Tinh Anh cùng mã quái nhiệm vụ: không bao giờ nhắm nó");
    for(auto& x:f.shots)CHECK(x.target!=elite,"không nhắm Tinh Anh");
}
void far_home(){   // Chỗ ở của Tinh Anh nằm về phía bot dời tới: quãng đầu chưa thoát, quãng sau tính theo server thì thoát hẳn.
    Sim f;f.home={3300,3300};
    f.mob(2130773390,{3760,3270},9000);f.mob(2130773391,{3800,3180},9000);   // đánh lâu: bot còn đứng đó khi nó đuổi tới
    f.mob(700,{3200,3850},9000);   // cách chỗ bị chắn lần hai 713 nhưng vẫn trong vùng nó đuổi: không được chọn
    for(I i=0;i<6;++i)f.mob(501+i,{4700+30.0*double(i),3480+60.0*double(i%3)},615);
    CHECK(f.until([&]{return f.count("main-hunt=RELOCATE")==2;},60),"vẫn bị bám thì dời tiếp, xa hơn");
    CHECK(f.longest_blocked()<=5,"không quá 5 đòn trúng con khác liên tiếp");
    CHECK(f.m.goals.size()==2,"hai chặng");
    const Spot to{double(f.m.goals[1].at.x),double(f.m.goals[1].at.y)};
    CHECK(gap(to,f.home)>=660,"chỗ mới ngoài vùng đuổi dù chỗ ở của nó ở đâu");
    const auto n=f.hits();
    CHECK(f.until([&]{return f.hits()>=n+20;},90)&&f.longest_blocked()<=5&&!f.logged("main-hunt=CORNERED"),"thoát hẳn, đánh trúng đều");
    // Đi xa, không còn thấy Tinh Anh: vẫn không quay lại đánh quái trong vùng nó đuổi khi ở đây còn quái.
    f.follows=false;f.w.receiver.world.population.monsters.erase(elite);
    const auto from=f.shots.size();(void)f.until([]{return false;},40);
    for(auto k=from;k<f.shots.size();++k)CHECK(f.shots[k].target>500&&f.shots[k].target<510,"không quay lại chỗ bị chắn");
    auto& all=f.w.receiver.world.population.monsters;const auto legs=f.m.goals.size();
    for(I id:{700,501,502,503,504,505,506})all.erase(id);
    f.dead.clear();(void)f.until([]{return false;},10);
    CHECK(f.m.goals.size()==legs,"hết quái ở chỗ mới: chờ hồi sinh, chưa quay lại vùng vừa rời");
    CHECK(f.count("main-hunt=RELOCATE")==2,"không chạy qua lại");
}
void in_front(){   // QA 25/12/2026 23:31:16: quái mục tiêu đứng cạnh Tinh Anh, cùng phía, thì đánh trúng được dù nó không đi.
    const Spot front{2782,3077},back{2752,3035};   // cách bot 34 cùng phía Tinh Anh; cách 17 ở phía ngược lại
    {   Sim f(",\"hunt_blocked_limit\":1");f.mob(901,back,615);
        CHECK(f.until([&]{return f.shots.size()==1;},20)&&f.shots[0].target==901&&f.shots[0].struck==elite,"gần hơn nhưng ngược phía: vẫn bị chắn");
        f.move(901,{2562,2749});f.mob(900,front,615);   // con đó đi xa, một con khác tới đứng cạnh Tinh Anh
        CHECK(f.until([&]{return f.hits()>=5;},20)&&f.longest_blocked()==1,"đánh ngay con đứng trước con chắn");
        CHECK(f.shots[1].target==900&&f.m.goals.empty()&&f.logged("main-hunt=FRONT actor=900 blocked-by=2130787940"),"không dời");
        CHECK(f.until([&]{return !f.m.goals.empty();},60)&&!f.get(900),"hạ xong, lại bị chắn thì mới dời");
    }
    {   Sim f;f.mob(901,back,615);
        CHECK(f.until([&]{return !f.m.goals.empty();},20)&&f.shots.size()==3,"Tinh Anh và quái ngược phía thay nhau hứng đòn: đủ ba đòn thì dời");
    }
    {   // Đứng trước theo tọa độ bot thấy mà server vẫn báo trúng con chắn: không chọn mãi con đó.
        Sim f;f.mob(900,front,615);f.lie=true;
        CHECK(f.until([&]{return !f.m.goals.empty();},30)&&f.shots.size()==3,"vẫn dời sau ba đòn");
    }
}
void once(){   // #267: bị chắn một, hai lần thì chỉ đổi mục tiêu và đánh tiếp ngay tại chỗ.
    for(const std::size_t blocked:{1u,2u}){
        Sim f;f.follows=false;
        CHECK(f.until([&]{return f.shots.size()==blocked;},20),"bị chắn");
        f.move(elite,{2796,2300});
        const auto last=f.shots.back();
        CHECK(f.until([&]{return f.shots.size()>blocked;},5)&&f.shots.back().at-last.at<=3000,"đánh tiếp trong 3 giây");
        CHECK(f.shots.back().target!=last.target&&f.m.goals.empty(),"đổi mục tiêu, không dời chỗ");
        CHECK(f.until([&]{return f.hits()>=5;},20)&&!f.logged("main-hunt=RELOCATE"),"trúng lại thì đếm từ đầu");
    }
    // Trúng xen giữa làm lại bộ đếm: 2 lần chắn, trúng, 2 lần chắn thì chưa dời.
    Sim f;f.follows=false;CHECK(f.until([&]{return f.shots.size()==2;},20),"hai lần đầu");
    f.move(elite,{2796,2300});
    CHECK(f.until([&]{return f.hits()==1;},10),"trúng một đòn");f.move(elite,{2796,3097});
    CHECK(f.until([&]{return f.shots.size()==5;},20)&&!f.logged("main-hunt=RELOCATE"),"bộ đếm tính liên tiếp");
}
void cornered(){   // Không có chỗ nào đi được: không đứng yên, đổi sang chiêu không bị chắn nếu với tới, không thì đánh tiếp.
    {   Sim f;f.m.open=false;f.mob(m371,{2700,2960},615);   // cách 108: đòn thường (tầm 140) với tới
        CHECK(f.until([&]{return f.hits()>=10;},60),"đánh trúng bằng chiêu không bị chắn");
        CHECK(f.longest_blocked()<=5&&f.shots.back().skill==swing,"chuyển sang đòn thường");
        CHECK(f.logged("main-hunt=CORNERED from=2130787940"),"log hết chỗ dời");
    }
    // Có chiêu không bị chắn nhưng không quái nào trong tầm của nó; và chỉ có chiêu bị chắn: vẫn ra đòn đều, rồi thôi săn.
    for(const std::vector<int>& learned:{std::vector<int>{1,swing,bolt},{1,bolt}}){
        Sim f("",learned);f.m.open=false;std::uint64_t idle=0;
        const auto end=f.w.now+120000;
        while(f.w.now<end&&!f.logged("main-hunt=REST")){f.step();idle=std::max(idle,f.w.now-(f.shots.empty()?1000:f.shots.back().at));}
        CHECK(idle<=8000,"còn đánh thì không đứng yên, nghỉ lâu nhất "+std::to_string(idle)+" ms");
        CHECK(f.resting()&&f.shots.size()<=25,"thôi săn sau "+std::to_string(f.shots.size())+" đòn trượt");
    }
}
// QA 175, 27/12/2026, ktmbot 46d0b56: ktt3132d03 đánh trượt liền 434 đòn (02:15:44) và 1147 đòn (05:50:00).
void whiff_434(){   // Chỉ có chiêu bị chắn, bãi duy nhất, con chắn luôn bám theo: ca thật trượt 15 phút.
    {   Sim f("",{1,bolt},true);f.leash=1e9;
        (void)f.until([&]{return f.logged("main-hunt=REST");},900);
        CHECK(f.logged("main-hunt=REST")&&f.longest_blocked()<=25&&f.w.now<=120000,
              "thôi săn trong 2 phút, trượt "+std::to_string(f.longest_blocked())+" đòn, "+std::to_string(f.w.now)+" ms");
        CHECK(f.count("main-hunt=RELOCATE")==1&&f.count("main-hunt=STUCK")==1,"đã thử bước ra một lần");
        const auto from=f.w.now;const auto n=f.shots.size();const Spot was=f.m.at();
        CHECK(f.resting()&&f.h->status().busy,"bước ra khỏi tầm con chắn");
        CHECK(f.until([&]{return !f.h->status().busy;},20)&&gap(f.m.at(),was)>=500,"đã rời chỗ bị chắn");
        CHECK(f.resting(),"tới nơi vẫn giữ lý do: "+f.h->status().reason);
        while(!f.ask()&&f.w.now-from<600000)(void)f.until([]{return false;},1);
        CHECK(f.w.now-from>=110000&&f.w.now-from<=130000&&f.shots.size()==n,"thử lại sau 2 phút, giữa chừng không ra đòn");
        f.follows=false;f.move(elite,{2796,2300});
        CHECK(f.until([&]{return f.hits()>=20;},90),"con chắn đi rồi: đánh trúng, không cần mạnh lên");
    }
    {   Sim f("",{1,bolt},true);   // con chắn về chỗ của nó sau khi bot bước ra: quay lại đánh tiếp nhiệm vụ
        CHECK(f.until([&]{return f.logged("main-hunt=RELOCATE");},40),"bị dồn mà chiêu nào cũng bị chắn: bước ra");
        const Spot to{double(f.m.goals[0].at.x),double(f.m.goals[0].at.y)};
        CHECK(gap(to,f.where(elite))>=1200,"đủ xa để nó bỏ đuổi");
        f.follows=false;f.move(elite,{2796,2300});
        CHECK(f.until([&]{return f.hits()>=20;},90)&&!f.logged("main-hunt=STUCK")&&f.longest_blocked()<=6,"quay lại đánh trúng");
    }
}
void other_field(){   // Bị chắn mãi ở bãi A: sang bãi khác của cùng nhiệm vụ, không quay lại A trong lúc A còn bị chắn.
    {   Sim f("",{1,bolt});f.leash=1e9;
        CHECK(f.until([&]{return f.logged("main-hunt=STUCK");},300),"con chắn bám khắp nơi: bỏ chỗ này");
        const Spot bad=f.where(elite);f.follows=false;const auto n=f.shots.size();const auto at=f.w.now;
        for(const Spot p:{Spot{4114,4254},{4780,3496},{2715,3076}})for(I k=0;k<3;++k)
            f.mob(I(5000+p.x+double(k)),{p.x+60*double(k),p.y+150},615);
        const auto killed=[&]{return std::count_if(f.shots.begin()+std::ptrdiff_t(n),f.shots.end(),[&](auto& x){return f.quest(x);})>=20;};
        CHECK(f.until(killed,100),"sang bãi khác và hạ được quái");
        CHECK(!f.logged("main-hunt=REST")&&!f.logged("main-power=")&&f.w.now-at<=100000,"không nghỉ, không coi là quá sức");
        for(auto k=n;k<f.shots.size();++k)CHECK(gap(f.shots[k].from,bad)>=300&&f.shots[k].struck!=elite,"không đánh lại chỗ bị chắn: đòn "+std::to_string(k-n)+" từ ("+std::to_string(f.shots[k].from.x)+","+std::to_string(f.shots[k].from.y)+") trúng "+std::to_string(f.shots[k].struck)+", chỗ xấu ("+std::to_string(bad.x)+","+std::to_string(bad.y)+")");
    }
    {   Sim f("",{1,bolt});f.leash=1e9;   // bãi nào cũng có quái mà con chắn đuổi khắp map: bốn bãi, mỗi bãi thử tối đa hai lần rồi thôi
        for(const Spot p:{Spot{4114,4254},{4780,3496},{2715,3076}})for(I k=0;k<3;++k)
            f.mob(I(5000+p.x+double(k)),{p.x+60*double(k),p.y+150},615);
        (void)f.until([&]{return f.logged("main-hunt=REST");},1200);
        CHECK(f.logged("main-hunt=REST")&&f.count("main-hunt=STUCK")<=8&&f.shots.size()<=15*f.count("main-hunt=STUCK"),
              std::to_string(f.count("main-hunt=STUCK"))+" chỗ, "+std::to_string(f.shots.size())+" đòn, "+std::to_string(f.w.now)+" ms");
        CHECK(!f.logged("main-power="),"không coi là quá sức");
    }
}
void whiff_1147(){   // Đòn thường vẫn trúng nhưng bị né ba lần liền, rồi bot quay sang chiêu bị chắn và không bao giờ dùng lại đòn thường.
    Sim f("",{1,swing,bolt},true);f.m.open=f.follows=false;
    auto& all=f.w.receiver.world.population.monsters;for(I id:{m372,m375,m378})all.erase(id);
    f.mob(m371,{2700,2960},1200);f.get(elite)->set(9,I(1000000));   // đánh lạc bao nhiêu cũng không hạ nhầm được con chắn
    CHECK(f.until([&]{return f.hits()>=5;},30)&&f.shots.back().skill==swing,"đang đánh thường trúng");
    f.dodges=3;const auto from=f.shots.size();
    (void)f.until([&]{return !f.dead.empty()||f.logged("main-hunt=STUCK");},2400);
    CHECK(!f.dead.empty(),"hạ được con đang đánh, trượt dài nhất "+std::to_string(f.longest_blocked())+" đòn");
    CHECK(f.longest_blocked()<=3&&!f.logged("main-hunt=STUCK")&&!f.logged("main-power=")&&f.shots.size()-from<=110,"không trượt mãi, không bỏ nhầm; trượt dài nhất "+std::to_string(f.longest_blocked())+" đòn");
}
void rare_hits(){   // Cứ 12 giây mới trúng một đòn, còn lại đều bị chắn: các đòn trượt cũng tính vào 2 phút của con quái.
    Sim f("",{1,bolt},true);f.m.open=f.follows=false;
    auto& all=f.w.receiver.world.population.monsters;for(I id:{m372,m375,m378})all.erase(id);
    f.get(m371)->set(9,I(3000));std::uint64_t swap=f.w.now;
    (void)f.until([&]{
        if(f.quest(f.shots.empty()?Sim::Shot{}:f.shots.back())&&f.where(elite).y<3000){f.move(elite,{2796,3097});swap=f.w.now;}
        else if(f.w.now-swap>=12000)f.move(elite,{2796,2300});
        return f.logged("main-hunt=STUCK");},900);
    CHECK(f.logged("main-hunt=STUCK")&&!f.logged("main-power=")&&f.w.now<=200000,"dừng ở "+std::to_string(f.w.now)+" ms, trúng "+std::to_string(f.hits())+" đòn");
}
// KiemTheMobile#308: ktt391b118 đánh trùm 2130778883 (227.970 máu) map 72, 26/12/2026 20:12:35. Chiêu 175 bị chắn ba đòn, không có chỗ
// dời, rồi con chắn không còn ở trên đường đạn; bot vẫn dùng chiêu 3 thêm 2.615 đòn tới 20:54:12, không thử lại 175 lần nào.
struct Boss : Sim {
    std::size_t start=0;
    // Ca này xét chiêu nào được dùng lúc bị dồn, nên nới mốc 2 phút (#298) và để quái ít máu hơn ca thật cho đủ thời gian đánh.
    explicit Boss():Sim(",\"hunt_max_kill_ms\":3600000"){
        m.open=follows=false;w.receiver.world.population.monsters.erase(m375);
        mob(m371,{2700,2960},30000);   // trong tầm đòn thường
        for(I id:{m372,m378})get(id)->set(9,I(30000));
        auto& f=*this;
        CHECK(until([&]{return logged("main-hunt=CORNERED");},20)&&shots.size()<=4,"ba đòn 175 bị chắn, hết chỗ dời");
        CHECK(until([&]{return shots.size()>=6;},15),"vẫn ra đòn");
        for(std::size_t i=3;i<6;++i)CHECK(shots[i].skill==swing&&quest(shots[i]),"đánh thường trúng mục tiêu");
        start=shots.size();
    }
    std::size_t used(int skill,std::size_t from,bool hit)const{
        return std::size_t(std::count_if(shots.begin()+std::ptrdiff_t(from),shots.end(),[&](auto& x){return x.skill==skill&&quest(x)==hit;}));}
    void run(double seconds){(void)until([]{return false;},seconds);}
};
void main_skill_back(){
    {   Boss f;f.move(elite,{2900,3150});f.run(60);   // con chắn đứng yên, vẫn thấy, nhưng không còn trên đường đạn
        CHECK(f.used(bolt,f.start,true)>=30&&f.used(bolt,f.start,true)>=3*f.used(swing,f.start,true),"dùng lại chiêu chính: "+
              std::to_string(f.used(bolt,f.start,true))+" đòn chính, "+std::to_string(f.used(swing,f.start,true))+" đòn thường");
        CHECK(f.logged("main-hunt=RESUME skill=175"),"log dùng lại");
        // Con chắn quay lại sát bot: vài đòn trượt là về đòn thường.
        f.move(elite,{2796,3097});const auto back=f.shots.size();f.run(12);
        CHECK(f.used(bolt,back,false)>=1&&f.used(bolt,back,false)<=3&&f.shots.back().skill==swing&&f.quest(f.shots.back()),"bị chắn lại thì đổi ngay");
    }
    {   Boss f;f.run(120);   // con chắn đứng yên sát bot suốt trận: thử thưa, không đánh mãi vào nó, không đứng im, không đổi mục tiêu
        const auto lost=f.used(bolt,f.start,false);
        CHECK(lost>=4&&lost<=9,"thử lại mỗi 15 giây, được "+std::to_string(lost));
        CHECK(f.longest_blocked()<=3&&f.used(swing,f.start,true)>=60,"vẫn đánh thường đều, được "+std::to_string(f.used(swing,f.start,true)));
        for(auto k=f.start;k<f.shots.size();++k){
            CHECK(f.shots[k].at-f.shots[k-1].at<=5000,"không đứng im");
            CHECK(f.shots[k].target==f.shots[3].target,"giữ mục tiêu");
        }
    }
    {   Boss f;f.w.receiver.world.population.monsters.erase(elite);   // con khác cùng loại nhiệm vụ đứng chắn: đánh nó bằng chiêu chính
        f.mob(elite,{2796,3097},30000,1);f.mob(700,{2790,3060},9000);f.run(60);
        CHECK(f.used(bolt,f.start,true)>=30&&f.used(bolt,f.start,false)<=3,"đánh con chắn bằng chiêu chính, trúng "+
              std::to_string(f.used(bolt,f.start,true)));
    }
    {   Boss f;f.power=5;f.move(elite,{2900,3150});f.run(120);   // đo thấy chiêu chính yếu hơn đòn thường: không dùng dù trúng
        CHECK(f.used(swing,f.start,true)>=2*f.used(bolt,f.start,true)&&f.logged("main-hunt=HOLD skill=175"),"theo số đo: "+
              std::to_string(f.used(bolt,f.start,true))+" đòn chính, "+std::to_string(f.used(swing,f.start,true))+" đòn thường");
    }
}
void relentless(){   // Con chắn đuổi khắp map: số lần dời có hạn, sau đó đánh trúng bằng chiêu không bị chắn.
    Sim f;f.leash=1e9;
    for(I i=0;i<6;++i){f.mob(501+i,{4060+20.0*double(i),4300},615);f.mob(601+i,{4740+20.0*double(i),3540},615);}
    // Nhiều cụm quái ở xa để lúc nào cũng còn chỗ dời.
    f.mob(801,{7300,900},615);f.mob(802,{900,6600},615);f.mob(803,{7300,6600},615);f.mob(804,{900,900},615);
    (void)f.until([]{return false;},300);
    CHECK(f.count("main-hunt=RELOCATE")<=2,"dời hai lần không thoát thì thôi, được "+std::to_string(f.count("main-hunt=RELOCATE")));
    CHECK(f.longest_blocked()<=5&&f.hits()>=60,"vẫn đánh trúng đều, được "+std::to_string(f.hits()));
}
void free_again(){   // Đã thoát con chắn: chưa hết quái ở xa nó thì không quay lại; hết thì chờ hồi sinh reply_ms (15 giây).
    Sim f;f.mob(2130773390,{3480,3250},615);
    CHECK(f.until([&]{return f.hits()>=3;},30),"thoát và đánh trúng");
    CHECK(f.m.goals.size()==1,"một chặng");
    f.w.receiver.world.population.monsters.erase(2130773390);const auto from=f.w.now;
    CHECK(f.until([&]{return f.m.goals.size()>1;},30),"hết chờ thì quay lại, không đứng mãi");
    CHECK(f.w.now-from>=14000&&f.w.now-from<=19000,"chờ hồi sinh, được "+std::to_string(f.w.now-from)+" ms");
    // Con chắn đuổi tới sau khi bot đã trúng ở chỗ mới: một đòn bị chắn vẫn chỉ đổi mục tiêu.
    Sim r;r.mob(2130773390,{3480,3250},615);r.mob(2130773391,{3560,3190},615);
    CHECK(r.until([&]{return r.hits()>=3;},30),"thoát và đánh trúng");
    r.w.receiver.world.population.monsters.erase(2130773390);   // bot đứng ngay chỗ con này
    r.follows=false;const Spot at=r.m.at();r.move(elite,{at.x+30,at.y+50});const auto n=r.shots.size();
    CHECK(r.until([&]{return r.shots.size()==n+2;},15),"bị chắn hai đòn");
    CHECK(r.count("main-hunt=RELOCATE")==1&&!r.logged("main-hunt=CORNERED"),"chưa đủ ba đòn thì chưa dời lần nữa");
    // Ở chỗ mới, một quái nhiệm vụ chạy ngang hứng đòn rồi chết: vẫn nhớ chỗ đã rời, không quay lại ngay.
    Sim q;q.mob(2130773390,{3480,3250},615);q.mob(2130773391,{3560,3190},615);
    CHECK(q.until([&]{return q.hits()>=1;},30),"thoát và đánh trúng");
    q.w.receiver.world.population.monsters.erase(2130773390);
    CHECK(q.until([&]{return q.quest(q.shots.back())&&q.shots.back().target==2130773391;},10),"đánh con còn lại");
    q.mob(702,{3510,3228},10);const auto shot=q.shots.size();
    CHECK(q.until([&]{return q.shots.size()>shot;},10)&&q.shots.back().struck==702,"con chạy ngang hứng đòn");
    q.step();q.dead.clear();q.w.receiver.world.population.monsters.erase(2130773391);const auto alone=q.w.now;
    CHECK(q.until([&]{return q.m.goals.size()>1;},30)&&q.w.now-alone>=12000,"vẫn chờ, được "+std::to_string(q.w.now-alone)+" ms");
    // Khuất hết quái sau khi dời: đi tới bãi khác, không về bãi vừa rời dù bãi đó gần hơn.
    Sim v;v.mob(2130773390,{3480,3250},615);
    CHECK(v.until([&]{return v.hits()>=1;},30),"thoát và đánh trúng");
    v.follows=false;v.w.receiver.world.population.monsters.clear();v.dead.clear();
    CHECK(v.until([&]{return v.m.goals.size()>1;},30)&&int(v.m.goals.back().at.x)==4114,"sang bãi khác");
}
void killable(){   // Con chắn chính là quái nhiệm vụ thường: đánh luôn nó, không bỏ chạy.
    Sim f;f.mob(elite,{2796,3097},615);
    CHECK(f.until([&]{return !f.get(elite)||f.get(elite)->number(9)<=0;},60),"hạ con chắn");
    CHECK(f.m.goals.empty()&&f.longest_blocked()<=3,"không dời chỗ khi con chắn là quái nhiệm vụ");
    Sim r(",\"hunt_blocked_limit\":1");r.w.receiver.world.population.monsters.erase(elite);
    CHECK(r.until([&]{return r.hits()==1;},10),"đang đánh một con khác");
    r.mob(elite,{2796,3097},615);const auto n=r.shots.size();
    CHECK(r.until([&]{return r.shots.size()==n+2;},15),"bị chắn rồi đánh tiếp");
    CHECK(r.shots[n].struck==elite&&r.shots[n+1].target==elite&&r.m.goals.empty()&&r.logged("main-hunt=FOCUS"),"đánh luôn con chắn");
}
void alternating(){   // Thử trên QA 175, 26/12/2026 00:58:45: hai quái nhiệm vụ 010 (cách 60) và 011 (cách 42) lệch nhau 74 độ, nhắm con
    // nào cũng trúng con kia. Bot từng FOCUS lặp vòng 7 đòn vì mỗi lần FOCUS lại đếm từ đầu.
    constexpr I m010=2130775010,m011=2130775011;
    Sim f;auto& all=f.w.receiver.world.population.monsters;all.erase(elite);
    f.mob(m010,{2822,3049},615);f.mob(m011,{2773,3089},615);f.mob(2130773390,{3480,3250},615);f.mob(2130773391,{3560,3190},615);
    CHECK(f.until([&]{return !f.m.goals.empty();},20)&&f.shots.size()==3,"hai con thay nhau hứng đòn: đủ ba đòn thì dời");
    CHECK(f.shots[0].target==m011&&f.shots[0].struck==m010,"đòn đầu trúng con kia");
    CHECK(f.shots[1].target==m010&&f.shots[1].struck==m011,"nhắm ngay con vừa hứng đòn");
    CHECK(f.shots[2].target==m011&&f.shots[2].struck==m010&&f.logged("casts=3/3"),"FOCUS không xóa bộ đếm");
    CHECK(f.until([&]{return f.hits()>=10;},60)&&f.longest_blocked()<=5,"tới chỗ mới thì đánh trúng");
    // Chỉ một con hứng đòn: nhắm nó ngay từ đòn thứ hai, không chờ đủ ba.
    Sim g;auto& some=g.w.receiver.world.population.monsters;some.erase(elite);
    CHECK(g.until([&]{return g.hits()==1;},10),"đang đánh một con ở xa");
    g.mob(m010,{2822,3049},615);const auto n=g.shots.size();
    CHECK(g.until([&]{return g.shots.size()==n+2;},15),"hai đòn kế");
    CHECK(g.shots[n].struck==m010&&g.quest(g.shots[n+1])&&g.shots[n+1].target==m010&&g.m.goals.empty(),"trúng ngay con vừa chắn");
}
void near_left(){   // QA 175, 26/12/2026 02:21:15: rời (7515,2439), tới (7137,1890) thì quái thường 992 ở (7168,1940) chắn 3 đòn liền. Nó
    // cách chỗ vừa rời 608, trong vùng tránh 658, nên bot từng không nhắm nó.
    constexpr I m992=2130774992,m981=2130774981;
    Sim f;f.follows=false;f.m.put({7515,2439});f.w.receiver.world.population.monsters.clear();
    f.mob(elite,{7573,2451},67000,1);
    f.mob(m992,{7600,2700},1675);f.mob(2130774996,{7300,2650},1675);f.mob(2130774998,{7700,2300},1675);
    f.mob(m981,{7004,1697},9000);f.mob(2130774988,{6900,1750},9000);f.mob(2130774979,{6850,1650},9000);
    CHECK(f.until([&]{return f.hits()>=2;},30)&&f.m.goals.size()==1&&f.shots.back().target==m981,"dời rồi đánh trúng 981");
    CHECK(gap(f.m.at(),{7137,1890})<=5,"đứng đúng chỗ trong ca thật");
    f.m.put({7137,1890});f.move(m992,{7168,1940});const auto n=f.shots.size();
    CHECK(f.until([&]{return f.shots.size()>=n+10;},40),"đánh tiếp");
    CHECK(f.shots[n].target==m981&&f.shots[n].struck==m992,"992 hứng đòn");
    for(auto k=n+1;k<n+10;++k)CHECK(f.shots[k].target==m992&&f.quest(f.shots[k]),"nhắm 992 ngay đòn sau và đánh tới cùng");
    CHECK(f.m.goals.size()==1,"không phải dời lần nữa");
    f.move(m992,{7480,2400});const auto k0=f.shots.size();   // nó lùi về chỗ cũ, cạnh Tinh Anh
    CHECK(f.until([&]{return f.shots.size()>=k0+3;},20)&&f.m.goals.size()==1,"không đuổi theo về chỗ vừa rời");
    CHECK(f.shots.back().target!=m992&&f.quest(f.shots.back()),"đánh con khác tại chỗ");
}
void configured(){   // hunt_blocked_limit chỉnh được, đọc ở mỗi quyết định.
    for(const std::size_t n:{1u,5u}){
        Sim f(",\"hunt_blocked_limit\":"+std::to_string(n));
        CHECK(f.until([&]{return !f.m.goals.empty();},30)&&f.shots.size()==n,"dời sau "+std::to_string(n)+" đòn, được "+
              std::to_string(f.shots.size()));
    }
}
}
// ----- Tầm đuổi của từng con (KiemTheMobile#322, AGENTS.md mục cùng tên) -----
void seek_leave(){   // Dời ra ngoài tầm của chính con chắn: tầm ngắn thì gần, tầm dài thì xa.
    for(const int seek:{300,900}){
        Sim f("",{1,swing,bolt},false,seek);
        for(I k=0;k<4;++k){f.mob(700+k,{3230+30*double(k),3330+40*double(k)},615);f.mob(710+k,{3900+30*double(k),3500+40*double(k)},615);}
        CHECK(f.until([&]{return !f.m.goals.empty();},30),"dời");
        const Spot to{double(f.m.goals[0].at.x),double(f.m.goals[0].at.y)};const double away=gap(to,f.where(elite));
        CHECK(away>=seek+58&&(seek>600||away<658),"tầm "+std::to_string(seek)+": dời cách "+std::to_string(int(away)));
        const auto n=f.hits();CHECK(f.until([&]{return f.hits()>=n+20;},120)&&f.longest_blocked()<=6,"thoát, đánh trúng đều");
    }
}
void seek_still(){   // Tầm 0: con chắn không đuổi theo. Bước ra khỏi nó là đánh được, không coi là hết chỗ.
    Sim f("",{1,swing,bolt},false,0);
    CHECK(f.until([&]{return f.hits()>=20;},120)&&!f.logged("main-hunt=STUCK")&&!f.logged("main-hunt=REST"),"đánh trúng đều");
}
void seek_far(){   // Tầm rất lớn: không chỗ nào thoát được con chắn. Vẫn ra đòn rồi thôi săn, nói rõ lý do; không đứng im.
    for(const int seek:{5000,2000000000}){
        Sim f("",{1,bolt},false,seek);f.shield=true;std::uint64_t quiet=0,last=f.w.now;
        CHECK(f.until([&]{if(!f.shots.empty())last=f.shots.back().at;quiet=std::max(quiet,f.w.now-last);return f.logged("main-hunt=REST");},300),"thôi săn, tầm "+std::to_string(seek));
        CHECK(quiet<=20000,"không đứng im, lâu nhất "+std::to_string(quiet)+" ms");
        CHECK(f.count("main-hunt=STUCK")==1&&f.resting(),"mọi bãi trong tầm con chắn bị bỏ cùng một lần");
    }
}
void seek_left(){   // Chỗ đã rời nhớ tầm của con chắn ở đó: tầm 900 thì con cách chỗ đó 890 chưa được đánh, tầm 600 thì được.
    for(const int seek:{600,900}){
        Sim f("",{1,swing,bolt},false,seek);f.mob(720,{3600,3350},615);
        for(I k=0;k<4;++k)f.mob(710+k,{3900+30*double(k),3500+40*double(k)},615);
        CHECK(f.until([&]{return f.hits()>=20;},90),"thoát và đánh trúng");
        const bool near=std::any_of(f.shots.begin(),f.shots.end(),[](auto& x){return x.target==720;});
        CHECK(near==(seek==600),"tầm "+std::to_string(seek)+(near?": có":": không")+" đánh con ở gần chỗ đã rời");
    }
}
void seek_again(){   // Dời rồi vẫn bị chính nó chắn: dời thêm đúng một lần tầm của nó (300), không phải 600.
    Sim f("",{1,swing,bolt},false,300);f.home={3000,3230};f.mob(700,{3350,3360},3000);f.mob(701,{3380,3300},3000);
    for(I k=0;k<4;++k)f.mob(710+k,{3760+20*double(k),3600+20*double(k)},615);
    CHECK(f.until([&]{return f.count("main-hunt=RELOCATE")==2;},60),"bị bám thì dời lần nữa");
    const Spot to{double(f.m.goals[1].at.x),double(f.m.goals[1].at.y)};const double away=gap(to,f.home);
    CHECK(away>=360&&away<940,"chỗ mới cách chỗ ở của nó "+std::to_string(int(away)));
}
void seek_free(){   // Bị dồn mà con chắn đã ra ngoài tầm 300 của nó (cách 450): dùng lại chiêu chính ngay. Tầm 600 thì chưa.
    for(const int seek:{300,600}){
        Sim f(",\"reply_ms\":60000",{1,swing,bolt},false,seek);f.m.open=false;f.mob(m371,{2700,2960},90000);
        CHECK(f.until([&]{return f.logged("main-hunt=CORNERED")&&f.shots.back().skill==swing;},60),"bị dồn, dùng đòn thường");
        f.follows=false;f.move(elite,{f.m.at().x+450,f.m.at().y});const auto n=f.shots.size();
        CHECK(f.until([&]{return f.shots.size()>=n+4;},20),"đánh tiếp");
        const bool main=std::any_of(f.shots.begin()+std::ptrdiff_t(n)+1,f.shots.end(),[](auto& x){return x.skill==bolt;});
        CHECK(main==(seek==300),"tầm "+std::to_string(seek)+(main?": đã":": chưa")+" dùng lại chiêu chính");
    }
}
void seek_unseen(){   // Đánh mãi không trúng mà không thấy con chắn nào: bỏ chỗ này rộng bằng tầm xa nhất trong các quái của map.
    for(const int seek:{600,3000}){
        Sim f("",{1,swing,bolt},false,seek);f.w.receiver.world.population.monsters.erase(elite);f.whiff=true;
        CHECK(f.until([&]{return f.logged("main-hunt=STUCK");},300)&&f.logged("blocked-by=0 "),"bỏ chỗ, không nêu con chắn");
        (void)f.until([]{return false;},5);
        CHECK(f.logged("main-hunt=REST")==(seek==3000),"tầm "+std::to_string(seek)+": hai bãi kia cách khoảng 1800 và 2100");
    }
}
void seek_place(){   // Tầm 0, con chắn đứng cách tâm bãi hơn khoảng nó với tới: vẫn bỏ cả bãi (600), không quay lại đúng bãi đó.
    Sim f("",{1,bolt},true,0);f.shield=true;f.m.open=false;f.home={3150,3076};f.move(elite,f.home);
    for(I id:{m371,m375,m378})f.w.receiver.world.population.monsters.erase(id);
    f.mob(m372,{2936,3200},615);f.m.put({2850,3080});
    CHECK(f.until([&]{return f.logged("main-hunt=STUCK");},300),"bỏ chỗ");f.m.open=true;(void)f.until([]{return false;},5);
    CHECK(f.logged("main-hunt=REST"),"thôi săn");
}
void seek_shut(){   // Tầm 0 mà đánh mãi không trúng: chỗ bị bỏ vẫn rộng 600, bot thôi săn chứ không quay lại đúng chỗ đó mãi.
    Sim f("",{1,bolt},true,0);f.shield=true;
    CHECK(f.until([&]{return f.logged("main-hunt=REST");},300)&&f.count("main-hunt=STUCK")==1&&f.resting(),"thôi săn sau một lần bỏ chỗ");
}
int main(){
    std::ostringstream bad;
    for(const auto& [name,run]:std::initializer_list<std::pair<const char*,void(*)()>>{
        {"ticket_case",ticket_case},{"far_home",far_home},{"in_front",in_front},{"once",once},{"cornered",cornered},
        {"whiff_434",whiff_434},{"other_field",other_field},{"whiff_1147",whiff_1147},{"rare_hits",rare_hits},{"main_skill_back",main_skill_back},{"relentless",relentless},
        {"free_again",free_again},{"killable",killable},{"alternating",alternating},{"near_left",near_left},{"configured",configured},
        {"seek_leave",seek_leave},{"seek_still",seek_still},{"seek_shut",seek_shut},{"seek_far",seek_far},{"seek_left",seek_left},{"seek_again",seek_again},
        {"seek_free",seek_free},{"seek_unseen",seek_unseen},{"seek_place",seek_place},
        })
        try{run();}catch(const std::exception& e){bad<<"combat-blocked=FAIL "<<name<<": "<<e.what()<<"\n";}
    if(!bad.str().empty()){std::cerr<<bad.str();return 1;}
    std::cout<<"combat-blocked=PASS checks="<<checks<<"\n";return 0;
}
