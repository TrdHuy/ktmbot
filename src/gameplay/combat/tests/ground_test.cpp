// KiemTheMobile#387: đánh ở chỗ do người gọi đưa (HuntGoal::areas) và sức đánh trùm (Hunter::boss_rate). AGENTS.md mục "Đánh trong phụ bản".
// Map 50 là map ải: không có quái nào trong GameData::spawns. Quái 9001 cũng có bãi ở map 38, để thấy bot có tự đi sang đó không.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
using namespace t;
namespace g=ktmbot::gameplay;
using Areas=std::vector<c::SpawnArea>;
namespace {
constexpr int stage=50,town=38,foe=9001,pirate=2204,nobody=9002;
std::shared_ptr<Data> world(){
    auto d=std::make_shared<Data>();d->add_map(town,10);d->add_map(stage,10);d->add_map(51,10);
    d->monsters.push_back({town,foe,12,"Quái ngoài thành",true,{{{300,300},100,5}}});
    d->monsters.push_back({town,pirate,12,"Hải tặc",false,{{{300,300},100,1}}});
    c::SkillDef k;k.id=1;k.type=1;k.damage=true;k.target_enemy=true;k.weapon_limit=11;k.range=140;k.max_level=20;
    d->attack=c::AttackSkill{1,140,0};d->skill_list={{1,k}};
    return d;
}
struct Fight {
    MockMover m;World w;std::unique_ptr<g::Hunter> h;
    explicit Fight(int map=stage,int x=300,int y=300){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
                                     {"skill_result","int int int int int",{}},{"g2_c_use_skill","int int int int int bool",{}},
                                     {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
                                     {"g2_c_bullet_explode","int int int int float int",{}},
                                     {"g2_c_sprite_series_state","int int float int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;ktmcore::session::install_world_layouts(w.schema);
        h=g::combat::make_hunter(world(),{m});
        h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"hunt_probe_ms":10000})"));
        w.bind(map,x,y,{},50);w.tick(*h,1);
    }
    void mob(I id,int code,int kind,int x=360,int y=300){
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{id}},{6,{I(x)}},{7,{I(y)}},{9,{I(100000)}},{11,{I(code)}},{12,{I(50)}},{17,{I(kind)}}});
    }
    void move(int map){auto& r=w.receiver.world.character.role;r.set(12,I(map));w.receiver.world.population.monsters.clear();}
    int casts()const{return int(std::count(w.sent.begin(),w.sent.end(),45009));}
    bool strikes(int ticks=12){const int n=casts();for(int i=0;i<ticks&&casts()==n;++i)w.tick(*h);return casts()>n;}
    void hit(I target,I amount,I source=17){
        w.message(*h,45014,"skill_result",{{1,{source}},{2,{target}},{3,{I(4)}},{4,{amount}},{5,{I(90000)}}});}
    // Cứ step ms một dòng, tổng cộng ms.
    void beat(I target,I amount,std::uint64_t ms,std::uint64_t step=1000){
        for(std::uint64_t at=0;at<=ms;at+=step){hit(target,amount);w.now+=step;}
        w.now-=step;
    }
    [[nodiscard]] bool elsewhere(int map)const{return std::any_of(m.goals.begin(),m.goals.end(),[&](const auto& x){return x.map!=map;});}
};
g::HuntGoal goal(int monster,Areas areas,int map=stage){
    g::HuntGoal out{map,monster,0,0,0,"xoyo",true};out.areas=std::move(areas);return out;
}
const Areas here{{{300,300},100,5}},corner{{{560,560},60,5}},left{{{60,560},60,5}};
bool near(double a,double b){return std::abs(a-b)<=b*0.01;}

void grounds(){
    {   Fight f;f.mob(101,nobody,0);
        check(!f.h->hunt(goal(nobody,{})),"không areas: quái không có trong dữ liệu thì từ chối như cũ");
        check(f.h->hunt(goal(nobody,here)),"có areas: nhận quái không có trong dữ liệu");
        check(f.strikes()&&!f.elsewhere(stage),"có areas: đánh ngay ở map đang đứng");
    }
    {   Fight f;f.mob(101,foe,3);
        check(f.h->hunt(goal(foe,here))&&f.strikes(),"trùm phụ bản (loại 3) cũng đánh");
    }
    for(const int kind:{5,6,8}){   // quái thường của phụ bản (Quân doanh, KiemTheMobile#396): không special vẫn đánh, con cùng loại đứng quanh không làm bot bỏ chỗ
        Fight f;f.mob(101,foe,kind);f.mob(102,nobody,kind,420,360);
        auto plain=goal(foe,here);plain.special=false;
        check(f.h->hunt(plain)&&f.strikes(),"có areas: đánh quái loại "+std::to_string(kind));
        Fight field(town);field.mob(101,foe,kind);
        auto open=goal(foe,{},town);open.special=false;
        check(field.h->hunt(open)&&!field.strikes(),"ngoài phụ bản: vẫn không nhắm loại "+std::to_string(kind));
    }
    {   Fight f;f.mob(101,foe,5);f.m.walk=true;   // người gọi vừa cho đi, Mover còn chờ server (KiemTheMobile#396)
        check(f.h->hunt(goal(foe,here)),"nhận khi Mover còn bận");
        check(!f.strikes()&&f.m.cancels>0&&f.m.ticks>0,"Mover còn bận: dừng nó và chờ, chưa ra đòn");
        f.m.walk=false;check(f.strikes(),"Mover xong: đánh");
    }
    {   Fight f(stage,60,60);   // chưa thấy quái: đi tới chỗ được đưa, không sang bãi của quái ở map 38
        check(f.h->hunt(goal(foe,corner)),"nhận");
        for(int i=0;i<12;++i)f.w.tick(*f.h);
        check(!f.m.goals.empty()&&!f.elsewhere(stage),"chưa thấy quái: chỉ đi trong map đang đứng");
        check(f.m.goals.front().at.x==560&&f.m.goals.front().at.y==560,"đi tới đúng chỗ người gọi đưa");
        f.m.goals.clear();
        check(f.h->hunt(goal(foe,left)),"đổi chỗ: vẫn nhận");
        for(int i=0;i<12;++i)f.w.tick(*f.h);
        check(!f.m.goals.empty()&&f.m.goals.front().at.x==60&&f.m.goals.front().at.y==560,"đổi chỗ thì tới chỗ mới, không dùng chỗ đã nhớ");
    }
    {   Fight f;f.mob(101,foe,0);   // mục tiêu của map khác: đứng yên, không đi
        const bool taken=f.h->hunt(goal(foe,here,town));
        for(int i=0;i<40;++i)f.w.tick(*f.h);
        check(!taken&&f.m.goals.empty()&&!f.casts(),"areas cho map khác: không nhận, không đi");
        check(f.h->hunt(goal(foe,here,0))&&f.strikes(),"map = 0: đánh ở map đang đứng");
    }
    {   Fight f;f.mob(101,foe,0);   // nhận rồi mới bị đưa đi
        check(f.h->hunt(goal(foe,here)),"nhận");f.move(town);f.mob(201,foe,0);
        for(int i=0;i<40;++i)check(f.w.tick(*f.h)!=c::TickResult::failed,"bị đưa đi: Hunter không hỏng");
        check(f.m.goals.empty()&&!f.casts(),"bị đưa sang map khác: đứng yên, không quay lại, không đánh");
        check(f.h->status().reason.find("không có chỗ đánh được")!=std::string::npos,"nói lý do ("+f.h->status().reason+")");
        check(f.h->hunt(goal(foe,here,town))&&f.strikes(),"đổi mục tiêu thì đánh tiếp");
    }
    {   Fight f;f.mob(101,foe,0);   // không areas: đi sang map có quái như trước
        auto plain=goal(foe,{},0);plain.special=false;
        check(f.h->hunt(plain),"không areas: nhận");
        for(int i=0;i<4;++i)f.w.tick(*f.h);
        check(!f.casts()&&!f.m.goals.empty()&&f.m.goals.front().map==town,"không areas: vẫn tự đi tới map 38 như cũ");
    }
}
void moved(){
    Fight f;f.mob(101,foe,0);
    check(f.h->hunt(goal(foe,here))&&f.strikes(),"đòn đang chờ server");
    f.move(51);f.mob(301,foe,0);
    for(int round=0;round<30;++round){   // nhiều hơn hunt_reject_limit: bị đưa đi không phải lỗi
        f.w.finished.clear();
        check(f.w.tick(*f.h,50)!=c::TickResult::failed,"đổi map giữa đòn: Hunter không hỏng");
        check(f.w.finished==std::vector{c::RequestPhase::indeterminate,c::RequestPhase::rejected},"đổi map giữa đòn: ý định được đóng");
        check(!f.h->status().busy,"không còn gì chờ server");
        const int map=round%2?51:stage;
        f.h->stop();check(f.h->hunt(goal(foe,here,map==stage?51:stage)),"nhận mục tiêu ở map mới");
        check(f.strikes(),"đánh tiếp ở map mới");
        f.move(map);f.mob(301,foe,0);
    }
}
void rate(){
    {   Fight f;f.mob(101,foe,0);f.mob(102,foe,3);
        check(f.h->hunt(goal(foe,here)),"nhận");
        check(f.h->boss_rate()==0,"chưa đánh trùm nào");
        f.beat(101,900,30000);check(f.h->boss_rate()==0,"quái ải thường không tính");
        f.beat(102,500,9000);check(f.h->boss_rate()==0,"chưa đủ hunt_probe_ms: chưa có số");
        f.w.now+=1000;f.beat(102,500,5000);check(near(f.h->boss_rate(),500),"500 máu mỗi giây ("+std::to_string(f.h->boss_rate())+")");
        f.beat(101,9000,30000);check(near(f.h->boss_rate(),500),"đánh quái thường sau đó: số không đổi");
        // Chết: độc còn trừ máu trùm. Sống lại, đánh tiếp sau 20 giây: đo đoạn mới, không chia cho lúc nghỉ.
        f.w.receiver.world.character.role.set(16,I(0));f.beat(102,1,30000);
        check(near(f.h->boss_rate(),500),"độc trừ máu trùm lúc bot đã chết: không tính");
        f.w.receiver.world.character.role.set(16,I(100));f.w.now+=20000;
        f.beat(102,800,12000);check(near(f.h->boss_rate(),800),"đánh lại: số của đoạn mới ("+std::to_string(f.h->boss_rate())+")");
        for(int i=0;i<12;++i){f.hit(102,5000,99);f.w.now+=1000;}
        check(near(f.h->boss_rate(),800),"đòn của đồng đội không tính");
        f.w.id.connection_generation=4;f.w.tick(*f.h);
        check(near(f.h->boss_rate(),800),"phiên mới: vẫn nhớ số gần nhất");
    }
    {   Fight f;f.mob(101,foe,5);   // Tần Lăng (#397): quái loại 5 của mục tiêu có areas, chỉ con đang nhắm
        check(f.h->hunt(goal(foe,here))&&f.strikes(),"đánh quái loại 5");
        f.mob(102,foe,5);
        for(int i=0;i<=12;++i){f.hit(101,600);f.hit(102,50);f.w.now+=1000;}
        check(near(f.h->boss_rate(),600),"chiêu lan trúng con bên cạnh không làm đo lại ("+std::to_string(f.h->boss_rate())+")");
    }
    {   Fight f(town);f.mob(101,pirate,4);f.mob(102,foe,1);   // ngoài phụ bản: hải tặc tính, Tinh Anh của quái thường không
        f.beat(102,700,12000);check(f.h->boss_rate()==0,"Tinh Anh của quái thường không tính");
        f.beat(101,300,12000);check(near(f.h->boss_rate(),300),"hải tặc: tính, cả khi mục tiêu không phải do hoạt động này giao");
        f.mob(103,pirate,4);f.beat(103,600,5000);
        check(near(f.h->boss_rate(),300),"trận sau quá ngắn: giữ số cũ");
    }
    {   Fight f(town);f.mob(101,pirate,4);f.mob(103,pirate,4);   // hạ trùm trước hunt_probe_ms
        f.beat(101,4000,3000);check(f.h->boss_rate()==0,"trùm còn sống, chưa đủ hunt_probe_ms: chưa có số");
        f.w.receiver.world.population.monsters.erase(101);f.hit(103,0);
        check(near(f.h->boss_rate(),4000),"trùm biến mất sớm: lấy trận đó ("+std::to_string(f.h->boss_rate())+")");
        f.w.now+=20000;f.beat(103,90000,1000);f.w.receiver.world.population.monsters.erase(103);f.hit(101,0);
        check(near(f.h->boss_rate(),4000),"đã có số thì trận ngắn không đổi nó");
    }
    {   Fight f(town);f.mob(102,foe,3);   // trùm đời thường của map thường mà không có areas: dữ liệu nói là quái thường
        f.beat(102,700,12000);check(f.h->boss_rate()==0,"không areas thì theo MonsterSpawn::ordinary");
    }
}
} // namespace
int main(){try{
    grounds();moved();rate();
    std::cout<<"combat-ground=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-ground=FAIL "<<e.what()<<"\n";return 1;}}
