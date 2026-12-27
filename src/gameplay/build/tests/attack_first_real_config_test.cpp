// build_skill_order mặc định với config server thật (KiemTheMobile#336): bot đã cộng điểm theo thứ tự nhánh tới cấp 49, lên cấp 50 thì điểm mới
// vào chiêu tấn công cấp 50 của nhánh. Đối số 1: resources/Config; không có thì bỏ qua (mã 77).
#include "../contract/build.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
using namespace t;
namespace b=ktmbot::gameplay::build;

// Kỹ năng nhận điểm đầu tiên của gói 45001 ở cấp 50.
static int first_point(std::shared_ptr<const c::GameData> data,int faction,int route,const std::map<int,int>& levels){
    World w;MockMover mover;
    auto schema=s::build_schema({{"c2_g_distribute_skill_point","int %int",{}}});check(bool(schema),"schema");w.schema=*schema;w.receiver.context.active=true;
    auto builder=b::make_builder(data,{mover,nullptr,[](std::size_t){return std::size_t(0);}});
    builder->set_behavior_config(fixture::behavior("{\"potential_auto\":false,\"build_branch\":"+std::to_string(route)+"}"));
    w.bind(1,10,10,{},50,faction);auto& role=w.receiver.world.character.role;
    std::erase_if(role.fields,[](const auto& p){return p.first==28;});
    s::List list;for(const auto& [id,level]:levels)list.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(level)}}}});
    role.fields.push_back({28,{list}});role.set(49,1);
    for(int i=0;i<5&&w.sent.empty();++i)w.tick(*builder);
    if(w.sent.empty()||w.sent.back()!=45001)return 0;
    const auto row=s::decode_message(w.schema,"c2_g_distribute_skill_point",w.bodies.back());
    check(row&&row->size()==2,"45001");const auto& points=std::get<s::Object>((*row)[1].second.data);
    return points.empty()?0:points.front().first;
}

int main(int argc,char** argv){
    if(argc<2||std::string(argv[1]).empty()){std::cout<<"attack_first_real_config: bỏ qua (không có KTMBOT_SERVER_CONFIG)\n";return 77;}
    try{
        std::string error;const std::shared_ptr<const c::GameData> data=ktmbot::gamedata::load_game_data(argv[1],error);
        check(bool(data),"nạp config: "+error);int seen=0;
        for(const auto& f:data->factions())for(const auto& r:f.routes){
            const auto attack=[&](int id){const auto* d=data->skill(id);return d&&d->damage&&d->require_level==50;};
            if(std::none_of(r.skills.begin(),r.skills.end(),attack))continue;
            std::map<int,int> levels;for(int id:r.skills)levels[id]=0;
            for(int level=10;level<=49;++level)for(const auto& [id,add]:b::plan_skill_points(*data,r,level,1,levels))levels[id]+=add;
            const int id=first_point(data,f.id,r.id,levels);const auto* d=data->skill(id);
            std::cout<<"phái "<<f.id<<" nhánh "<<r.id<<": điểm cấp 50 vào "<<id<<" (cấp yêu cầu "<<(d?d->require_level:0)<<")\n";
            check(d&&d->damage,"điểm cấp 50 vào chiêu tấn công, phái "+std::to_string(f.id)+" nhánh "+std::to_string(r.id));
            seen+=d->require_level==50;
        }
        check(seen>0,"có nhánh nhận chiêu cấp 50");std::cout<<"attack-first=PASS chiêu cấp 50: "<<seen<<" nhánh\n";return 0;
    }catch(const std::exception& e){std::cerr<<"attack-first=FAIL "<<e.what()<<"\n";return 1;}
}
