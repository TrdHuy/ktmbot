// Tiêu chí xong của contract "Chiêu chỉ để người chơi bấm" (KiemTheMobile#336, AGENTS.md combat). Chỉ build khi bật
// -DKTMBOT_PLAYER_SKILLS_CRITERIA=ON; PR cài đặt bỏ cờ. Mã và thuộc tính chiêu theo SkillData.xml thật.
#include "skill_sim.hpp"
using namespace sim;
namespace k=ktmbot::gameplay::combat;
namespace {
using V=std::vector<int>;
using Bars=std::vector<std::string>;
constexpr int dash=64,trap=71,late_trap=73,medic=98,common_jump=10;
c::SkillDef quiet(int id,int type,int require,bool enemy){
    auto s=def(id,type,require,false,false);s.damage=false;s.target_enemy=enemy;return s;}
// Đường Môn: khinh công Mê Ảnh Tung, bẫy Câu Hồn Tĩnh. Thêm một bẫy cấp cao và một chiêu hồi máu đồng đội (Type 2, TargetType "team").
std::shared_ptr<Data> full_field(){
    auto d=field();
    for(const auto& s:{quiet(dash,1,30,false),quiet(trap,5,40,true),quiet(late_trap,5,70,true),quiet(medic,2,30,false),quiet(common_jump,1,1,false)})d->skill_list[s.id]=s;
    d->faction_list[0].routes[0].skills={old_skill,trap,aura,medic,late_trap,dash,support,strong};
    return d;
}
void rules(){
    auto d=full_field();
    k::CastContext ctx;ctx.faction=3;ctx.route=1;
    ctx.learned={{old_skill,20},{trap,5},{late_trap,0},{aura,13},{medic,10},{dash,10},{support,14},{strong,2},{common_jump,1}};
    check(k::player_only_skills(*d,ctx)==V{dash,trap},"khinh công trước, rồi khống chế; bỏ tấn công, bổ trợ, vòng sáng, chiêu đồng đội, chiêu ngoài nhánh, chưa học");
    ctx.learned[late_trap]=1;
    check(k::player_only_skills(*d,ctx)==V{dash,late_trap,trap},"khống chế cấp yêu cầu cao đứng trước");
    d->skill_list[trap].weapon_limit=22;ctx.weapon_category=23;
    check(k::player_only_skills(*d,ctx)==V{dash,late_trap},"sai vũ khí thì bỏ");
    d->skill_list[late_trap].horse_limit=true;ctx.riding=true;
    check(k::player_only_skills(*d,ctx)==V{dash},"không dùng được trên ngựa thì bỏ");
    d->skill_list[trap].weapon_limit=0;d->skill_list[trap].aura=true;ctx.riding=false;
    check(k::player_only_skills(*d,ctx)==V{dash,late_trap},"vòng sáng nhắm địch không phải khống chế");
    d->skill_list[dash].type=3;
    check(k::player_only_skills(*d,ctx)==V{late_trap},"khinh công bị động không bấm được");
    ctx.faction=0;check(k::player_only_skills(*d,ctx).empty(),"chưa vào phái");
}
struct Learned : Sim {
    explicit Learned(const std::string& config="{}",std::optional<std::string> bar=std::string("-1|-1|-1|-1|-1|-1|-1|-1|-1|-1")):Sim(config,std::move(bar),full_field()){
        levels[dash]=10;levels[trap]=5;levels[medic]=10;table();}
};
void bar(){
    {Learned f;f.attacks(30);
     CHECK((f.bars()==Bars{"24|21|177|64|71|-1|-1|-1|-1|-1"}),"tấn công, bổ trợ, khinh công, khống chế; gửi một lần");
     CHECK(f.count(45009,dash)==0&&f.count(45009,trap)==0,"bot không tự ra khinh công, khống chế");
     CHECK(f.hits()>=30,"vẫn đánh");}
    {Learned f("{}","-1|21|6|-1|71|-1|-1|-1|-1|-1");f.attacks(3);
     CHECK((f.bars()==Bars{"24|21|6|177|71|64|-1|-1|-1|-1"}),"ô đã có chiêu giữ nguyên, không lặp chiêu");}
    {Learned f("{}","1|2|3|4|5|6|7|-1|-1|-1");f.attacks(3);
     CHECK((f.bars()==Bars{"1|2|3|4|5|6|7|24|21|177"}),"thiếu ô: bỏ khinh công, khống chế trước");}
    {Learned f("{}","1|2|3|4|5|24|21|177|9|-1");f.attacks(3);
     CHECK((f.bars()==Bars{"1|2|3|4|5|24|21|177|9|64"}),"còn một ô: khinh công trước khống chế");}
    {Learned f("{\"skill_off\":[\"64\"]}");f.attacks(3);
     CHECK((f.bars()==Bars{"24|21|177|71|-1|-1|-1|-1|-1|-1"}),"chiêu bị tắt không lên thanh");}
    {Learned f("{\"skill_bar_auto\":false}");f.attacks(3);CHECK(f.bars().empty(),"tắt tự xếp");}
}
}
int main(){try{
    rules();bar();
    std::cout<<"gameplay-combat-player-skills=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-combat-player-skills=FAIL "<<e.what()<<"\n";return 1;}}
