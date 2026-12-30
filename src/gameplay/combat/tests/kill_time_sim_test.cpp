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
// #421: thêm chiêu phái 162 tốn 81 nội lực; đòn tay không vẫn là chiêu 1.
constexpr int spell=162;
std::shared_ptr<Data> with_spell(std::shared_ptr<Data> d){
    c::SkillDef k;k.id=spell;k.type=5;k.require_level=1;k.max_level=20;k.range=140;k.target_enemy=k.damage=true;k.cost_type=1;k.cost.assign(20,81);d->skill_list[spell]=k;
    c::FactionRoute route;route.id=1;route.skills={spell};c::FactionDef f;f.id=9;f.routes={route};d->faction_list={f};return d;
}
struct Mob{Spot at;double hp=0,full=0,heal=0;bool dead=false;};   // heal: máu hồi mỗi 5 giây
struct Sim {
    Walker m;World w;std::unique_ptr<g::Hunter> h;std::ostringstream out;std::streambuf* old;std::mt19937 dice{298};
    std::map<I,Mob> mobs;std::map<I,std::vector<std::uint64_t>> casts;   // con nào bị đánh, lúc nào
    std::size_t served=0;std::uint64_t start=0,healed=0,moved=0,still=0,asked=0;
    std::map<I,std::vector<double>> script;   // sát thương từng đòn đầu vào một con; hết thì theo power
    unsigned refused=0;std::string refusal;bool failed=false,wild=false,special=false,corpses=false;double power=150;
    // Chỉ dùng khi có chiêu phái: nội lực hiện có, tối đa, cộng mỗi nửa giây (món ăn cấp 50: 45; đứng trong vòng sáng hải tặc: 45-65); sát thương đòn thường.
    I mana=0,mana_max=0,regen=45;std::uint64_t fed=0;double plain=0;
    explicit Sim(const std::string& extra="{}",I config_hp=0,bool mage=false){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;m.w=&w;
        h=g::combat::make_hunter(mage?with_spell(cave(config_hp)):cave(config_hp),{m});h->set_behavior_config(fixture::behavior(extra));
        w.bind(59,1000,1000,{},39,mage?9:0);if(mage)learn_spell();start=moved=healed=w.now;
        old=std::cout.rdbuf(out.rdbuf());
    }
    void learn_spell(){
        auto& fields=w.receiver.world.character.role.fields;std::erase_if(fields,[](const auto& x){return x.first==28;});
        fields.emplace_back(28,s::Value{s::List{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}},s::Value{s::Object{{2,{I(spell)}},{3,{I(7)}}}}}});}
    double spent(I id)const{const auto& c=casts.at(id);return double(c.back()-c.front())/1000;}
    ~Sim(){std::cout.rdbuf(old);}
    void mob(I id,Spot at,double hp,double heal){mobs[id]={at,hp,hp,heal};}
    bool ask(){return h->hunt({59,418,0,0,0,"254",special});}
    void world(){   // hồi máu và tầm nhìn: chạy cả khi bot bận việc khác
        for(;w.now-healed>=5000;healed+=5000)for(auto& [id,x]:mobs)if(!x.dead)x.hp=std::min(x.full,x.hp+x.heal);
        auto& seen=w.receiver.world.population.monsters;const Spot me=m.at();
        const bool here=w.receiver.world.character.role.number(12)==59;
        for(auto& [id,x]:mobs){
            if((x.dead&&!corpses)||!here||std::abs(me.x-x.at.x)>780||std::abs(me.y-x.at.y)>780){seen.erase(id);continue;}
            if(!seen.contains(id))seen[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(x.at.x)}},{7,{I(x.at.y)}},
                {9,{I(x.hp)}},{11,{I(418)}},{12,{I(2)}}});
            seen[id]->set(9,I(x.hp));
        }
    }
    void step(){   // một nhịp như chính tuyến: hỏi lại hunt() mỗi decision_ms khi Hunter không bận
        world();if(!fed)fed=w.now;
        for(;w.now-fed>=500;fed+=500)mana=std::clamp<I>(mana+regen,0,mana_max);
        if(mana_max)w.receiver.world.character.role.set(18,mana);
        if(!h->status().busy&&w.now>=asked){asked=w.now+750;if(!ask()){++refused;refusal=h->status().reason;}}
        const Spot was=m.at();
        if(w.tick(*h,50)==c::TickResult::failed)failed=true;
        if(gap(was,m.at())>0)moved=w.now;
        for(;served<w.frames.size();++served){
            if(w.frames[served].command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",w.frames[served].body,{1});check(bool(row),"gói đánh");
            I target=0,skill=0;for(auto& [tag,v]:*row){if(tag==3)target=std::get<I>(v.data);if(tag==1)skill=std::get<I>(v.data);}
            auto& x=mobs.at(target);casts[target].push_back(w.now);moved=w.now;
            double hurt=power;if(mana_max){if(skill==spell)mana-=81;else hurt=plain;}
            if(wild)hurt*=std::uniform_real_distribution<>(0,2)(dice);
            if(const auto n=casts[target].size();n<=script[target].size())hurt=script[target][n-1];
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
    // Danh sách chiêu như server gửi: bonus là một số chung cho mọi chiêu, gộp cả đồ, ngựa và buff.
    void skills(I level,I bonus){
        auto& fields=w.receiver.world.character.role.fields;std::erase_if(fields,[](const auto& x){return x.first==28;});
        fields.emplace_back(28,s::Value{s::List{s::Value{s::Object{{2,{I(1)}},{3,{level}},{6,{bonus}}}}}});}
    void wear(I row,I item,I forge=0){
        check(w.receiver.world.goods.storage.replace(0,{{{1,{row}},{2,{item}},{3,{I(3)}},{4,{forge}},{7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"mặc đồ thử");}
    g::PowerMark mark(){return w.with([&](c::GameIo& io){return h->power_mark(io);});}
    std::size_t count(const std::string& text)const{
        const auto log=out.str();std::size_t n=0;for(auto at=log.find(text);at!=std::string::npos;at=log.find(text,at+1))++n;return n;}
    std::string state()const{
        std::ostringstream o;o<<"lúc "<<double(w.now-start)/1000<<" s, lý do: "<<h->status().reason<<", bị từ chối "<<refused<<", đứng im lâu nhất "<<still<<" ms";
        for(const auto& [id,x]:mobs)o<<"\n  quái "<<id<<": máu "<<x.hp<<"/"<<x.full<<", "<<(casts.contains(id)?casts.at(id).size():0)<<" đòn";
        std::istringstream log(out.str());for(std::string line;std::getline(log,line);)
            if(line.find("main-power=")!=std::string::npos||(line.find("BLOCKED")!=std::string::npos&&line.find("cooldown")==std::string::npos))o<<"\n  "<<line;
        return o.str();}
};
void corpse(){   // Server để xác quái nằm lại với máu 0 (QA 175, 27/12/2026): 29 con hạ xong mà bot vẫn chưa biết sức mình.
    Sim f;f.corpses=true;for(I i=1;i<=3;++i)f.mob(i,{fields[0].x+60,fields[0].y+double(i)*20},3000,0);
    f.until([&]{return f.mobs[1].dead&&f.mobs[2].dead&&f.mobs[3].dead&&!f.h->status().busy;},200);
    f.until([]{return false;},3);
    CHECK(f.mobs[1].dead&&f.mobs[2].dead&&f.mobs[3].dead,"hạ đủ ba con");
    const double real=9000/(f.spent(1)+f.spent(2)+f.spent(3));
    CHECK(f.h->usual_rate()>real*0.7&&f.h->usual_rate()<real*1.3,"ba con là có số đo: "+std::to_string(f.h->usual_rate())+", thật khoảng "+std::to_string(real));
}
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
// ----- QA 175, 27/12/2026, bản e7e904c -----
constexpr double boss_hp=142684,mob_hp=5770,mob_heal=226;   // trùm 524; Bang Chúng Tào Bang 2129
void mounted(){   // ktt6216719: lên ngựa thì mọi chiêu +1 cấp, bot tưởng mạnh lên, đánh lại trùm 524 mỗi 38 giây, 119 lần.
    Sim f;f.power=190;f.skills(20,1);f.wear(700,3154);f.mob(1,{1060,1000},boss_hp,mob_heal);
    f.until([&]{return f.refused>0;},120);
    CHECK(f.refused&&f.spent(1)<=32,"trùm quá sức bị từ chối ngay lần đầu");
    const auto hits=f.casts[1].size();const auto before=f.mark();
    for(int i=0;i<10;++i){f.skills(20,i%2?1:2);CHECK(f.mark()==before,"lên xuống ngựa không đổi sức mạnh");f.until([]{return false;},38);}
    CHECK(f.casts[1].size()==hits&&f.count("main-power=REFUSE")==1,"lên xuống ngựa: không đánh lại");
    const auto retry=[&](const std::string& what){
        CHECK(!(f.mark()==before),what+": sức mạnh đã đổi");const auto had=f.casts[1].size(),refusals=f.count("main-power=REFUSE");
        f.until([&]{return f.count("main-power=REFUSE")>refusals;},90);CHECK(f.casts[1].size()>had,what+": đánh lại");};
    f.skills(21,1);retry("học thêm một cấp chiêu");
    f.wear(700,3154,2);retry("cường hóa");
    f.wear(701,3155,2);f.skills(21,3);retry("đổi sang món có cộng cấp chiêu");
    f.w.receiver.world.character.role.set(5,40);retry("lên cấp");
}
void mounted_clock(){   // Lên xuống ngựa giữa các lần đánh: không xóa số đo, không làm mới 2 phút của con đang đánh.
    Sim f;f.power=155;f.skills(20,1);
    for(I id=1;id<=3;++id){f.mob(id,{1060,1000},mob_hp,mob_heal);f.until([&]{return f.mobs[id].dead;},120);}
    f.until([]{return false;},2);const auto rate=f.h->usual_rate();CHECK(rate>0,"đủ mẫu thì có tốc độ chung");
    f.skills(20,2);f.step();CHECK(f.h->usual_rate()==rate,"lên ngựa: số đo vẫn còn");
    Sim x;x.skills(20,1);x.mob(1,{1060,1000},100000,3000);double fought=0;
    while(!x.refused&&fought<600){x.until([&]{return x.refused>0;},12);fought+=12;if(!x.refused){x.skills(20,2);x.step();x.away(40);x.skills(20,1);x.step();}}
    check(x.refused&&fought<=150,"vẫn cộng dồn các lần đánh cùng một con, đã đánh "+std::to_string(fought)+"\n"+x.state());
}
// Sát thương từng đòn của ktt3132d03 vào con thứ 38, 15:22:07 tới 15:22:27; đòn bị con khác chắn ghi là 0.
const std::vector<double> unlucky_hits{0,0,0,155,0,155,0,0,155,155,0,0,0,0,0,155,155,0,155,0,0};
void warm_up(Sim& f,int kills){
    for(I id=1;id<=kills;++id){f.mob(id,{1060,1000},mob_hp,mob_heal);f.until([&]{return f.mobs[id].dead;},120);CHECK(f.mobs[id].dead,"hạ con thứ "+std::to_string(id));}
}
void unlucky(){   // ktt3132d03: hạ 37 con, con thứ 38 né liên tiếp, bot bỏ cả loại rồi đứng trong thành.
    Sim f;f.power=155;warm_up(f,37);
    f.mob(38,{1060,1000},mob_hp,mob_heal);f.script[38]=unlucky_hits;
    f.until([&]{return f.mobs[38].dead||f.refused;},140);
    CHECK(f.mobs[38].dead&&f.count("main-power=")==0,"con xui vẫn trong 2 phút thì đánh cho xong");
}
void one_bad_mob(){   // Loại đã hạ được mà một con đánh mãi không xuống: bỏ riêng nó ở mốc 2 phút, đánh con khác, lát sau mới thử lại nó.
    Sim f;f.power=155;warm_up(f,1);
    f.mob(38,{1060,1000},mob_hp,mob_heal);f.script[38]=std::vector<double>(200,0);
    f.until([&]{return f.count("main-power=")>0;},200);
    CHECK(f.count("main-power=SKIP task=254 actor=38 ")==1&&!f.refused&&f.spent(38)>=100&&f.spent(38)<=133,"bỏ riêng con đó, không quá 2 phút 12 giây");
    const auto hits=f.casts[38].size();f.mob(39,{1000,1060},mob_hp,mob_heal);
    f.until([&]{return f.mobs[39].dead;},100);CHECK(f.mobs[39].dead&&f.casts[38].size()==hits,"đánh con khác");
    f.script.clear();f.until([&]{return f.mobs[38].dead;},240);
    CHECK(f.mobs[38].dead&&f.count("main-power=REFUSE")==0,"bãi chỉ còn con đó: hết hạn thì thử lại, không đứng mãi");
}
// KiemTheMobile#421, ktt6216719, 30/12/2026 13:33: hạ một con 2133, hết nội lực, đánh thường 82 đòn vào con kế trong 2 phút, máu nó vẫn đầy.
void out_of_mana(){
    Sim f("{}",0,true);f.power=270;f.plain=8;f.mana=f.mana_max=1370;
    for(I id=1;id<=2;++id){f.mob(id,{1060,1000},mob_hp,mob_heal);f.until([&]{return f.mobs[id].dead;},120);CHECK(f.mobs[id].dead,"đủ nội lực thì hạ được");}
    f.mana=0;f.regen=45-65;f.mob(3,{1060,1000},mob_hp,mob_heal);f.mob(4,{1060,3000},mob_hp,mob_heal);
    f.until([&]{return f.count("main-hunt=SPENT")>0;},120);
    CHECK(f.count("main-hunt=SPENT monster=418")==1&&f.spent(3)<=32,"hết nội lực, máu quái không giảm: rời chỗ trong khoảng 20 giây");
    CHECK(f.count("main-power=")==0&&!f.h->too_strong(),"không kết luận quái quá sức");
    const auto hits=f.casts[3].size();f.regen=45;f.until([&]{return f.mobs[4].dead;},90);
    CHECK(f.mobs[4].dead&&f.casts[3].size()==hits,"sang bãi khác, nội lực hồi thì đánh bằng chiêu phái");
    f.until([&]{return f.mobs[3].dead;},300);CHECK(f.mobs[3].dead,"hết hạn thì quay lại hạ con cũ");
}
void low_but_winning(){   // Hết nội lực mà đòn thường vẫn hạ được quái: đánh cho xong, không bỏ.
    Sim f("{}",0,true);f.power=270;f.plain=120;f.mana=f.mana_max=1370;f.mob(1,{1060,1000},mob_hp,mob_heal);f.until([&]{return f.mobs[1].dead;},120);
    f.mana=f.regen=0;f.mob(2,{1060,1000},mob_hp,mob_heal);f.until([&]{return f.mobs[2].dead;},130);
    CHECK(f.mobs[2].dead&&f.count("main-hunt=SPENT")==0,"đánh thường vẫn hạ được");
}
void bad_in_a_row(){   // Ba con liền không hạ được: bằng chứng lặp lại, từ chối cả loại, và lần đánh thử sau đó dừng sớm như loại chưa hạ được.
    Sim f;f.power=155;warm_up(f,3);f.power=0;
    for(I id=40;id<43;++id){
        CHECK(!f.refused,"chưa đủ ba con thì chưa từ chối");f.mob(id,{1060,1000},mob_hp,mob_heal);
        f.until([&]{return f.count("main-power=")>=std::size_t(id-39);},200);CHECK(f.spent(id)<=133,"không con nào quá 2 phút 12 giây");
        f.mobs[id].at={3900,3900};
    }
    f.until([&]{return f.refused>0;},10);
    CHECK(f.count("main-power=SKIP")==2&&f.count("main-power=REFUSE")==1&&f.refused,"con thứ ba thì từ chối cả loại");
    f.mob(50,{1060,1000},mob_hp,mob_heal);CHECK(f.h->hunt({59,418,0,0,0,"254",false,true}),"đánh thử");
    f.until([&]{return f.count("main-power=REFUSE")>1;},60);CHECK(f.count("main-power=REFUSE")==2&&f.spent(50)<=32,"đánh thử: dừng sớm");
}
void leftover(){   // Hạ nốt trùm chỉ còn ít máu không phải là bằng chứng hạ được cả con.
    Sim f;f.power=190;f.mob(1,{1060,1000},3000,0);f.until([&]{return f.mobs[1].dead;},60);
    f.mob(2,{1060,1000},boss_hp,mob_heal);f.until([&]{return f.refused>0;},120);
    CHECK(f.refused&&f.spent(2)<=32&&f.count("main-power=SKIP")==0,"trùm đầy máu vẫn bị từ chối sớm");
}
void pirate(){   // HuntGoal::special: người gọi tự giới hạn bằng thời gian, Hunter không bỏ.
    Sim f;f.special=true;f.mob(1,{1060,1000},507800,900);
    f.until([]{return false;},600);
    CHECK(f.count("main-power=")==0&&f.refused==0&&f.casts[1].size()>500,"hải tặc: đánh tiếp");
}
void other_map(){   // KiemTheMobile#298: trần 1024 đòn cũ làm bot đứng im cả sau khi đổi bản đồ. Đánh quá số đó, sang map 6 rồi về: đánh tiếp ngay.
    const auto trip=[](Sim& f,double seconds){
        auto& role=f.w.receiver.world.character.role;role.set(12,6);f.away(seconds);role.set(12,59);f.m.put({1000,1000});f.world();};
    Sim f;f.special=true;f.mob(1,{1060,1000},5000000,900);
    f.until([&]{return f.casts[1].size()>=1100;},3000);
    CHECK(f.casts[1].size()>=1100&&!f.refused,"đánh quá 1024 đòn vẫn đánh");
    for(int i=0;i<3;++i){
        trip(f,60);const auto had=f.casts[1].size();f.until([&]{return f.casts[1].size()>=had+20;},60);
        CHECK(f.casts[1].size()>=had+20&&!f.refused&&!f.failed,"về lại bãi thì đánh tiếp trong 1 phút, chuyến "+std::to_string(i+1));
    }
    // Con quá sức đã để lại: đi map khác rồi về cũng không đứng ở bãi, Hunter trả quyền ngay để làm việc khác. Loại khác thì đánh được.
    Sim x;x.mob(1,{1060,1000},111150,900);x.until([&]{return x.refused>0;},120);
    trip(x,60);check(!x.ask()&&!x.h->status().busy,"về lại bãi vẫn trả quyền, không giữ bot đứng chờ\n"+x.state());
    x.w.receiver.world.character.role.set(5,40);x.power=4000;x.until([&]{return x.mobs[1].dead;},120);
    check(x.mobs[1].dead,"mạnh lên thì hạ được, không còn trần nào giữ lại\n"+x.state());
}
} // namespace
int main(){
    std::ostringstream bad;
    for(const auto& [name,run]:std::initializer_list<std::pair<const char*,void(*)()>>{{"corpse",corpse},{"outhealed",outhealed},{"slow",slow},{"breaks",breaks},
        {"elites",elites},{"stronger",stronger},{"mounted",mounted},{"mounted_clock",mounted_clock},
        {"unlucky",unlucky},{"one_bad_mob",one_bad_mob},{"out_of_mana",out_of_mana},{"low_but_winning",low_but_winning},{"bad_in_a_row",bad_in_a_row},{"leftover",leftover},{"pirate",pirate},{"other_map",other_map}})
        try{run();}catch(const std::exception& e){bad<<"combat-kill-time-sim=FAIL "<<name<<": "<<e.what()<<"\n";}
    if(!bad.str().empty()){std::cerr<<bad.str();return 1;}
    std::cout<<"combat-kill-time-sim=PASS checks="<<checks<<"\n";return 0;
}
