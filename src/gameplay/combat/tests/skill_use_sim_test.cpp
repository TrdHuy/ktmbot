// Dùng hết chiêu đã học (KiemTheMobile#336, AGENTS.md combat): Hunter với server giả. Server giả như GameServer: 45003 không trả lời và
// bị bỏ im lặng trong cổng tốc đánh; buff báo bằng 45015; chiêu bổ trợ được ACK 45009; 45002 không trả lời.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
#define CHECK(ok,why) do{const bool good=(ok);check(good,good?std::string():std::string(why)+"\n"+f.out.str());}while(0)
namespace {
constexpr int quest=2132,map_id=87;
constexpr int aura=61,support=177,strong=24,old_skill=21,basic=1;
c::SkillDef def(int id,int type,int require,bool self,bool ring){
    c::SkillDef k;k.id=id;k.type=type;k.require_level=require;k.max_level=20;k.range=200;k.target_self=self;k.target_enemy=!self;k.damage=!self;k.aura=ring;
    k.physical=true;return k;}
std::shared_ptr<Data> field(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(map_id,50);
    m.width=m.height=10240;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    d->monsters.push_back({map_id,quest,55,"Quái",true,{{{4000,3000},900,10}}});d->attack=c::AttackSkill{basic,140,0};
    for(const auto& k:{def(aura,4,40,true,true),def(support,2,40,true,false),def(strong,1,50,false,false),def(old_skill,1,10,false,false)})d->skill_list[k.id]=k;
    c::FactionRoute route;route.id=1;route.skills={old_skill,aura,support,strong};
    c::FactionDef f;f.id=3;f.routes={route};d->faction_list={f};
    return d;
}
struct Sim {
    MockMover m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;
    struct Shot{int command,skill;I target;std::uint64_t at;std::string body;};
    std::vector<Shot> shots;std::size_t seen=0;
    bool silent=false;                                  // không báo buff nào
    I support_ack=19;
    std::map<int,I> damage{{strong,300},{old_skill,520},{basic,10}};
    std::map<int,int> levels{{aura,13},{support,14},{strong,2},{old_skill,20}};
    I hp=200000,bullet=9000;
    std::uint64_t gate=0;int misses=0,flies=0;          // misses: chiêu này luôn bị né; flies: đạn luôn bay hụt, không có kết quả nào
    bool slow_ack=false,owed=false;                     // ACK và buff của chiêu bổ trợ tới cùng lúc với đòn kế
    explicit Sim(const std::string& config="{}",std::optional<std::string> bar=std::string("-1|-1|-1|-1|-1|-1|-1|-1|-1|-1")){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},{"g2_c_sprite_series_state","int int float int",{}},{"g2_c_sprite_buff","int int int long long int int text",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},{"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        h=g::combat::make_hunter(field(),{m});configure(config);
        w.bind(map_id,4000,3000,{},52,3);table();
        if(bar)role().fields.emplace_back(30,s::Value{*bar});
        check(h->hunt({map_id,quest,40,0,0,"361"}),"nhận mục tiêu săn");
        mob(101);old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    ktmcore::state::Entity& role(){return w.receiver.world.character.role;}
    void configure(const std::string& extra){
        auto text=extra;text.insert(1,std::string("\"build_branch\":1,\"hunt_max_kill_ms\":3600000")+(extra=="{}"?"":","));h->set_behavior_config(fixture::behavior(text));}
    void table(){
        s::List rows;rows.push_back(s::Value{s::Object{{2,{I(basic)}},{3,{I(1)}}}});
        for(const auto& [id,level]:levels)rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(level)}}}});
        std::erase_if(role().fields,[](const auto& f){return f.first==28;});role().fields.emplace_back(28,s::Value{std::move(rows)});
    }
    void mob(I id,I kind=0){
        w.receiver.world.population.monsters.clear();
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{id}},{6,{I(4060)}},{7,{I(3000)}},{9,{hp}},{11,{I(quest)}},{12,{I(2)}},{17,{kind}}});
    }
    void buff(int skill,bool on){
        w.message(*h,45015,"g2_c_sprite_buff",{{1,{I(17)}},{2,{I(skill)}},{3,{I(1)}},{4,{I(w.now)}},{5,{I(180000)}},{6,{I(1)}},{7,{I(on?1:0)}},{8,{std::string{}}}});}
    void bullet_line(I target,I amount,I kind=4){
        auto it=w.receiver.world.population.monsters.find(target);if(it==w.receiver.world.population.monsters.end())return;
        const I left=std::max<I>(0,it->second->number(9)-amount);it->second->set(9,left);
        w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{target}},{3,{kind}},{4,{amount}},{5,{left}}});
    }
    void serve(){
        while(seen<w.frames.size()){
            const auto frame=w.frames[seen++];const std::string body(frame.body.begin(),frame.body.end());
            if(frame.command==45002){shots.push_back({45002,0,0,w.now,body});continue;}
            if(frame.command==45003){
                const int id=std::stoi(body);shots.push_back({45003,id,0,w.now,body});
                if(w.now<gate||silent||role().number(16)<=0)continue;
                gate=w.now+500;w.now+=20;buff(id,true);continue;
            }
            if(frame.command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",frame.body,{1});check(bool(row),"gói đánh");
            I skill=0,target=0;for(auto& [tag,v]:*row){if(tag==1)skill=std::get<I>(v.data);if(tag==3)target=std::get<I>(v.data);}
            shots.push_back({45009,int(skill),target,w.now,{}});
            check(w.now>=gate,"gửi trong cổng tốc đánh\n"+out.str());gate=w.now+500;w.now+=20;
            if(skill==support&&slow_ack){owed=true;continue;}
            if(std::exchange(owed,false)){
                w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}},{2,{I(4000)}},{3,{I(3000)}}});buff(support,true);}
            const I code=skill==support?support_ack:19;
            if(skill==support&&!silent&&code==19)buff(support,true);
            w.message(*h,45009,"g2_c_use_skill_result",{{1,{code}},{2,{I(4000)}},{3,{I(3000)}}});
            if(skill==support)continue;
            if(skill==flies){
                w.message(*h,45012,"g2_c_create_bullet",{{1,{++bullet}},{2,{I(129)}},{3,{I(4000)}},{4,{I(3000)}},{5,{I(4000)}},{6,{I(3100)}},
                    {7,{I(-1)}},{8,{I(650)}},{9,{1.0}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
                continue;
            }
            w.now+=100;
            if(skill==misses)bullet_line(target,0,1);else bullet_line(target,damage[int(skill)]);
        }
    }
    void step(){check(w.tick(*h,50)!=c::TickResult::failed,"không dừng hẳn\n"+out.str());serve();}
    void run(double seconds){for(const auto end=w.now+std::uint64_t(seconds*1000);w.now<end;)step();}
    void attacks(long n,double seconds=60){for(const auto end=w.now+std::uint64_t(seconds*1000);hits()<n&&w.now<end;)step();step();}   // nhịp cuối đóng đòn
    [[nodiscard]] long count(int command,int skill)const{
        return std::count_if(shots.begin(),shots.end(),[&](auto& x){return x.command==command&&x.skill==skill;});}
    [[nodiscard]] long hits()const{return std::count_if(shots.begin(),shots.end(),[](auto& x){return x.command==45009&&x.skill!=support;});}
    [[nodiscard]] std::vector<std::string> bars()const{std::vector<std::string> o;for(auto& x:shots)if(x.command==45002)o.push_back(x.body);return o;}
    [[nodiscard]] long said(const std::string& line)const{
        long n=0;const auto all=out.str();for(std::size_t at=0;(at=all.find(line,at))!=std::string::npos;++at)++n;return n;}
};
std::vector<int> casts(const Sim& f){std::vector<int> o;for(const auto& x:f.shots)if(x.command!=45002)o.push_back(x.skill);return o;}

void turns_on(){
    Sim f;f.attacks(3);const auto all=casts(f);
    CHECK(all.size()==5&&all[0]==aura&&all[1]==support&&all[2]==strong,"vòng sáng, chiêu bổ trợ, rồi mới đánh");
    CHECK(std::any_of(f.shots.begin(),f.shots.end(),[](auto& x){return x.command==45003&&x.body=="61_1";}),"gói 45003");
    CHECK(std::any_of(f.shots.begin(),f.shots.end(),[](auto& x){return x.skill==support&&x.target==-1;}),"chiêu bổ trợ không có mục tiêu");
    CHECK(f.said("main-hunt=BUFF skill=61 level=13 result=on")==1&&f.said("main-hunt=BUFF skill=177 level=14 result=on")==1,"log");
    CHECK(f.said("main-hunt=HIT")==3&&f.said("AMBIGUOUS")==0,"ACK của chiêu bổ trợ không lẫn vào đòn đánh");
}
void silent_server(){
    Sim f;f.silent=true;f.attacks(10);
    std::vector<std::uint64_t> at;for(auto& x:f.shots)if(x.command!=45002)at.push_back(x.at);
    for(std::size_t i=1;i<at.size();++i)CHECK(at[i]-at[i-1]<=1500,"không đứng chờ buff");
    f.run(20);
    CHECK(f.count(45003,aura)==1&&f.count(45009,support)==1&&f.said("skill=61 level=13 result=rejected")==1&&f.said("skill=177 level=14 result=rejected")==1,"mỗi chiêu một lần");
    CHECK(f.hits()>20,"vẫn đánh");
    f.mob(102);f.run(5);CHECK(f.count(45003,aura)==1,"con khác cũng không thử lại");
    f.silent=false;f.levels[old_skill]=19;f.table();f.mob(103);f.run(5);
    CHECK(f.count(45003,aura)==2&&f.said("skill=61 level=13 result=on")==1,"sức mạnh đổi thì thử lại");
}
void refused(){   // Server từ chối: rejected ngay, đánh tiếp, ACK không lẫn.
    Sim f;f.support_ack=12;f.attacks(5);
    CHECK(f.said("skill=177 level=14 result=rejected")==1&&f.count(45009,support)==1&&f.said("main-hunt=HIT")==5,"từ chối thì thôi");
}
void slow_ack(){   // ACK của chiêu bổ trợ tới sau khi đã ra đòn kế: vẫn là của nó, không làm hỏng biên nhận của đòn.
    Sim f;f.slow_ack=true;f.attacks(4);
    CHECK(f.said("AMBIGUOUS")==0&&f.said("main-hunt=HIT")==4&&f.said("skill=177 level=14 result=on")==1&&f.count(45009,support)==1,"ACK muộn");
}
void late_buff(){   // Buff báo muộn hơn cửa sổ của ý định: vẫn ghi on, không gửi lại.
    Sim f;f.silent=true;f.attacks(4);f.buff(aura,true);f.run(1);
    CHECK(f.said("skill=61 level=13 result=on")==1&&f.count(45003,aura)==1,"buff tới muộn");
}
void death(){   // Chết mất buff: sống lại thì bật lại, kể cả chiêu đã bị từ chối.
    Sim f;f.support_ack=12;f.attacks(3);f.role().set(16,I(0));f.buff(aura,false);f.run(3);
    const auto before=f.shots.size();f.run(1);CHECK(f.shots.size()==before,"chết thì không gửi gì");
    f.support_ack=19;f.role().set(16,I(100));
    g::HuntGoal again{map_id,quest,40,0,0,"361"};again.trial=true;check(f.h->hunt(again),"nhận đánh thử");   // chết là thua (#308): chỉ đánh lại khi được giao đánh thử
    f.run(5);
    CHECK(f.count(45003,aura)==2&&f.count(45009,support)==2&&f.said("skill=177 level=14 result=on")==1,"bật lại sau hồi sinh");
}
void expires(){   // Quái thường: hết buff giữa trận thì để tới con sau. Trùm: bật lại ngay.
    Sim f;f.attacks(3);f.buff(support,false);f.attacks(6);CHECK(f.count(45009,support)==1,"đang đánh quái thường");
    f.mob(102);f.attacks(8);CHECK(f.count(45009,support)==2,"giữa hai con thì bật lại");
    Sim b;b.h->stop();check(b.h->hunt({map_id,quest,40,0,0,"361",true}),"trùm");b.attacks(3);b.buff(support,false);b.attacks(5);
    {auto& f=b;CHECK(f.count(45009,support)==2,"đang đánh trùm thì bật lại ngay");}
}
void switched_off(){
    Sim f("{\"hunt_self_buffs\":\"off\"}");f.attacks(4);CHECK(f.count(45003,aura)==0&&f.count(45009,support)==0,"off");
    Sim a("{\"hunt_self_buffs\":\"aura_only\"}");a.attacks(4);{auto& f=a;CHECK(f.count(45003,aura)==1&&f.count(45009,support)==0,"aura_only");}
}
void no_mana(){   // Thiếu nội lực cho chiêu bổ trợ: không gửi, vẫn đánh.
    Sim f;auto d=field();d->skill_list[support].cost.assign(20,500);d->skill_list[support].cost_type=1;
    f.h=g::combat::make_hunter(d,{f.m});f.configure("{}");check(f.h->hunt({map_id,quest,40,0,0,"361"}),"săn");
    f.attacks(4);CHECK(f.count(45009,support)==0&&f.hits()==4,"không đủ nội lực");
}
int first_after(const Sim& f,std::size_t from){for(auto i=from;i<f.shots.size();++i)if(f.shots[i].command==45009&&f.shots[i].skill!=support)return f.shots[i].skill;return 0;}
void measured(){
    Sim f;f.attacks(10);CHECK(f.count(45009,strong)==10,"đo chiêu cấp 50 trước");
    f.mob(102);f.attacks(20);CHECK(f.count(45009,old_skill)==10&&f.said("ORDER skills=21:-,24:300")==1,"rồi đo chiêu kia, số đo giữ qua con khác");
    f.attacks(30);CHECK(f.count(45009,old_skill)==20&&f.said("ORDER")==1,"chiêu đau hơn đứng trước, thứ tự không đổi thì không log");
    const auto at=f.shots.size();f.levels[strong]=3;f.table();f.attacks(33);
    CHECK(first_after(f,at)==strong&&f.said("ORDER skills=24:-,21:520")==1,"đổi cấp chiêu thì đo lại chiêu đó");
    Sim plain("{\"hunt_skill_order\":\"strongest\"}");plain.attacks(25);
    {auto& f=plain;CHECK(f.count(45009,strong)==25&&f.said("ORDER")==0,"strongest: không đo");}
}
void gear(){   // Đổi vũ khí: đo lại hết.
    Sim f;f.attacks(25);const auto at=f.shots.size();
    check(f.w.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3727)}},{3,{I(5)}},{4,{I(0)}},{7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"mặc đồ");
    f.attacks(30);CHECK(first_after(f,at)==strong,"đo lại từ đầu");
}
void counts_miss(){   // Chiêu cấp 50 đau hơn nhưng luôn hụt.
    Sim f;f.damage[strong]=5000;f.misses=strong;f.attacks(25,90);
    CHECK(f.said("24:0")==1&&f.count(45009,old_skill)>=10,"hụt tính 0");
    Sim g;g.flies=strong;g.attacks(25,120);{auto& f=g;CHECK(f.said("NO-EFFECT skill=24")==10&&f.said("24:0")==1,"đạn bay hụt cũng tính 0");}
}
void late_damage(){   // Sát thương tới sau khi đòn đã đóng (bẫy, độc, đạn sau) tính cho chiêu gây ra nó.
    Sim f;std::size_t done=0;
    for(const auto end=f.w.now+60000;f.hits()<22&&f.w.now<end;){
        f.step();
        if(f.shots.size()>done){done=f.shots.size();if(f.shots.back().skill==strong){f.w.now+=50;(void)f.w.tick(*f.h,0);f.bullet_line(101,400);}}
    }
    CHECK(f.said("ORDER skills=21:-,24:700")==1&&f.said("ORDER skills=24:700,21:520")==1,"300 của đòn và 400 tới sau");
}
void poison(){   // Độc của chiêu này tích trong lúc đánh chiêu khác: tính cho chiêu gây độc.
    Sim f;f.damage[old_skill]=250;std::size_t done=0;bool on=false;
    for(const auto end=f.w.now+60000;f.hits()<22&&f.w.now<end;){
        f.step();
        if(f.shots.size()==done)continue;
        done=f.shots.size();const int skill=f.shots.back().skill;
        if(skill!=strong&&skill!=old_skill)continue;
        f.w.now+=50;(void)f.w.tick(*f.h,0);
        if(!std::exchange(on,true))f.w.message(*f.h,45021,"g2_c_sprite_series_state",{{1,{I(101)}},{2,{I(21)}},{3,{3.0}},{4,{I(1)}}});
        if(skill==old_skill)f.bullet_line(101,100);
    }
    CHECK(f.said("ORDER skills=24:390,21:250")+f.said("ORDER skills=24:400,21:250")==1,"độc cộng cho chiêu gây độc, không cho chiêu đang đánh");
}
void skill_bar(){
    Sim f;f.attacks(25);CHECK((f.bars()==std::vector<std::string>{"24|21|177|-1|-1|-1|-1|-1|-1|-1"}),"xếp một lần, không có vòng sáng");
    Sim kept("{}","-1|21|6|-1|-1|-1|-1|-1|-1|-1");kept.attacks(3);
    {auto& f=kept;CHECK((f.bars()==std::vector<std::string>{"24|21|6|177|-1|-1|-1|-1|-1|-1"}),"không đè ô đã có");}
    Sim full("{}","1|2|3|4|5|6|7|8|9|10");full.attacks(3);{auto& f=full;CHECK(f.bars().empty(),"thanh đầy");}
    Sim odd("{}","1|x|3");odd.attacks(3);{auto& f=odd;CHECK(f.bars().empty(),"thanh lạ thì không động vào");}
    Sim none("{}",std::string{});none.attacks(3);{auto& f=none;CHECK(f.bars().size()==1,"server chưa có thanh");}
    Sim off("{\"skill_bar_auto\":false}");off.attacks(3);{auto& f=off;CHECK(f.bars().empty(),"tắt");}
}
}
int main(){try{
    turns_on();silent_server();refused();slow_ack();late_buff();death();expires();switched_off();no_mana();measured();gear();counts_miss();late_damage();poison();skill_bar();
    std::cout<<"skill-use-sim=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"skill-use-sim=FAIL "<<e.what()<<"\n";return 1;}}
