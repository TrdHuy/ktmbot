// Tiêu chí xong của contract "Tự tổ đội hạ trùm chính tuyến" (KiemTheMobile#318, AGENTS.md). Phần đầu là luật thuần trong contract/boss_party.hpp, phần sau là chính tuyến với Hunter, Squad giả. Số liệu lấy từ trùm và
// sát thương thật đo ngày 26/12/2026; mã trùm, NPC, map ở đây chỉ là dữ liệu test.
#include "../contract/boss_party.hpp"
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <algorithm>
#include <functional>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
namespace q=ktmbot::gameplay::quest;
using Ro=q::Round;
namespace {
constexpr std::uint64_t minute=60000,hour=60*minute,limit=2*minute;
g::PowerMark mark(int level){g::PowerMark m;m.level=level;m.gear[3]={100,0};return m;}
void pure(){
    // Giờ hẹn: giữa giờ, 10 phút; năm phút đầu dành cho người đang kẹt trùm.
    check(!q::boss_meeting(29*minute,hour,10*minute)&&!q::boss_meeting(5*minute,hour,10*minute),"đầu giờ là của Hải Tặc");
    const auto m=q::boss_meeting(5*hour+33*minute,hour,10*minute);
    check(m&&m->begin==5*hour+30*minute&&m->helpers==5*hour+35*minute&&m->until==5*hour+40*minute,"hẹn lệch nửa nhịp");
    check(q::boss_meeting(30*minute,hour,10*minute)&&!q::boss_meeting(40*minute,hour,10*minute),"tính cả lúc mở, không tính lúc đóng");

    // Mức giúp trong 24 giờ gần nhất.
    const std::uint64_t now=100*hour;
    check(q::may_help({},now,2*hour)&&!q::may_help({},now,0),"chưa giúp: được; mức 0: không bao giờ giúp");
    check(q::may_help({{90*hour,91*hour}},now,2*hour)&&!q::may_help({{90*hour,91*hour},{95*hour,96*hour}},now,2*hour),"đủ hai giờ thì thôi");
    check(q::may_help({{70*hour,75*hour}},now,2*hour),"giúp từ hôm qua: đã quá 24 giờ, không tính");
    check(!q::may_help({{74*hour,78*hour}},now,2*hour)&&q::may_help({{74*hour,77*hour}},now,2*hour),"quãng vắt qua mốc 24 giờ: chỉ tính phần sau");

    // Số người. Máu trùm thật, sát thương mỗi giây của chính bot.
    check(q::people_needed(142200,limit,478,{})==3&&q::people_needed(192790,limit,478,{})==4,"nhiệm vụ 390 cần 3 người, 391 cần 4");
    check(q::people_needed(227970,limit,346,{})==6&&q::people_needed(227970,limit,249,{})==6,"333 cần 6; mình yếu thì đoán vẫn không quá 6");
    check(q::people_needed(10000,limit,478,{})==1&&q::people_needed(142200,limit,0,{})==6,"vừa sức: 1; chưa có số đo của mình: 6");
    check(q::people_needed(0,limit,478,{})==2&&q::people_needed(0,limit,478,q::TeamPace{4,1000})==2,"chưa biết máu: 2");
    check(q::people_needed(227970,limit,100,q::TeamPace{6,2058})==6,"đội 6 người đánh 2.058 mỗi giây: đủ, dù mình yếu");
    check(q::people_needed(227970,limit,1000,q::TeamPace{6,1448})==8,"đội 6 người đánh 1.448 mỗi giây: cần 8, tức là chưa đủ sức");
    check(q::people_needed(227970,limit,1000,q::TeamPace{4,-5})==5,"trùm hồi nhanh hơn cả đội đánh: phải đông hơn");
    check(q::people_needed(120000,limit,1000,q::TeamPace{4,1000})==4,"vừa đúng 2 phút: không cần thêm người");

    // Lượt đội trưởng.
    check(q::party_round(0,3)==Ro::first&&q::party_round(2,3)==Ro::first&&q::party_round(3,3)==Ro::second&&
          q::party_round(5,3)==Ro::second&&q::party_round(6,3)==Ro::over,"đội 3 người: ba lượt đầu, ba lượt sau, rồi tan");
    check(q::next_leader({200110,200133,200136},200110)==200133&&q::next_leader({200136,200110,200133},200136)==200110,"nhường theo ID, hết thì quay lại đầu");
    check(q::next_leader({200110},200110)==0,"còn một mình: không nhường ai");

    // Đội trưởng có dẫn đi không.
    q::BossCase boss{192790,limit,478,mark(54),{}};
    check(!q::may_lead(boss,{1,54,{}},Ro::first)&&!q::may_lead(boss,{4,210,{}},Ro::over),"một mình, hoặc hết vòng: không");
    check(q::may_lead(boss,{4,210,{}},Ro::first)&&!q::may_lead(boss,{3,160,{}},Ro::first),"cần 4: đủ 4 mới đi ở vòng đầu");
    check(q::may_lead(boss,{3,160,{}},Ro::second),"vòng sau: thiếu người theo phép đoán vẫn thử một lần");
    check(!q::may_lead(boss,{3,160,q::TeamPace{3,1000}},Ro::second)&&q::may_lead(boss,{3,160,q::TeamPace{3,1700}},Ro::first),"đã đo cả đội thì theo số đo");
    boss.lost=q::TeamLoss{4,210,mark(54)};
    check(!q::may_lead(boss,{4,210,{}},Ro::first)&&!q::may_lead(boss,{4,210,{}},Ro::second),"đã thua, không gì đổi: không đánh lại y như cũ");
    check(!q::may_lead(boss,{3,250,{}},Ro::first)&&q::may_lead(boss,{3,250,{}},Ro::second),"đã thua, nay cấp cao hơn: chờ vòng sau");
    check(!q::may_lead(boss,{5,205,{}},Ro::first)&&q::may_lead(boss,{5,205,{}},Ro::second),"đã thua, nay đông hơn: chờ vòng sau");
    check(q::may_lead(boss,{5,260,q::TeamPace{5,2000}},Ro::first),"đã thua, nay đông hơn và số đo đủ: đi ngay");
    check(!q::may_lead(boss,{4,210,q::TeamPace{4,2000}},Ro::first),"số đo đủ mà đội y như lần thua: không");
    boss.mark=mark(55);check(q::may_lead(boss,{4,210,{}},Ro::second),"chính mình mạnh lên: thử lại");

    // Thành viên biết đánh con nào.
    const c::Point leader{1000,1000};
    check(!q::leader_target({},leader)&&!q::leader_target({{418,{1000,1000},111150,111150}},leader),"trùm còn đầy máu: đội trưởng chưa ra tay");
    check(q::leader_target({{418,{1200,1000},111000,111150}},leader)==418,"trùm mất máu cạnh đội trưởng: đánh con đó");
    check(!q::leader_target({{418,{2501,1000},111000,111150}},leader)&&q::leader_target({{418,{2500,1000},111000,111150}},leader)==418,"chỉ trong 1500");
    check(!q::leader_target({{418,{1200,1000},0,111150}},leader),"con đã chết: bỏ");
    check(q::leader_target({{77,{1000,1000},10,500},{418,{1900,1000},111000,111150}},leader)==418,"nhiều con: lấy con trùm");
    check(q::leader_target({{5,{1900,1000},10,500},{6,{1100,1000},10,500}},leader)==6,"ngang nhau: con gần đội trưởng");
}

struct MockHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;std::optional<g::TooStrong> refuse;double team=0;
    bool hunt(const g::HuntGoal& goal)override{
        if(refuse&&!goal.trial&&goal.party<=1)return false;
        if(goals.empty()||goals.back().monster!=goal.monster||goals.back().party!=goal.party||refuse)goals.push_back(goal);
        refuse.reset();return true;
    }
    void stop()override{}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    std::optional<g::TooStrong> too_strong()const override{return refuse;}
    double usual_rate()const override{return 300;}
    double team_rate()const override{return team;}
    c::TickResult tick(c::GameIo&)override{return refuse?c::TickResult::idle:c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,refuse?"quái quá sức":""};}
    [[nodiscard]] std::size_t party_fights()const{std::size_t n=0;for(const auto& x:goals)n+=x.party>1;return n;}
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
    bool points_pending(const c::GameIo&)const override{return false;}
    bool join_faction(const g::FactionGoal&)override{return false;}
    int faction()const override{return 11;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockSquad final : g::Squad {
    std::vector<g::SquadGoal> goals;std::vector<I> passes;unsigned leaves=0,refused=0;bool obey=true;g::SquadView seen;
    bool gather(const g::SquadGoal& x)override{goals.push_back(x);return true;}
    g::SquadView view(const c::GameIo&)const override{return seen;}
    void leave()override{++leaves;seen={};}
    bool promote(I role)override{
        if(!seen.leader||role==17||std::ranges::none_of(seen.members,[&](const auto& m){return m.role==role;}))return false;
        if(!obey){++refused;return true;}   // server không đổi đội trưởng
        passes.push_back(role);seen.leader=false;return true;
    }
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
    // Đội n người cấp 32, bot là 17; ai cũng ở map 55, tại (x, 300).
    void team(int n,bool leader,int x,bool complete=true){
        seen.in_team=true;seen.complete=complete;seen.leader=leader;seen.members.clear();
        for(int i=0;i<n;++i)seen.members.push_back({17+i,32,55,{x,300},100,100});
    }
};
// Như nhiệm vụ 254 thật: hạ quái 418, 111.150 máu. Chỗ hẹn là NPC nhận Hải Tặc 2994, đặt cùng map cho gọn.
std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(55).team={true,true,true,true,true,true,true};
    d->npc_spots={{55,18,{150,100}},{55,2994,{500,500}}};
    d->monsters.push_back({55,418,35,"Vô Ưu Tử",true,{{{300,300},100,1}},111150});
    c::QuestDef x;x.id=254;x.kind=0;x.min_level=32;x.max_level=150;x.accept_npc=x.finish_npc=18;x.accept_map=x.finish_map=55;
    x.target=c::QuestTarget::kill_monster;x.target_map=55;x.target_id=418;x.target_count=1;x.reward.exp=1000;
    c::QuestDef pirate=x;pirate.id=6000;pirate.kind=int(c::QuestKind::pirate);pirate.min_level=50;pirate.accept_npc=pirate.finish_npc=2994;
    pirate.accept_map=pirate.finish_map=-2;
    d->quests={{254,x},{6000,pirate}};d->chain={254};return d;
}
// Thêm nhiệm vụ kế 255 với trùm 419 ít máu hơn, đứng gần trùm 418.
std::shared_ptr<Data> two_bosses(){
    auto d=data();auto next=d->quests.at(254);next.id=255;next.prev=254;next.target_id=419;d->quests.at(254).next=255;d->quests[255]=next;d->chain={254,255};
    d->monsters.push_back({55,419,35,"Tiểu Vô Ưu",true,{{{400,300},100,1}},70000});return d;
}
struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockSquad squad;World w;
    unsigned escorts=0;std::unique_ptr<g::Activity> quest;
    g::PowerState full{mark(32),false,true,300,true};
    explicit Rig(const std::string& extra=R"(,"boss_party":true)",std::shared_ptr<Data> d=data()){
        q::Ports ports{mover,hunter,buyer,builder,clicks};ports.squad=&squad;
        ports.escort=[this](c::GameIo&){++escorts;return c::TickResult::idle;};
        quest=q::make_main_quest(std::move(d),ports);
        quest->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"npc_probe_attempts":0)"+extra+"}"));
        w.now=10*minute;stand(400,400);
    }
    void stand(int x,int y){w.bind(55,x,y,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(254)}},{3,{I(0)}}}}},32);}
    void boss(I hp){
        auto& all=w.receiver.world.population.monsters;all.clear();
        all[101]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(101)}},{6,{I(300)}},{7,{I(300)}},{9,{hp}},{10,{I(111150)}},{11,{I(418)}},{12,{I(2)}}});
    }
    void mob(I id,int code,int x,I hp,I max){
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(x)}},{7,{I(300)}},{9,{hp}},{10,{max}},{11,{I(code)}},{12,{I(2)}}});
    }
    void see_log(std::ostream& out){out<<ready()<<meeting()<<bool(quest->power_need())<<quest->status().busy<<quest->status().reason<<"\n";}
    // Đội trưởng ra chiêu (45010) đứng ở (x, 300), quay về phía đông.
    void cast(I leader,int x=300){
        ktmcore::session::WorldEvent ev;ev.combat.skill=s::Object{{1,{leader}},{2,{I(6)}},{3,{I(1)}},{4,{I(x)}},{5,{I(300)}}};w.observe(*quest,45010,ev);
    }
    bool ready(){return w.with([&](c::GameIo& io){return quest->ready(io);});}
    bool meeting(){return w.with([&](c::GameIo& io){return quest->meeting(io);});}
    void beat(int n=1){while(n-->0){w.now+=600;quest->set_power(full);if(ready())w.tick(*quest,0);}}
    // Một mình đã đánh thử, quá 2 phút, đã nâng hết cỡ: để lại (Retry::shelve).
    void stuck(){
        beat(3);hunter.refuse=g::TooStrong{55,418,g::PowerWhy::slow,111150,300,370500,120000,20000,1,300};beat(3);
        check(!ready()&&hunter.goals.size()==1,"chưa tới giờ hẹn: để trùm lại như #298");
    }
    void expect(std::initializer_list<const char*> parts,const std::string& when){
        const auto say=quest->status().reason;
        for(const char* p:parts)check(say.find(p)!=std::string::npos,when+": lý do thiếu \""+p+"\": "+say);
    }
};
void main_quest(){
    {   // Tắt khóa: giờ hẹn cũng không đi.
        Rig r("");r.stuck();r.w.now=31*minute;r.beat(3);
        check(!r.meeting()&&!r.ready()&&r.squad.goals.empty(),"boss_party tắt: không gọi đội");
    }
    {   // Bot chết khi đánh trùm vừa sức (KiemTheMobile#308): đủ sát thương mà một mình không chịu nổi, nên không nói "cần 1 người".
        Rig r;r.beat(3);r.hunter.refuse=g::TooStrong{55,418,g::PowerWhy::defeat,10000,300,33334,120000,9000,1,300};
        r.w.observe(*r.quest,166,{});r.beat(3);r.w.now=18*minute;(void)r.ready();
        r.expect({"Để lại Vô Ưu Tử (418)","hạ bot","Cần 2 người, hẹn lập đội sau 12 phút."},"chết một mình");
    }
    {   // Kẹt trùm: tới giờ thì có hẹn, tới chỗ hẹn, gom đội.
        Rig r;r.stuck();check(!r.meeting(),"ngoài giờ hẹn: chưa có hẹn");
        r.w.now=31*minute;r.beat(2);check(r.meeting()&&r.ready(),"giờ hẹn: có hẹn, sẵn sàng");
        check(!r.mover.goals.empty()&&r.mover.goals.back().map==55&&r.mover.goals.back().at.x==500&&r.mover.goals.back().at.y==500,"đi tới chỗ hẹn");
        r.stand(500,500);r.beat(2);
        check(!r.squad.goals.empty()&&r.squad.goals.back().need==2&&r.squad.goals.back().min_level<=1&&r.squad.goals.back().max_level>=150&&
              r.squad.goals.back().until_ms==40*minute&&r.squad.goals.back().why=="main"&&r.squad.goals.back().title=="Hạ trùm chính tuyến","gom đội mọi cấp tới hết giờ hẹn");
        r.squad.team(2,true,500,false);r.beat(2);r.expect({"Vô Ưu Tử","có 2 người","cần 4"},"đang gom");
        check(r.hunter.party_fights()==0,"chưa gom xong: chưa đánh");
        // Không đủ người: nhường đội trưởng cho người kế.
        r.squad.team(2,true,500);r.w.now=41*minute;r.beat(3);
        check(r.squad.passes==std::vector<I>{18}&&r.hunter.party_fights()==0,"2 người, cần 4: nhường đội trưởng, không đánh ở vòng đầu");
    }
    {   // Để trùm lại rồi đi farm (KiemTheMobile#331): vào lại chưa đo được tốc độ, hoặc lên cấp mà vẫn thiếu, thì vẫn là kẹt trùm và vẫn có hẹn từ đầu giờ.
        Rig r;r.stuck();const auto shelved=[&](const std::string& when){
            r.beat(3);r.w.now=20*minute;r.beat();check(!r.meeting()&&!r.ready()&&r.quest->power_need(),when+": ngoài giờ vẫn để lại");
            r.expect({"Để lại Vô Ưu Tử (418)","lập đội sau"},when);
            r.w.now=31*minute;r.quest->set_power(r.full);check(r.meeting()&&r.ready(),when+": đúng giờ thì đi gom đội");
        };
        r.full.rate=0;shelved("chưa đo tốc độ");
        Rig up;up.stuck();up.full.mark=mark(33);up.full.rate=320;up.beat(3);up.w.now=31*minute;up.quest->set_power(up.full);
        check(up.hunter.goals.size()==1&&up.meeting(),"lên cấp mà vẫn quá sức: không đánh một mình lại, vẫn đi gom đội");
    }
    {   // Đủ người: chờ nhau ở trùm rồi mới đánh; thua thì không đánh lại y như cũ.
        Rig r;r.stuck();r.w.now=41*minute;r.squad.team(4,true,300);r.squad.seen.members[3].at={5000,300};r.boss(111150);r.stand(320,300);r.beat(5);
        check(r.hunter.party_fights()==0&&r.squad.passes.empty()&&r.meeting(),"còn người chưa tới: chờ");
        r.squad.team(4,true,300);r.beat(3);
        check(r.hunter.party_fights()==1&&r.hunter.goals.back().party==4&&r.hunter.goals.back().trial&&r.hunter.goals.back().monster==418,"đủ mặt: đánh theo đội 4 người");
        check(!r.quest->power_need(),"trong chuyến: không mở lượt đi mua đồ");
        r.hunter.team=700;r.hunter.refuse=g::TooStrong{55,418,g::PowerWhy::slow,111150,700,158786,120000,20000,2,300,4};r.beat(5);
        check(r.hunter.party_fights()==1&&r.squad.passes==std::vector<I>{18},"đội không kịp 2 phút: thôi, nhường lượt, không đánh lại");
    }
    {   // Thành viên: đi theo đội trưởng, chỉ đánh khi trùm đã mất máu.
        Rig r;r.stuck();r.w.now=41*minute;r.squad.team(4,false,300);r.squad.seen.members[1].role=16;r.boss(111150);r.stand(320,300);
        r.w.receiver.world.character.peers[16]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{I(16)}},{2,{std::string("P16")}},{5,{I(32)}},{12,{I(55)}},{13,{I(300)}},{14,{I(300)}},{34,{I(5)}},{35,{I(16)}}});
        r.beat(4);check(r.escorts>0&&r.hunter.party_fights()==0,"đội trưởng chưa ra tay: đi theo, không đánh trước");
        r.boss(111000);r.beat(3);check(r.hunter.party_fights()==0,"máu giảm mà đội trưởng không ra chiêu nào: đòn lan hoặc người ngoài, không vào");
        r.cast(16);r.boss(110000);r.beat(3);
        check(r.hunter.party_fights()==1&&r.hunter.goals.back().party==4&&r.hunter.goals.back().monster==418,"trùm mất máu: đánh cùng");
        check(r.hunter.goals.back().actor==101,"đúng con đội trưởng đang đánh");
    }
    {   // Bot không kẹt trùm: chỉ tới giúp từ nửa sau giờ gom, và khi còn mức giúp.
        Rig r;r.beat(3);r.w.now=31*minute;check(!r.meeting(),"nửa đầu giờ gom dành cho người kẹt trùm");
        r.w.now=36*minute;r.beat(2);check(r.meeting(),"nửa sau: đi giúp");
        Rig no(R"(,"boss_party":true,"boss_party_help_ms":0)");no.beat(3);no.w.now=36*minute;no.beat(2);check(!no.meeting(),"mức giúp 0: không đi giúp");
    }
}
struct Log { std::ostringstream text;std::streambuf* old;Log():old(std::cout.rdbuf(text.rdbuf())){}~Log(){std::cout.rdbuf(old);}
    int count(const std::string& what)const{int n=0;const auto all=text.str();for(auto i=all.find(what);i!=all.npos;i=all.find(what,i+1))++n;return n;} };
// Chuyến đi của đội trưởng 17, cả đội đứng cạnh trùm.
struct Trip : Rig {
    explicit Trip(int size=4,const std::string& extra=R"(,"boss_party":true)"):Rig(extra){
        stuck();w.now=41*minute;squad.team(size,true,300);boss(111150);stand(320,300);
    }
    void see(){w.observe(*quest,112,{});}
    void progress(int n){ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,254,n,0,0};w.observe(*quest,139,ev);}
    void life(I hp){w.receiver.world.character.role.set(16,hp);squad.seen.members[0].hp=hp;see();}
    void wait(std::uint64_t ms){w.now+=ms;see();}
};
void trips(){
    {   // Thắng: đi trả nhiệm vụ như thường, vẫn là đội trưởng.
        Trip r;Log log;r.beat(3);check(r.hunter.party_fights()==1&&log.count("main-party=START task=254 monster=418 party=4 name=Vô Ưu Tử\n")==1,"đang đánh");
        r.hunter.team=1000;r.boss(0);r.progress(1);
        check(log.count("main-party=WIN task=254 monster=418 party=4")==1&&log.count("rate=1000 name=Vô Ưu Tử\n")==1,"thắng khi nhiệm vụ tăng");
        r.beat(3);check(!r.mover.goals.empty()&&r.mover.goals.back().at.x==150&&r.squad.passes.empty()&&r.meeting(),"thắng: dẫn đội đi trả nhiệm vụ");
        check(log.count("main-party=LEAD task=254 monster=418 need=4 size=4 round=first")==1&&log.count("LOSE")==0,"log một lần");
    }
    {   // Người ngoài lấy mất: không phải thua, đánh con sau.
        Trip r;Log log;r.beat(3);r.boss(0);r.see();r.wait(1000);check(log.count("STOLEN")==0,"chờ server báo tiến độ");
        r.wait(3000);check(log.count("main-party=STOLEN task=254 monster=418\n")==1&&log.count("LOSE")==0,"trùm chết, nhiệm vụ không tăng");
        r.beat(3);check(log.count("START")==1&&r.squad.passes.empty(),"trùm chưa sống lại: chờ");
        r.boss(111150);r.beat(2);check(log.count("START")==2,"đánh con sau");
    }
    {   // Trùm đã mất máu khi đội chưa ra đòn: không chen vào; chờ quá pirate_rally_ms thì nhường.
        Trip r;Log log;I hp=90000;const auto fall=[&](int n){while(n-->0){r.boss(hp-=100);r.beat();}};
        fall(5);check(log.count("START")==0&&r.squad.passes.empty(),"người ngoài đang đánh: chờ");
        fall(520);check(log.count("START")==0&&log.count("main-party=PASS to=18 reason=rally\n")==1,"chờ quá lâu: nhường lượt");
    }
    {   // Đội trưởng chết, đồng đội đánh tiếp và hạ được: đội trưởng không được tính, đánh con sau.
        Trip r;Log log;r.beat(3);r.life(0);r.see();
        check(log.count("main-party=DOWN task=254 monster=418\n")==1,"chết: ghi một lần");
        r.boss(0);r.see();r.wait(4000);check(log.count("main-party=MISSED task=254 monster=418\n")==1&&log.count("LOSE")==0,"trùm chết lúc mình chết");
        r.life(100);r.boss(111150);r.beat(3);check(log.count("START")==2,"sống lại: đánh con sau");
    }
    {   // Chết rồi quay lại khi trùm còn mất máu: đánh tiếp trận cũ.
        Trip r;Log log;r.beat(3);r.boss(80000);r.life(0);r.life(100);r.beat(3);
        check(log.count("START")==1&&log.count("MISSED")==0&&log.count("LOSE")==0,"quay lại: vẫn là trận cũ");
    }
    {   // Cả đội chết 10 giây: thua, không đánh lại y như cũ.
        Trip r;Log log;r.beat(3);r.boss(50000);for(auto& m:r.squad.seen.members)m.hp=0;
        r.life(0);r.wait(9000);check(log.count("LOSE")==0,"chưa đủ 10 giây");
        r.wait(2000);check(log.count("main-party=LOSE task=254 monster=418 party=4 why=wipe")==1,"cả đội chết");
        for(auto& m:r.squad.seen.members)m.hp=100;
        r.life(100);r.boss(111150);r.beat(3);
        check(log.count("START")==1&&log.count("reason=lost-same")==1&&r.squad.passes==std::vector<I>{18},"không đánh lại, nhường lượt");
    }
    {   // Có người rời đội: chưa đánh thì hỏi lại số người, đang đánh thì đánh nốt.
        Trip before;Log log;before.squad.seen.members[3].at={5000,300};before.beat(3);before.squad.team(3,true,300);before.beat(2);
        check(before.hunter.party_fights()==0&&log.count("main-party=PASS to=18 reason=need-more\n")==1,"còn 3 người, cần 4: nhường");
        Trip during;during.beat(3);during.squad.team(1,true,300);during.beat(5);
        check(during.hunter.party_fights()==1&&during.squad.leaves==0,"đang giữa trận: đánh nốt");
        during.boss(0);during.progress(1);during.beat(2);
        check(during.squad.leaves==1&&log.count("main-party=DISBAND reason=alone\n")==1&&!during.meeting(),"xong trận, còn một mình: rời đội");
    }
    {   // Hết giờ chuyến đi: đánh nốt rồi mới rời.
        Trip r;Log log;r.beat(3);r.w.now+=hour;r.beat(2);check(r.squad.leaves==0,"hết giờ giữa trận: đánh nốt");
        r.boss(0);r.progress(1);r.beat(2);
        check(r.squad.leaves==1&&log.count("main-party=DISBAND reason=outing\n")==1,"xong trận thì rời đội");
        r.beat(2);check(!r.meeting()&&r.squad.leaves==1,"rời rồi: hết hẹn");
    }
    {   // Không nhường được hai lần: rời đội để server đưa người khác lên.
        Trip r(2);Log log;r.squad.obey=false;r.beat(3);check(r.squad.refused==1&&r.squad.leaves==0,"lần một");
        r.beat(105);check(r.squad.refused==2&&r.squad.leaves==0,"lần hai sau social_retry_ms");
        r.beat(105);check(r.squad.leaves==1&&log.count("DISBAND")==1,"thôi, rời đội");
    }
    {   // Đi giúp: hết mức thì rời. Tắt khóa giữa chuyến thì rời, và còn bận tới lúc rời xong.
        const auto helper=[](Rig& r){r.beat(3);r.w.now=36*minute;r.beat(2);r.squad.team(3,false,500);r.beat(2);};
        Log log;Rig r(R"(,"boss_party":true,"boss_party_help_ms":600000)");helper(r);
        check(log.count("role=help")==1&&r.meeting(),"đang đi giúp");r.expect({"Đi cùng đội","3 người","Đã giúp","tối đa 10 phút"},"đi giúp");
        r.w.now+=11*minute;r.beat(2);check(r.squad.leaves==1&&log.count("main-party=DISBAND reason=help-limit\n")==1,"hết mức giúp");
        // Bot giúp không giữ nhiệm vụ nào: trong chuyến vẫn báo Sống sót là đang săn, để nó ăn trước khi đánh; hết chuyến thì thôi.
        Rig idle;idle.w.bind(55,400,400,s::List{},20);idle.beat(3);check(!idle.quest->focus(),"không có việc săn: không báo gì");
        idle.w.now=36*minute;idle.beat(2);idle.squad.team(3,false,500);idle.beat(2);
        const auto f=idle.quest->focus();check(f&&!f->ready&&f->target==c::QuestTarget::kill_monster,"đi giúp: báo đang săn");
        idle.w.now+=3*hour;idle.beat(4);check(idle.squad.leaves==1&&!idle.quest->focus(),"tan đội: hết báo");
        Rig off;helper(off);off.quest->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"npc_probe_attempts":0})"));
        check(!off.meeting()&&off.quest->status().busy,"vừa tắt: còn việc phải làm");off.beat(2);
        check(off.squad.leaves==1&&log.count("main-party=DISBAND reason=config\n")==1&&!off.quest->status().busy,"tắt khóa: rời đội");
    }
    {   // Chờ giờ hẹn: câu "Để lại" có thêm số người và giờ hẹn.
        Rig r;r.stuck();r.w.now=18*minute;(void)r.ready();r.expect({"Để lại Vô Ưu Tử (418)","Cần 4 người, hẹn lập đội sau 12 phút."},"chờ giờ hẹn");
    }
    {   // Mặc định tắt: y như khi không có Squad, suốt một giờ có cả giờ hẹn; không đụng tới Squad.
        const auto play=[](bool squad,Rig& r){
            if(!squad){
                q::Ports ports{r.mover,r.hunter,r.buyer,r.builder,r.clicks};r.quest=q::make_main_quest(data(),ports);
                r.quest->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"npc_probe_attempts":0})"));
            }
            Log log;r.stuck();for(int i=0;i<700;++i){r.w.now+=5000;r.beat();r.see_log(log.text);}
            r.full.mark=mark(33);r.beat(3);r.see_log(log.text);return log.text.str();
        };
        Rig a(""),b("");a.squad.team(4,true,300);const auto with=play(true,a),none=play(false,b);
        check(with==none&&a.hunter.goals.size()==b.hunter.goals.size()&&a.mover.goals.size()==b.mover.goals.size(),"boss_party tắt: hành vi y như cũ");
        check(a.squad.goals.empty()&&a.squad.leaves==0&&a.escorts==0&&with.find("main-party=")==std::string::npos,"boss_party tắt: không dùng Squad");
    }
}
// Lần chạy thật với 6 bot ngày 27/12/2026: máu trùm không hồi, hai con cùng mã, nhường đội trưởng không dứt. Mỗi ca báo riêng.
int real_run(){
    const std::function<void()> cases[]={
    [] {   // Thành viên thấy trùm máu chưa đầy nhưng đứng yên, hoặc đang mất máu mà đội trưởng không ở cạnh: không vào đánh.
        const auto join=[](Rig& r,int leader_x){
            r.stuck();r.w.now=41*minute;r.squad.team(4,false,300);r.squad.seen.members[1].role=16;r.boss(110000);r.stand(320,300);
            r.w.receiver.world.character.peers[16]=std::make_shared<ktmcore::state::Entity>(
                s::Object{{1,{I(16)}},{2,{std::string("P16")}},{5,{I(32)}},{12,{I(55)}},{13,{I(leader_x)}},{14,{I(300)}},{34,{I(5)}},{35,{I(16)}}});
            r.beat(4);
        };
        Rig r;join(r,300);r.beat(30);check(r.hunter.party_fights()==0&&r.escorts>0,"máu chưa đầy mà đứng yên: đội trưởng chưa ra tay");
        r.cast(16);r.boss(109000);r.beat(2);check(r.hunter.party_fights()==1,"bắt đầu mất máu: vào đánh");
        Rig far;join(far,1500);far.cast(16,1500);far.boss(109000);far.beat(3);check(far.hunter.party_fights()==0,"đội trưởng ở xa: người ngoài đang đánh, không vào");
    },
    [] {   // Đội trưởng nhường giữa trận mà trùm còn sống là đã thua: mình cũng nhớ, không dẫn đội đánh lại y như cũ. Trùm còn mất máu vì độc cũng không vào lại.
        // Hai người nhường qua nhường lại thì tan sau đúng hai vòng.
        Rig r;Log log;r.stuck();r.w.now=41*minute;I hp=111150;
        const auto leader=[&](bool me){
            r.squad.team(2,me,300);r.w.receiver.world.character.peers[18]=std::make_shared<ktmcore::state::Entity>(
                s::Object{{1,{I(18)}},{2,{std::string("P18")}},{5,{I(32)}},{12,{I(55)}},{13,{I(300)}},{14,{I(300)}},{34,{I(5)}},{35,{I(me?17:18)}}});};
        r.boss(hp);r.stand(320,300);leader(false);r.beat(3);r.cast(18);r.boss(hp-=500);r.beat(3);check(r.hunter.party_fights()==1,"đánh cùng đội trưởng");
        int turns=0;
        while(turns<20&&!r.squad.leaves){++turns;leader(turns%2==1);for(int i=0;i<3&&!r.squad.leaves;++i){r.boss(hp-=20);r.beat();}}
        check(log.count("main-party=LOSE")==1&&log.count("reason=lost-same")>0,"đội trưởng bỏ trận: tính là thua");
        check(r.hunter.party_fights()==1&&log.count("START")==1,"không mở lại trận");
        check(turns==4&&log.count("main-party=DISBAND reason=over\n")==1,"2 người: tan ở lần đổi đội trưởng thứ tư, thật "+std::to_string(turns));
    },
    [] {   // Chuyến 28/12/2026: đòn lan làm cả hai trùm mất máu. Đánh con đội trưởng quay mặt vào, không phải con nhiều máu nhất. Hạ xong một con thì đòn
        // lan sang nó lúc sống lại không kéo thành viên quay về, trừ khi đội trưởng đánh lại nó thật.
        Rig r(R"(,"boss_party":true)",two_bosses());Log log;r.stuck();r.w.now=41*minute;r.squad.team(4,false,300);r.squad.seen.members[1].role=16;
        r.w.receiver.world.character.peers[16]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{I(16)}},{2,{std::string("P16")}},{5,{I(32)}},{12,{I(55)}},{13,{I(300)}},{14,{I(300)}},{34,{I(5)}},{35,{I(16)}}});
        I a=111000,b=69000;const auto both=[&](I da,I db){r.mob(101,418,200,a-=da,111150);r.mob(102,419,400,b-=db,70000);r.w.observe(*r.quest,112,{});r.beat();};
        r.stand(320,300);both(0,0);both(0,0);r.cast(16);both(100,300);both(100,300);
        check(r.hunter.party_fights()==1&&r.hunter.goals.back().monster==419,"đội trưởng ở (300, 300) quay về phía đông: đánh con 419 trước mặt, không phải con 418 sau lưng");
        b=0;both(0,0);check(log.count("main-party=WIN task=255")==1,"hạ được 419\n"+log.text.str());
        r.cast(16);a=111000;b=69000;both(100,100);both(100,100);both(100,100);check(log.count("START")==1,"chiêu tới muộn của trận vừa xong: không mở trận mới");
        r.w.now+=1000;r.cast(16,100);both(300,300);both(300,300);
        check(log.count("START")==2&&r.hunter.goals.back().monster==418,"hai con cùng trước mặt: con vừa hạ xếp sau");
        Rig k(R"(,"boss_party":true)",two_bosses());k.stuck();k.w.now=41*minute;k.squad.team(4,false,300);k.squad.seen.members[1].role=16;
        k.w.receiver.world.character.peers[16]=r.w.receiver.world.character.peers[16];k.stand(320,300);
        const auto one=[&](I hp){k.mob(102,419,400,hp,70000);k.w.observe(*k.quest,112,{});k.beat();};
        one(69000);one(69000);k.cast(16);one(68000);one(67000);one(0);one(0);check(k.hunter.party_fights()==1,"hạ một con");
        k.w.now+=20000;one(70000);k.cast(16);one(69900);one(69800);k.cast(16);one(69700);check(log.count("task=255 monster=419 party=4 name")==2,"một hai chiêu: chưa vào lại");
        k.cast(16);one(69600);one(69500);check(log.count("main-party=START task=255")==3,"đội trưởng đánh lại nó thật: vào đánh");
    },
    [] {   // Trùm không hồi máu sau khi có người đánh dở: máu chưa đầy mà đứng yên thì không ai đang đánh, cứ đánh. Số người tính theo máu lúc này.
        Trip r(2);Log log;r.boss(50000);r.beat(5);check(log.count("START")==0&&r.squad.passes.empty(),"mới thấy: chưa biết có ai đang đánh không");
        r.beat(20);check(log.count("START")==1&&log.count("PASS")==0&&r.hunter.goals.back().actor==101,"máu đứng yên 10 giây: đánh, đúng con đó");
        check(log.count("need=2 size=2 round=first")==1,"còn 50.000 máu thì 2 người là đủ");
    },
    [] {   // Hai con cùng mã, một con người ngoài đang đánh: đội trưởng chọn con không ai đánh.
        Trip r;Log log;auto& all=r.w.receiver.world.population.monsters;
        for(I hp=90000;hp>88000;hp-=100){
            r.boss(hp);all[102]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(102)}},{6,{I(300)}},{7,{I(420)}},{9,{I(70000)}},{10,{I(111150)}},{11,{I(418)}},{12,{I(2)}}});
            r.beat();
        }
        check(log.count("START")==1&&r.hunter.goals.back().actor==102,"đánh con đang rảnh");
    },
    };
    int bad=0;
    for(const auto& run:cases)try{run();}catch(const std::exception& e){++bad;std::cerr<<"gameplay-quest-boss-party=FAIL "<<e.what()<<"\n";}
    return bad;
}
}
int main(){try{
    const int bad=real_run();pure();main_quest();trips();if(bad)return 1;
    std::cout<<"gameplay-quest-boss-party=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-boss-party=FAIL "<<e.what()<<"\n";return 1;}}
