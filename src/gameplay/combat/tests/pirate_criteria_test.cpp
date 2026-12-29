// Tiêu chí xong của contract Hải Tặc cho Hunter (HuntGoal::special, AGENTS.md mục "Mục tiêu đặc biệt").
// Quái 2204 ở đây là quái KHÔNG thường (MonsterSpawn::ordinary sai).
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <array>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
// Config hành vi của test: mặc định của repo, nhịp nhanh như các ca chạy nhanh, cộng ghi đè từng ca.
static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"reply_ms":3000)"+(extra.empty()?"":","+extra)+"}");
}
static std::unique_ptr<g::Hunter> hunter(std::shared_ptr<const c::GameData> d,g::Mover& m,const std::string& extra=""){
    auto h=g::combat::make_hunter(std::move(d),{m});h->set_behavior_config(cfg(extra));return h;
}
static c::SkillDef attack(int id,int require,int weapon,int range){
    c::SkillDef k;k.id=id;k.type=1;k.damage=true;k.target_enemy=true;k.require_level=require;k.weapon_limit=weapon;
    k.range=range;k.max_level=20;return k;   // FactionID = SubID = 0 như SkillData.xml thật
}
// Minh Giáo (phái 11) như Faction.xml/SkillData.xml thật: nhánh 1 Chùy Minh (194 cần chùy, 199 mọi vũ khí), nhánh 2
// Kiếm Minh (205 cần kiếm). Đòn thường 1 (tay không), 6 (chùy). Chùy 3727 Category 16.
static std::shared_ptr<Data> minh(){
    auto d=std::make_shared<Data>();d->add_map(38,10);
    d->monsters.push_back({38,2204,12,"Hải tặc",false,{{{300,300},100,5}}});
    d->attack=c::AttackSkill{1,140,0};
    d->skill_list={{1,attack(1,0,11,140)},{6,attack(6,0,16,140)},{194,attack(194,10,16,80)},{199,attack(199,30,0,520)},
                   {205,attack(205,10,12,80)}};
    c::FactionRoute mace;mace.id=1;mace.skills={194,196,199,768};
    c::FactionRoute sword;sword.id=2;sword.skills={205};
    c::FactionDef f;f.id=11;f.routes={mace,sword};d->faction_list={f};
    c::ItemDef mace_item;mace_item.id=3727;mace_item.genre=1;mace_item.category=16;d->item_list[3727]=mace_item;
    return d;
}
struct Fight {
    MockMover m;World w;std::unique_ptr<g::Hunter> h;
    bool accepted=false;
    Fight(std::vector<int> learned,bool weapon,const std::string& extra,bool special){
        // Đạn và động tác theo đúng layout của session/gameplay_catalog.hpp (ca #239).
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
                                     {"skill_result","int int int int int",{}},{"g2_c_use_skill","int int int int int bool",{}},
                                     {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
                                     {"g2_c_bullet_explode","int int int int float int",{}},
                                     {"g2_c_sprite_series_state","int int float int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;ktmcore::session::install_world_layouts(w.schema);
        h=hunter(minh(),m,extra);
        w.bind(38,300,300,{},12,11);
        auto& role=w.receiver.world.character.role;
        s::List rows;for(int id:learned)rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(1)}}}});
        std::erase_if(role.fields,[](const auto& f){return f.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
        std::vector<s::Object> bag;
        if(weapon)bag.push_back({{1,{I(9001)}},{2,{I(3727)}},{3,{I(3)}},{4,{I(0)}},{7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}});
        check(w.receiver.world.goods.storage.replace(0,std::move(bag)),"túi đồ thử");
        w.receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(101)}},{6,{I(360)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}},{17,{I(4)}}});   // Monster.cs:174: MonsterAIType.Pirate
        accepted=h->hunt({38,2204,1,0,0,"pirate 6000",special});
    }
    // Kỹ năng của gói đánh (45009) kế tiếp; 0 nếu không gửi gói nào.
    I cast(){
        const auto before=w.frames.size();
        for(int i=0;i<12&&w.frames.size()==before;++i)w.tick(*h);
        if(w.frames.size()==before||w.frames.back().command!=45009)return 0;
        auto row=s::decode_message(w.schema,"c2_g_use_skill",w.frames.back().body,{1});
        check(bool(row),"gói đánh giải mã được");
        for(const auto& [tag,value]:*row)if(tag==1)return std::get<I>(value.data);
        return 0;
    }
};
int main(){try{
    const auto land=[](Fight& f){
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
        f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(48)}},{5,{I(272)}}});
        f.w.tick(*f.h,10);
    };
    {   Fight f({1,194},true,"",false);
        check(f.cast()==0,"special = false: vẫn không đánh quái không thường");
    }
    {   Fight f({1,194},true,"",true);
        check(f.accepted&&f.cast()==194,"special = true: đánh quái được chỉ đích danh");
        land(f);
        check(f.h->fight_ms(f.w.now+600000)==0,"special: đánh lâu không báo cho Outfitter là bot yếu");
        check(f.cast()==194,"special: đánh tiếp");
    }
    {   // QA 175, 28/12/2026: hải tặc đứng ngay cạnh mà bot chờ "waiting for visible quest monsters" rồi đi tìm khắp map.
        Fight f({1,194},true,"",true);
        for(int i=0;i<4;++i)f.w.tick(*f.h);
        check(f.h->status().reason.find("waiting for visible quest monsters")==std::string::npos,"thấy hải tặc loại 4 server gửi");
    }
    // ----- KiemTheMobile#363, QA 175, 29/12/2026: hải tặc 3015 của nhiệm vụ 6020, bot đứng im 11 phút -----
    {   // Dữ liệu không có bãi nào đánh được: từ chối ngay lúc giao, để Hải Tặc hủy nhiệm vụ.
        MockMover m;auto d=minh();d->maps[38].walkable.assign(32*32,0);auto h=hunter(d,m);
        check(!h->hunt({38,2204,1,0,0,"pirate 6020",true})&&h->status().reason.find("không có bãi")!=std::string::npos,
              "không có bãi: từ chối ngay, nêu lý do ("+h->status().reason+")");
        check(!h->hunt({39,2204,1,0,0,"pirate 6020",true}),"map không có hải tặc này: từ chối ngay");
        auto shut=minh();shut->maps[38].allow_attack=false;h=hunter(shut,m);
        check(!h->hunt({38,2204,1,0,0,"pirate 6020",true}),"map cấm đánh: từ chối ngay");
    }
    {   // Có bãi trong dữ liệu nhưng Mover không tìm được đường: thôi trong chốc lát, và nói lý do khi được hỏi lại.
        Fight f({1,194},true,"",true);f.w.receiver.world.population.monsters.clear();f.m.accept=false;
        auto& role=f.w.receiver.world.character.role;role.set(13,I(20));role.set(14,I(20));
        int n=0;for(;n<60&&f.h->hunt({38,2204,1,0,0,"pirate 6000",true});++n)f.w.tick(*f.h);
        check(n<60,"không có đường tới bãi: thôi trong 36 giây, không đứng chờ");
        check(f.h->status().reason.find("không tới được")!=std::string::npos,"nêu lý do ("+f.h->status().reason+")");
        f.h->stop();check(f.h->hunt({38,2204,1,0,0,"pirate 6000",true}),"người gọi đã thôi: lần sau thử lại từ đầu");
    }
    {   // Thấy hải tặc mà không chỗ nào đứng đánh được: cũng thôi.
        Fight f({1,194},true,"",true);f.m.accept=false;
        auto& role=f.w.receiver.world.character.role;role.set(13,I(20));role.set(14,I(20));
        int n=0;for(;n<80&&f.h->hunt({38,2204,1,0,0,"pirate 6000",true});++n)f.w.tick(*f.h);
        check(n<80,"thấy mà không tới được: thôi, không đứng nhìn");
    }
    {   // Đang đứng trong bãi, hải tặc chưa hồi: đó là chờ, không phải không tới được.
        Fight f({1,194},true,"",true);f.w.receiver.world.population.monsters.clear();f.m.accept=false;
        for(int i=0;i<100;++i){check(f.h->hunt({38,2204,1,0,0,"pirate 6000",true}),"chờ hồi sinh: vẫn giữ mục tiêu");f.w.tick(*f.h);}
    }
    std::cout<<"combat-pirate=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-pirate=FAIL "<<e.what()<<"\n";return 1;}}
