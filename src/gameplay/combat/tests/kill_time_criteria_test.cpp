// Tiêu chí xong của contract "Tối đa bao lâu một con" (KiemTheMobile#298, AGENTS.md).
// Phần đầu là luật thuần trong contract/combat.hpp, phần sau là Hunter đánh với server giả có quái hồi máu.
#include "../kill_clock.hpp"
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <sstream>
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
using namespace t;
namespace g=ktmbot::gameplay;
namespace k=ktmbot::gameplay::combat;
using V=k::KillVerdict;
using W=g::PowerWhy;
namespace {
constexpr k::KillRule rule{120000,10000,10};
// Đánh đều: mỗi giây một điểm, tới giây `seconds`, máu mất `rate` mỗi giây.
std::vector<k::KillPoint> steady(I hp,double rate,int seconds){
    std::vector<k::KillPoint> out;
    for(int i=0;i<=seconds;++i)out.push_back({std::uint64_t(i)*1000,std::max(I(0),hp-I(std::llround(rate*i)))});
    return out;
}
void pure(){
    // Đo trước trận: tổng máu chia tổng thời gian của 10 con gần nhất, cần ít nhất 3 con.
    check(!k::loss_rate({})&&!k::loss_rate({{3000,10000},{3000,10000}}),"dưới 3 con: chưa có số đo");
    check(k::loss_rate({{3000,10000},{6000,20000},{3000,10000}})==300.0,"3 con: 12.000 máu trong 40 giây là 300 mỗi giây");
    std::vector<k::KillSample> many(5,{100,10000});many.insert(many.end(),10,{3000,10000});
    check(k::loss_rate(many)==300.0,"chỉ lấy 10 con cuối");
    check(!k::loss_rate({{0,1000},{0,1000},{0,1000}}),"tổng máu mất bằng 0: chưa có số đo");
    check(k::kill_need_ms(111150,300.0)==370500u,"111.150 máu với 300 mỗi giây: 370,5 giây");
    check(!k::kill_need_ms(0,300.0)&&!k::kill_need_ms(1000,std::nullopt),"chưa biết máu hoặc tốc độ: chưa đoán được");
    check(k::may_start(120000,rule)&&!k::may_start(120001,rule),"đúng 2 phút thì đánh, quá 1 ms thì không");
    check(k::may_start(std::nullopt,rule),"chưa đoán được thì đánh để đo");

    // Đang đánh. 300 máu mỗi giây.
    check(k::watch_kill(steady(30000,300,99),rule).verdict==V::go,"30.000 máu: 100 giây, đánh hết");
    check(k::watch_kill(steady(111150,300,19),rule).verdict==V::go,"xấu mà chưa đủ hai lần hunt_probe_ms: chưa dừng");
    const auto slow=k::watch_kill(steady(111150,300,20),rule);
    check(slow.verdict==V::slow&&std::abs(slow.rate-300)<1&&slow.total_ms>370000&&slow.total_ms<371000,"111.150 máu: dừng ở giây 20, dự kiến 370 giây");
    check(k::watch_kill(steady(38000,300,60),rule).verdict==V::go,"tính ra 127 giây: lố dưới 10 % thì đánh nốt");
    check(k::watch_kill(steady(41000,300,60),rule).verdict==V::slow,"tính ra 137 giây: dừng");
    check(k::watch_kill(steady(38000,300,60),{120000,10000,0}).verdict==V::slow,"không cho lố: 127 giây là dừng");
    // Hết giờ thật: quái máu xuống rồi khựng, vẫn không vượt quá cap.
    auto late=steady(39000,300,125);for(int i=126;i<=132;++i)late.push_back({std::uint64_t(i)*1000,late.back().hp-100});
    check(late.back().hp>0&&k::watch_kill(late,rule).verdict==V::limit,"2 phút 12 giây mà quái còn sống: dừng hẳn");
    check(k::watch_kill(steady(39600,300,132),rule).verdict==V::go,"quái chết đúng lúc đó: không phải là dừng");
    // Quái hồi nhanh.
    const auto heal=k::watch_kill(steady(50000,0,20),rule);
    check(heal.verdict==V::healing&&heal.rate<=0&&heal.total_ms==0,"máu không giảm 20 giây: hồi nhanh hơn đánh");
    // Một nhịp trượt giữa trận không phải là xấu: máu đứng yên 8 giây rồi xuống tiếp.
    auto miss=steady(20000,300,20);const auto held=miss.back().hp;
    for(int i=21;i<=28;++i)miss.push_back({std::uint64_t(i)*1000,held});
    check(k::watch_kill(miss,rule).verdict==V::go,"trượt 8 giây: đánh tiếp");
    // Tốc độ lấy 30 giây gần nhất: đầu trận nhanh, sau đó quái hồi thì vẫn nhận ra.
    auto turn=steady(60000,1000,30);const auto stuck=turn.back().hp;
    for(int i=31;i<=70;++i)turn.push_back({std::uint64_t(i)*1000,stuck});
    check(k::watch_kill(turn,rule).verdict==V::healing,"máu đứng yên 40 giây: dừng dù đầu trận đánh nhanh");
}
// Quái 2204 (máu ít) và 2205 (trùm) cạnh bot, đánh bằng đòn tay không 48 sát thương. Quái hồi `regen` máu mỗi giây.
struct Fight {
    MockMover m;World w;std::shared_ptr<Data> d=std::make_shared<Data>();std::unique_ptr<g::Hunter> h;
    I actor=101,hp=0,regen=0;int monster=2204,hits=0;std::uint64_t healed=0;std::size_t seen=0;
    explicit Fight(const std::string& extra=""){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},
            {"skill_result","int int int int int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        d->add_map(38,10);d->attack=c::AttackSkill{1,140,0};
        d->monsters={{38,2204,12,"Cường Tặc",true,{{{300,300},100,5}},480},{38,2205,12,"Trùm",true,{{{300,300},100,1}},100000}};
        h=k::make_hunter(d,{m});config(extra);w.bind(38,300,300,{},12);
    }
    void config(const std::string& extra){h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000)"+(extra.empty()?"":","+extra)+"}"));}
    void show(){
        auto& all=w.receiver.world.population.monsters;all.clear();
        if(hp>0)all[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{actor}},{6,{I(360)}},{7,{I(300)}},{9,{hp}},{11,{I(monster)}},{12,{I(2)}}});
    }
    void spawn(int id,I life,I heal=0){monster=id;hp=life;regen=heal;++actor;healed=w.now;show();}
    bool hunt(int id,int kills=1,bool trial=false){return h->hunt({38,id,kills,0,0,"254",false,trial});}
    // Chạy tới khi quái chết, Hunter từ chối, hoặc hết giờ; trả số giây.
    double run(double limit){
        const auto from=w.now;
        while(double(w.now-from)<limit*1000){
            (void)w.tick(*h,50);
            if(w.now-healed>=1000){healed+=1000;if(hp>0&&regen){hp+=regen;show();}}
            for(;seen<w.sent.size();++seen)if(w.sent[seen]==45009){
                ++hits;hp=std::max(I(0),hp-48);
                w.message(*h,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
                w.message(*h,45014,"skill_result",{{1,{I(17)}},{2,{actor}},{3,{I(4)}},{4,{I(48)}},{5,{hp}}});
                show();
            }
            if(hp==0||h->too_strong())break;
        }
        for(int i=0;i<4;++i)(void)w.tick(*h,50);
        return double(w.now-from)/1000;
    }
};
struct Said{std::ostringstream text;std::streambuf* old=std::cout.rdbuf(text.rdbuf());~Said(){std::cout.rdbuf(old);}};
void hunter(){
    {   // Con vừa sức: đánh hết.
        Fight f;f.spawn(2204,1200);check(f.hunt(2204)&&f.run(100)<100&&f.hp==0&&!f.h->too_strong(),"con vừa sức thì hạ được");
    }
    {   // Trùm: máu có xuống nhưng quá lâu.
        Fight f;f.spawn(2205,100000);check(f.hunt(2205),"chưa có số đo: được đánh để đo");
        const auto took=f.run(100);const auto why=f.h->too_strong();
        check(why&&why->why==W::slow&&took>=19&&took<=30,"trùm quá sức: dừng sau hai lần hunt_probe_ms, đã đánh "+std::to_string(took)+" s");
        check(why->monster==2205&&why->map==38&&why->hp>=99000&&why->rate>0&&why->need_ms>why->limit_ms&&why->limit_ms==120000&&
              why->fought_ms>=19000&&why->count==1,"số liệu của lần từ chối");
        const auto before=f.w.sent.size();
        check(!f.hunt(2205)&&!f.h->status().reason.empty(),"gọi lại cùng mục tiêu: vẫn từ chối, có lý do");
        for(int i=0;i<600;++i)(void)f.w.tick(*f.h,100);
        check(!f.hunt(2205)&&f.w.sent.size()==before,"chờ một phút không phải là lý do để đánh lại");
        check(f.hunt(2205,1,true)&&!f.h->too_strong(),"đánh thử thì được nhận lại");
        const auto again=f.run(100);const auto second=f.h->too_strong();
        check(second&&second->count==2&&again>=19&&again<=30,"đánh thử vẫn dừng theo luật lúc đang đánh, giờ tính lại từ đầu");
        f.w.receiver.world.character.role.set(5,13);
        check(f.hunt(2205),"lên cấp: có thứ đã đổi, được đo lại");
    }
    {   // Quái hồi nhanh hơn bot đánh.
        Fight f;f.spawn(2205,100000,200);check(f.hunt(2205),"nhận");const auto took=f.run(100);const auto why=f.h->too_strong();
        check(why&&why->why==W::healing&&why->rate<=0&&why->need_ms==0&&took<=30,"máu không giảm thì dừng, đã đánh "+std::to_string(took)+" s");
    }
    {   // Đổi mốc lúc chạy là áp dụng ngay, cả khi đang từ chối.
        Fight f;f.spawn(2205,100000);check(f.hunt(2205),"nhận");(void)f.run(100);check(bool(f.h->too_strong()),"mốc 2 phút: từ chối");
        f.config(R"("hunt_max_kill_ms":3600000)");check(f.hunt(2205),"mốc 60 phút: nhận lại");
        (void)f.run(60);check(!f.h->too_strong(),"đánh 60 giây vẫn chưa bỏ");
    }
    {   // Tính trước: đã hạ đủ số con thì con trùm bị từ chối khi chưa đánh đòn nào, cũng không đi tới.
        Fight f;f.hunt(2204,20);
        for(int i=0;i<4;++i){f.spawn(2204,480);(void)f.run(60);check(f.hp==0,"hạ quái thường");}
        const auto usual=f.h->usual_rate();check(usual>20&&usual<500,"đã đủ mẫu: có tốc độ chung");
        f.spawn(2205,100000);const auto hits=f.hits;const auto goals=f.m.goals.size();
        check(!f.hunt(2205),"tính trước thấy quá lâu: từ chối ngay");
        const auto why=f.h->too_strong();
        check(why&&why->why==W::forecast&&why->fought_ms==0&&why->need_ms>why->limit_ms&&why->hp==100000&&why->usual>0,"từ chối vì tính trước");
        (void)f.run(10);check(f.hits==hits&&f.m.goals.size()==goals,"không đánh, không đi tới");
        check(f.hunt(2204,20)&&!f.h->too_strong(),"quái vừa sức vẫn săn được");
        f.w.receiver.world.character.role.set(5,13);(void)f.w.tick(*f.h,600);
        check(f.h->usual_rate()==0,"lên cấp: số đo cũ bỏ, chờ đo lại");
    }
    {   // Bot mạnh hạ mỗi con ba đòn (KiemTheMobile#392): cộng dồn nhiều con thì vẫn có số đo, và không thấp hơn khi đánh con nhiều máu.
        Fight slow;slow.hunt(2204,20);for(int i=0;i<4;++i){slow.spawn(2204,480);(void)slow.run(60);}
        const auto full=slow.h->usual_rate();
        Fight f;f.hunt(2204,99);f.spawn(2204,100);(void)f.run(60);check(f.hits==3&&f.h->usual_rate()==0,"một con quá ngắn: chưa có số đo");
        for(int i=0;i<30;++i){f.spawn(2204,100);(void)f.run(60);}
        const auto quick=f.h->usual_rate();
        check(quick>full*0.8&&quick<full*1.3,"30 con ba đòn: số đo "+std::to_string(quick)+" gần với "+std::to_string(full));
    }
    {   // Con quái chết vì đạn, độc của đòn trước, hoặc không rõ đòn nào: vẫn vào số đo như con mình hạ.
        const auto twenty=[](auto&& die){
            k::KillClock clock;clock.configure({},"");std::uint64_t now=1000;
            for(I actor=1;actor<=20;++actor,now+=5000){
                clock.hit(actor,1,7,3000,2000,now);clock.hit(actor,1,7,2000,1000,now+=1000);die(clock,actor,now+500);clock.pause();
            }
            return clock.rate().value_or(0);
        };
        check(twenty([](auto& c,I,std::uint64_t at){c.see(0,at);})==1000,"thấy xác: 1.000 máu mỗi giây");
        check(twenty([](auto& c,I actor,std::uint64_t at){c.hit(actor,1,7,0,0,at,false);})==1000,"không rõ đòn nào giết: vẫn 1.000 máu mỗi giây");
    }
    {   // Hải Tặc có đồng hồ riêng (HuntGoal::special).
        Fight f;f.d->monsters[1].ordinary=false;f.spawn(2205,100000);
        check(f.h->hunt({38,2205,1,0,0,"pirate 6000",true}),"nhận hải tặc");(void)f.run(60);
        check(!f.h->too_strong()&&f.hits>20,"special: không áp hunt_max_kill_ms");
    }
    // Đánh theo đội (KiemTheMobile#318): cùng mốc, nhưng không lẫn vào sức riêng của bot.
    const auto party=[](Fight& f,int id,int size){return f.h->hunt({38,id,1,0,0,"254",false,true,size});};
    {
        Fight f;check(f.h->team_rate()==0,"chưa đánh theo đội trận nào");
        for(int i=0;i<4;++i){f.spawn(2204,480);check(party(f,2204,3),"nhận trận theo đội");(void)f.run(60);check(f.hp==0,"hạ được");}
        check(f.h->team_rate()>20&&f.h->usual_rate()==0,"có tốc độ của đội; sức riêng vẫn là chưa đo");
    }
    {
        Fight f;f.spawn(2205,100000);check(party(f,2205,4),"nhận trùm theo đội");
        const auto took=f.run(100);const auto why=f.h->too_strong();
        check(why&&why->party==4&&why->why==W::slow&&took>=19&&took<=30,"cả đội vẫn quá lâu: dừng như đánh một mình, đã đánh "+std::to_string(took)+" s");
        check(f.h->team_rate()>0,"trận bị dừng vẫn cho số đo của đội");
        check(f.hunt(2205)&&!f.h->too_strong(),"một mình chưa từng đánh con đó: vẫn được đo riêng");
    }
    {   // Đã biết sức riêng không hạ nổi: đánh một mình bị từ chối, theo đội vẫn được đánh, xong rồi sức riêng không đổi.
        Fight f;f.hunt(2204,20);for(int i=0;i<4;++i){f.spawn(2204,480);(void)f.run(60);}
        const auto usual=f.h->usual_rate();f.spawn(2205,100000);
        check(usual>0&&!f.hunt(2205)&&f.h->too_strong()->party==1,"một mình: tính trước là quá sức");
        const int count=f.h->too_strong()->count;Said said;
        check(party(f,2205,4)&&!f.h->too_strong(),"theo đội: không tính trước");(void)f.run(100);
        const auto why=f.h->too_strong();
        check(why&&why->party==4&&why->count==count+1&&why->usual==usual&&f.h->usual_rate()==usual,"số lần từ chối chỉ tăng; sức riêng không đổi");
        check(said.text.str().find(" party=4 name=")!=std::string::npos,"log có party= trước name=");
        check(!f.hunt(2205)&&f.h->too_strong()->party==1,"một mình: vẫn quá sức như trước trận theo đội");
        check(said.text.str().find("party=1")==std::string::npos,"đánh một mình: dòng log như cũ");
    }
    {   // Đồng đội ra đòn cuối: vẫn có số đo của cả đội. Người rời giữa trận: đo tiếp, không đo lại từ đầu.
        Fight f;f.spawn(2205,100000);check(party(f,2205,4),"nhận");(void)f.run(12);
        check(party(f,2205,3),"còn ba người: đánh tiếp");const auto rest=f.run(100);
        check(f.h->too_strong()&&f.h->too_strong()->party==3&&rest<16,"không đo lại từ đầu, dừng sau "+std::to_string(rest)+" s");
        Fight g;g.spawn(2204,2000);check(party(g,2204,2),"nhận");(void)g.run(5);
        g.hp=0;auto& mob=*g.w.receiver.world.population.monsters.at(g.actor);mob.set(9,0);(void)g.w.tick(*g.h,50);
        check(g.h->team_rate()>100&&g.h->usual_rate()==0,"đồng đội hạ: tính trên cả trận");
    }
}
}
int main(){try{
    pure();hunter();
    std::cout<<"combat-kill-time=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-kill-time=FAIL "<<e.what()<<"\n";return 1;}}
