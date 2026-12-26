// Tiêu chí xong của contract "Thua thì mạnh lên rồi mới đánh lại" (KiemTheMobile#308, AGENTS.md).
// Mã quái, map, nhiệm vụ là dữ liệu test (hình theo ca thật 361/2132).
#include "../contract/quest.hpp"
#include "../pirate_fight.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
namespace q=ktmbot::gameplay::quest;

struct MockHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;unsigned stops=0;bool busy=false;std::string reason;
    bool hunt(const g::HuntGoal& h)override{goals.push_back(h);return true;}
    void stop()override{++stops;}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {busy,reason};}
};
struct MockBuyer final : g::Buyer {
    bool buy(const g::PurchaseGoal&)override{return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockBuilder final : g::Builder {
    bool points=false;
    bool points_pending(const c::GameIo&)const override{return points;}
    bool join_faction(const g::FactionGoal&)override{return false;}
    int faction()const override{return 3;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
// Map 6 thành; 87 có quái nhiệm vụ 2132 (cấp 52) và quái thường 2130; 86, 85 có quái thường vừa sức; 84 quái quá cấp, 83 boss,
// 82 quái đúng cấp nhưng không có cổng tới.
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    for(int id:{6,82,83,84,85,86,87})d->add_map(id);
    int gate=1;for(int id:{83,84,85,86,87}){
        d->gate_list.push_back({6,gate++,{300,100},60,id,{100,100}});d->gate_list.push_back({id,gate++,{20,20},60,6,{300,150}});}
    const std::vector<c::SpawnArea> area{{{300,300},100,5}};
    d->monsters={{87,2132,52,"Quái đích",true,area,5770},{87,2130,51,"Quái cạnh đích",true,area,5770},{86,2120,50,"Quái 50",true,area,5000},
                 {85,2110,47,"Quái 47",true,area,4210},{84,2140,56,"Quái 56",true,area,5770},{83,3000,50,"Boss",false,area,5000},{82,2150,52,"Quái lạc",true,area,100}};
    c::QuestDef x;x.id=361;x.min_level=1;x.accept_npc=x.finish_npc=3583;x.accept_map=x.finish_map=6;
    x.target=c::QuestTarget::kill_monster;x.target_map=87;x.target_id=2132;x.target_count=10;
    d->npc_spots={{6,3583,{150,100}}};d->quests[361]=x;d->chain={361};return d;
}
struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;World w;
    std::unique_ptr<g::Activity> quest;
    explicit Rig(std::shared_ptr<Data> d,const std::string& extra="",int map=87){
        quest=q::make_main_quest(std::move(d),{mover,hunter,buyer,builder,clicks});
        quest->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"npc_probe_attempts":0)"+
            (extra.empty()?"":","+extra)+"}"));
        quest->set_active(true);
        w.bind(map,250,250,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(361)}},{3,{I(0)}}}}},52,3);
        w.receiver.world.population.monsters[500]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{I(500)}},{6,{I(300)}},{7,{I(300)}},{9,{I(9000)}},{11,{I(2132)}},{12,{I(2)}}});
        w.observe(*quest,104,{});
    }
    bool ready(){return w.with([&](c::GameIo& io){return quest->ready(io);});}
    bool trains(){return w.with([&](c::GameIo& io){return quest->can_train(io);});}
    void set(int tag,I v){w.receiver.world.character.role.set(tag,v);}
    // Như server: gói 50046 đổi trạng thái cưỡi, rồi gói 166 của mình mới báo máu tối đa mới.
    void ride(bool on){
        const std::string text=on?"17:1":"17:0";const s::Frame frame{50046,s::Bytes(text.begin(),text.end())};
        const auto ev=w.receiver.world.receive(frame,w.schema,true,I(w.now));
        w.with([&](c::GameIo& io){quest->observe(frame,ev,io);return 0;});
    }
    void vitals(I hp_max){set(17,hp_max);ktmcore::session::WorldEvent ev;ev.close_revival=true;w.observe(*quest,166,ev);}
    void hit(I from,I to,I amount,I hp){
        ktmcore::session::WorldEvent ev;ev.combat.hits.push_back({{from,to,4,amount,hp},to==17,false,to!=17,300,300});w.observe(*quest,45014,ev);}
    void blows(I damage){for(int i=0;i<4;++i){hit(17,500,damage,9000);w.tick(*quest,1000);}}
    // Chết: Sống sót giữ nhịp nên hoạt động không được tick cho tới lúc sống lại ở thành.
    void die(bool fighting){
        if(fighting){blows(100);hit(500,17,100,0);}else w.now+=60000;
        set(16,0);w.observe(*quest,166,{});w.now+=5000;set(16,100);set(12,6);w.observe(*quest,106,{});
    }
    int hunts(int monster)const{int n=0;for(const auto& x:hunter.goals)n+=x.monster==monster;return n;}
};
template<class F> static std::string log(F&& f){
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    try{f();}catch(...){std::cout.rdbuf(old);throw;}
    std::cout.rdbuf(old);return out.str();
}
static bool has(const std::string& all,const std::string& part){return all.find(part)!=std::string::npos;}

int main(){try{
    {   // Luật thuần: mạnh lên.
        q::Condition at;at.level=52;at.hp_max=2000;at.dps=300;at.gear={{3,{3727,4}}};
        const q::Defeat lost{at,600000,false};
        check(q::rematch(lost,at,20)==q::Rematch::grow,"y như cũ: không đánh lại");
        auto now=at;now.dps=400;check(q::rematch(lost,now,20)==q::Rematch::grow,"chỉ số đo dao động, không có gì đổi: không");
        now=at;now.level=53;check(q::rematch(lost,now,20)==q::Rematch::grow,"lên cấp mà chưa mạnh hơn 20%: không");
        now.dps=360;check(q::rematch(lost,now,20)==q::Rematch::again,"lên cấp và mạnh hơn đúng 20%: được");
        now=at;now.gear[3]={3727,5};now.dps=360;check(q::rematch(lost,now,20)==q::Rematch::again,"cường hóa và mạnh hơn 20%: được");
        now=at;now.gear[10]={3493,0};check(q::rematch(lost,now,20)==q::Rematch::grow,"đeo ngựa mà không mạnh lên: chưa");
        now.hp_max=2600;check(q::rematch(lost,now,20)==q::Rematch::again,"máu lúc không cưỡi tăng 30%: được đánh lại");
        now.hp_max=0;now.dps=9000;check(q::rematch(lost,now,20)==q::Rematch::grow,"chưa biết máu lúc không cưỡi: chưa kết luận là mạnh hơn");
        check(q::rematch({at,0,false},now,20)==q::Rematch::grow,"chưa biết sức lúc thua: chưa kết luận là mạnh hơn");
        // Bù thứ thiếu: được đánh lại một lần, không cần mạnh hơn.
        std::vector<q::Condition> lacking(4,at);
        lacking[0].lacks.hp_potion=lacking[1].lacks.mana=lacking[2].lacks.food=lacking[3].points_left=true;
        for(const auto& poor:lacking){
            check(q::rematch({poor,600000,false},poor,20)==q::Rematch::refill,"còn thiếu: đi bù");
            check(q::rematch({poor,600000,false},at,20)==q::Rematch::again,"bù đủ: đánh lại");
            check(q::rematch({poor,600000,true},at,20)==q::Rematch::grow,"đã dùng lượt bù: phải mạnh lên");
        }
        auto two=at;two.lacks.mana=two.points_left=true;auto one=at;one.points_left=true;
        check(q::rematch({two,600000,false},one,20)==q::Rematch::refill,"thiếu hai thứ, mới bù một: chưa");
        auto strong=two;strong.level=53;strong.dps=400;
        check(q::rematch({two,600000,false},strong,20)==q::Rematch::again,"đã mạnh hơn đủ mức thì không cần chờ bù");
    }
    {   // Kinh nghiệm server trả (MonsterDeadHelper.cs): bảng theo cấp quái, trừ theo chênh lệch cấp.
        check(q::kill_exp(8,8)==50&&q::kill_exp(9,9)==100&&q::kill_exp(45,45)==300&&q::kill_exp(49,49)==400&&q::kill_exp(55,55)==400,"bảng: khóa đầu tiên lớn hơn cấp quái");
        check(q::kill_exp(50,45)==300&&q::kill_exp(52,45)==276&&q::kill_exp(65,45)==120&&q::kill_exp(66,45)==120,"trên quái quá 5 cấp bị trừ dần, quá 20 cấp còn 2/5");
        check(q::kill_exp(50,55)==400&&q::kill_exp(49,55)==320&&q::kill_exp(41,55)==1,"dưới quái quá 5 cấp bị trừ, quá 13 cấp còn 1");
        check(q::kill_exp(100,85)==1&&q::kill_exp(100,90)==850&&q::kill_exp(130,115)==950,"từ cấp 100: quái dưới 90 chỉ được 1, từ 90 thì đủ");
    }
    {   // Chọn bãi luyện cấp từ GameData, theo kinh nghiệm mỗi giây.
        auto d=data();const q::Pace unknown,known{250,3.5};
        const auto pick=[&](int level,const q::Pace& pace,std::set<int> avoid){const auto g=q::training_ground(*d,6,level,pace,avoid);return g?g->monster:0;};
        const auto a=q::training_ground(*d,6,52,unknown,{87});check(a&&a->map==86&&a->monster==2120&&a->level==50,"tránh map đã thua, trả đủ map, quái, cấp");
        check(pick(52,known,{86,87})==2110&&pick(52,known,{85,86,87})==0,"thua cả map 86 thì sang 85; không chọn boss, quái quá cấp, map không có đường");
        const std::vector<c::SpawnArea> area{{{300,300},100,5}};
        for(int id:{70,71,72}){d->add_map(id);d->gate_list.push_back({6,900+id,{300,100},60,id,{100,100}});}
        d->monsters={{70,5,5,"Quái nhỏ",true,area,134},{71,2087,45,"Quái 45",true,area,4210},{72,456,45,"Quái có tên",true,area,151970}};
        check(pick(52,unknown,{})==2087&&pick(52,known,{})==2087,"cấp 52: bãi 45, không phải quái cấp 5 hay quái 151.970 máu");
        check(pick(52,{250,0},{})==2087&&pick(52,{0,3.5},{})==2087,"thiếu một số đo thì xếp theo cách đơn giản");
        check(pick(52,{5,3.5},{})==5,"đánh quá yếu: 842 giây một con cấp 45 thì quái cấp 5 lên cấp nhanh hơn");
        check(pick(100,known,{})==0,"cấp 100: quái dưới 90 server chỉ cho 1, loại hết");
        const auto plain=d->monsters;
        d->monsters={{70,2135,55,"Quái 55",true,area,5770},{71,555,60,"Quái có tên",true,area,213200},{72,2156,65,"Quái 65",true,area,8015}};
        check(pick(62,unknown,{})==2135&&pick(62,known,{})==2135,"cấp 62: quái có tên cấp 60 không bị trừ kinh nghiệm nhưng 213.200 máu, chọn quái 55");
        d->monsters=plain;d->monsters.push_back({70,2132,52,"Quái 52",true,area,5770});check(pick(52,known,{})==2132,"có quái đúng cấp, đủ kinh nghiệm: chọn nó");
        d->maps[70].allow_attack=false;check(pick(52,known,{})==2087,"map không cho đánh thì bỏ");
        d->monsters={{71,2087,45,"Không rõ máu",true,area,0}};check(pick(52,unknown,{})==0,"không biết máu thì không chọn");
    }
    {   // Chết một lần khi đánh mục tiêu: không giao lại mục tiêu; không việc nào khác thì luyện cấp.
        Rig r(data());r.w.tick(*r.quest);check(r.hunts(2132)==1&&r.ready()&&r.quest->lost_fights()==0,"chưa thua: săn mục tiêu");
        const auto lose=log([&]{r.die(true);});
        for(const char* part:{"main-fight=LOSE","task=361","monster=2132","map=87","why=death","attempt=1","level=52","strength=","name=Quái đích"})
            check(has(lose,part),std::string("log thua có ")+part+": "+lose);
        check(r.quest->lost_fights()==1&&r.hunter.stops>=1,"tính một lần thua, dừng Hunter");
        const auto weak=log([&]{for(int i=0;i<10;++i)r.w.tick(*r.quest);});
        check(!r.ready()&&r.trains(),"nhường hoạt động khác, có thể luyện cấp");
        check(r.hunts(2132)==1&&r.hunts(2120)==1,"săn quái vừa sức, không quay lại mục tiêu");
        check(has(weak,"main-fight=WEAK")&&has(weak,"step=grow")&&!r.quest->status().reason.empty(),"báo đang yếu: "+weak);
        const auto f=r.quest->focus();check(f&&f->task==361&&!f->ready,"focus vẫn là nhiệm vụ dở để Sống sót mua và ăn");
        r.set(5,53);r.w.tick(*r.quest);check(r.hunts(2132)==1&&!r.ready(),"lên cấp mà chưa đo được mạnh hơn: vẫn chưa");
        r.set(17,200);const auto again=log([&]{r.blows(200);for(int i=0;i<4;++i)r.w.tick(*r.quest);});
        check(has(again,"main-fight=RETRY")&&has(again,"by=stronger")&&has(again,"level:52>53")&&r.ready()&&r.hunts(2132)==2,"mạnh hơn: đánh lại, nói rõ đổi gì");
    }
    {   // Ca 175 ngày 26/12/2026 (kttcd55374): thua với 1144 máu, lên ngựa thành 1744 rồi quay lại và thua ngay. Lên ngựa không phải mạnh lên.
        Rig r(data());r.set(17,1144);r.w.tick(*r.quest);const auto lose=log([&]{r.die(true);});check(has(lose,"hp-max=1144"),"thua lúc không cưỡi: "+lose);
        const auto still=[&](const char* why){const auto out=log([&]{for(int i=0;i<4;++i)r.w.tick(*r.quest);});
            check(!has(out,"main-fight=RETRY")&&!r.ready()&&r.hunts(2132)==1,why+(": "+out));};
        r.w.now+=5000;r.ride(true);r.vitals(1744);still("lên ngựa thêm 600 máu: chưa mạnh hơn");
        r.set(5,53);still("lên cấp lúc đang cưỡi: chưa biết máu lúc không cưỡi thì chưa kết luận");
        r.w.now+=20000;r.ride(false);still("vừa xuống ngựa, máu tối đa còn là số lúc cưỡi: chưa");
        r.vitals(1200);still("xuống ngựa, lên cấp mà chỉ thêm 56 máu: chưa đủ 20%");
        r.vitals(1400);r.w.now+=5000;r.ride(true);r.vitals(2000);
        const auto back=log([&]{for(int i=0;i<4;++i)r.w.tick(*r.quest);});
        check(has(back,"by=stronger")&&has(back,"hp-max:1144>1400")&&r.hunts(2132)==2,"mạnh lên thật thì đang cưỡi cũng nhận ra, so bằng máu lúc không cưỡi: "+back);
    }
    {   // Máu lúc cưỡi tới ngay trước gói lên ngựa (server cộng máu trước, báo cưỡi sau): không nhận nhầm là máu lúc không cưỡi.
        Rig r(data());r.set(17,1144);r.w.tick(*r.quest);(void)log([&]{r.die(true);});
        r.w.now+=5000;(void)log([&]{r.vitals(1744);});r.w.now+=20;r.ride(true);
        const auto out=log([&]{for(int i=0;i<4;++i)r.w.tick(*r.quest);});check(!has(out,"main-fight=RETRY")&&r.hunts(2132)==1,"chưa mạnh hơn: "+out);
    }
    {   // Chết lúc đang cưỡi: ghi máu lúc không cưỡi. Vào game đã cưỡi thì chưa biết, lấy số đầu tiên thấy lúc không cưỡi làm mức đã thua.
        Rig r(data());r.set(17,1144);r.w.tick(*r.quest);r.blows(100);r.vitals(1144);r.w.now+=2000;r.ride(true);r.vitals(1744);r.hit(500,17,100,0);
        const auto lose=log([&]{r.set(16,0);r.w.observe(*r.quest,166,{});});check(has(lose,"why=death")&&has(lose,"hp-max=1144"),"không ghi máu lúc cưỡi: "+lose);
        Rig o(data());o.ride(true);o.vitals(1744);o.w.tick(*o.quest);const auto lost=log([&]{o.die(true);});check(has(lost,"hp-max=0"),"chưa biết: "+lost);
        (void)log([&]{o.w.now+=20000;o.ride(false);o.vitals(1144);for(int i=0;i<3;++i)o.w.tick(*o.quest);});check(!o.ready(),"biết máu lúc không cưỡi: đó là mức đã thua");
        o.set(5,53);(void)log([&]{o.vitals(1500);});check(o.ready(),"mạnh hơn mức đó: được đánh lại");
    }
    {   // Ca thật: hết nội lực, còn điểm chưa cộng lúc thua. Bù đủ thì được đánh lại một lần; thua tiếp thì phải mạnh lên.
        Rig r(data());r.builder.points=true;r.quest->set_lacks({false,true,false});r.w.tick(*r.quest);
        const auto lose=log([&]{r.die(true);});check(has(lose,"missing=mana,points"),"log nêu thứ đang thiếu: "+lose);
        const auto refill=log([&]{r.w.tick(*r.quest);});check(has(refill,"step=refill")&&!r.ready(),"còn thiếu: đi bù");
        r.quest->set_lacks({});(void)log([&]{r.w.tick(*r.quest);});check(!r.ready(),"có bình mà điểm chưa cộng: chưa");
        r.builder.points=false;const auto back=log([&]{for(int i=0;i<3;++i)r.w.tick(*r.quest);});
        check(has(back,"by=refill")&&r.ready(),"bù đủ: đánh lại");
        r.set(12,87);r.builder.points=true;(void)log([&]{r.die(true);});r.builder.points=false;
        (void)log([&]{for(int i=0;i<3;++i)r.w.tick(*r.quest);});
        check(r.quest->lost_fights()==2&&!r.ready(),"lần hai cùng kiểu: không lặp lại");
    }
    {   // Nhật ký thật ktt521c663 ngày 26/12/2026, 19:30–19:36: thua ở 361 lúc vừa uống hết bình nội lực, mua 50 bình rồi vẫn chết thêm bốn
        // lần cùng một kiểu. Luật mới: có bình thì đánh lại đúng một lần, thua nữa thì đi luyện, bình đầy túi cũng không quay lại.
        Rig r(data());r.w.tick(*r.quest);r.quest->set_lacks({false,true,false});(void)log([&]{r.die(true);});
        (void)log([&]{for(int i=0;i<5;++i)r.w.tick(*r.quest);});check(r.hunts(2132)==1,"chưa có bình: chưa quay lại, dù nội lực đã đầy");
        r.quest->set_lacks({});(void)log([&]{for(int i=0;i<3;++i)r.w.tick(*r.quest);});check(r.hunts(2132)==2,"mua bình xong: đánh lại");
        r.set(12,87);(void)log([&]{r.die(true);for(int i=0;i<600;++i)r.w.tick(*r.quest,1000);});
        check(r.hunts(2132)==2&&r.quest->lost_fights()==2&&!r.ready()&&r.trains(),"chết lần hai: mười phút sau vẫn không quay lại, đi luyện cấp");
    }
    {   // Chết khi đang luyện: why=train, tránh map đó.
        Rig r(data());r.w.tick(*r.quest);(void)log([&]{r.die(true);for(int i=0;i<3;++i)r.w.tick(*r.quest);});check(r.hunts(2120)==1,"đang luyện ở map 86");
        r.set(12,86);const auto lost=log([&]{r.die(false);});
        check(has(lost,"map=86 why=train attempt=2")&&r.quest->lost_fights()==2,"chết ở bãi luyện: "+lost);
        (void)log([&]{for(int i=0;i<3;++i)r.w.tick(*r.quest);});check(r.hunts(2110)==1&&r.hunts(2132)==1,"sang bãi khác, không về mục tiêu");
    }
    {   // Chết trên đường: lần đầu bỏ qua, lần hai của cùng nhiệm vụ là thua.
        Rig r(data(),"",85);r.w.tick(*r.quest);const auto first=log([&]{r.die(false);});
        check(has(first,"main-fight=DOWN")&&r.quest->lost_fights()==0&&r.ready(),"chết trên đường một lần: chưa phải thua");
        r.set(12,85);const auto second=log([&]{r.die(false);});
        check(has(second,"why=route")&&r.quest->lost_fights()==1&&!r.ready(),"chết trên đường lần hai: đổi hướng");
    }
    {   // Vào game thấy xác ở map mục tiêu: đã thua từ trước.
        Rig r(data());r.set(16,0);const auto login=log([&]{
            ktmcore::session::WorldEvent ev;r.w.observe(*r.quest,104,ev);r.w.observe(*r.quest,50010,ev);});
        check(has(login,"why=login")&&r.quest->lost_fights()==1&&!r.ready(),"chết lúc đăng nhập: tính là thua: "+login);
    }
    {   // Hết hướng: không có chỗ luyện thì dừng, báo rõ, không dừng bot; quá hạn thì xét lại.
        auto d=data();std::erase_if(d->monsters,[](const auto& m){return m.monster!=2132;});
        Rig r(d,R"("pirate_weak_max_ms":600000)");r.w.tick(*r.quest);(void)log([&]{r.die(true);});
        const auto stop=log([&]{for(int i=0;i<4;++i)check(r.w.tick(*r.quest)!=c::TickResult::failed,"không dừng bot");});
        for(const char* part:{"main-fight=STOP","monster=2132","losses=1","tried=","need=","name=Quái đích"})check(has(stop,part),std::string("log dừng có ")+part+": "+stop);
        check(!r.ready()&&!r.trains()&&has(r.quest->status().reason,"2132"),"dừng nhiệm vụ này, nêu thua con nào");
        r.w.now+=600001;(void)log([&]{r.w.tick(*r.quest);});check(r.hunts(2132)==1,"chờ hết hạn cũng không phải lý do đánh lại");
    }
    {   // Chết khi đang luyện: cũng là thua, bỏ map đó, xuống bãi thấp hơn; không ghi đè sức lúc thua mục tiêu.
        Rig r(data());r.w.tick(*r.quest);(void)log([&]{r.die(true);for(int i=0;i<3;++i)r.w.tick(*r.quest);});
        check(r.hunts(2120)==1,"đang luyện ở map 86");
        r.set(12,86);const auto lost=log([&]{r.die(false);});
        check(has(lost,"main-fight=LOSE")&&has(lost,"map=86 why=train attempt=2")&&r.quest->lost_fights()==2,"chết ở bãi luyện: "+lost);
        (void)log([&]{for(int i=0;i<3;++i)r.w.tick(*r.quest);});
        check(r.hunts(2110)==1&&r.hunts(2120)==1&&r.hunts(2132)==1,"sang bãi quái thấp hơn");
        r.set(5,53);r.set(17,200);const auto back=log([&]{r.w.tick(*r.quest);});
        check(has(back,"by=stronger")&&has(back,"level:52>53")&&r.hunts(2132)==2,"mạnh hơn lần thua mục tiêu thì đánh lại: "+back);
    }
    {   // Nhịp săn đo từ đòn của bot: 3,5 giây giữa hai con như nhật ký thật; đòn trúng nhiều con một lúc, nghỉ quá 10 giây không tính.
        q::Power p;std::uint64_t t=1000;
        for(int i=0;i<4;++i)p.hit(t+=1000,250,1);
        check(p.pace().between_s==0&&p.pace().dps==250,"mới đánh một con: chưa đo được");
        p.hit(t+=3500,250,2);p.hit(t,250,3);p.hit(t+=1000,250,3);p.hit(t+=1000,250,1);check(p.pace().between_s==3.5,"một lần sang con mới");
        p.hit(t+=60000,250,4);check(p.pace().between_s==3.5,"nghỉ một phút rồi đánh con khác: không tính");
        for(int i=0;i<400;++i)p.hit(t+=1000,250,4);check(p.pace().between_s==0,"số đo cũ hơn 5 phút giao tranh thì bỏ");
    }
    {   // Không tới được bãi luyện: Hunter đứng ngoài map đó và nêu lý do thì chọn bãi khác.
        Rig r(data());r.w.tick(*r.quest);r.hunter.reason="hunt map not reachable";
        (void)log([&]{r.die(true);for(int i=0;i<25;++i)r.w.tick(*r.quest);});
        check(r.hunts(2110)>=1&&r.hunter.goals.back().monster==2110,"bỏ bãi 86, sang bãi 85");
    }
    {   // Hunter còn đòn chưa đóng lúc bot chết: chờ đóng rồi bỏ mục tiêu, không đi về map nhiệm vụ giữa chừng.
        Rig r(data());r.w.tick(*r.quest);r.hunter.busy=true;(void)log([&]{r.die(true);for(int i=0;i<3;++i)r.w.tick(*r.quest);});
        check(r.hunts(2120)==0,"đòn dở chưa đóng: chưa giao việc khác");const auto before=r.hunter.stops;
        r.hunter.busy=false;(void)log([&]{r.w.tick(*r.quest,100);});
        check(r.hunter.stops==before+1&&r.hunts(2132)==1&&r.hunts(2120)==1,"đóng xong là bỏ mục tiêu, đi luyện cấp");
    }
    {   // Hoạt động khác đang chạy thì chết không tính cho nhiệm vụ này; đang yếu mà không được tick vẫn thấy mình mạnh lên.
        Rig r(data());r.w.tick(*r.quest);r.quest->set_active(false);(void)log([&]{r.die(true);});
        check(r.quest->lost_fights()==0&&r.ready(),"chết lúc hoạt động khác chạy: không tính");
        r.set(12,87);r.quest->set_active(true);r.w.tick(*r.quest);(void)log([&]{r.die(true);});r.quest->set_active(false);
        check(!r.ready(),"thua: nhường");r.set(5,53);r.set(17,200);check(r.ready(),"ready() tự xét lại sức");
        const auto seen=log([&]{r.w.now+=1000;r.w.observe(*r.quest,166,{});});check(has(seen,"main-fight=RETRY"),"ghi đánh lại dù không được tick: "+seen);
    }
    {   // Lên cấp trong lúc STOP vẫn dừng; config mới thì xét lại bãi luyện. Không có dps lúc thua thì lấy số đo đầu tiên sau đó.
        auto d=data();const auto wild=d->monsters;d->monsters={wild[0]};Rig r(d);r.w.tick(*r.quest);
        const auto lose=log([&]{r.hit(500,17,100,0);r.set(16,0);r.w.observe(*r.quest,166,{});r.set(16,100);r.set(12,6);r.w.observe(*r.quest,106,{});});
        check(has(lose,"why=death")&&has(lose,"dps=0"),"chưa kịp đánh đòn nào: "+lose);
        (void)log([&]{r.w.tick(*r.quest);});check(!r.trains()&&has(r.quest->status().reason,"chưa đo được"),"không có bãi: dừng");
        d->monsters=wild;r.quest->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"npc_probe_attempts":0})"));
        check(r.trains()&&!r.ready(),"config mới: hết STOP, vẫn chưa được đánh lại");
        (void)log([&]{r.w.tick(*r.quest);r.blows(100);});check(r.hunts(2120)==1&&!r.ready(),"luyện cấp, số đo đầu tiên là mức đã thua");
        r.set(5,53);r.set(17,200);check(r.ready(),"mạnh gấp đôi mức đó: được đánh lại");
    }
    std::cout<<"quest-stronger=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"quest-stronger=FAIL "<<e.what()<<"\n";return 1;}}
