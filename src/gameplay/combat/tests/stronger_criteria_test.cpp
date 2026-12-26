// Tiêu chí xong của contract KiemTheMobile#308 cho Hunter (AGENTS.md mục "Nội lực chiêu chính cần"). Chỉ build khi bật
// -DKTMBOT_STRONGER_CRITERIA=ON; PR cài đặt bỏ cờ. Chi phí như ca thật: chiêu 69 tốn 150, chiêu 159 tốn 50, nội lực tối đa 200.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;

static int need(I mana,I mana_max,int cost69,int type69=1,int faction=11){
    auto d=std::make_shared<Data>();d->add_map(38,10);d->attack=c::AttackSkill{1,140,0};
    const auto skill=[&](int id,int level,int type,std::vector<int> cost){
        c::SkillDef k;k.id=id;k.type=1;k.damage=k.target_enemy=true;k.require_level=level;k.range=200;k.max_level=20;k.cost_type=type;k.cost=std::move(cost);
        d->skill_list[id]=k;};
    skill(1,0,1,{});skill(159,10,1,{40,50});skill(69,50,type69,{100,cost69});
    c::FactionRoute r;r.id=1;r.skills={159,69};c::FactionDef f;f.id=11;f.routes={r};d->faction_list={f};
    MockMover m;World w;auto h=g::combat::make_hunter(d,{m});h->set_behavior_config(fixture::behavior("{}"));
    w.bind(38,300,300,{},52,faction);auto& role=w.receiver.world.character.role;
    s::List rows;for(int id:{1,159,69})rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(2)}}}});
    std::erase_if(role.fields,[](const auto& x){return x.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
    role.set(18,mana);role.set(19,mana_max);check(w.receiver.world.goods.storage.replace(0,{}),"túi thử");
    return w.with([&](c::GameIo& io){return h->mana_need(io);});
}
int main(){try{
    check(need(200,200,150)==150,"chiêu mạnh nhất tốn 150 ở cấp 2");
    check(need(0,200,150)==150,"hết nội lực vẫn tính theo chiêu chính, không tụt xuống chiêu rẻ");
    check(need(0,120,150)==50,"tối đa 120 không bao giờ đủ 150: tính theo chiêu kế tiếp");
    check(need(0,200,150,2)==50,"chiêu tốn thể lực: bình nội lực không giúp, xét chiêu kế tiếp");
    check(need(0,200,150,1,0)==0,"chưa vào phái: đòn thường không tốn nội lực");
    std::cout<<"combat-stronger=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-stronger=FAIL "<<e.what()<<"\n";return 1;}}
