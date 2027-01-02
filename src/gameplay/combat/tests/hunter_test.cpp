// make_hunter với Mover giả: quái không ở map hiện tại thì nhờ Mover đi tới vùng quái của map khác.
// B4: ca chạy thật trên QA, bot cấp 12 Minh Giáo săn quái 2204 ở map 38 chỉ đánh thường 15/đòn: đánh bằng kỹ năng
// nhánh đã học đúng vũ khí đang cầm, server từ chối thì đòn sau dùng kỹ năng kế.
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <array>
#include <set>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
// Config hành vi của test: mặc định của repo, nhịp nhanh như các ca chạy nhanh, cộng ghi đè từng ca.
static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"skill_bar_auto":false)"+(extra.empty()?"":","+extra)+"}");   // thanh kỹ năng (45002) thử ở skill_use_sim_test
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
    Fight(std::vector<int> learned,bool weapon,const std::string& extra=""){
        // Đạn và động tác theo đúng layout của session/gameplay_catalog.hpp (ca #239).
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
                                     {"skill_result","int int int int int",{}},{"g2_c_use_skill","int int int int int bool",{}},
                                     {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},
                                     {"g2_c_bullet_explode","int int int int float int",{}},
                                     {"g2_c_sprite_series_state","int int float int int int",{}},
                                     {"g2_c_attack_speed_changed","int int int",{}}});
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
// Biên nhận đòn đánh (b1_cast_deadline, b1_combat_guards, b1_hunt_route_selection của đường worker cũ, xóa ở ca6ac9e):
// chỉ gói của server cho đúng phiên, đúng bot, đúng mục tiêu, trước hạn mới xác nhận; còn lại đóng indeterminate,
// và không bao giờ gửi lại đòn đó. Bằng chứng mâu thuẫn thì đối chiếu rồi đánh tiếp (#271); không có ACK thì dừng.
static std::size_t phases(const World& w,c::RequestPhase p){return std::size_t(std::count(w.finished.begin(),w.finished.end(),p));}
static void ack(Fight& f,I code=19){f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{code}}});}
static void hit(Fight& f,I source=17,I target=101){
    f.w.message(*f.h,45014,"skill_result",{{1,{source}},{2,{target}},{3,{I(4)}},{4,{I(48)}},{5,{I(272)}}});
}
static std::size_t casts(const World& w){return std::size_t(std::count(w.sent.begin(),w.sent.end(),45009));}
static void cast_receipts(){
    {   // Trúng trước rồi mới có ACK: vẫn xác nhận (thứ tự gói server không cố định).
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        hit(f);ack(f);f.w.tick(*f.h,10);
        check(phases(f.w,c::RequestPhase::confirmed)==1&&!f.h->status().busy,"trúng trước ACK: xác nhận");
    }
    {   // Contract trang-bi-theo-cap: fight_ms tính từ đòn đầu server nhận vào mục tiêu, về 0 khi bỏ mục tiêu.
        Fight f({1,194},true);
        check(f.h->fight_ms(f.w.now)==0,"chưa có đòn được nhận: 0");
        check(f.cast()==194,"gửi đòn");
        check(f.h->fight_ms(f.w.now+1000)==0,"đòn chưa được nhận: 0");
        ack(f);hit(f);f.w.tick(*f.h,10);
        const auto start=f.w.now;
        check(f.h->fight_ms(start+5000)==5000,"đánh cùng mục tiêu: tăng theo thời gian");
        f.h->stop();
        check(f.h->fight_ms(start+5000)==0,"stop: về 0");
    }
    {   // ACK trùng: bằng chứng mâu thuẫn. Không xác nhận, không gửi lại đòn đó; đóng rồi đánh đòn khác (#271).
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        ack(f);ack(f);hit(f);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&phases(f.w,c::RequestPhase::indeterminate)==1&&
              phases(f.w,c::RequestPhase::rejected)==1&&phases(f.w,c::RequestPhase::confirmed)==0,"ACK trùng thì không xác nhận");
        check(casts(f.w)==1&&!f.h->status().busy&&f.cast()==194,"đòn mới, ý định mới");
    }
    {   // Mâu thuẫn mãi, không đòn nào được xác nhận ở giữa: quá hunt_reject_limit thì dừng có lý do.
        Fight f({1,194},true,R"("hunt_reject_limit":2)");
        for(int i=0;i<3;++i){check(f.cast()==194,"gửi đòn");ack(f);ack(f);f.w.tick(*f.h,10);}
        check(f.w.tick(*f.h,10)==c::TickResult::failed&&f.h->status().reason.find("hunt_reject_limit")!=std::string::npos&&
              f.h->status().reason.find("no replay")!=std::string::npos&&phases(f.w,c::RequestPhase::confirmed)==0,"quá trần: dừng");
    }
    {   // Trúng của người khác (nguồn 99) hoặc lên quái khác không phải bằng chứng xác nhận. Server đã nhận đòn (ACK 19)
        // và đòn trúng quái khác (555) trên đường bay: tới hạn thì đóng rejected (không có hiệu lực vào mục tiêu), không
        // cách ly bot (#239). Không có ACK thì vẫn indeterminate (ca dưới).
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        f.w.receiver.world.population.monsters[555]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(555)}},{6,{I(600)}},{7,{I(600)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
        ack(f);hit(f,99,101);hit(f,17,555);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&phases(f.w,c::RequestPhase::confirmed)==0,"trúng lạ không xác nhận");
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        c::TickResult r=c::TickResult::working;
        for(int i=0;i<8&&f.w.finished.empty();++i)r=f.w.tick(*f.h);
        std::cout.rdbuf(old);
        check(r!=c::TickResult::failed&&phases(f.w,c::RequestPhase::rejected)==1&&
              phases(f.w,c::RequestPhase::indeterminate)==0&&casts(f.w)==1,"hết hạn sau ACK 19: rejected, không dừng\n"+out.str());
        check(out.str().find("main-hunt=NO-EFFECT skill=194 actor=101 reason=hit-other-target")!=std::string::npos,
              "log ghi lý do đòn không có kết quả\n"+out.str());
    }
    {   // Không có ACK nào tới hạn: không biết server đã làm gì. Đóng như bằng chứng mâu thuẫn (KiemTheMobile#283): không gửi lại
        // đòn đó, không dừng, đánh đòn mới; im lặng quá hunt_reject_limit đòn liên tiếp mới dừng.
        Fight f({1,194},true,R"("hunt_reject_limit":2)");check(f.cast()==194,"gửi đòn");
        c::TickResult r=c::TickResult::working;
        for(int i=0;i<8&&f.w.finished.empty();++i)r=f.w.tick(*f.h);
        check(r!=c::TickResult::failed&&phases(f.w,c::RequestPhase::indeterminate)==1&&phases(f.w,c::RequestPhase::rejected)==1&&
              phases(f.w,c::RequestPhase::confirmed)==0&&casts(f.w)==1,"không ACK: đóng, không gửi lại, không dừng");
        check(f.cast()==194,"đòn mới, ý định mới");
        for(int i=0;i<60&&r!=c::TickResult::failed;++i)r=f.w.tick(*f.h);
        check(r==c::TickResult::failed&&casts(f.w)==3&&f.h->status().reason.find("hunt_reject_limit")!=std::string::npos,"im lặng mãi: dừng theo trần");
    }
    {   // Biên nhận tới sau hạn: không thành xác nhận mới.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        f.w.now+=4000;ack(f);hit(f);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&phases(f.w,c::RequestPhase::confirmed)==0&&
              phases(f.w,c::RequestPhase::indeterminate)==1&&phases(f.w,c::RequestPhase::rejected)==1,"biên nhận trễ không xác nhận");
    }
    {   // Server từ chối hẳn (mã ngoài danh sách tạm thời, ví dụ 1): rejected rồi dừng, không gửi lại.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        ack(f,1);
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        const auto r=f.w.tick(*f.h,10);
        std::cout.rdbuf(old);
        check(r==c::TickResult::failed&&phases(f.w,c::RequestPhase::rejected)==1&&
              f.h->status().reason=="cast denial outside recovery policy","từ chối ngoài chính sách: rejected, dừng");
        check(out.str().find("main-step=REJECTED task=200 kind=hunt-cast ack=1")!=std::string::npos,"log REJECTED kèm mã");
    }
    {   // Nhật ký từ chối nhận ý định: không gửi gói đánh.
        Fight f({1,194},true);f.w.start_ok=false;
        check(f.cast()==0&&casts(f.w)==0&&f.h->status().reason=="hunt journal admission rejected","nhật ký từ chối thì không gửi");
    }
    {   // Gửi lỗi: indeterminate, dừng, không gửi lại khi mạng ổn trở lại.
        Fight f({1,194},true);f.w.send_ok=false;
        c::TickResult r=c::TickResult::working;
        for(int i=0;i<12&&r!=c::TickResult::failed;++i)r=f.w.tick(*f.h);
        f.w.send_ok=true;
        for(int i=0;i<3;++i)f.w.tick(*f.h);
        check(r==c::TickResult::failed&&f.h->status().reason=="hunt send failed; no replay"&&
              phases(f.w,c::RequestPhase::indeterminate)==1&&casts(f.w)==0,"gửi lỗi: không gửi lại");
    }
    {   // Mất kết nối khi đòn đang chờ: indeterminate, dừng, cần đối chiếu.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        f.w.with([&](c::GameIo& io){f.h->interrupted(io.finish);return 0;});
        check(phases(f.w,c::RequestPhase::indeterminate)==1&&f.w.tick(*f.h)==c::TickResult::failed&&casts(f.w)==1,
              "mất kết nối: indeterminate, không gửi lại");
    }
    {   // Thế hệ kết nối đổi khi đòn đang chờ: không mang biên nhận sang phiên mới.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        ++f.w.id.connection_generation;
        check(f.w.tick(*f.h,10)==c::TickResult::failed&&f.h->status().reason=="hunt cast authority changed; no replay"&&
              phases(f.w,c::RequestPhase::indeterminate)==1,"đổi thẩm quyền: dừng, indeterminate");
    }
    {   // Trạng thái đang đồng bộ lại (resync): không nhận ý định, không gửi gì.
        Fight f({1,194},true);f.w.resync=true;
        for(int i=0;i<6;++i)check(f.w.tick(*f.h)!=c::TickResult::failed,"chờ đồng bộ không dừng");
        check(casts(f.w)==0&&f.w.finished.empty(),"đang đồng bộ lại thì không đánh");
        f.w.resync=false;
        check(f.cast()==194,"đồng bộ xong thì đánh");
    }
}
// Tầm đánh và tầm nhìn (b1_combat_guards cũ): quái cách đúng bằng tầm kỹ năng thì đánh, xa hơn một đơn vị thì đi lại
// gần (qua Mover) chứ không gửi đòn; có tường chắn giữa bot và quái thì không đánh xuyên tường.
static void range_and_sight(){
    for(int extra:{-1,0,1}){
        Fight f({1,194},true);   // 194: tầm 80, cần chùy
        f.w.receiver.world.population.monsters[101]->set(6,I(300+80+extra));
        const auto skill=f.cast();
        if(extra<=0)check(skill==194,"quái trong tầm "+std::to_string(80+extra)+": đánh bằng 194");
        else check(skill!=194,"quái ngoài tầm 81: không đánh bằng 194");
    }
    {
        auto d=minh();auto& grid=d->maps[38];
        for(int y=0;y<32;++y)grid.walkable[std::size_t(16*32+y)]=0;   // cột ô 16 (x 320-340) là tường; lưới xếp theo cột
        Fight f({1,194},true);f.h=hunter(d,f.m);check(f.h->hunt({38,2204,5,0,0,"200"}),"nhận mục tiêu");
        for(int i=0;i<6;++i)f.w.tick(*f.h);
        check(casts(f.w)==0,"tường chắn giữa bot (300) và quái (360): không đánh xuyên tường");
    }
}
// Giữ mục tiêu (b2_hunt_target cũ): quái đang đánh dở (còn máu) không bị đổi sang con khác gần hơn; quái đã chết thì
// chọn con mới từ quái đang thấy.
static void keep_target(){
    Fight f({1,194},true);
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    const auto first=f.cast();
    ack(f);hit(f);f.w.tick(*f.h,10);   // trúng, quái còn 272 máu
    f.w.receiver.world.population.monsters[102]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{I(102)}},{6,{I(320)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
    const auto second=f.cast();
    std::cout.rdbuf(old);
    const auto log=out.str();
    check(first==194&&second==194&&phases(f.w,c::RequestPhase::confirmed)==1,"hai đòn liên tiếp");
    const auto at=log.rfind("main-step=QUEUED");
    check(at!=std::string::npos&&log.find("actor=101",at)!=std::string::npos,"quái đánh dở còn máu: giữ mục tiêu 101 dù 102 gần hơn\n"+log);
    // Quái 101 chết (server báo HP 0): đòn kế chọn 102.
    std::ostringstream again;old=std::cout.rdbuf(again.rdbuf());
    ack(f);f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(272)}},{5,{I(0)}}});
    f.w.tick(*f.h,10);
    f.w.receiver.world.population.monsters.erase(101);
    const auto third=f.cast();
    std::cout.rdbuf(old);
    const auto next=again.str();const auto q=next.rfind("main-step=QUEUED");
    check(third!=0&&q!=std::string::npos&&next.find("actor=102",q)!=std::string::npos,"quái cũ chết: chọn quái mới 102\n"+next);
}
// Mọi đường tới quái đều không đi được (Mover từ chối mọi đích, kể cả khi quá move_wait_ms): không ghi ý định,
// không gửi gói, báo lý do (b1_hunt_route_selection all_unroutable_no_admission, all_over_duration_no_admission).
static void unroutable(){
    Fight f({1,194},true);f.m.accept=false;
    f.w.receiver.world.population.monsters[101]->set(6,I(450));   // cách 150: ngoài tầm 194 (80)
    auto& w=f.w;auto& m=f.m;auto& h=f.h;
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    bool ok=true;for(int i=0;i<8;++i)ok=ok&&w.tick(*h)!=c::TickResult::failed;
    std::cout.rdbuf(old);
    check(ok,"không có đường: không dừng hẳn");
    check(w.sent.empty()&&w.finished.empty()&&m.goals.empty(),"không có đường: không ý định, không gói");
    check(out.str().find("main-quest=BLOCKED reason=no reachable hunt approach")!=std::string::npos,"không có đường: báo lý do của Mover; lý do: "+h->status().reason+" log:\n"+out.str());
}
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(35);
    d->monsters.push_back({35,2201,5,"Quái",true,{{{300,300},100,5}}});
    d->monsters.push_back({35,2999,9,"Boss",false,{{{200,200},100,1}}});
    return d;
}
// Đuổi quái như client (KTLeaderMovingManager.cs:50-107), ca log thật nt-cfg: quái chạy khi bot đang đi tới thì đổi
// đích giữa đường, vào tầm thì dừng rồi đánh; không chờ hết chặng, không đăng nhập lại.
static void chase(){
    Fight f({1},false);
    auto& mob=*f.w.receiver.world.population.monsters[101];
    auto& role=f.w.receiver.world.character.role;
    mob.set(6,600);mob.set(7,300);
    f.m.walk=true;   // Mover nhận đích thì đi bộ ngay
    for(int i=0;i<4&&f.m.goals.empty();++i)f.w.tick(*f.h);
    check(f.m.goals.size()==1&&f.m.goals[0].at.x==537&&f.m.goals[0].at.y==300,"quái ngoài tầm: đi tới điểm trong tầm");
    mob.set(6,600);mob.set(7,500);
    for(int i=0;i<3;++i)f.w.tick(*f.h,200);
    check(f.m.goals.size()==2&&f.m.goals[1].why.find("chase=1")!=std::string::npos,"quái chạy: đổi đích giữa đường");
    check(f.m.cancels==0&&f.w.frames.empty(),"chưa vào tầm: không dừng, không đánh");
    const auto to=f.m.goals[1].at;
    mob.set(6,602);
    for(int i=0;i<3;++i)f.w.tick(*f.h,200);
    check(f.m.goals.size()==2,"quái nhích trong sai số tới nơi: giữ đích");
    role.set(13,602);role.set(14,370);     // cách quái 130: trong tầm 140 nhưng chưa tới tầm − 20 của client
    for(int i=0;i<3;++i)f.w.tick(*f.h,200);
    check(f.m.cancels==0&&f.w.frames.empty(),"đang đuổi, trong tầm mà chưa tới tầm − 20: đi tiếp, chưa đánh");
    role.set(13,to.x);role.set(14,to.y);   // Mover ghi vị trí dự tính vào role
    for(int i=0;i<3&&!f.m.cancels;++i)f.w.tick(*f.h,200);
    check(f.m.cancels==1&&f.w.frames.empty(),"vào tầm giữa đường: dừng (Mover gửi C413), chưa đánh");
    f.m.walk=false;
    check(f.cast()==1,"nhịp sau: đánh");
}
// 175, 29/12/2026 23:11, ktt6216719 đang farm bãi 1: chết ngay sau khi gửi lệnh đi đuổi quái. Hunter phải để Mover đóng lệnh đó
// (Mover::tick); không thì lệnh treo mãi, bộ não không cho Survival tới lượt và bot nằm chết luôn. Săn cho nhiệm vụ thì chết là bỏ
// mục tiêu nên không treo; farm theo bãi (area >= 0) giữ mục tiêu.
static void death_while_chasing(int area){
    const auto name=" (area="+std::to_string(area)+")";
    Fight f({1},false);
    g::HuntGoal goal{38,2204,5,0,0,"200"};goal.area=area;
    check(f.h->hunt(goal),"nhận mục tiêu"+name);
    // Quái trong bãi (300,300 bán kính 100), bot cách 220: ngoài tầm đánh 140.
    f.w.receiver.world.population.monsters[101]->set(6,300);f.w.receiver.world.character.role.set(14,I(520));
    f.m.walk=true;
    for(int i=0;i<4&&f.m.goals.empty();++i)f.w.tick(*f.h);
    check(f.m.goals.size()==1&&f.m.goals[0].why.find("actor=101")!=std::string::npos&&f.h->status().busy,"đang đuổi quái"+name);
    f.w.receiver.world.character.role.set(16,I(0));
    const auto before=f.m.ticks;
    f.w.tick(*f.h,5000);   // quá cả decision_ms lẫn vòng 0,2 giây
    check(f.m.ticks==before+1,"chết giữa đường: vẫn tick Mover để đóng lệnh đi"+name);
    f.m.walk=false;        // Mover đã đóng lệnh
    for(int i=0;i<3;++i)check(f.w.tick(*f.h,5000)!=c::TickResult::failed,"chờ hồi sinh"+name);
    check(!f.h->status().busy&&f.m.goals.size()==1&&f.w.frames.empty(),"lệnh đi đã đóng: không bận, không đi, không đánh"+name);
}
// Ca nghiệm thu chung (moc-qa/ca/nt-chung, 24/12): dừng giữa đường cách quái 59 (tầm 80), đánh ngay thì server trả
// ack 2 vì server dừng role ở nhịp storyboard gần nhất; bot vào lại game. Client chỉ báo lỗi, không đăng nhập lại.
static void out_of_range(){
    Fight f({1,194},true);
    check(f.cast()==194,"gửi đòn");
    f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(2)}}});
    const auto r=f.w.tick(*f.h,10);
    check(r!=c::TickResult::failed,"ack 2: không dừng săn");
    f.m.walk=true;
    const auto sent=f.w.frames.size();
    for(int i=0;i<4&&f.m.goals.empty();++i)f.w.tick(*f.h);
    check(f.m.goals.size()==1&&f.m.goals[0].why.find("resync=1")!=std::string::npos,"ack 2: đi một chặng tới quái");
    check(f.m.goals[0].at.x==360&&f.m.goals[0].at.y==300,"điểm trong tầm quá gần (24 <= sai số 40): đi tới chỗ quái");
    check(f.w.frames.size()==sent,"chưa đi lại thì không đánh lại");
    const auto cancels=f.m.cancels;
    for(int i=0;i<3;++i)f.w.tick(*f.h,200);
    check(f.m.cancels==cancels&&f.m.goals.size()==1,"chặng đồng bộ đi hết, không dừng hay đổi đích giữa đường");
    auto& role=f.w.receiver.world.character.role;role.set(13,360);role.set(14,300);
    f.m.walk=false;
    check(f.cast()==194,"tới nơi thì đánh lại");
}
// #496: ack 2 mãi (server không trả chỗ đứng nào mới) thì quá hunt_reject_limit lần liền bỏ con đó, đánh con khác; không dừng bộ não.
static void out_of_range_forever(){
    Fight f({1,194},true,R"("hunt_reject_limit":2)");auto& mobs=f.w.receiver.world.population.monsters;
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    std::set<I> tried;
    for(int i=0;i<9;++i){
        const auto before=casts(f.w);
        for(int k=0;k<40&&casts(f.w)==before;++k){
            check(f.w.tick(*f.h)!=c::TickResult::failed,"ack 2 lần "+std::to_string(i)+": không dừng");
            if(!f.m.goals.empty()){   // Mover đưa tới nơi ngay
                auto& role=f.w.receiver.world.character.role;
                role.set(13,f.m.goals.back().at.x);role.set(14,f.m.goals.back().at.y);f.m.goals.clear();
            }
        }
        if(casts(f.w)==before)break;
        const auto row=s::decode_message(f.w.schema,"c2_g_use_skill",f.w.frames.back().body,{1});check(bool(row),"gói đánh");
        for(const auto& [tag,value]:*row)if(tag==3)tried.insert(std::get<I>(value.data));
        ack(f,2);check(f.w.tick(*f.h,10)!=c::TickResult::failed,"ack 2 không dừng săn");
        if(i==0)mobs[102]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(102)}},{6,{I(240)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
    }
    std::cout.rdbuf(old);
    check(casts(f.w)>3&&tried.size()==2,"quá trần thì đổi sang con khác, đã thử "+std::to_string(tried.size())+" con\n"+out.str());
}
// Ca thử hái vật (moc-qa/ca/hai-vat, 24/12): quái 2218 khống chế bot, server trả ack 12 rồi bot vào lại game. Client chỉ
// báo lỗi và đánh tiếp khi hết khống chế (KTTCPSkilManager.cs:201-202).
static void locked(){
    Fight f({1,194},true,R"("hunt_reject_limit":2)");
    check(f.cast()==194,"gửi đòn");
    for(int i=0;i<5;++i){   // khống chế lâu hơn hunt_reject_limit lần từ chối
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(12)}}});
        const auto r=f.w.tick(*f.h,10);
        check(r!=c::TickResult::failed,"ack 12: không dừng săn");
        check(f.cast()!=0,"hết nhịp chờ: đánh lại");
    }
}
// #239, ca thật 25/12/2026 12:00 (worker.log 341835-341878, bots.sqlite.trace/ktt6d567c2.fault.log 192-253): bot
// ktt6d567c2 (Đoàn Thị, kỹ năng 226 bắn đạn 141 bay thẳng, không đuổi mục tiêu) đánh quái 2204 actor 2130773323 trúng
// 99 (máu 615 -> 516). Đòn thứ hai 12:00:12.291: server tạo đạn của bot (45012), phát động tác (45010), ACK (45009)
// lúc 12:00:12.422, rồi không có nổ (45013) hay trúng (45022) nào của đạn đó: đạn bay hụt, server im lặng. Bot
// ktt6d56109 đánh cùng con quái mỗi 2 giây (trúng 38, 40...). Cũ: chờ hết reply_ms 15 s, đóng indeterminate, cách ly.
static void bullet_missed_239(){
    Fight f({1,194},true);
    f.h=g::combat::make_hunter(minh(),{f.m});f.h->set_behavior_config(fixture::behavior());   // decision 750, reply 15000
    check(f.h->hunt({38,2204,15,0,0,"137"}),"nhận nhiệm vụ 137");
    auto& mobs=f.w.receiver.world.population.monsters;
    mobs[101]->set(9,I(615));
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    check(f.cast()==194,"đòn đầu");
    ack(f);f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(99)}},{5,{I(516)}}});
    f.w.tick(*f.h,10);
    check(phases(f.w,c::RequestPhase::confirmed)==1,"đòn đầu trúng 99, máu 516");
    check(f.cast()==194,"đòn thứ hai");
    // Thứ tự gói như fault.log 251-253: đạn của bot (CasterID 17, bay thẳng 505 px với tốc 650), động tác, ACK 19.
    f.w.message(*f.h,45012,"g2_c_create_bullet",{{1,{I(7001)}},{2,{I(141)}},{3,{I(300)}},{4,{I(300)}},{5,{I(805)}},
        {6,{I(300)}},{7,{I(-1)}},{8,{I(650)}},{9,{505.0}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
    f.w.message(*f.h,45010,"g2_c_use_skill",{{1,{I(17)}},{2,{I(194)}},{3,{I(101)}}});
    ack(f);
    // Bot kia (role 99) đánh cùng con quái: đạn của nó nổ, nó trúng, máu quái giảm. Không có gì cho đạn 7001.
    c::TickResult r=c::TickResult::working;I hp=516;
    for(int i=0;i<80&&f.w.finished.size()<2&&r!=c::TickResult::failed;++i){
        if(i%8==4){
            f.w.message(*f.h,45013,"g2_c_bullet_explode",{{1,{I(8000+i)}},{2,{I(89)}},{3,{I(360)}},{4,{I(300)}},{6,{I(101)}}});
            hp-=38;f.w.message(*f.h,45014,"skill_result",{{1,{I(99)}},{2,{I(101)}},{3,{I(4)}},{4,{I(38)}},{5,{hp}}});
        }
        r=f.w.tick(*f.h,250);
    }
    const auto settled=f.w.now;
    const auto next=f.cast();
    std::cout.rdbuf(old);
    const auto log=out.str();
    check(r!=c::TickResult::failed&&phases(f.w,c::RequestPhase::indeterminate)==0,"đạn hụt: không cách ly bot\n"+log);
    check(phases(f.w,c::RequestPhase::rejected)==1,"đạn hụt: đóng rejected (không có hiệu lực)\n"+log);
    check(log.find("main-step=REJECTED task=137 kind=hunt-cast ack=19 no-effect=bullet-missed")!=std::string::npos&&
          log.find("main-hunt=NO-EFFECT skill=194 actor=101 reason=bullet-missed target=alive")!=std::string::npos,
          "log ghi rõ đạn bay hụt (phân biệt với mất gói)\n"+log);
    check(next==194,"đánh tiếp như người chơi thật, không đăng nhập lại\n"+log);
    const auto at=log.rfind("main-step=QUEUED");
    check(at!=std::string::npos&&log.find("actor=101",at)!=std::string::npos,"quái vẫn mất máu (bot kia đang đánh): đánh tiếp con này");
    check(settled<20000,"không phải chờ hết reply_ms: đóng sau khi đạn bay hết đường");
}
// #239: đòn không có đạn (hoặc đạn đuổi mục tiêu) được nhận mà tới hạn không có kết quả, quái không mất máu: rejected,
// đổi mục tiêu như client đánh hụt mà máu quái không đổi. Quái bị bot khác kết liễu rồi server xóa khỏi tầm nhìn:
// rejected target-dead, chọn con khác.
static void no_effect_239(){
    {
        Fight f({1,194},true);
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        const auto first=f.cast();ack(f);
        f.w.receiver.world.population.monsters[102]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(102)}},{6,{I(330)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
        for(int i=0;i<10&&f.w.finished.empty();++i)f.w.tick(*f.h);
        const auto second=f.cast();
        std::cout.rdbuf(old);
        const auto log=out.str();const auto at=log.rfind("main-step=QUEUED");
        check(first==194&&second==194&&phases(f.w,c::RequestPhase::rejected)==1&&phases(f.w,c::RequestPhase::indeterminate)==0,
              "không kết quả sau ACK 19: rejected\n"+log);
        check(log.find("reason=no-hit target=alive")!=std::string::npos,"lý do no-hit\n"+log);
        check(at!=std::string::npos&&log.find("actor=102",at)!=std::string::npos,"máu quái không đổi: đổi mục tiêu\n"+log);
    }
    {
        Fight f({1,194},true);
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        check(f.cast()==194,"gửi đòn");ack(f);
        f.w.message(*f.h,45014,"skill_result",{{1,{I(99)}},{2,{I(101)}},{3,{I(4)}},{4,{I(320)}},{5,{I(0)}}});
        f.w.receiver.world.population.monsters.erase(101);
        f.w.receiver.world.population.monsters[102]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(102)}},{6,{I(330)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
        f.w.message(*f.h,45013,"g2_c_bullet_explode",{{1,{I(9)}},{6,{I(101)}}});   // gói bất kỳ sau khi quái bị xóa
        c::TickResult r=c::TickResult::working;
        for(int i=0;i<4&&f.w.finished.empty();++i)r=f.w.tick(*f.h);
        const auto next=f.cast();
        std::cout.rdbuf(old);
        const auto log=out.str();const auto at=log.rfind("main-step=QUEUED");
        check(r!=c::TickResult::failed&&phases(f.w,c::RequestPhase::rejected)==1&&
              log.find("ack=19 target-dead=1")!=std::string::npos,"bot khác kết liễu, quái bị xóa: rejected trước hạn\n"+log);
        check(next==194&&at!=std::string::npos&&log.find("actor=102",at)!=std::string::npos,"chọn con khác\n"+log);
    }
}
// #267, ca thật 25/12/2026 20:26 (ktt3f74187, kỹ năng 59, đạn 39 bay thẳng tốc 650): đòn nhắm 101, 0,44 s sau server báo
// sát thương vào quái khác. Cũ: đứng chờ hết reply_ms 15 s. Mới: đạn hết đường bay thì đánh tiếp, trong 3 s từ lúc ra đòn.
static void bullet(Fight& f,I id,I length,I target=-1,I speed=650,double life=0){
    f.w.message(*f.h,45012,"g2_c_create_bullet",{{1,{id}},{2,{I(39)}},{3,{I(300)}},{4,{I(300)}},{5,{I(300)+length}},
        {6,{I(300)}},{7,{target}},{8,{speed}},{9,{life}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
}
static void hit_other_267(){
    auto start=[](Fight& f){
        f.h=g::combat::make_hunter(minh(),{f.m});f.h->set_behavior_config(fixture::behavior());   // decision 750, reply 15000
        check(f.h->hunt({38,2204,15,0,0,"168"}),"nhận nhiệm vụ 168");
        f.w.receiver.world.population.monsters[555]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(555)}},{6,{I(330)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2205)}},{12,{I(2)}}});
        check(f.cast()==194,"ra đòn");
    };
    // Chạy tới khi đòn được đóng hoặc hết ms; trả thời gian đã trôi.
    auto settle=[](Fight& f,std::uint64_t ms){
        const auto from=f.w.now;
        while(f.w.finished.empty()&&f.w.now-from<ms)check(f.w.tick(*f.h,50)!=c::TickResult::failed,"không cách ly bot");
        return f.w.now-from;
    };
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    struct Restore{std::streambuf* b;~Restore(){std::cout.rdbuf(b);}} restore{old};
    {   // Đạn trúng quái khác: đóng rejected rồi ra đòn kế trong 3 s từ lúc ra đòn (tầm xa nhất 520, tốc 650: bay 0,8 s).
        Fight f({1,194},true);start(f);const auto cast_at=f.w.now;
        f.w.now+=100;bullet(f,7001,520);ack(f);f.w.tick(*f.h,340);hit(f,17,555);
        settle(f,14000);
        check(phases(f.w,c::RequestPhase::rejected)==1&&phases(f.w,c::RequestPhase::indeterminate)==0,"đóng rejected\n"+out.str());
        check(out.str().find("main-hunt=NO-EFFECT skill=194 actor=101 reason=hit-other-target target=alive")!=std::string::npos,"log lý do");
        while(casts(f.w)<2&&f.w.now-cast_at<15000)f.w.tick(*f.h,50);
        check(casts(f.w)==2&&f.w.now-cast_at<=3000,"đòn kế sau "+std::to_string(f.w.now-cast_at)+" ms");
    }
    {   // Đạn xuyên: trúng quái khác trước, rồi mới trúng mục tiêu ở cuối đường bay: vẫn là trúng.
        Fight f({1,194},true);start(f);
        bullet(f,7002,520);ack(f);f.w.tick(*f.h,200);hit(f,17,555);
        for(int i=0;i<12;++i)f.w.tick(*f.h,50);
        check(f.w.finished.empty(),"đạn còn bay: chưa kết luận");
        hit(f);f.w.tick(*f.h,10);
        check(phases(f.w,c::RequestPhase::confirmed)==1&&phases(f.w,c::RequestPhase::rejected)==0,"đạn xuyên: xác nhận trúng");
    }
    {   // Nhiều đợt đạn, nhịp dài nhất 0,5 s: đợt đầu trúng quái khác, đợt sau trúng mục tiêu.
        Fight f({1,194},true);start(f);
        bullet(f,7003,65);ack(f);f.w.tick(*f.h,100);hit(f,17,555);          // đạn đầu bay 0,1 s
        for(int i=0;i<8;++i)f.w.tick(*f.h,50);
        bullet(f,7004,520);                                                  // đợt sau, bay 0,8 s
        for(int i=0;i<16;++i)f.w.tick(*f.h,50);
        check(f.w.finished.empty(),"đợt đạn sau còn bay: chưa kết luận");
        hit(f);f.w.tick(*f.h,10);
        check(phases(f.w,c::RequestPhase::confirmed)==1&&phases(f.w,c::RequestPhase::rejected)==0,"đợt đạn sau: xác nhận trúng");
    }
    {   // Đạn đuổi mục tiêu: server giữ tối đa 5 s. Còn trong hạn thì chờ, hết hạn thì kết luận, không chờ đủ 15 s.
        Fight f({1,194},true);start(f);
        bullet(f,7005,0,101);ack(f);f.w.tick(*f.h,200);hit(f,17,555);
        const auto waited=settle(f,14000);
        check(phases(f.w,c::RequestPhase::rejected)==1&&waited>=5000&&waited<=6500,"đạn đuổi: chờ "+std::to_string(waited)+" ms");
    }
    {   // Đạn đứng yên (tốc 0): hạn là LifeTime của gói; không có LifeTime thì không biết, chờ tới hạn như cũ.
        for(const double life:{0.5,0.0}){
            Fight f({1,194},true);start(f);
            bullet(f,7006,0,-1,0,life);ack(f);f.w.tick(*f.h,100);hit(f,17,555);
            const auto waited=settle(f,16000);
            check(phases(f.w,c::RequestPhase::rejected)==1&&(waited<2500)==(life>0),"đạn đứng yên: chờ "+std::to_string(waited)+" ms");
        }
    }
    {   // Đòn cận chiến không có đạn: chờ death_settle_ms sau kết quả cuối.
        Fight f({1,194},true);start(f);
        ack(f);f.w.tick(*f.h,100);hit(f,17,555);
        const auto waited=settle(f,14000);
        check(phases(f.w,c::RequestPhase::rejected)==1&&waited>=1900&&waited<=2500,"cận chiến: chờ "+std::to_string(waited)+" ms");
    }
}
// #247, ca thật 25/12/2026 15:47 (bots.sqlite.trace/ktt9f917c63.fault.log): mỗi đòn 8 trúng để lại độc nhỏ, sau đó cứ
// 500 ms server gửi một 45022 dài 17 byte: loại 4 (Normal), sát thương 0, máu 1164 không đổi. Nhịp thứ ba tới 22 ms sau
// khi gửi đòn kế, trước ACK; bot coi là "invalid hit outcome" và bị cách ly.
static void result(Fight& f,I kind,I amount,I hp){
    f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{kind}},{4,{amount}},{5,{hp}}});
}
static void poison_tick_247(){
    {   // Nhịp độc trước ACK, giữa ACK và đòn trúng: đòn vẫn được xác nhận bằng chính kết quả của nó.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        result(f,4,0,320);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&f.w.finished.empty(),"nhịp độc trước ACK: chờ tiếp, không cách ly");
        ack(f);result(f,4,0,320);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&f.w.finished.empty(),"nhịp độc không xác nhận thay đòn đang chờ");
        hit(f);result(f,4,0,272);f.w.tick(*f.h,10);
        check(phases(f.w,c::RequestPhase::confirmed)==1&&phases(f.w,c::RequestPhase::indeterminate)==0,"đòn trúng được xác nhận");
        check(f.cast()==194,"đánh tiếp");
    }
    {   // Server từ chối đòn mới trong lúc quái còn dính độc: vẫn là từ chối, không phải mâu thuẫn.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");
        result(f,4,0,320);ack(f,7);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&phases(f.w,c::RequestPhase::rejected)==1,"nhịp độc cùng ACK từ chối: rejected");
    }
    {   // Đòn hụt, chỉ có nhịp độc tới quá hạn: đóng no-hit như #239, không cách ly.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");ack(f);
        f.w.now+=4000;result(f,4,0,320);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&phases(f.w,c::RequestPhase::rejected)==1,"nhịp độc sau hạn không làm hỏng biên nhận");
    }
    {   // Cùng khung: đòn chí mạng kết liễu và nhịp độc 0, máu đọc lúc gửi là 0.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");ack(f);
        result(f,5,320,0);result(f,4,0,0);f.w.tick(*f.h,10);
        check(phases(f.w,c::RequestPhase::confirmed)==1,"nhịp độc 0 lên quái vừa chết: đòn kết liễu vẫn xác nhận");
    }
    // Kết quả server không bao giờ gửi vẫn bị phát hiện, log và nhật ký ghi đủ loại đòn, sát thương, máu.
    struct Bad{I kind,amount,hp;const char* log;};
    for(const auto& b:{Bad{5,0,300,"hit-kind=5 damage=0 hp=300"},
                       Bad{4,-3,300,"hit-kind=4 damage=-3 hp=300"},Bad{1,7,300,"hit-kind=1 damage=7 hp=300"}}){
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");ack(f);
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        result(f,b.kind,b.amount,b.hp);
        const auto r=f.w.tick(*f.h,10);
        std::cout.rdbuf(old);
        check(r!=c::TickResult::failed&&phases(f.w,c::RequestPhase::indeterminate)==1&&phases(f.w,c::RequestPhase::confirmed)==0,std::string("vẫn là mâu thuẫn: ")+b.log);
        check(out.str().find(std::string("main-hunt=AMBIGUOUS task=200 actor=101 ack=19 skill=194 ")+b.log+
              " hp-before=320 reason=invalid hit outcome")!=std::string::npos,"log đủ loại đòn, sát thương, máu\n"+out.str());
    }
    {   // Trúng lần hai vào quái đã chết: mâu thuẫn, log cả kết quả đã nhận trước đó.
        Fight f({1,194},true);check(f.cast()==194,"gửi đòn");ack(f);
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        result(f,4,320,0);result(f,4,5,10);
        const auto r=f.w.tick(*f.h,10);
        std::cout.rdbuf(old);
        check(r!=c::TickResult::failed&&phases(f.w,c::RequestPhase::confirmed)==0&&out.str().find("hit-kind=4 damage=5 hp=10 accepted-hit-kind=4 accepted-damage=320 accepted-hp=0")
              !=std::string::npos,"trúng sau khi chết: vẫn mâu thuẫn, đủ hai kết quả\n"+out.str());
    }
}
// #271, ca thật 25/12/2026 20:45:41 (bots.sqlite.trace/ktt3f74187.fault.log): kỹ năng 59 có độc, đạn 39. Các 45022 có độc
// tới lúc 40.610, 41.112, 41.621; đòn mới gửi lúc 41.618, ACK 12 (bị khống chế) lúc 41.680. Dòng 41.621 tới 3 ms sau khi
// gửi nên không thể là kết quả của đòn đó; bot coi là "denial contradicts server action/hit" và bị cách ly.
static void series(Fight& f,I state,bool on,I target=101){
    f.w.message(*f.h,45021,"g2_c_sprite_series_state",{{1,{target}},{2,{state}},{3,{3.0}},{4,{I(on?1:0)}}});
}
static void burst(Fight& f,I id,I target,double delay){
    f.w.message(*f.h,45013,"g2_c_bullet_explode",{{1,{id}},{2,{I(39)}},{3,{I(360)}},{4,{I(300)}},{5,{delay}},{6,{target}}});
}
// Một 45022 có nhiều dòng cho cùng quái 101: {loại, sát thương, máu}.
static void results(Fight& f,const std::vector<std::array<I,3>>& rows){
    s::List list;
    for(const auto& [kind,amount,hp]:rows)
        list.push_back({s::Object{{1,{I(17)}},{2,{I(101)}},{3,{kind}},{4,{amount}},{5,{hp}}}});
    f.w.message(*f.h,45022,"results",{{1,{list}}});
}
static void earlier_damage_271(){
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    struct Restore{std::streambuf* b;~Restore(){std::cout.rdbuf(b);}} restore{old};
    auto start=[&](Fight& f,bool poisoned=true){
        f.h=g::combat::make_hunter(minh(),{f.m});f.h->set_behavior_config(fixture::behavior());   // decision 750, reply 15000
        check(f.h->hunt({38,2204,15,0,0,"171"}),"nhận nhiệm vụ 171");
        f.w.receiver.world.population.monsters[555]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(555)}},{6,{I(330)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2205)}},{12,{I(2)}}});
        if(poisoned){series(f,21,true);result(f,4,7,313);f.w.now+=500;result(f,4,7,306);}
        check(f.cast()==194,"ra đòn");out.str("");
    };
    auto run=[](Fight& f,std::uint64_t ms){
        for(const auto end=f.w.now+ms;f.w.now<end&&f.w.finished.empty();)
            check(f.w.tick(*f.h,50)!=c::TickResult::failed,"không cách ly bot");
    };
    auto n=[](Fight& f,c::RequestPhase p){return phases(f.w,p);};
    using P=c::RequestPhase;
    for(const bool known:{true,false}){   // từ chối vì bị khống chế, cùng lúc độc của đòn trước trừ máu
        Fight f({1,194},true);start(f,known);
        f.w.now+=3;result(f,4,7,299);f.w.now+=59;ack(f,12);result(f,4,7,292);
        check(f.w.tick(*f.h,1)!=c::TickResult::failed&&n(f,P::rejected)==1&&n(f,P::indeterminate)==0&&n(f,P::confirmed)==0,
              "bị khống chế kèm nhịp độc: rejected\n"+out.str());
        check(out.str().find("main-hunt=LOCKED actor=101 ack=12")!=std::string::npos,"log LOCKED");
        check(f.cast()==194,"hết khống chế: đánh tiếp");
    }
    {   // Đạn của đòn đang bay: nhịp độc không phải kết quả. Đạn nổ vào quái (45013 tới trước 45012), hết Delay mới tính.
        Fight f({1,194},true);start(f);
        burst(f,8001,101,0.4);bullet(f,8001,520);ack(f);f.w.tick(*f.h,100);
        result(f,4,7,299);f.w.tick(*f.h,10);
        check(f.w.finished.empty(),"nhịp độc trước lúc đạn trừ máu: chưa xác nhận");
        f.w.tick(*f.h,400);result(f,4,35,264);f.w.tick(*f.h,10);
        check(n(f,P::confirmed)==1&&out.str().find("amount=35 hp=264")!=std::string::npos&&out.str().find("amount=7")==std::string::npos,
              "xác nhận bằng kết quả của chính đòn\n"+out.str());
    }
    {   // Đạn bay hụt, chỉ có nhịp độc: không ghi HIT, kết luận bullet-missed như #239.
        Fight f({1,194},true);start(f);
        bullet(f,8002,520);ack(f);
        for(int i=0;i<8&&f.w.finished.empty();++i){result(f,4,7,299-7*i);run(f,500);}
        check(n(f,P::rejected)==1&&n(f,P::confirmed)==0&&out.str().find("reason=bullet-missed")!=std::string::npos,"đạn hụt\n"+out.str());
    }
    {   // Đạn nổ vào quái mà server không báo kết quả nào: kết luận sau 2 s, không chờ hết 15 s.
        Fight f({1,194},true);start(f,false);
        burst(f,8003,101,0.1);bullet(f,8003,520);ack(f);const auto from=f.w.now;run(f,14000);
        check(n(f,P::rejected)==1&&f.w.now-from<=3500&&out.str().find("reason=exploded-no-hit")!=std::string::npos,"nổ không kết quả\n"+out.str());
    }
    {   // Quái khác còn dính độc của đòn trước: không phải "đòn trúng quái khác", không kéo dài lúc chờ.
        Fight f({1,194},true);series(f,21,true,555);start(f,false);series(f,21,true,555);
        bullet(f,8004,520);ack(f);const auto from=f.w.now;
        for(int i=0;i<20&&f.w.finished.empty();++i){hit(f,17,555);run(f,500);}
        check(n(f,P::rejected)==1&&f.w.now-from<=3500&&out.str().find("reason=bullet-missed")!=std::string::npos,"độc ở quái khác\n"+out.str());
    }
    {   // Cận chiến, quái đang trúng độc: chỉ thấy nhịp độc (kể cả hai nhịp dồn) thì không ghi HIT, sau 2 s đánh tiếp.
        Fight f({1,194},true);start(f);ack(f);const auto from=f.w.now;
        result(f,4,7,299);run(f,500);result(f,4,14,285);run(f,14000);
        check(n(f,P::rejected)==1&&n(f,P::confirmed)==0&&f.w.now-from<=2600&&
              out.str().find("reason=earlier-damage-only")!=std::string::npos,"cận chiến chỉ có độc\n"+out.str());
    }
    for(const auto& [kind,amount]:std::vector<std::pair<I,I>>{{4,30},{5,9},{1,0}}){   // cận chiến: trúng thật, chí mạng, né
        Fight f({1,194},true);start(f);ack(f);result(f,kind,amount,280);f.w.tick(*f.h,10);
        check(n(f,P::confirmed)==1,"kết quả của chính đòn, loại "+std::to_string(kind));
    }
    {   // Hết độc (server xóa trạng thái): đòn nhỏ bằng nhịp độc cũ vẫn là đòn trúng.
        Fight f({1,194},true);start(f);ack(f);series(f,21,false);result(f,4,7,280);f.w.tick(*f.h,10);
        check(n(f,P::confirmed)==1,"hết độc");
    }
    {   // Kỹ năng đánh nhiều đợt không có độc: các đợt sau của đòn trước không làm đòn mới bị bỏ qua.
        Fight f({1,194},true);
        result(f,4,48,300);f.w.now+=500;result(f,4,48,252);
        check(f.cast()==194,"ra đòn");ack(f);result(f,4,48,204);f.w.tick(*f.h,10);
        check(n(f,P::confirmed)==1,"nhiều đợt, không độc");
    }
    {   // Độc của đòn trước giết quái trong lúc đòn mới chờ: tính là quái mình hạ, không ghi đòn mới trúng.
        Fight f({1,194},true);start(f);bullet(f,8005,520);ack(f);result(f,4,7,0);f.w.tick(*f.h,10);
        check(n(f,P::rejected)==1&&n(f,P::confirmed)==0&&
              out.str().find("main-hunt=KILLED-BY-EARLIER-CAST task=171 target=101 kills=1")!=std::string::npos,"độc giết quái\n"+out.str());
    }
    // Ca thật 25/12/2026 22:51:36 (ktt3f74187, chiêu 59, quái 2130775388): đạn trừ máu sau 0,17 s, rồi một 45022 có hai dòng
    // cho cùng quái: nhịp độc 8 máu (loại 4) đứng trước, né (loại 1) đứng sau. Bot từng ghi "HIT amount=8 hp=1117".
    auto land=[&](Fight& f,int bullets=1){
        start(f);result(f,4,8,298);f.w.now+=87;ack(f);
        for(int i=0;i<bullets;++i){burst(f,8100+i,101,0.17);bullet(f,8100+i,520);}
        f.w.tick(*f.h,345);check(f.w.finished.empty(),"chưa có kết quả của đòn");
    };
    using Rows=std::vector<std::array<I,3>>;
    for(const auto& rows:{Rows{{4,8,290},{1,0,290}},Rows{{1,0,290},{4,8,290}},Rows{{4,40,290},{1,0,290}},Rows{{4,8,290},{2,0,290}}}){
        Fight f({1,194},true);land(f);results(f,rows);f.w.tick(*f.h,1);
        check(n(f,P::confirmed)==1&&out.str().find("amount=0 hp=290")!=std::string::npos&&
              out.str().find("amount=8")==std::string::npos&&out.str().find("amount=40")==std::string::npos,
              "nhịp độc kèm né: đòn này né, không phụ thuộc độ lớn hay thứ tự\n"+out.str());
        check(f.cast()==194,"đánh tiếp");
    }
    {   // Cùng ca, hai dòng nằm ở hai gói tới trước khi bot kết luận.
        Fight f({1,194},true);land(f);result(f,4,8,290);result(f,1,0,290);f.w.tick(*f.h,1);
        check(n(f,P::confirmed)==1&&out.str().find("amount=0 hp=290")!=std::string::npos,"hai gói liền nhau\n"+out.str());
    }
    {   // Hết độc ngay trước lần gửi: nhịp cuối vẫn là độc.
        Fight f({1,194},true);land(f);series(f,21,false);results(f,{{4,8,290},{1,0,290}});f.w.tick(*f.h,1);
        check(n(f,P::confirmed)==1&&out.str().find("amount=0 hp=290")!=std::string::npos,"vừa hết độc\n"+out.str());
    }
    {   // Chí mạng kèm nhịp độc: ghi đúng sát thương chí mạng. Quái chết cùng lần gửi thì cả hai dòng có máu 0, không mâu thuẫn.
        Fight f({1,194},true);land(f);results(f,{{4,8,200},{5,90,200}});f.w.tick(*f.h,1);
        check(n(f,P::confirmed)==1&&out.str().find("amount=90 hp=200")!=std::string::npos,"chí mạng kèm độc\n"+out.str());
        Fight k({1,194},true);land(k);results(k,{{4,8,0},{5,290,0}});k.w.tick(*k.h,1);
        check(n(k,P::confirmed)==1&&out.str().find("amount=290 hp=0")!=std::string::npos&&
              out.str().find("AMBIGUOUS")==std::string::npos,"chí mạng giết quái kèm độc\n"+out.str());
    }
    for(const auto& rows:{Rows{{4,8,0},{1,0,0}},Rows{{1,0,0},{4,8,0}}}){   // độc giết quái, đòn mới né: không ghi đòn mới trúng
        Fight f({1,194},true);land(f);results(f,rows);f.w.tick(*f.h,1);
        check(n(f,P::confirmed)==0&&n(f,P::rejected)==1&&
              out.str().find("main-hunt=KILLED-BY-EARLIER-CAST")!=std::string::npos,"độc giết quái kèm né\n"+out.str());
    }
    {   // Hai đạn cùng nổ vào quái: một trúng, một né. Gói không đủ để tách độc khỏi đạn trúng, vẫn là đòn trúng.
        Fight f({1,194},true);land(f,2);results(f,{{4,60,230},{1,0,230}});f.w.tick(*f.h,1);
        check(n(f,P::confirmed)==1&&out.str().find("amount=60 hp=230")!=std::string::npos,"nhiều đạn\n"+out.str());
    }
    {   // Quái không trúng độc: không bỏ dòng Normal.
        Fight f({1,194},true);start(f,false);ack(f);burst(f,8200,101,0.1);bullet(f,8200,520);f.w.tick(*f.h,345);
        results(f,{{4,60,230},{1,0,230}});f.w.tick(*f.h,1);
        check(n(f,P::confirmed)==1&&out.str().find("amount=60 hp=230")!=std::string::npos,"không độc\n"+out.str());
    }
    {   // Mâu thuẫn thật: server từ chối mà lại báo mình ra chiêu (45010). Vẫn bị phát hiện, log đủ, bot đánh tiếp.
        Fight f({1,194},true);start(f);
        result(f,4,7,299);
        f.w.message(*f.h,45010,"g2_c_use_skill",{{1,{I(17)}},{2,{I(1)}},{3,{I(194)}},{4,{I(300)}},{5,{I(300)}},{6,{false}}});
        ack(f,12);
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&n(f,P::indeterminate)==1&&n(f,P::confirmed)==0,"mâu thuẫn thật");
        check(out.str().find("main-hunt=AMBIGUOUS task=171 actor=101 ack=12 skill=194 hit-kind=4 damage=7 hp=299 hp-before=")!=std::string::npos&&
              out.str().find("reason=denial contradicts server action")!=std::string::npos&&
              out.str().find("main-hunt=RECONCILED skill=194 actor=101 outcome=unknown")!=std::string::npos,"log mâu thuẫn\n"+out.str());
        check(f.cast()==194,"đánh tiếp");
    }
}
// #249, ca thật 25/12/2026 16:04 (bot ktt3132d03, nhiệm vụ 141, map 38, quái 2026): bot đứng ở (3119,4383) cạnh quái
// hơn 45 phút, log "no reachable hunt approach". Quái dừng trong ô bị chặn của dải đá phía trên bên trái. Lưới dưới là
// trích nguyên Obs.txt map 38 từ ô (134,212), 31x31 ô, mỗi dòng một hàng y; tọa độ thử = tọa độ thật trừ (2680,4240).
// Vị trí quái (2936,4563) ước từ video của ticket vì log cũ không ghi tọa độ quái.
static const char* const rock_249[31]={
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    ".....................###.......",
    ".....................###.......",
    ".....................###.......",
    "...............................",
    "...............................",
    "...............................",
    "....######.....................",
    "....########...................",
    "....#########..................",
    "....############...............",
    "....###########################",
    ".....##########################",
    ".......########################",
    ".........######################",
    "...........####################",
    "...........................####",
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    "...............................",
    "..............................."};
static std::shared_ptr<Data> rock_map(){
    auto d=minh();auto& m=d->maps[38];
    for(int y=0;y<31;++y)for(int x=0;x<31;++x)m.walkable[std::size_t(x)*m.rows+y]=rock_249[y][x]=='.'?1:0;
    d->skill_list[199].require_level=0;   // tầm 520 như kỹ năng 21 bot đang dùng
    d->monsters[0].areas={{{560,560},100,5}};
    return d;
}
static constexpr I hero_x=3119-2680,hero_y=4383-4240,rock_x=2936-2680,rock_y=4563-4240;
static void put(World& w,I id,I x,I y){
    w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{id}},{6,{x}},{7,{y}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
}
struct Rock : Fight {
    std::ostringstream out;std::streambuf* old;
    explicit Rock(std::vector<int> learned,bool route=true):Fight(learned,true){
        m.accept=route;h=hunter(rock_map(),m);check(h->hunt({38,2204,5,0,0,"200"}),"nhận mục tiêu");
        stand(hero_x,hero_y);put(w,101,rock_x,rock_y);
        old=std::cout.rdbuf(out.rdbuf());
    }
    ~Rock(){std::cout.rdbuf(old);}
    void stand(I x,I y){w.receiver.world.character.role.set(13,x);w.receiver.world.character.role.set(14,y);}
    bool logged(const std::string& part)const{return out.str().find(part)!=std::string::npos;}
    // Số giây tới khi điều kiện đúng, tối đa limit giây.
    template<class F> double wait(F&& done,double limit=60){
        const auto from=w.now;
        while(!done()&&double(w.now-from)/1000<limit)check(w.tick(*h)!=c::TickResult::failed,"không dừng hẳn\n"+out.str());
        return double(w.now-from)/1000;
    }
};
static void rock_249_case(){
    {   // Đúng ca thật: quái trong tầm, đường thẳng chỉ chạm khối đá chứa quái. Đánh tại chỗ như client, log đủ tọa độ.
        Rock f({1,199});
        check(f.cast()==199,"quái trong ô bị chặn, trong tầm: đánh ngay\n"+f.out.str());
        check(f.logged("main-hunt=DIRECT actor=101 monster=2204 map=38 x=256 y=323 hero-x=439 hero-y=143 distance=256 blocked-cell=1 task=200"),
              "log mã quái, vị trí quái và bot\n"+f.out.str());
        ack(f);hit(f);f.w.tick(*f.h,10);
        check(phases(f.w,c::RequestPhase::confirmed)==1&&f.cast()==199,"trúng thì đánh tiếp");
    }
    {   // Đòn bay hụt vì khối đá: không bắn mãi một con, bỏ có thời hạn rồi đánh con khác.
        Rock f({1,199});check(f.cast()==199,"đòn đầu");
        ack(f);
        check(f.wait([&]{return f.logged("main-hunt=UNREACHABLE actor=101");})<5,"đòn hụt: bỏ quái 101\n"+f.out.str());
        check(f.logged("blocked-cell=1 retry-ms=3000 task=200 reason=no-effect:"),"log lý do và hạn thử lại\n"+f.out.str());
        put(f.w,102,hero_x+60,hero_y);
        check(f.cast()==199&&f.logged("kind=hunt-cast monster=2204 actor=102"),"đánh quái 102\n"+f.out.str());
    }
    {   // Kỹ năng tầm ngắn, quanh quái toàn ô bị chặn: không có chỗ đứng. Đổi sang quái khác, không vào lại game.
        Rock f({1,194});
        check(f.wait([&]{return f.logged("main-hunt=UNREACHABLE actor=101");},30)<3,"bỏ quái 101\n"+f.out.str());
        put(f.w,102,hero_x+60,hero_y);
        check(f.cast()==194&&f.logged("kind=hunt-cast monster=2204 actor=102"),"đánh quái 102\n"+f.out.str());
    }
    {   // Chỉ có con không tới được: sang vùng quái (560,560) ngay, không chờ thêm; hết hạn thì xét lại con cũ.
        Rock f({1,194});
        const auto took=f.wait([&]{return !f.m.goals.empty();},30);
        check(took<3&&f.m.goals[0].at.x==560&&f.m.goals[0].at.y==560,"sang vùng quái khác sau "+std::to_string(took)+" s\n"+f.out.str());
        check(f.logged("main-hunt=UNREACHABLE actor=101 monster=2204 map=38 x=256 y=323 hero-x=439 hero-y=143 distance=256 blocked-cell=1"),
              "log đủ dữ kiện khi bị chặn\n"+f.out.str());
        const auto first=f.out.str().size();
        (void)f.wait([&]{return f.out.str().find("main-hunt=UNREACHABLE actor=101",first)!=std::string::npos;},10);
        check(f.out.str().find("main-hunt=UNREACHABLE actor=101",first)!=std::string::npos,"hết hạn: xét lại con cũ\n"+f.out.str());
    }
    {   // Quái bị bỏ mà đi ra chỗ trống cạnh bot: đánh ngay, không đợi hết hạn.
        Rock f({1,194},false);
        (void)f.wait([&]{return f.logged("main-hunt=UNREACHABLE actor=101");},10);
        put(f.w,101,hero_x+60,hero_y);
        check(f.cast()==194,"quái ra chỗ trống: đánh lại ngay\n"+f.out.str());
    }
    {   // Không đi được đâu cả: báo bị chặn một lần, thử lại định kỳ (không phải mỗi nhịp); có đường thì đi.
        Rock f({1,194},false);
        (void)f.wait([]{return false;},30);
        const auto log=f.out.str();std::size_t blocked=0,tries=0;
        for(auto at=log.find("main-quest=BLOCKED reason=no reachable hunt approach");at!=std::string::npos;
            at=log.find("main-quest=BLOCKED reason=no reachable hunt approach",at+1))++blocked;
        for(auto at=log.find("main-hunt=UNREACHABLE");at!=std::string::npos;at=log.find("main-hunt=UNREACHABLE",at+1))++tries;
        check(blocked==1&&tries>=5&&tries<=12,"30 s bị chặn: báo 1 lần, thử lại mỗi 3 s; được "+std::to_string(blocked)+", "+
              std::to_string(tries)+"\n"+log);
        f.m.accept=true;
        check(f.wait([&]{return !f.m.goals.empty();},10)<=4,"có đường lại: đi tiếp");
    }
    {   // Khối cản khác nằm giữa bot và quái trong ô bị chặn: không đánh xuyên.
        Rock f({1,199});auto d=rock_map();auto& g=d->maps[38];
        for(int x=0;x<31;++x)g.walkable[std::size_t(x)*g.rows+9]=0;   // tường ngang y 180-200 giữa bot (143) và khối đá
        f.h=hunter(d,f.m);check(f.h->hunt({38,2204,5,0,0,"200"}),"nhận mục tiêu");
        for(int i=0;i<8;++i)f.w.tick(*f.h);
        check(casts(f.w)==0,"không đánh xuyên tường vào khối đá\n"+f.out.str());
    }
}
// #252: nhận nhiệm vụ khi đứng xa mọi vùng quái thì đi ngay (ca thật kttcd55374: đứng 15 giây rồi mới đi). Chỉ đứng chờ
// khi bot ở trong một vùng xuất hiện (đợi hồi sinh, hoặc danh sách quái chưa tới).
struct Zones {
    MockMover m;World w;std::unique_ptr<g::Hunter> h;
    Zones(I x,I y){
        auto d=data();d->monsters.resize(1);   // bỏ boss: ca này không xét tránh quái tự đánh (#308)
        d->monsters[0].areas={{{300,300},100,5},{{540,540},60,5}};
        h=hunter(d,m);w.bind(35,int(x),int(y));
        check(h->hunt({35,2201,5,0,0,"171"}),"nhận mục tiêu");m.walk=true;
    }
    // Số ms tới khi Mover được giao thêm một đích, tối đa limit.
    std::uint64_t until_goal(std::uint64_t limit=20000){
        const auto from=w.now;const auto had=m.goals.size();
        while(m.goals.size()==had&&w.now-from<limit)check(w.tick(*h,100)!=c::TickResult::failed,"không dừng hẳn");
        return w.now-from;
    }
    // Mover đi xong chặng, bot đứng ở (x,y).
    void walked(I x,I y){
        w.receiver.world.character.role.set(13,x);w.receiver.world.character.role.set(14,y);
        m.walk=false;w.tick(*h,10);m.walk=true;
    }
    bool to(int x,int y)const{return !m.goals.empty()&&m.goals.back().at.x==x&&m.goals.back().at.y==y;}
};
static void zones_252(){
    {   // Xa mọi vùng: đi ngay tới vùng gần nhất, không đợi reply_ms (3000).
        Zones z(100,100);const auto took=z.until_goal();
        check(took<=1000&&z.to(300,300),"xa mọi vùng: đi ngay, được "+std::to_string(took)+" ms");
        // Tới nơi mà quái chưa hồi sinh: chờ đủ reply_ms rồi mới sang vùng kia; tới đó lại chờ, không chạy qua chạy lại.
        z.walked(300,300);auto wait=z.until_goal();
        check(wait>=2900&&z.to(540,540),"trong vùng: chờ "+std::to_string(wait)+" ms rồi sang vùng khác");
        z.walked(540,540);wait=z.until_goal();
        check(wait>=2900&&z.to(300,300),"vùng thứ hai cũng chờ, được "+std::to_string(wait)+" ms");
    }
    {   // Mép vùng (server đặt quái trong hình vuông tâm (300,300), nửa cạnh Radius): vẫn là trong vùng.
        Zones z(390,390);const auto took=z.until_goal();
        check(took>=2900,"ở mép vùng: chờ, được "+std::to_string(took)+" ms");
    }
    {   // Vừa vào game giữa bãi (vùng (300,300), Radius 100), danh sách quái tới sau: không bỏ đi, thấy quái thì đánh.
        // Bãi trống trở lại thì chờ hồi sinh từ đầu, không dùng hạn chờ cũ đã qua.
        Fight f({1,199},true);
        f.w.receiver.world.character.role.set(13,I(350));
        auto mob=f.w.receiver.world.population.monsters[101];f.w.receiver.world.population.monsters.clear();
        for(int i=0;i<10;++i)f.w.tick(*f.h,200);
        check(f.m.goals.empty()&&f.h->status().reason=="waiting for visible quest monsters","chưa có danh sách quái: đứng chờ giữa bãi");
        f.w.receiver.world.population.monsters[101]=mob;
        check(f.cast()!=0&&f.m.goals.empty(),"quái tới: đánh tại chỗ");
        f.w.now+=2000;ack(f);
        f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(320)}},{5,{I(0)}}});
        f.w.tick(*f.h,10);f.w.receiver.world.population.monsters.clear();
        check(phases(f.w,c::RequestPhase::confirmed)==1,"con duy nhất đã chết");
        const auto from=f.w.now;
        while(f.m.goals.empty()&&f.w.now-from<20000)f.w.tick(*f.h,100);
        check(f.w.now-from>=2900,"bãi vừa trống: chờ đủ, được "+std::to_string(f.w.now-from)+" ms");
    }
    {   // Chặng đi tới vùng kết thúc giữa đường, vẫn ở xa: thử lại theo reply_ms, không đi lại mỗi nhịp.
        Zones z(100,100);(void)z.until_goal();
        z.walked(120,120);const auto took=z.until_goal();
        check(took>=2900&&z.to(300,300),"chặng dở dang: thử lại sau "+std::to_string(took)+" ms");
    }
    {   // Đã vào vùng rồi bị đưa ra xa (ăn, mua đồ, về thành cùng map): lại đi ngay.
        Zones z(100,100);(void)z.until_goal();z.walked(300,300);
        z.w.tick(*z.h);check(z.h->status().reason=="waiting for visible quest monsters","đang chờ trong vùng");
        z.w.receiver.world.character.role.set(13,I(60));z.w.receiver.world.character.role.set(14,I(60));
        const auto took=z.until_goal();
        check(took<=1000&&z.to(300,300),"rời vùng: đi ngay, được "+std::to_string(took)+" ms");
    }
}
// KiemTheMobile#286: 8 bot trên QA 175 đều ra đòn cách nhau đúng 2 giây dù chiêu đã hồi. Đồng hồ giả, nhịp worker 10 ms.
struct Rhythm : Fight {
    std::uint64_t cast_at=0,ack_at=0;I hp=100000;std::size_t seen=0;
    Rhythm(I attack,I cast,bool physical=true,I cooldown=0,const std::string& extra="{}"):Fight({1,194},true){
        auto d=minh();d->skill_list[194].physical=physical;
        h=g::combat::make_hunter(d,{m});h->set_behavior_config(fixture::behavior(extra));   // decision_ms mặc định 750
        check(h->hunt({38,2204,15,0,0,"286"}),"nhận nhiệm vụ");
        w.receiver.world.population.monsters[101]->set(9,hp);
        speed(attack,cast);
        if(cooldown)recharge(100,cooldown);
    }
    void speed(I attack,I cast){w.message(*h,45025,"g2_c_attack_speed_changed",{{1,{I(17)}},{2,{attack}},{3,{cast}}});}
    // Server báo mốc hồi chiêu của 194 (danh sách kỹ năng của nhân vật, thẻ 4 và 5).
    void recharge(I start,I duration){
        auto& role=w.receiver.world.character.role;
        std::erase_if(role.fields,[](const auto& f){return f.first==28;});
        role.fields.emplace_back(28,s::Value{s::List{s::Value{s::Object{{2,{I(194)}},{3,{I(1)}},{4,{start}},{5,{duration}}}}}});
    }
    void spawn(I id,I x){w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{id}},{6,{x}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});}
    void run(std::uint64_t ms){
        for(const auto end=w.now+ms;w.now<end;){
            const auto step=std::min<std::uint64_t>(10,end-w.now);
            check(w.tick(*h,step)!=c::TickResult::failed,"không dừng bot");
        }
    }
    std::uint64_t next(){   // chờ đòn kế, trả lúc gửi
        for(const auto end=w.now+6000;casts(w)==seen;){check(w.now<end,"không ra đòn");(void)w.tick(*h,10);}
        seen=casts(w);return cast_at=w.now;
    }
    void accept(){run(40);::ack(*this);ack_at=w.now;}
    void strike(I amount=10){hp-=amount;result(*this,4,amount,hp);}
};
static void rhythm_286(){
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    struct Restore{std::streambuf* b;~Restore(){std::cout.rdbuf(b);}} restore{old};
    auto near=[&](std::uint64_t took,std::uint64_t least,std::uint64_t most,const std::string& what){
        check(took>=least&&took<=most,what+": "+std::to_string(took)+" ms, cần "+std::to_string(least)+"-"+std::to_string(most)+"\n"+out.str());
    };
    struct Speed{I attack,cast;bool physical;std::uint64_t gap;};   // gap: cổng server, (0,8 - 0,6 x tốc/100) s + 0,1 s
    for(const auto& v:{Speed{0,0,true,900},{50,0,true,600},{0,50,true,900},{0,50,false,600},{100,0,true,300}}){
        Rhythm f(v.attack,v.cast,v.physical);
        for(int i=0;i<6;++i){
            f.next();
            if(i)near(f.w.now-f.ack_at,v.gap,std::max<std::uint64_t>(v.gap,420)+(i==1?700:30),"tốc "+std::to_string(v.attack)+"/"+std::to_string(v.cast)+" đòn "+std::to_string(i));
            f.accept();f.run(420);f.strike();
        }
        check(phases(f.w,c::RequestPhase::confirmed)==5&&phases(f.w,c::RequestPhase::rejected)==0,"mọi đòn được xác nhận bằng kết quả của nó");
    }
    {   // Tốc đánh đổi giữa hai đòn: server xét theo tốc lúc nhận đòn sau.
        Rhythm f(100,0);
        for(int i=0;i<3;++i){f.next();f.accept();f.run(420);f.strike();}
        f.speed(0,0);f.next();near(f.w.now-f.ack_at,900,930,"tốc giảm về 0");
    }
    for(const I cooldown:{1200,2500}){   // Hồi chiêu dài hơn cổng tốc đánh: mốc mới tới cùng ACK, tính từ lúc đó.
        Rhythm f(50,0,true,cooldown);
        for(int i=0;i<4;++i){
            f.next();
            if(i)near(f.w.now-f.ack_at,std::uint64_t(cooldown)+1,std::uint64_t(cooldown)+30,"hồi chiêu "+std::to_string(cooldown));
            f.run(40);f.recharge(1000+i*5000,cooldown);ack(f);f.ack_at=f.w.now;f.run(420);f.strike();
        }
    }
    {   // Giữa hai con quái: con cũ chết thì đòn đầu vào con mới trong tầm ra ngay khi server cho phép.
        Rhythm f(0,0);
        for(int i=0;i<2;++i){f.next();f.accept();f.run(420);f.strike();}
        f.next();f.accept();f.spawn(102,330);f.run(420);f.strike(f.hp);f.w.receiver.world.population.monsters.erase(101);
        f.next();near(f.w.now-f.ack_at,900,930,"con mới trong tầm");
        check(out.str().rfind("actor=102")>out.str().rfind("kills="),"đòn đầu vào con 102");
    }
    {   // Con mới ngoài tầm: đi ngay khi hết động tác đánh; vào tầm (tầm chiêu - 20) thì dừng và đánh theo vòng 0,2 giây của client.
        Rhythm f(0,0);
        for(int i=0;i<2;++i){f.next();f.accept();f.run(420);f.strike();}
        f.next();f.accept();f.spawn(102,500);f.run(420);f.strike(f.hp);f.w.receiver.world.population.monsters.erase(101);
        const auto goals=f.m.goals.size();f.m.walk=true;
        while(f.m.goals.size()==goals&&f.w.now<f.ack_at+4000)(void)f.w.tick(*f.h,10);
        near(f.w.now-f.ack_at,900,930,"đi tới con mới");
        f.run(500);check(casts(f.w)==f.seen,"đang đi: chưa đánh");
        f.w.receiver.world.character.role.set(13,I(445));const auto reached=f.w.now;
        const auto cancels=f.m.cancels;
        while(f.m.cancels==cancels&&f.w.now<reached+3000)(void)f.w.tick(*f.h,10);
        f.m.walk=false;f.next();near(f.w.now-reached,10,240,"vào tầm rồi đánh");
    }
    {   // Bãi trống, quái vừa hồi sinh: thấy trong một vòng 0,2 giây.
        Rhythm f(0,0);f.w.receiver.world.population.monsters.clear();f.run(1500);
        f.spawn(103,330);const auto shown=f.w.now;f.next();near(f.w.now-shown,10,220,"quái vừa hiện ra");
    }
    {   // Chiêu nhiều đợt đạn: đợt sau của đòn trước không được thành kết quả của đòn sau.
        Rhythm f(100,0);
        for(int i=0;i<4;++i){
            f.next();
            if(i)check(f.w.now>=f.ack_at+1100,"đòn "+std::to_string(i)+" ra sau "+std::to_string(f.w.now-f.ack_at)+" ms, đợt sau chưa xong");
            f.run(40);bullet(f,9000+i*2,65);ack(f);f.ack_at=f.w.now;
            f.run(100);burst(f,9000+i*2,101,0);f.strike();f.run(400);
            bullet(f,9001+i*2,65);f.run(100);burst(f,9001+i*2,101,0);
        }
        check(phases(f.w,c::RequestPhase::confirmed)>=3&&phases(f.w,c::RequestPhase::indeterminate)==0,"không mâu thuẫn");
    }
    {   // Đòn không có đạn, kết quả tới thành hai lần: cũng là nhiều đợt.
        Rhythm f(100,0);
        for(int i=0;i<4;++i){
            f.next();
            if(i)check(f.w.now>=f.ack_at+900,"đòn "+std::to_string(i)+" ra sau "+std::to_string(f.w.now-f.ack_at)+" ms");
            f.accept();f.run(100);f.strike();f.run(500);f.strike();
        }
    }
}
int main(){try{
    rhythm_286();
    zones_252();
    bullet_missed_239();hit_other_267();earlier_damage_271();
    no_effect_239();
    poison_tick_247();
    rock_249_case();
    chase();
    for(int area:{-1,0})death_while_chasing(area);
    out_of_range();out_of_range_forever();
    locked();
    cast_receipts();
    range_and_sight();
    keep_target();
    unroutable();
    {
        MockMover m;World w;auto h=hunter(data(),m);w.bind(6,100,100);
        check(h->hunt({0,2201,2,0,0,"117"}),"nhận mục tiêu săn");
        w.tick(*h);
        check(m.goals.size()==1&&m.goals[0].map==35&&m.goals[0].at.x==300&&m.goals[0].at.y==300,"đi tới vùng quái map khác qua Mover");
        check(m.goals[0].why.starts_with("task=117 monster=2201 return-hunt=1"),"lý do đi giữ mã nhiệm vụ");
        check(w.sent.empty(),"Hunter không tự gửi gói di chuyển");
    }
    {   // Quái đặc biệt (không phải quái thường) không săn được.
        MockMover m;World w;auto h=hunter(data(),m);w.bind(6,100,100);
        (void)h->hunt({0,2999,1,0,0,"118"});w.tick(*h);
        check(m.goals.empty()&&h->status().reason.find("not reachable")!=std::string::npos,"boss không được chọn");
    }
    {   // Map chỉ định khác map có quái: không thay bằng map khác.
        MockMover m;World w;auto h=hunter(data(),m);w.bind(6,100,100);
        (void)h->hunt({28,2201,1,0,0,"119"});w.tick(*h);
        check(m.goals.empty(),"map chỉ định được tôn trọng");
    }
    {   // Đang đứng trong vùng quái, chưa thấy quái: chờ reply_ms rồi mới đi (xa vùng thì đi ngay, xem zones_252).
        MockMover m;World w;auto h=hunter(data(),m);w.bind(35,220,220);
        (void)h->hunt({35,2201,1,0,0,"120"});w.tick(*h);
        check(m.goals.empty()&&h->status().reason=="waiting for visible quest monsters","chờ quái xuất hiện");
        for(int i=0;i<8&&m.goals.empty();++i)w.tick(*h);
        check(m.goals.size()==1&&m.goals[0].map==35,"hết chờ thì đi tới vùng quái");
    }
    {
        MockMover m;World w;auto h=g::combat::make_hunter(data(),{m});w.bind(6,1,1);
        (void)h->hunt({0,2201,2,0,0,"117"});
        check(w.tick(*h)==c::TickResult::failed&&!h->status().reason.empty(),"chưa nhận config hành vi thì dừng");
        MockMover n;auto x=hunter(nullptr,n);check(w.tick(*x)==c::TickResult::failed,"thiếu GameData");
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
        const auto why=f.h->too_strong();check(why&&why->why==g::PowerWhy::defeat,"chết khi đang săn là thua (#308)");
        for(int i=0;i<3;++i)(void)f.w.tick(*f.h);check(f.w.frames.size()==sent,"hồi sinh xong: không tự đánh lại y như cũ");
    }
    {   // Server trả Caster_Is_Dead (10) cho đòn đang chờ: không phải lỗi săn.
        Fight f({1,194},true);
        check(f.cast()==194,"gửi đòn");
        f.w.receiver.world.character.role.set(16,I(0));
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(10)}}});
        check(f.w.tick(*f.h,10)!=c::TickResult::failed&&!f.h->status().busy,"ack 10 khi chết: không dừng");
    }
    {   // hunt_skill_order: strongest (199 cần cấp 30 trước), route_order (194 đứng trước trong nhánh), basic_only (đòn
        // thường của chùy, không dùng kỹ năng nhánh).
        Fight a({1,6,194,199},true);check(a.cast()==199,"hunt_skill_order = strongest: kỹ năng cấp yêu cầu cao trước");
        Fight b({1,6,194,199},true,R"("hunt_skill_order":"route_order")");
        check(b.cast()==194,"hunt_skill_order = route_order: theo thứ tự kỹ năng trong nhánh");
        Fight d({1,6,194,199},true,R"("hunt_skill_order":"basic_only")");
        check(d.cast()==6,"hunt_skill_order = basic_only: chỉ đòn thường (của chùy khi cầm chùy)");
        // Đổi config lúc chạy: áp ở đòn kế tiếp, không dựng lại Hunter.
        a.w.message(*a.h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
        a.w.message(*a.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(48)}},{5,{I(272)}}});
        a.w.tick(*a.h,10);
        a.h->set_behavior_config(cfg(R"("hunt_skill_order":"basic_only")"));
        check(a.cast()==6,"đổi hunt_skill_order lúc chạy: đòn kế tiếp theo config mới");
    }
    {   // KiemTheMobile#298: đã bỏ trần số đòn. Quái chưa chết thì đòn kế vẫn gửi; quái chết thì đánh con khác.
        Fight f({1,194},true);
        check(f.cast()==194,"đòn đầu vào quái 101");
        f.w.message(*f.h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
        f.w.message(*f.h,45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(48)}},{5,{I(272)}}});
        f.w.tick(*f.h,10);
        check(f.cast()!=0,"quái 101 còn sống: đánh tiếp");
    }
    {   // hunt_target_radius: quái cách 60, bán kính 50 thì không chọn làm mục tiêu (không đánh); bán kính 100 thì đánh.
        Fight near({1,194},true,R"("hunt_target_radius":100)");check(near.cast()==194,"quái trong hunt_target_radius: đánh");
        Fight far({1,194},true,R"("hunt_target_radius":100)");
        far.w.receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(101)}},{6,{I(420)}},{7,{I(300)}},{9,{I(320)}},{11,{I(2204)}},{12,{I(2)}}});
        check(far.cast()==0,"quái ngoài hunt_target_radius (cách 120): không đánh");
    }
    {   // hunt_reject_limit: server từ chối tạm thời (7) lần đầu; giới hạn 0 thì dừng, mặc định 8 thì săn tiếp. Ack 2 không bao giờ dừng (#496).
        Fight zero({1,194},true,R"("hunt_reject_limit":0)");check(zero.cast()==194,"gửi đòn");
        ack(zero,7);
        check(zero.w.tick(*zero.h,10)==c::TickResult::failed,"hunt_reject_limit = 0: từ chối đầu tiên là dừng");
        Fight eight({1,194},true);check(eight.cast()==194,"gửi đòn");
        ack(eight,7);
        check(eight.w.tick(*eight.h,10)!=c::TickResult::failed,"hunt_reject_limit = 8: chịu được lần từ chối đầu");
        Fight far({1,194},true,R"("hunt_reject_limit":0)");check(far.cast()==194,"gửi đòn");ack(far,2);
        check(far.w.tick(*far.h,10)!=c::TickResult::failed,"ack 2 quá trần: bỏ con quái, không dừng");
    }
    std::cout<<"gameplay-combat=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-combat=FAIL "<<e.what()<<"\n";return 1;}}
