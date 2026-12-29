// Tiêu chí xong của contract "Quái quá sức thì nâng sức mạnh rồi mới đánh" (KiemTheMobile#298, AGENTS.md).
// Phần đầu là luật thuần trong contract/quest.hpp, phần sau là chính tuyến với Hunter giả.
// Số liệu như nhiệm vụ 254 thật: hạ quái 418, 111.150 máu.
#include "../contract/quest.hpp"
#include "../saved.hpp"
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
    std::vector<g::HuntGoal> goals;unsigned stops=0;std::optional<g::TooStrong> refuse;bool busy=false;   // busy: còn đòn chờ server trả lời
    bool hunt(const g::HuntGoal& goal)override{
        if(refuse&&!goal.trial)return false;
        if(goals.empty()||goals.back().monster!=goal.monster||goals.back().trial!=goal.trial||refuse)goals.push_back(goal);
        refuse.reset();return true;
    }
    void stop()override{++stops;}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    std::optional<g::TooStrong> too_strong()const override{return refuse;}
    c::TickResult tick(c::GameIo&)override{busy=false;return refuse?c::TickResult::idle:c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {busy,refuse?"quái quá sức":""};}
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
// Bot chết là thua một lần (KiemTheMobile#308): đi đúng đường của quái quá sức.
void defeat(){
    // Luật thuần: chết tính là đã đo. Tốc độ hạ vẫn đủ, chỉ là bot chịu không nổi.
    q::GivenUp x;x.fight={55,418,W::defeat,30000,300,100000,120000,20000,1,300};x.tried={mark(52)};x.measured=true;
    check(q::retry(x,{mark(52),false,false,300,true})==R::upgrade,"chết xong: nâng hết cỡ đã");
    check(q::retry(x,at(mark(52),300,true))==R::shelve&&q::retry(x,at(mark(52),300))==R::shelve,"không đổi được gì: để lại, kể cả khi hết việc khác");
    check(q::retry(x,at(mark(53),300,true))==R::fight&&q::retry(x,at(mark(52,100,1),300,true))==R::fight,"lên cấp hoặc cường hóa: quay lại");
    check(q::retry(x,at(mark(90),300,true))==R::fight,"vượt cấp bao nhiêu cũng quay lại");

    // Chính tuyến. Lúc chết: túi hết bình. Sống sót hồi sinh, mua bình xong rồi hoạt động mới được tick.
    Rig r;const auto die=[&](int count){
        r.hunter.refuse=g::TooStrong{55,418,W::defeat,30000,300,100000,120000,20000,count,300};
        r.w.receiver.world.character.role.set(16,I(0));r.w.observe(*r.quest,166,{});r.w.receiver.world.character.role.set(16,I(100));};
    const auto full=at(mark(52),300,true);g::PowerState empty=full;empty.lacking=true;
    r.beat(empty,3);check(r.hunter.goals.size()==1,"đang săn, vừa hết bình");
    die(1);const auto need=r.quest->power_need();
    check(need&&need->why==W::defeat&&need->count==1&&!r.ready(),"báo bộ não ngay trong observe, chưa cần được tick");
    check(r.quest->focus()&&r.quest->focus()->task==254,"vẫn báo nhiệm vụ đang dở, để Sống sót mua bình");
    r.quest->set_power({mark(52),false,false,300,true});
    const auto say=r.quest->status().reason;check(say.find("Vô Ưu Tử")!=std::string::npos&&say.find("hạ bot")!=std::string::npos,"câu cho người đọc: "+say);
    r.beat(full,2);check(r.hunter.goals.size()==2&&r.hunter.goals.back().trial,"lúc chết thiếu bình, nay đã đủ: đánh lại");
    r.quest->set_power(empty);die(2);r.beat(full,2000);
    check(r.hunter.goals.size()==2&&!r.ready()&&r.quest->power_need()->count==2,"chết nữa, dù lại hết bình: để lại, chờ bao lâu cũng vậy");
    const auto left=r.quest->status().reason;
    check(left.find("Để lại")!=std::string::npos&&left.find("hạ bot")!=std::string::npos&&left.find("để hạ, tối đa")==std::string::npos,"nói là bot chết, không nói là đánh lâu: "+left);
    r.beat(at(mark(53),300,true),2);check(r.hunter.goals.size()==3,"lên một cấp: đánh lại một lần");
    die(3);r.beat(at(mark(53),300,true),2000);check(r.hunter.goals.size()==3&&!r.ready(),"vẫn chết: lại phải mạnh hơn nữa");

    // Chết mà không thiếu gì: không có lượt đánh lại nào.
    Rig z;z.beat(full,3);z.hunter.refuse=g::TooStrong{55,418,W::defeat,30000,300,100000,120000,20000,1,300};z.w.observe(*z.quest,166,{});
    z.beat(full,2000);check(z.hunter.goals.size()==1&&!z.ready(),"thua một lần là đổi hướng");

    // Chết lúc còn đòn chờ, Sống sót hồi sinh và mua đủ bình trước khi Hunter đóng đòn đó: câu "đã thua" cũ không được tính thành lần thua mới.
    Rig y;y.beat(empty,3);y.quest->set_power(empty);y.hunter.busy=true;
    y.hunter.refuse=g::TooStrong{55,418,W::defeat,30000,300,100000,120000,20000,1,300};y.w.observe(*y.quest,166,{});
    check(y.quest->power_need()&&!y.ready(),"còn đòn chờ: vẫn biết đã thua");
    y.beat(full,4);check(y.hunter.goals.size()==2&&y.hunter.goals.back().trial&&y.ready(),"đóng xong đòn cũ: vẫn được đánh lại lần đó");
}
}
// Trí nhớ qua lần khởi động lại (KiemTheMobile#363, AGENTS.md mục cùng tên).
void remembered(){
    const auto full=at(mark(52),300,true);
    const auto lose=[&](Rig& r,int count){
        r.hunter.refuse=g::TooStrong{55,418,W::defeat,30000,300,100000,120000,20000,count,300};
        r.w.receiver.world.character.role.set(16,I(0));r.w.observe(*r.quest,166,{});r.w.receiver.world.character.role.set(16,I(100));};
    const auto recall=[](Rig& r,const std::string& saved){return r.w.with([&](c::GameIo& io){return r.quest->recall(saved,io);});};
    Rig a;check(a.quest->memory().empty(),"chưa vướng con nào: không có gì để nhớ");
    a.beat(full,3);lose(a,1);a.beat(full,50);
    const auto saved=a.quest->memory();
    check(!saved.empty()&&!a.ready(),"đã để trùm lại");a.beat(full,200);check(a.quest->memory()==saved,"không có gì mới thì văn bản không đổi");
    {   // Khởi động lại: không đánh thử lại, câu cho người đọc vẫn đúng, mạnh lên mới quay lại.
        Rig b;check(recall(b,saved),"đọc lại được");b.beat(full,2000);
        check(b.hunter.goals.empty()&&!b.ready()&&b.quest->power_need()&&b.quest->power_need()->monster==418,"không đánh lại y như cũ");
        check(b.quest->power_need()->count==0,"số lần tính lại từ đầu, để lần thua mới vẫn là mới");
        check(b.quest->status().reason.find("Để lại Vô Ưu Tử")!=std::string::npos,"lý do: "+b.quest->status().reason);
        b.beat(at(mark(53),300,true),2);check(b.hunter.goals.size()==1&&b.hunter.goals.back().trial,"lên một cấp: đánh lại một lần");
        // Tắt giữa trận đánh lại: trận dở không phải kết quả, vào lại vẫn được đánh.
        Rig c;check(recall(c,b.quest->memory()),"đọc lại được lúc đang đánh lại");c.beat(at(mark(53),300,true),2);
        check(c.hunter.goals.size()==1&&c.hunter.goals.back().trial,"đánh tiếp lượt còn dở");
        lose(c,1);c.beat(at(mark(53),300,true),2000);check(c.hunter.goals.size()==1&&!c.ready(),"thua nữa: để lại");
        Rig d;check(recall(d,c.quest->memory()),"đọc lại lần nữa");d.beat(full,500);d.beat(at(mark(53),300,true),500);
        check(d.hunter.goals.empty(),"nhớ mọi tình trạng sức mạnh đã thua, không chỉ lần cuối");
    }
    {   // Trong lúc tắt, người đã đổi khóa của luật 2 phút: quên, như khi đổi lúc đang chơi.
        Rig b;b.config(R"(,"hunt_max_kill_ms":600000)");check(recall(b,saved),"đọc được");b.beat(full,2);
        check(b.hunter.goals.size()==1&&!b.quest->power_need(),"khóa đã đổi: đánh lại");
        Rig k;k.config(R"(,"loot_radius":900)");
        check(recall(k,saved),"đọc được");k.beat(full,200);check(k.hunter.goals.empty(),"khóa khác đổi: vẫn nhớ");
    }
    {   // Người đã trả nhiệm vụ đó trong lúc bot tắt: bỏ.
        Rig b;b.w.bind(55,400,400,{},32);check(recall(b,saved),"đọc được");b.w.observe(*b.quest,166,{});
        check(!b.quest->power_need(),"không còn giữ nhiệm vụ đó: quên con đã để lại");
    }
    for(const int why:{-1,5}){   // lý do ngoài danh sách: hỏng, không đem đi tra tên
        g::TooStrong odd;odd.why=W(why);g::quest::Saver out(1);save(out,odd);
        g::quest::Loader in(out.text());int version=0;in>>version;g::TooStrong got;load(in,got);check(!in.done(),"lý do lạ: không đọc được");
    }
    for(const auto& bad:{std::string{},std::string("rác"),std::string("999 1 2 3"),saved.substr(0,saved.size()/2),saved.substr(0,saved.size()-1),saved+"1"}){
        Rig b;check(!recall(b,bad),"văn bản hỏng: báo không đọc được");b.beat(full,3);
        check(b.hunter.goals.size()==1&&!b.quest->power_need(),"văn bản hỏng: chơi như chưa nhớ gì");
    }
}
int main(){try{
    pure();main_quest();
    defeat();
    remembered();
    std::cout<<"gameplay-quest-too-strong=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-too-strong=FAIL "<<e.what()<<"\n";return 1;}}
