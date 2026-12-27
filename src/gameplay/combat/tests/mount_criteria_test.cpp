// Tiêu chí xong của contract thú cưỡi cho Hunter (AGENTS.md mục "Thú cưỡi"): xuống ngựa trước chiêu có HorseLimit, còn khóa 15
// giây thì đánh bằng chiêu dùng được trên ngựa, chiêu dùng được trên ngựa thì không xuống. Rider giả.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
using namespace t;
namespace g=ktmbot::gameplay;

struct FakeRider final : g::Rider {
    g::Footing foot=g::Footing::ground;unsigned downs=0;bool accept=true;
    g::Footing footing(const c::GameIo&)const override{return foot;}
    bool worth_mounting(const c::GameIo&,double)const override{return false;}
    bool mount(c::GameIo&)override{return false;}
    bool dismount(c::GameIo&)override{if(!accept)return false;++downs;foot=g::Footing::changing;return true;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,"giả"};}
};
// Nhánh có chiêu 21 (HorseLimit, mạnh nhất) và 22 (đánh được trên ngựa); đòn thường 1.
static std::shared_ptr<Data> data(bool strongest_limited){
    auto d=std::make_shared<Data>();d->add_map(38,10);
    d->monsters.push_back({38,2204,12,"Quái",true,{{{300,300},100,5}}});d->attack=c::AttackSkill{1,140,0};
    auto skill=[&](int id,int require,bool limited){
        c::SkillDef k;k.id=id;k.type=1;k.damage=k.target_enemy=true;k.require_level=require;k.range=200;k.max_level=20;k.horse_limit=limited;
        d->skill_list[id]=k;};
    skill(1,0,false);skill(21,strongest_limited?20:10,true);skill(22,strongest_limited?10:20,false);
    c::FactionRoute r;r.id=1;r.skills={21,22};c::FactionDef f;f.id=11;f.routes={r};d->faction_list={f};
    return d;
}
struct Fight {
    MockMover m;World w;FakeRider rider;std::unique_ptr<g::Hunter> h;
    explicit Fight(bool strongest_limited,g::Footing foot){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}}});check(bool(schema),"schema");
        w.schema=*schema;ktmcore::session::install_world_layouts(w.schema);
        h=g::combat::make_hunter(data(strongest_limited),{m,&rider});
        h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"skill_bar_auto":false})"));
        w.bind(38,300,300,{},30,11);auto& role=w.receiver.world.character.role;
        s::List rows;for(int id:{1,21,22})rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(5)}}}});
        std::erase_if(role.fields,[](const auto& f){return f.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
        set(foot);
        w.receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(101)}},{6,{I(360)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
        check(h->hunt({38,2204,5,0,0,"200"}),"nhận mục tiêu");
    }
    void set(g::Footing foot){rider.foot=foot;}
    I cast(int ticks=6){
        for(int i=0;i<ticks&&w.frames.empty()&&rider.foot!=g::Footing::changing;++i)check(w.tick(*h)!=c::TickResult::failed,"không dừng săn");
        if(w.frames.empty())return 0;
        auto row=s::decode_message(w.schema,"c2_g_use_skill",w.frames.back().body,{1});check(bool(row),"gói đánh");
        for(const auto& [tag,value]:*row)if(tag==1)return std::get<I>(value.data);
        return 0;
    }
    bool needs_foot(){return w.with([&](c::GameIo& io){return h->needs_foot(io);});}
};
int main(){try{
    using F=g::Footing;
    {
        Fight f(true,F::mounted);
        check(f.needs_foot(),"chiêu mạnh nhất không dùng được trên ngựa");
        check(f.cast()==0&&f.rider.downs==1,"xuống ngựa trước, chưa gửi đòn nào");
        f.set(F::ground);check(f.cast(2)==21&&f.rider.downs==1,"xuống xong đánh ngay bằng chiêu mạnh nhất");
    }
    {Fight f(true,F::locked);check(f.cast()==22&&f.rider.downs==0,"còn khóa 15 giây: đánh bằng chiêu dùng được trên ngựa, không đứng chờ");}
    {Fight f(false,F::mounted);check(!f.needs_foot()&&f.cast()==22&&f.rider.downs==0,"chiêu mạnh nhất đánh được trên ngựa: không xuống");}
    {Fight f(true,F::ground);check(f.needs_foot()&&f.cast()==21&&f.rider.downs==0,"dưới đất: như trước");}
    {   // Chưa xuống được (đang bị khống chế): không gửi chiêu server chắc chắn từ chối; xuống được thì đánh.
        Fight f(true,F::mounted);f.rider.accept=false;
        check(f.cast()==0&&f.rider.downs==0,"không gửi đòn bị từ chối");
        f.rider.accept=true;check(f.cast()==0&&f.rider.downs==1,"hết khống chế thì xuống");
    }
    {   // Quái ngoài tầm: chưa xuống, đi tới gần đã.
        Fight f(true,F::mounted);f.w.receiver.world.population.monsters[101]->set(6,I(620));
        (void)f.cast(3);check(f.rider.downs==0&&!f.m.goals.empty(),"ngoài tầm: cưỡi tới gần");
    }
    std::cout<<"combat-mount=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-mount=FAIL "<<e.what()<<"\n";return 1;}}
