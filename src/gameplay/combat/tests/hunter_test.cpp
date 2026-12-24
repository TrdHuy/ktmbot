// make_hunter với Mover giả: quái không ở map hiện tại thì nhờ Mover đi tới vùng quái của map khác.
// B4: ca chạy thật trên QA, bot cấp 12 Minh Giáo săn quái 2204 ở map 38 chỉ đánh thường 15/đòn: đánh bằng kỹ năng
// nhánh đã học đúng vũ khí đang cầm, server từ chối thì đòn sau dùng kỹ năng kế.
#include "../contract/combat.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
using namespace t;
namespace g=ktmbot::gameplay;
static c::SkillDef attack(int id,int require,int weapon,int range){
    c::SkillDef k;k.id=id;k.type=1;k.damage=true;k.target_enemy=true;k.require_level=require;k.weapon_limit=weapon;
    k.range=range;k.max_level=20;return k;   // FactionID = SubID = 0 như SkillData.xml thật
}
// Minh Giáo (phái 11) như Faction.xml/SkillData.xml thật: nhánh 1 Chùy Minh (194 cần chùy, 199 mọi vũ khí), nhánh 2
// Kiếm Minh (205 cần kiếm). Đòn thường 1 (tay không), 6 (chùy). Chùy 3727 Category 16.
static std::shared_ptr<Data> minh(){
    auto d=std::make_shared<Data>();d->add_map(38,10);
    d->monsters.push_back({38,2204,12,"Quái",true,{{{300,300},100,5}}});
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
    Fight(std::vector<int> learned,bool weapon){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
                                     {"skill_result","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        h=g::combat::make_hunter(policy(),minh(),{m});
        w.bind(38,300,300,{},12,11);
        auto& role=w.receiver.world.character.role;
        s::List rows;for(int id:learned)rows.push_back(s::Value{s::Object{{2,{I(id)}},{3,{I(1)}}}});
        std::erase_if(role.fields,[](const auto& f){return f.first==28;});role.fields.emplace_back(28,s::Value{std::move(rows)});
        std::vector<s::Object> bag;
        if(weapon)bag.push_back({{1,{I(9001)}},{2,{I(3727)}},{3,{I(3)}},{4,{I(0)}},{7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}});
        check(w.receiver.world.goods.storage.replace(0,std::move(bag)),"túi đồ thử");
        w.receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(101)}},{6,{I(360)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
        check(h->hunt({38,2204,5,0,0,"200"}),"nhận mục tiêu săn quái 2204");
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
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(35);
    d->monsters.push_back({35,2201,5,"Quái",true,{{{300,300},100,5}}});
    d->monsters.push_back({35,2999,9,"Boss",false,{{{200,200},100,1}}});
    return d;
}
int main(){try{
    {
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(6,100,100);
        check(h->hunt({0,2201,2,0,0,"117"}),"nhận mục tiêu săn");
        w.tick(*h);
        check(m.goals.size()==1&&m.goals[0].map==35&&m.goals[0].at.x==300&&m.goals[0].at.y==300,"đi tới vùng quái map khác qua Mover");
        check(m.goals[0].why.starts_with("task=117 monster=2201 return-hunt=1"),"lý do đi giữ mã nhiệm vụ");
        check(w.sent.empty(),"Hunter không tự gửi gói di chuyển");
    }
    {   // Quái đặc biệt (không phải quái thường) không săn được.
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(6,100,100);
        (void)h->hunt({0,2999,1,0,0,"118"});w.tick(*h);
        check(m.goals.empty()&&h->status().reason.find("not reachable")!=std::string::npos,"boss không được chọn");
    }
    {   // Map chỉ định khác map có quái: không thay bằng map khác.
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(6,100,100);
        (void)h->hunt({28,2201,1,0,0,"119"});w.tick(*h);
        check(m.goals.empty(),"map chỉ định được tôn trọng");
    }
    {   // Đang đứng ở map có quái, chưa thấy quái: chờ reply_ms rồi mới đi tới vùng quái.
        MockMover m;World w;auto h=g::combat::make_hunter(policy(),data(),{m});w.bind(35,100,100);
        (void)h->hunt({35,2201,1,0,0,"120"});w.tick(*h);
        check(m.goals.empty()&&h->status().reason=="waiting for visible quest monsters","chờ quái xuất hiện");
        for(int i=0;i<8&&m.goals.empty();++i)w.tick(*h);
        check(m.goals.size()==1&&m.goals[0].map==35,"hết chờ thì đi tới vùng quái");
    }
    {
        auto p=policy();p["hunt-policy"]="65";MockMover m;World w;auto h=g::combat::make_hunter(p,data(),{m});w.bind(6,1,1);
        check(w.tick(*h)==c::TickResult::failed,"hunt-policy vượt giới hạn");
        MockMover n;auto x=g::combat::make_hunter(policy(),nullptr,{n});check(w.tick(*x)==c::TickResult::failed,"thiếu GameData");
    }
    {   // Ca 175: cầm chùy, đã học 194 (WeaponLimit 16) -> gói đánh dùng 194, không phải đòn thường.
        Fight f({1,194},true);
        check(f.cast()==194,"cầm chùy, đã học 194 thì đánh bằng 194");
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
        f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(48)}},{5,{I(272)}}});
        f.w.tick(*f.h,10);
        check(f.h->status().reason.find("FAIL")==std::string::npos&&!f.h->status().busy,"đòn kỹ năng được xác nhận");
    }
    {   // Không cầm vũ khí: 194 (cần chùy) bị loại, dùng đòn thường tay không.
        Fight f({1,194},false);
        check(f.cast()==1,"tay không thì không dùng kỹ năng chùy, đánh thường");
    }
    {   // Cầm chùy, chưa có kỹ năng nhánh: đòn thường của chùy (6), không dùng đòn tay không (server từ chối 14).
        Fight f({1,6},true);
        check(f.cast()==6,"cầm chùy thì đánh thường bằng đòn của chùy");
    }
    {   // Server từ chối kỹ năng (3: thiếu nội lực) -> đòn sau dùng kỹ năng kế, không dừng săn.
        Fight f({1,194,199},true);
        check(f.cast()==199,"cấp yêu cầu cao hơn dùng trước");
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(3)}}});
        check(f.w.tick(*f.h,10)!=c::TickResult::failed,"bị từ chối không dừng săn");
        check(f.cast()==194,"đòn sau dùng kỹ năng kế");
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(14)}}});
        check(f.w.tick(*f.h,10)!=c::TickResult::failed,"sai vũ khí không dừng săn");
        check(f.cast()==199,"cầm chùy không gửi đòn tay không; hết thời gian bỏ qua thì dùng lại 199");
    }
    {   // Role chết khi đòn đang chờ (không có trúng): đóng rejected, không dừng săn, không đi, giữ mục tiêu.
        Fight f({1,194},true);
        check(f.cast()==194,"gửi đòn");
        f.w.receiver.world.character.role.set(16,I(0));
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&!f.h->status().busy,"chết khi đòn đang chờ: không dừng, không bận");
        check(f.h->status().reason=="role dead; survival owns revival","lý do chờ hồi sinh");
        const auto sent=f.w.frames.size();
        for(int i=0;i<3;++i)check(f.w.tick(*f.h)!=c::TickResult::failed,"chết thì chờ");
        check(f.w.frames.size()==sent,"chết thì không đánh, không đi");
        f.w.receiver.world.character.role.set(16,I(100));
        check(f.cast()==194,"hồi sinh xong thì săn tiếp");
    }
    {   // Server trả Caster_Is_Dead (10) cho đòn đang chờ: không phải lỗi săn.
        Fight f({1,194},true);
        check(f.cast()==194,"gửi đòn");
        f.w.receiver.world.character.role.set(16,I(0));
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(10)}}});
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&!f.h->status().busy,"ack 10 khi chết: không dừng");
    }
    std::cout<<"gameplay-combat=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-combat=FAIL "<<e.what()<<"\n";return 1;}}
