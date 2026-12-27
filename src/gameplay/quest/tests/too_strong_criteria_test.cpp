// Tiêu chí xong của contract "Quái quá sức thì nâng sức mạnh rồi mới đánh" (KiemTheMobile#298, AGENTS.md). Bật bằng
// KTMBOT_KILL_TIME_CRITERIA; PR cài đặt bỏ cờ. Phần đầu là luật thuần trong contract/quest.hpp, phần sau là chính tuyến với Hunter giả.
// Số liệu như nhiệm vụ 254 thật: hạ quái 418, 111.150 máu.
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;
namespace q=ktmbot::gameplay::quest;
using R=q::Retry;
using W=g::PowerWhy;
namespace {
g::PowerMark mark(int level,int weapon=100,int forge=0){g::PowerMark m;m.level=level;m.gear[3]={weapon,forge};m.skills[194]=level/2;return m;}
g::PowerState at(g::PowerMark m,double rate=0,bool can_measure=false){return {std::move(m),false,true,rate,can_measure};}
void pure(){
    q::GivenUp x;x.fight={55,418,W::forecast,111150,300,370500,120000,0,1,300};x.tried={mark(32)};
    check(q::retry(x,{mark(32),false,false})==R::upgrade&&q::retry(x,{mark(33),false,false,2000})==R::upgrade,"còn nâng được thì nâng hết đã");
    check(q::retry(x,at(mark(32),300,true))==R::fight,"hết cỡ, mới chỉ đoán: đánh thử một lần cho chắc");
    x.measured=true;x.fight.why=W::slow;
    check(q::retry(x,at(mark(32),300,true))==R::shelve&&q::retry(x,at(mark(32),2000))==R::shelve,"đã đo thật ở tình trạng này mà vẫn quá: để lại");
    check(q::retry(x,at(mark(33),320,true))==R::shelve,"lên một cấp, tính ra vẫn 347 giây: làm việc khác tiếp");
    check(q::retry(x,at(mark(60),930,true))==R::fight,"lên cấp 60, tính ra 119,5 giây: quay lại, dù cấp đã vượt xa nhiệm vụ cấp 32");
    check(q::retry(x,at(mark(32,101),930))==R::fight&&q::retry(x,at(mark(32,100,1),930))==R::fight,"đổi món hoặc cường hóa cũng tính lại");
    check(q::retry(x,at(mark(33),0,true))==R::shelve,"mạnh lên mà chưa đo lại, còn việc khác: làm việc khác để đo");
    check(q::retry(x,at(mark(33),0,false))==R::fight,"mạnh lên, không còn việc nào để đo: đánh thử chính con đó");
    x.tried.push_back(mark(32,101));
    check(q::retry(x,at(mark(32),930))==R::shelve,"đổi đồ qua lại về tình trạng đã thử: không tính là mạnh lên");
    x.lacking=true;
    check(q::retry(x,{mark(32),true,true,300,true})==R::shelve,"vẫn thiếu bình mà không mua được: để lại");
    check(q::retry(x,at(mark(32),300,true))==R::fight,"lúc bị từ chối thiếu bình, nay đủ: đánh lại");
    x.refilled=true;check(q::retry(x,at(mark(32),300,true))==R::shelve,"cách đó chỉ dùng một lần");
    // Sửa theo con đã đo: quái này ăn đòn bằng nửa quái thường.
    auto z=x.fight;z.rate=150;check(q::expected_rate(z,600)==300.0,"đo được một nửa tốc độ chung: vẫn tính một nửa");
    z.rate=-50;check(q::expected_rate(z,600)==250.0,"quái hồi nhanh: trừ đúng phần chênh 350");
    z.usual=0;check(q::expected_rate(z,600)==600.0,"chưa có tốc độ chung lúc đó: lấy thẳng số nay");
    z=x.fight;z.why=W::forecast;z.rate=150;check(q::expected_rate(z,600)==600.0,"chưa đo trên con đó: lấy thẳng số nay");
    check(q::short_dps(x.fight)==627,"111.150 máu trong 120 giây cần 926,25 mỗi giây, có 300: thiếu 627");
    auto y=x.fight;y.rate=-20;check(q::short_dps(y)==947,"quái hồi nhanh hơn đánh: thiếu cả phần nó hồi");
    y.rate=2000;check(q::short_dps(y)==0,"không âm");
}
struct MockHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;unsigned stops=0;std::optional<g::TooStrong> refuse;
    bool hunt(const g::HuntGoal& goal)override{
        if(refuse&&!goal.trial)return false;
        if(goals.empty()||goals.back().monster!=goal.monster||goals.back().trial!=goal.trial||refuse)goals.push_back(goal);
        refuse.reset();return true;
    }
    void stop()override{++stops;}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    std::optional<g::TooStrong> too_strong()const override{return refuse;}
    c::TickResult tick(c::GameIo&)override{return refuse?c::TickResult::idle:c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,refuse?"quái quá sức":""};}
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
std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(55);d->npc_spots.push_back({55,18,{150,100}});
    d->monsters.push_back({55,418,35,"Vô Ưu Tử",true,{{{300,300},100,1}},111150});
    c::QuestDef x;x.id=254;x.kind=0;x.min_level=32;x.max_level=150;x.accept_npc=x.finish_npc=18;x.accept_map=x.finish_map=55;
    x.target=c::QuestTarget::kill_monster;x.target_map=55;x.target_id=418;x.target_count=1;x.reward.exp=1000;
    d->quests[254]=x;d->chain={254};return d;
}
struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;World w;std::unique_ptr<g::Activity> quest;
    Rig(){
        quest=q::make_main_quest(data(),{mover,hunter,buyer,builder,clicks});config("");
        w.bind(55,400,400,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(254)}},{3,{I(0)}}}}},32);
    }
    void config(const std::string& extra){
        quest->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"npc_probe_attempts":0)"+extra+"}"));}
    bool ready(){return w.with([&](c::GameIo& io){return quest->ready(io);});}
    // Một nhịp của bộ não: đưa tình trạng sức mạnh, hỏi ready rồi mới tick.
    void beat(const g::PowerState& power,int n=1){while(n-->0){w.now+=600;quest->set_power(power);if(ready())w.tick(*quest,0);}}
};
void main_quest(){
    Rig r;const g::PowerState weak{mark(32),false,false},full=at(mark(32),300,true);
    r.beat(full,3);
    check(r.hunter.goals.size()==1&&!r.hunter.goals[0].trial&&!r.quest->power_need(),"quái vừa sức: săn như thường");
    // Hunter đang đánh thì kết luận quá sức. Còn nâng được: dừng, nhường nhịp, báo bộ não.
    r.hunter.refuse=g::TooStrong{55,418,W::slow,111150,300,370500,120000,20000,1};
    r.beat(weak,3);
    const auto need=r.quest->power_need();
    check(need&&need->monster==418&&need->count==1&&!r.ready(),"quá sức: thôi săn, báo cần nâng sức mạnh, không sẵn sàng");
    check(r.hunter.goals.size()==1&&r.w.sent.empty()&&r.mover.goals.empty(),"không giao lại con đó, không gửi gói, không tự đi đâu");
    const auto focus=r.quest->focus();
    check(focus&&focus->task==254,"vẫn báo nhiệm vụ đang dở, để Sống sót mua bình và thức ăn");
    // Đã nâng hết cỡ mà không đổi được gì: để lại, chờ bao lâu cũng vậy.
    r.beat(full,2000);
    check(r.hunter.goals.size()==1&&!r.ready()&&r.quest->power_need(),"hết cỡ, đã đo thật: để con đó lại, chờ lâu không đánh lại");
    // Câu báo cho dashboard: tên quái, thời gian dự kiến, mốc, còn thiếu bao nhiêu.
    const auto say=r.quest->status().reason;
    for(const char* part:{"Vô Ưu Tử","6 phút 11 giây","2 phút","627"})check(say.find(part)!=std::string::npos,std::string("lý do thiếu \"")+part+"\": "+say);
    // Làm việc khác, mạnh lên. Tính ra vẫn quá thì chưa quay lại; tính ra dưới mốc thì quay lại ngay.
    r.beat(at(mark(33),320,true),5);
    check(!r.ready()&&r.hunter.goals.size()==1,"cấp 33 vẫn quá 2 phút: chưa quay lại");
    const auto up=at(mark(60),930,true);
    r.quest->set_power(up);check(r.ready(),"cấp 60, tính ra dưới 2 phút: sẵn sàng lại");
    r.beat(up,2);
    check(r.hunter.goals.size()==2&&r.hunter.goals.back().trial,"giao lại cho Hunter, bỏ qua phần tính trước");
    r.hunter.refuse=g::TooStrong{55,418,W::slow,111150,600,185250,120000,20000,2,930};r.beat(up,20);
    check(r.hunter.goals.size()==2&&!r.ready()&&r.quest->power_need()->count==2,"đánh thật vẫn quá: để lại, không lặp");
    // Đổi mốc trên dashboard: xét lại ngay.
    r.config(R"(,"hunt_max_kill_ms":600000)");r.hunter.refuse.reset();r.beat(up,2);
    check(r.ready()&&!r.quest->power_need(),"config mới: quên con đã để lại, săn lại");
}
}
int main(){try{
    pure();main_quest();
    std::cout<<"gameplay-quest-too-strong=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-too-strong=FAIL "<<e.what()<<"\n";return 1;}}
