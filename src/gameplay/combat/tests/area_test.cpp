// Farm trong một bãi (KiemTheMobile#331, AGENTS.md mục "Farm Tinh Anh, Thủ Lĩnh"): HuntGoal::area, HuntGoal::elite, Hunter::tally với server giả.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <set>
#include <utility>
using namespace t;
namespace g=ktmbot::gameplay;
namespace k=ktmbot::gameplay::combat;
namespace {
// Mover giả: mỗi chặng mất hai nhịp, rồi dời nhân vật tới nơi.
struct StepMover final : g::Mover {
    ktmcore::state::Entity* role=nullptr;std::vector<g::MoveGoal> goals;std::set<int> closed;bool fails=false,going=false,there=false,started=false;std::string why;
    bool go(const g::MoveGoal& x)override{if(closed.contains(x.map))return false;goals.push_back(x);going=true;there=started=false;why.clear();return true;}
    void cancel()override{going=false;}
    bool walking()const override{return going;}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo&)override{
        if(!going)return c::TickResult::idle;
        if(!std::exchange(started,true))return c::TickResult::working;
        going=false;if(fails){why="đường bị chặn";return c::TickResult::idle;}
        there=true;role->set(12,goals.back().map);role->set(13,goals.back().at.x);role->set(14,goals.back().at.y);return c::TickResult::done;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {going,why};}
};
// Map 38: quái 2204 ở hai bãi, bãi 0 quanh (300, 300) bán kính 60, bãi 1 quanh (1500, 300). Đòn tay không tầm 140, 48 sát thương.
struct Field {
    struct Mob {I hp=0;int x=0,kind=0;I code=2204;};
    StepMover m;World w;std::shared_ptr<Data> d=std::make_shared<Data>();std::unique_ptr<g::Hunter> h;std::map<I,Mob> mobs;std::vector<I> hits;std::size_t seen=0;bool last_blow=true;
    explicit Field(int x=300,const std::string& extra=""){
        const auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},{"g2_c_use_skill","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        for(int id:{38,39}){auto& map=d->add_map(id,10);map.width=map.height=2000;map.cols=map.rows=128;map.walkable.assign(128*128,1);}
        d->attack=c::AttackSkill{1,140,0};
        d->monsters={{38,2204,12,"Cường Tặc",true,{{{300,300},60,20},{{1500,300},60,20}},480}};
        h=k::make_hunter(d,{m});h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000)"+extra+"}"));
        w.bind(38,x,300,{},12);m.role=&w.receiver.world.character.role;
    }
    void show(){
        auto& all=w.receiver.world.population.monsters;all.clear();
        for(const auto& [id,mob]:mobs)if(mob.hp>0)all[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(mob.x)}},{7,{I(300)}},{9,{mob.hp}},
            {11,{mob.code}},{12,{I(2)}},{17,{I(mob.kind)}}});
    }
    void put(I id,I hp,int x,int kind=0){mobs[id]={hp,x,kind};show();}
    bool hunt(int area,bool elite){g::HuntGoal x;x.map=38;x.monster=2204;x.why="train";x.area=area;x.elite=elite;return h->hunt(x);}
    c::TickResult run(double seconds){
        auto r=c::TickResult::idle;
        for(const auto to=w.now+std::uint64_t(seconds*1000);w.now<to;){
            r=w.tick(*h,50);
            for(;seen<w.sent.size();++seen)if(w.sent[seen]==45009){
                const auto body=s::decode_message(w.schema,"c2_g_use_skill",w.frames[seen].body);check(bool(body),"gói ra đòn");
                I id=0;for(const auto& [tag,value]:*body)if(const auto* n=std::get_if<I>(&value.data);n&&mobs.contains(*n))id=*n;
                check(id>0,"đòn có mục tiêu");hits.push_back(id);auto& mob=mobs[id];mob.hp=std::max(I(0),mob.hp-48);
                w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
                w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{id}},{3,{I(4)}},{4,{I(48)}},{5,{mob.hp}}});
                show();
            }
            if(r==c::TickResult::idle)break;
        }
        return r;
    }
    // Hạ vài con để có tốc độ đo được (khoảng 50 máu mỗi giây).
    void learn(){for(I id=900;id<904;++id){put(id,480,340);for(int i=0;i<40&&mobs[id].hp>0;++i)(void)run(1);check(mobs[id].hp==0,"hạ quái thường");}
        check(h->usual_rate()>0,"đã có số đo");hits.clear();}
    void peer(I id,int x){w.receiver.world.character.peers[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{12,{I(38)}},{13,{I(x)}},{14,{I(300)}}});}
    void cast(I id){w.message(*h,45010,"g2_c_use_skill",{{1,{id}},{2,{I(1)}},{3,{I(1)}},{4,{I(0)}},{5,{I(0)}}});}
};
void area(){
    Field f;check(f.hunt(0,false),"nhận bãi 0");
    f.put(1,96,340);f.put(2,96,1480);f.put(3,96,700);
    (void)f.run(20);
    check(f.mobs[1].hp==0&&f.mobs[2].hp==96&&f.mobs[3].hp==96,"chỉ đánh con trong bãi, kể cả khi còn con khác trong tầm nhìn");
    const auto& role=f.w.receiver.world.character.role;
    check(std::abs(role.number(13)-300)<=25&&f.run(120)==c::TickResult::working,"hết quái thì đứng giữa bãi chờ, không sang bãi khác, không tìm quanh");
    for(const auto& x:f.m.goals)check(std::abs(x.at.x-300)<=200,"không chặng nào ra khỏi bãi");
    f.put(4,96,345);(void)f.run(10);check(f.mobs[4].hp==0&&f.h->tally().normal==2,"quái hồi sinh thì đánh tiếp");
    check(f.hunt(1,false)&&f.h->tally().normal==0,"bãi khác là mục tiêu mới, đếm lại từ đầu");
    (void)f.run(20);check(f.mobs[2].hp==0&&f.mobs[3].hp==96,"sang bãi 1");
    Field old;g::HuntGoal x;x.map=38;x.monster=2204;x.why="254";check(old.h->hunt(x),"không có area");old.put(3,96,700);(void)old.run(20);
    check(old.mobs[3].hp==0,"mục tiêu nhiệm vụ như cũ: con nào của loại đó cũng đánh");
}
void lost(){
    Field f;f.m.role->set(12,39);f.m.closed={38};check(f.hunt(0,true)&&f.run(5)==c::TickResult::idle,"không có đường tới map: thôi mục tiêu");
    check(!f.h->too_strong()&&!f.h->status().busy&&f.h->status().reason.find("không tới được bãi")!=std::string::npos,"không phải quá sức");
    Field g2;g2.m.role->set(12,39);g2.m.fails=true;check(g2.hunt(0,true)&&g2.run(30)==c::TickResult::idle&&g2.m.goals.size()==3,"đi ba lần đều hỏng giữa đường: thôi");
    Field bad;check(bad.hunt(7,true)&&bad.run(5)==c::TickResult::idle,"bãi không có trong config");
}
void elite(){
    {   Field f;check(f.hunt(0,true),"nhận");
        f.put(1,960,310);f.put(2,960,360,1);(void)f.run(1.5);
        f.hits.clear();(void)f.run(60);
        check(!f.hits.empty()&&f.mobs[2].hp==0&&std::ranges::find(f.hits,I(1))>std::ranges::find(f.hits,I(2)),"Tinh Anh ra thì đánh nó trước, dù con thường gần hơn");
        f.put(3,480,350,2);(void)f.run(90);check(f.mobs[3].hp==0&&f.mobs[1].hp==0,"rồi Thủ Lĩnh, rồi con thường");
        const auto t=f.h->tally();check(t.normal==1&&t.elite==1&&t.leader==1&&t.held==0,"đếm riêng từng loại");}
    {   Field f;f.d->monsters[0].max_hp=480;check(f.hunt(0,false),"không có elite");f.put(1,96,310);f.put(2,96,360,1);(void)f.run(30);
        check(f.mobs[1].hp==0&&f.mobs[2].hp==96&&f.h->tally().elite==0,"không bao giờ nhắm Tinh Anh");}
    {   Field f;g::HuntGoal x;x.map=38;x.monster=2204;x.why="254";check(f.h->hunt(x),"mục tiêu nhiệm vụ");f.put(2,480,360,1);(void)f.run(30);
        check(f.mobs[2].hp==480&&f.h->tally().held==0,"nhiệm vụ: như cũ");}
}
void held(){
    {   Field f;check(f.hunt(0,true),"nhận");f.learn();
        f.put(1,96,310);f.put(2,33600,360,2);(void)f.run(20);
        check(f.mobs[2].hp==33600&&f.mobs[1].hp==0&&f.h->tally().held==1,"tính trước là quá 2 phút: không đánh, báo một lần, vẫn đánh con thường");
        check(!f.h->too_strong(),"không từ chối cả loại quái");}
    {   Field f;check(f.hunt(0,false),"chỉ săn con thường");f.learn();f.put(2,33600,360,1);(void)f.run(5);
        check(f.h->tally().held==1,"con quá sức đứng trong bãi thì vẫn báo");
        f.put(3,33600,1500,1);(void)f.run(5);check(f.h->tally().held==1,"con ở bãi khác không tính");}
    {   Field f;check(f.hunt(0,true),"nhận");f.put(2,33600,360,1);(void)f.run(60);   // chưa có số đo: đánh thử
        check(f.mobs[2].hp<33600&&f.mobs[2].hp>30000&&f.h->tally().held==1&&!f.h->too_strong(),"đang đánh mà thấy quá lâu thì bỏ con đó");}
}
void others(){
    Field f;check(f.hunt(0,true),"nhận");f.peer(99,320);(void)f.run(1);check(f.h->tally().others==0,"đứng đó mà không đánh: không tính");
    f.cast(99);(void)f.run(1);check(f.h->tally().others==1,"vừa ra đòn trong bãi");
    (void)f.run(10);check(f.h->tally().others==0,"thôi đánh 10 giây thì hết tính");
    f.peer(98,900);f.cast(98);(void)f.run(1);check(f.h->tally().others==0,"đánh ở ngoài bãi: không tính");
}
void tally_mine(){
    Field f;check(f.hunt(0,true),"nhận");f.put(1,480,340);(void)f.run(2);check(!f.hits.empty(),"đang đánh");
    f.mobs[1].hp=0;f.show();(void)f.run(5);
    check(f.h->tally().normal==0,"người khác kết liễu: không đếm");
}
// KiemTheMobile#397, QA 175 01/01/2027: chiêu nhiều nhịp ở Tần Lăng hạ 42 con mà chỉ đếm 3.
void tail_kills(){
    Field f;check(f.hunt(0,true),"nhận");f.put(1,4800,340);(void)f.run(2);check(!f.hits.empty(),"đang đánh");
    const auto line=[&](I target,I amount,I source=17){f.w.message(*f.h,45014,"skill_result",{{1,{source}},{2,{target}},{3,{I(4)}},{4,{amount}},{5,{I(0)}}});};
    const auto normal=[&]{return f.h->tally().normal;};
    // Chờ tới lúc đòn đã chốt với quái còn máu và chưa ra đòn mới, rồi nhịp sau mới đưa về 0; server gửi hai dòng của cùng nhịp.
    const auto casts=f.hits.size();for(int i=0;i<60&&f.hits.size()==casts;++i)(void)f.run(.05);
    (void)f.w.tick(*f.h,50);(void)f.w.tick(*f.h,50);
    f.mobs[1].hp=0;f.w.receiver.world.population.monsters.at(1)->set(9,I(0));line(1,40);line(1,12);   // server để xác lại một lúc, máu 0
    check(normal()==1,"nhịp sau kết liễu: đếm một con, được "+std::to_string(normal()));
    f.put(2,480,345);line(2,40);line(2,40);check(normal()==2,"chiêu lan hạ con bên cạnh: đếm một lần, được "+std::to_string(normal()));
    f.put(3,480,350);line(3,40,99);check(normal()==2,"người khác hạ: không đếm");
    f.mobs[2].hp=f.mobs[3].hp=0;f.put(1,96,340);(void)f.run(10);check(f.mobs[1].hp==0&&normal()==3,"cùng mã đó hồi sinh rồi bị hạ: đếm tiếp, được "+std::to_string(normal()));
}
void enough(){
    Field f;g::HuntGoal x;x.map=38;x.monster=2204;x.kills=2;x.why="254";check(f.h->hunt(x),"mục tiêu hai con");
    f.put(1,4800,340);(void)f.run(2);check(!f.hits.empty(),"đang đánh");
    f.put(2,480,345);f.put(3,480,350);
    for(const I id:{I(2),I(3)})f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{id}},{3,{I(4)}},{4,{I(48)}},{5,{I(0)}}});
    bool done=false;for(int i=0;i<60&&!done;++i)done=f.w.tick(*f.h,50)==c::TickResult::done;
    check(done,"đủ số con nhờ chiêu lan: báo xong");
}
// KiemTheMobile#421, QA 175 30/12/2026: bãi 1 của quái 2133 cách hải tặc 3000 chỉ 440, vòng sáng của nó rút cạn nội lực, bot đứng đánh tới chết.
void pirate_near(){
    {   Field f;check(f.hunt(0,false),"nhận");f.put(1,4800,340);(void)f.run(3);check(!f.hits.empty(),"đang đánh");
        f.mobs[3000]={507800,740,4,3000};f.show();
        check(f.run(5)==c::TickResult::idle&&!f.h->too_strong()&&!f.h->status().busy,"hải tặc vào tầm: thôi bãi này, không phải quái quá sức");
        check(f.h->status().reason.find("quái tự đánh 3000 chiếm bãi 0")!=std::string::npos,"lý do: "+f.h->status().reason);
        check(f.hunt(1,false),"nhận bãi khác");f.mobs.erase(3000);f.put(2,96,1480);(void)f.run(20);check(f.mobs[2].hp==0,"đánh tiếp ở bãi khác");}
    {   Field f;check(f.hunt(0,false),"nhận");f.mobs[3000]={507800,1000,4,3000};f.put(1,480,340);(void)f.run(20);
        check(f.mobs[1].hp==0,"hải tặc ngoài tầm 600: đánh như thường");}
    {   Field f;check(f.hunt(0,false),"nhận");f.d->seeks[3000]=0;f.mobs[3000]={507800,400,4,3000};f.put(1,480,340);(void)f.run(20);
        check(f.mobs[1].hp==0,"tầm 0 thì không tự đánh ai: ở lại");}
    {   Field f(1500);check(f.hunt(0,false),"nhận");f.mobs[3000]={507800,1600,4,3000};f.put(1,96,340);(void)f.run(20);
        check(f.mobs[1].hp==0,"đi ngang qua hải tặc trên đường tới bãi: không tính");}
}
} // namespace
int main(){
    int bad=0;
    for(auto [name,run]:{std::pair{"area",&area},{"lost",&lost},{"elite",&elite},{"held",&held},{"others",&others},{"tally",&tally_mine},{"tail_kills",&tail_kills},{"enough",&enough},{"pirate_near",&pirate_near}})
        try{run();std::cout<<"hunt-area "<<name<<"=PASS\n";}catch(const std::exception& e){++bad;std::cerr<<"hunt-area "<<name<<"=FAIL "<<e.what()<<"\n";}
    std::cout<<"gameplay-hunt-area checks="<<checks<<" failed="<<bad<<"\n";return bad?1:0;
}
