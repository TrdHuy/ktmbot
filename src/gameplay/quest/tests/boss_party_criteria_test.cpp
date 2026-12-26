// Tiêu chí xong của contract "Tự tổ đội hạ trùm chính tuyến" (KiemTheMobile#318, AGENTS.md). Bật bằng KTMBOT_BOSS_PARTY_CRITERIA; PR cài đặt
// bỏ cờ. Phần đầu là luật thuần trong contract/boss_party.hpp, phần sau là chính tuyến với Hunter, Squad giả. Số liệu lấy từ trùm và
// sát thương thật đo ngày 26/12/2026; mã trùm, NPC, map ở đây chỉ là dữ liệu test.
#include "../contract/boss_party.hpp"
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <algorithm>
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
    std::vector<g::SquadGoal> goals;std::vector<I> passes;unsigned leaves=0;g::SquadView seen;
    bool gather(const g::SquadGoal& x)override{goals.push_back(x);return true;}
    g::SquadView view(const c::GameIo&)const override{return seen;}
    void leave()override{++leaves;seen={};}
    bool promote(I role)override{
        if(!seen.leader||role==17||std::ranges::none_of(seen.members,[&](const auto& m){return m.role==role;}))return false;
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
struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockSquad squad;World w;
    unsigned escorts=0;std::unique_ptr<g::Activity> quest;
    g::PowerState full{mark(32),false,true,300,true};
    explicit Rig(const std::string& extra=R"(,"boss_party":true)"){
        q::Ports ports{mover,hunter,buyer,builder,clicks};ports.squad=&squad;
        ports.escort=[this](c::GameIo&){++escorts;return c::TickResult::idle;};
        quest=q::make_main_quest(data(),ports);
        quest->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"npc_probe_attempts":0)"+extra+"}"));
        w.now=10*minute;stand(400,400);
    }
    void stand(int x,int y){w.bind(55,x,y,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(254)}},{3,{I(0)}}}}},32);}
    void boss(I hp){
        auto& all=w.receiver.world.population.monsters;all.clear();
        all[101]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(101)}},{6,{I(300)}},{7,{I(300)}},{9,{hp}},{10,{I(111150)}},{11,{I(418)}},{12,{I(2)}}});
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
    {   // Kẹt trùm: tới giờ thì có hẹn, tới chỗ hẹn, gom đội.
        Rig r;r.stuck();check(!r.meeting(),"ngoài giờ hẹn: chưa có hẹn");
        r.w.now=31*minute;r.beat(2);check(r.meeting()&&r.ready(),"giờ hẹn: có hẹn, sẵn sàng");
        check(!r.mover.goals.empty()&&r.mover.goals.back().map==55&&r.mover.goals.back().at.x==500&&r.mover.goals.back().at.y==500,"đi tới chỗ hẹn");
        r.stand(500,500);r.beat(2);
        check(!r.squad.goals.empty()&&r.squad.goals.back().need==2&&r.squad.goals.back().min_level<=1&&r.squad.goals.back().max_level>=150&&
              r.squad.goals.back().until_ms==40*minute&&r.squad.goals.back().why=="main","gom đội mọi cấp tới hết giờ hẹn");
        r.squad.team(2,true,500,false);r.beat(2);r.expect({"Vô Ưu Tử","có 2 người","cần 4"},"đang gom");
        check(r.hunter.party_fights()==0,"chưa gom xong: chưa đánh");
        // Không đủ người: nhường đội trưởng cho người kế.
        r.squad.team(2,true,500);r.w.now=41*minute;r.beat(3);
        check(r.squad.passes==std::vector<I>{18}&&r.hunter.party_fights()==0,"2 người, cần 4: nhường đội trưởng, không đánh ở vòng đầu");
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
        r.boss(110000);r.beat(3);
        check(r.hunter.party_fights()==1&&r.hunter.goals.back().party==4&&r.hunter.goals.back().monster==418,"trùm mất máu: đánh cùng");
    }
    {   // Bot không kẹt trùm: chỉ tới giúp từ nửa sau giờ gom, và khi còn mức giúp.
        Rig r;r.beat(3);r.w.now=31*minute;check(!r.meeting(),"nửa đầu giờ gom dành cho người kẹt trùm");
        r.w.now=36*minute;r.beat(2);check(r.meeting(),"nửa sau: đi giúp");
        Rig no(R"(,"boss_party":true,"boss_party_help_ms":0)");no.beat(3);no.w.now=36*minute;no.beat(2);check(!no.meeting(),"mức giúp 0: không đi giúp");
    }
}
}
int main(){try{
    pure();main_quest();
    std::cout<<"gameplay-quest-boss-party=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-boss-party=FAIL "<<e.what()<<"\n";return 1;}}
