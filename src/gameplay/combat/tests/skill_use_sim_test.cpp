// Dùng hết chiêu đã học (KiemTheMobile#336, AGENTS.md combat): Hunter với server giả (skill_sim.hpp).
#include "skill_sim.hpp"
using namespace sim;
namespace {
void turns_on(){
    Sim f;f.attacks(3);const auto all=casts(f);
    CHECK(all.size()==5&&all[0]==aura&&all[1]==support&&all[2]==strong,"vòng sáng, chiêu bổ trợ, rồi mới đánh");
    CHECK(std::any_of(f.shots.begin(),f.shots.end(),[](auto& x){return x.command==45003&&x.body=="61_1";}),"gói 45003");
    CHECK(std::any_of(f.shots.begin(),f.shots.end(),[](auto& x){return x.skill==support&&x.target==-1;}),"chiêu bổ trợ không có mục tiêu");
    CHECK(f.said("main-hunt=BUFF skill=61 level=13 result=on")==1&&f.said("main-hunt=BUFF skill=177 level=14 result=on")==1,"log");
    CHECK(f.said("main-hunt=HIT")==3&&f.said("AMBIGUOUS")==0,"ACK của chiêu bổ trợ không lẫn vào đòn đánh");
}
void silent_server(){
    Sim f;f.silent=true;f.attacks(10);
    std::vector<std::uint64_t> at;for(auto& x:f.shots)if(x.command!=45002)at.push_back(x.at);
    for(std::size_t i=1;i<at.size();++i)CHECK(at[i]-at[i-1]<=1500,"không đứng chờ buff");
    f.run(20);
    CHECK(f.count(45003,aura)==1&&f.count(45009,support)==1&&f.said("skill=61 level=13 result=rejected")==1&&f.said("skill=177 level=14 result=rejected")==1,"mỗi chiêu một lần");
    CHECK(f.hits()>20,"vẫn đánh");
    f.mob(102);f.run(5);CHECK(f.count(45003,aura)==1,"con khác cũng không thử lại");
    f.silent=false;f.levels[old_skill]=19;f.table();f.mob(103);f.run(5);
    CHECK(f.count(45003,aura)==2&&f.said("skill=61 level=13 result=on")==1,"sức mạnh đổi thì thử lại");
}
void refused(){   // Server từ chối: rejected ngay, đánh tiếp, ACK không lẫn.
    Sim f;f.support_ack=12;f.attacks(5);
    CHECK(f.said("skill=177 level=14 result=rejected")==1&&f.count(45009,support)==1&&f.said("main-hunt=HIT")==5,"từ chối thì thôi");
}
void slow_ack(){   // ACK của chiêu bổ trợ tới sau khi đã ra đòn kế: vẫn là của nó, không làm hỏng biên nhận của đòn.
    Sim f;f.slow_ack=true;f.attacks(4);
    CHECK(f.said("AMBIGUOUS")==0&&f.said("main-hunt=HIT")==4&&f.said("skill=177 level=14 result=on")==1&&f.count(45009,support)==1,"ACK muộn");
}
void late_buff(){   // Buff báo muộn hơn cửa sổ của ý định: vẫn ghi on, không gửi lại.
    Sim f;f.silent=true;f.attacks(4);f.buff(aura,true);f.run(1);
    CHECK(f.said("skill=61 level=13 result=on")==1&&f.count(45003,aura)==1,"buff tới muộn");
}
void death(){   // Chết mất buff: sống lại thì bật lại, kể cả chiêu đã bị từ chối.
    Sim f;f.support_ack=12;f.attacks(3);f.role().set(16,I(0));f.buff(aura,false);f.run(3);
    const auto before=f.shots.size();f.run(1);CHECK(f.shots.size()==before,"chết thì không gửi gì");
    f.support_ack=19;f.role().set(16,I(100));
    g::HuntGoal again{map_id,quest,40,0,0,"361"};again.trial=true;check(f.h->hunt(again),"nhận đánh thử");   // chết là thua (#308): chỉ đánh lại khi được giao đánh thử
    f.run(5);
    CHECK(f.count(45003,aura)==2&&f.count(45009,support)==2&&f.said("skill=177 level=14 result=on")==1,"bật lại sau hồi sinh");
}
void expires(){   // Quái thường: hết buff giữa trận thì để tới con sau. Trùm: bật lại ngay.
    Sim f;f.attacks(3);f.buff(support,false);f.attacks(6);CHECK(f.count(45009,support)==1,"đang đánh quái thường");
    f.mob(102);f.attacks(8);CHECK(f.count(45009,support)==2,"giữa hai con thì bật lại");
    Sim b;b.h->stop();check(b.h->hunt({map_id,quest,40,0,0,"361",true}),"trùm");b.attacks(3);b.buff(support,false);b.attacks(5);
    {auto& f=b;CHECK(f.count(45009,support)==2,"đang đánh trùm thì bật lại ngay");}
}
void switched_off(){
    Sim f("{\"hunt_self_buffs\":\"off\"}");f.attacks(4);CHECK(f.count(45003,aura)==0&&f.count(45009,support)==0,"off");
    Sim a("{\"hunt_self_buffs\":\"aura_only\"}");a.attacks(4);{auto& f=a;CHECK(f.count(45003,aura)==1&&f.count(45009,support)==0,"aura_only");}
}
void no_mana(){   // Thiếu nội lực cho chiêu bổ trợ: không gửi, vẫn đánh.
    Sim f;auto d=field();d->skill_list[support].cost.assign(20,500);d->skill_list[support].cost_type=1;
    f.h=g::combat::make_hunter(d,{f.m});f.configure("{}");check(f.h->hunt({map_id,quest,40,0,0,"361"}),"săn");
    f.attacks(4);CHECK(f.count(45009,support)==0&&f.hits()==4,"không đủ nội lực");
}
int first_after(const Sim& f,std::size_t from){for(auto i=from;i<f.shots.size();++i)if(f.shots[i].command==45009&&f.shots[i].skill!=support)return f.shots[i].skill;return 0;}
void measured(){
    Sim f;f.attacks(10);CHECK(f.count(45009,strong)==10,"đo chiêu cấp 50 trước");
    f.mob(102);f.attacks(20);CHECK(f.count(45009,old_skill)==10&&f.said("ORDER skills=21:-,24:300")==1,"rồi đo chiêu kia, số đo giữ qua con khác");
    f.attacks(30);CHECK(f.count(45009,old_skill)==20&&f.said("ORDER")==1,"chiêu đau hơn đứng trước, thứ tự không đổi thì không log");
    const auto at=f.shots.size();f.levels[strong]=3;f.table();f.attacks(33);
    CHECK(first_after(f,at)==strong&&f.said("ORDER skills=24:-,21:520")==1,"đổi cấp chiêu thì đo lại chiêu đó");
    Sim plain("{\"hunt_skill_order\":\"strongest\"}");plain.attacks(25);
    {auto& f=plain;CHECK(f.count(45009,strong)==25&&f.said("ORDER")==0,"strongest: không đo");}
}
void gear(){   // Đổi vũ khí: đo lại hết.
    Sim f;f.attacks(25);const auto at=f.shots.size();
    check(f.w.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3727)}},{3,{I(5)}},{4,{I(0)}},{7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"mặc đồ");
    f.attacks(30);CHECK(first_after(f,at)==strong,"đo lại từ đầu");
}
void counts_miss(){   // Chiêu cấp 50 đau hơn nhưng luôn hụt.
    Sim f;f.damage[strong]=5000;f.misses=strong;f.attacks(25,90);
    CHECK(f.said("24:0")==1&&f.count(45009,old_skill)>=10,"hụt tính 0");
    Sim g;g.flies=strong;g.attacks(25,120);{auto& f=g;CHECK(f.said("NO-EFFECT skill=24")==10&&f.said("24:0")==1,"đạn bay hụt cũng tính 0");}
}
void late_damage(){   // Sát thương tới sau khi đòn đã đóng (bẫy, độc, đạn sau) tính cho chiêu gây ra nó.
    Sim f;std::size_t done=0;
    for(const auto end=f.w.now+60000;f.hits()<22&&f.w.now<end;){
        f.step();
        if(f.shots.size()>done){done=f.shots.size();if(f.shots.back().skill==strong){f.w.now+=50;(void)f.w.tick(*f.h,0);f.bullet_line(101,400);}}
    }
    CHECK(f.said("ORDER skills=21:-,24:700")==1&&f.said("ORDER skills=24:700,21:520")==1,"300 của đòn và 400 tới sau");
}
void poison(){   // Độc của chiêu này tích trong lúc đánh chiêu khác: tính cho chiêu gây độc.
    Sim f;f.damage[old_skill]=250;std::size_t done=0;bool on=false;
    for(const auto end=f.w.now+60000;f.hits()<22&&f.w.now<end;){
        f.step();
        if(f.shots.size()==done)continue;
        done=f.shots.size();const int skill=f.shots.back().skill;
        if(skill!=strong&&skill!=old_skill)continue;
        f.w.now+=50;(void)f.w.tick(*f.h,0);
        if(!std::exchange(on,true))f.w.message(*f.h,45021,"g2_c_sprite_series_state",{{1,{I(101)}},{2,{I(21)}},{3,{3.0}},{4,{I(1)}}});
        if(skill==old_skill)f.bullet_line(101,100);
    }
    CHECK(f.said("ORDER skills=24:390,21:250")+f.said("ORDER skills=24:400,21:250")==1,"độc cộng cho chiêu gây độc, không cho chiêu đang đánh");
}
void skill_bar(){
    Sim f;f.attacks(25);CHECK((f.bars()==std::vector<std::string>{"24|21|177|-1|-1|-1|-1|-1|-1|-1"}),"xếp một lần, không có vòng sáng");
    Sim kept("{}","-1|21|6|-1|-1|-1|-1|-1|-1|-1");kept.attacks(3);
    {auto& f=kept;CHECK((f.bars()==std::vector<std::string>{"24|21|6|177|-1|-1|-1|-1|-1|-1"}),"không đè ô đã có");}
    Sim swap("{}","21|24|6");swap.attacks(3);{auto& f=swap;CHECK((f.bars()==std::vector<std::string>{"24|21|6|177|-1|-1|-1|-1|-1|-1"}),"ô 1 là chiêu chính, đổi chỗ");}
    Sim pinned("{\"skill_bar\":[\"1:21\"]}","21|24|6");pinned.attacks(3);{auto& f=pinned;CHECK(!f.bars().empty()&&f.bars().front().starts_with("21|"),"ô người quản lý chỉ định thắng");}
    Sim full("{}","1|2|3|4|5|6|7|8|9|10");full.attacks(3);{auto& f=full;CHECK(f.bars().empty(),"thanh đầy");}
    Sim odd("{}","1|x|3");odd.attacks(3);{auto& f=odd;CHECK(f.bars().empty(),"thanh lạ thì không động vào");}
    Sim none("{}",std::string{});none.attacks(3);{auto& f=none;CHECK(f.bars().size()==1,"server chưa có thanh");}
    Sim off("{\"skill_bar_auto\":false}");off.attacks(3);{auto& f=off;CHECK(f.bars().empty(),"tắt");}
}
}
int main(){try{
    turns_on();silent_server();refused();slow_ack();late_buff();death();expires();switched_off();no_mana();measured();gear();counts_miss();late_damage();poison();skill_bar();
    std::cout<<"skill-use-sim=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"skill-use-sim=FAIL "<<e.what()<<"\n";return 1;}}
