// Tiêu chí xong của contract KiemTheMobile#308 cho Hunter (AGENTS.md mục "Bot chết là thua" và mana_need). Chỉ build khi bật
// -DKTMBOT_DEFEAT_CRITERIA=ON; PR cài đặt bỏ cờ.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
using namespace t;
namespace g=ktmbot::gameplay;
namespace k=ktmbot::gameplay::combat;
using W=g::PowerWhy;
namespace {
// Quái 2204 ở map 38 cạnh bot, đánh bằng đòn tay không 48 sát thương.
struct Fight {
    MockMover m;World w;std::shared_ptr<Data> d=std::make_shared<Data>();std::unique_ptr<g::Hunter> h;
    I actor=101,hp=0;std::size_t seen=0;
    Fight(){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        d->add_map(38,10);d->add_map(6);d->attack=c::AttackSkill{1,140,0};
        d->monsters={{38,2204,12,"Cường Tặc",true,{{{300,300},100,5}},480}};
        h=k::make_hunter(d,{m});h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000})"));w.bind(38,300,300,{},12);
    }
    void show(){
        auto& all=w.receiver.world.population.monsters;all.clear();
        if(hp>0)all[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{actor}},{6,{I(360)}},{7,{I(300)}},{9,{hp}},{11,{I(2204)}},{12,{I(2)}}});
    }
    void spawn(I life){hp=life;++actor;show();}
    static g::HuntGoal goal(){return {38,2204,20,0,0,"361"};}
    bool hunt(bool trial=false){auto x=goal();x.trial=trial;return h->hunt(x);}
    void run(double seconds){
        for(const auto from=w.now;double(w.now-from)<seconds*1000&&hp>0&&!h->too_strong();){
            (void)w.tick(*h,50);
            for(;seen<w.sent.size();++seen)if(w.sent[seen]==45009){
                hp=std::max(I(0),hp-48);
                w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
                w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{actor}},{3,{I(4)}},{4,{I(48)}},{5,{hp}}});show();
            }
        }
        for(int i=0;i<4;++i)(void)w.tick(*h,50);
    }
    void life(I value){w.receiver.world.character.role.set(16,value);w.observe(*h,166,{});}   // Sống sót giữ nhịp: Hunter chỉ được observe
    void revive(){life(100);(void)w.tick(*h,600);}
};
void defeat(){
    {   // Hạ được bốn con cùng loại rồi mới chết: vẫn là thua.
        Fight f;check(f.hunt(),"nhận");for(int i=0;i<4;++i){f.spawn(480);f.run(60);check(f.hp==0,"hạ được");}
        f.spawn(4000);f.run(15);check(!f.h->too_strong(),"đang đánh bình thường");
        f.life(0);const auto why=f.h->too_strong();
        check(why&&why->why==W::defeat&&why->monster==2204&&why->map==38&&why->count==1&&why->party==1,"chết khi đang săn: thua, biết ngay trong observe");
        check(why->hp==4000&&why->rate>0&&why->usual>0&&why->limit_ms==120000&&why->fought_ms>=10000,"có đủ số liệu của trận đó");
        f.life(0);check(f.h->too_strong()->count==1,"một lần chết chỉ tính một lần");
        f.revive();const auto sent=f.w.sent.size();check(!f.hunt()&&!f.h->status().reason.empty(),"sống lại: không nhận lại con đó, có lý do");
        for(int i=0;i<600;++i)(void)f.w.tick(*f.h,100);
        check(!f.hunt()&&f.w.sent.size()==sent,"chờ một phút không phải là lý do để đánh lại");
        check(f.hunt(true)&&!f.h->too_strong(),"đánh thử thì nhận");
        f.w.now+=600;f.life(0);check(f.h->too_strong()&&f.h->too_strong()->count==2,"chết nữa: thua lần hai");
        f.revive();f.w.receiver.world.character.role.set(5,I(13));check(f.hunt(),"lên cấp: được nhận lại");
    }
    {   // Chết khi chưa đánh được bao lâu: không lấy vài giây đó làm sức của mình.
        Fight f;(void)f.hunt();for(int i=0;i<4;++i){f.spawn(480);f.run(60);}
        f.spawn(4000);f.run(2);f.life(0);const auto why=f.h->too_strong();
        check(why&&why->usual>0&&why->rate==why->usual,"đánh chưa đủ hunt_probe_ms: rate lấy bằng usual");
    }
    {
        Fight f;(void)f.hunt();(void)f.w.tick(*f.h);f.life(0);const auto why=f.h->too_strong();
        check(why&&why->why==W::defeat&&why->hp==480,"tới bãi, chưa đánh con nào mà bị giết: thua, máu lấy trong config");
    }
    // Không phải thua.
    const auto spared=[](const char* what,auto&& before){Fight f;before(f);(void)f.w.tick(*f.h);f.life(0);check(!f.h->too_strong(),what);};
    spared("không săn gì (đang về trả nhiệm vụ)",[](Fight& f){(void)f.hunt();f.h->stop();});
    spared("chết trên đường, ở map khác",[](Fight& f){(void)f.hunt();f.w.receiver.world.character.role.set(12,I(6));});
    spared("Hải Tặc có luật riêng",[](Fight& f){auto x=Fight::goal();x.special=true;(void)f.h->hunt(x);});
    spared("đánh theo đội có luật riêng",[](Fight& f){auto x=Fight::goal();x.party=3;(void)f.h->hunt(x);});
    spared("farm có luật weak_deaths",[](Fight& f){auto x=Fight::goal();x.area=0;(void)f.h->hunt(x);});
    spared("máu 0 ngay từ lúc vào game",[](Fight& f){f.w.receiver.world.character.role.set(16,I(0));(void)f.hunt();});
}
// Chi phí như ca thật: chiêu 69 tốn 150, chiêu 159 tốn 50, nội lực tối đa 200.
int need(I mana,I mana_max,int cost,int type=1,int faction=11){
    auto d=std::make_shared<Data>();d->add_map(38,10);d->attack=c::AttackSkill{1,140,0};
    const auto skill=[&](int id,int level,int kind,std::vector<int> costs){
        c::SkillDef x;x.id=id;x.type=1;x.damage=x.target_enemy=true;x.require_level=level;x.range=200;x.max_level=20;x.cost_type=kind;x.cost=std::move(costs);
        d->skill_list[id]=x;};
    skill(1,0,1,{});skill(159,10,1,{40,50});skill(69,50,type,{100,cost});
    c::FactionRoute r;r.id=1;r.skills={159,69};c::FactionDef f;f.id=11;f.routes={r};d->faction_list={f};
    MockMover m;World w;auto h=k::make_hunter(d,{m});h->set_behavior_config(fixture::behavior("{}"));
    w.bind(38,300,300,{},52,faction);auto& role=w.receiver.world.character.role;
    s::List rows;for(int id:{1,159,69})rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(2)}}}});
    std::erase_if(role.fields,[](const auto& x){return x.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
    role.set(18,mana);role.set(19,mana_max);check(w.receiver.world.goods.storage.replace(0,{}),"túi thử");
    return w.with([&](c::GameIo& io){return h->mana_need(io);});
}
void mana(){
    check(need(200,200,150)==150,"chiêu mạnh nhất tốn 150 ở cấp 2");
    check(need(0,200,150)==150,"hết nội lực vẫn tính theo chiêu chính, không tụt xuống chiêu rẻ");
    check(need(0,120,150)==50,"tối đa 120 không bao giờ đủ 150: tính theo chiêu kế tiếp");
    check(need(0,200,150,2)==50,"chiêu tốn thể lực: bình nội lực không giúp, xét chiêu kế tiếp");
    check(need(0,200,150,1,0)==0,"chưa vào phái: đòn thường không tốn nội lực");
}
}
int main(){try{
    defeat();mana();
    std::cout<<"combat-defeat=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-defeat=FAIL "<<e.what()<<"\n";return 1;}}
