#pragma once
// Hunter với server giả cho test chọn chiêu (skill_use_sim_test, skill_panel_sim_test). Như GameServer: 45003 không trả lời và bị bỏ im
// lặng trong cổng tốc đánh (riêng lệnh hủy <chiêu>_0 thì làm ngay); buff báo bằng 45015; chiêu bổ trợ được ACK 45009; 45002 không trả lời.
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
namespace sim {
inline constexpr int quest=2132,map_id=87;
inline constexpr int aura=61,support=177,strong=24,old_skill=21,basic=1;
inline c::SkillDef def(int id,int type,int require,bool self,bool ring){
    c::SkillDef k;k.id=id;k.type=type;k.require_level=require;k.max_level=20;k.range=200;k.target_self=self;k.target_enemy=!self;k.damage=!self;k.aura=ring;
    k.physical=true;return k;}
inline std::shared_ptr<Data> field(){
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
    std::map<int,I> cooldown;std::map<int,std::uint64_t> used;   // chiêu có hồi chiêu (ms) và lúc ra đòn gần nhất
    explicit Sim(const std::string& config="{}",std::optional<std::string> bar=std::string("-1|-1|-1|-1|-1|-1|-1|-1|-1|-1"),
                 std::shared_ptr<Data> data=field()){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}},{"g2_c_sprite_series_state","int int float int",{}},{"g2_c_sprite_buff","int int int long long int int text",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},{"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        h=g::combat::make_hunter(std::move(data),{m});configure(config);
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
        for(const auto& [id,level]:levels){
            s::Object row{{2,{I(id)}},{3,{I(level)}}};
            if(used.contains(id)){row.push_back({4,{I(used[id])}});row.push_back({5,{cooldown[id]}});}
            rows.push_back(s::Value{std::move(row)});
        }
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
                if(body.ends_with("_0")){if(!silent)buff(id,false);continue;}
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
            if(cooldown.contains(int(skill))){used[int(skill)]=w.now;table();}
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
inline std::vector<int> casts(const Sim& f){std::vector<int> o;for(const auto& x:f.shots)if(x.command!=45002)o.push_back(x.skill);return o;}
} // namespace sim
