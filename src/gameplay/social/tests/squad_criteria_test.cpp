// Tiêu chí xong của contract đội Hải Tặc cho module social (AGENTS.md mục "Đội tự lập"). Khung thử như b6_criteria_test: World
// của ktmcore nhận đúng gói server. Bot là role 17, cấp 52.
#include "../contract/shout.hpp"
#include "../contract/social.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace so=ktmbot::gameplay::social;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}

// Layout tối thiểu của các gói đội, gia tộc, bang mà test gửi tới (tên như schema thật của ktmcore).
static s::Schema b6_schema(){
    s::Schema schema{{"role_data_mini",{{"int","int","text"},{}}},
                     {"team_info",{{"int","int","*role_data_mini"},{}}},
                     {"team_member_changed",{{"int","int","int","int","int","int","int","text"},{}}},
                     {"team_member_attributes",{{"int","int","int","int","int","int","int","int"},{}}},
                     {"family_info",{{"int","text","text","int","text","int","int","text"},{}}},
                     {"family_member",{{"int","int","text"},{}}},
                     {"family",{{"int","text","int","int","text","text","*family_member"},{}}},
                     {"guild_infomation",{{"int","text"},{}}},
                     {"sprite_chat",{{"text","text","text","int"},{}}}};
    ktmcore::session::install_world_layouts(schema);
    return schema;
}

// GameData giả: map 6 và 35 với quyền tổ đội đặt theo từng ca.
struct Data final : c::GameData {
    std::string sha=std::string(64,'b');std::vector<c::Gate> none;std::map<int,c::MapInfo> maps;
    c::AttackSkill attack{1,200,0};
    Data(){
        for(int id:{6,35}){
            c::MapInfo m;m.id=id;m.width=4000;m.height=4000;
            m.team={true,true,true,true,true,true,true};
            maps[id]=m;
        }
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
};

static std::string phase(c::RequestPhase p){
    switch(p){
    case c::RequestPhase::confirmed:return "confirmed";case c::RequestPhase::rejected:return "rejected";
    case c::RequestPhase::timed_out:return "timed_out";case c::RequestPhase::indeterminate:return "indeterminate";
    default:return "other";
    }
}

// Một bot thật sự (role 17 "A" ở map 6, (100,100), cấp 10) với World của core, nhật ký ý định và gói đã gửi.
struct Rig {
    ktmcore::session::Receiver receiver;
    s::Schema schema=b6_schema();
    c::SessionIdentity id{"A","qa",17,2,3};
    std::vector<s::Frame> sent;
    std::vector<std::string> journal;   // "start", rồi phase khi đóng
    std::vector<std::string> intents;   // mã ý định đã mở
    // Lần đóng mà nhật ký ý định thật không ghi được, theo đúng luật của Store::finish_gameplay_intent
    // (src/persistence/store.hpp): Evidence::server chỉ ghi indeterminate, hoặc confirmed/rejected kèm server_observed,
    // postcondition_verified và receipt không rỗng. Không ghi được thì ý định kẹt pending và bot bị khóa.
    std::size_t unsaved=0;
    std::uint64_t now=1000;
    std::ostringstream log;
    explicit Rig(s::Object extra={}){
        s::Object role{{1,{I(17)}},{2,{std::string("A")}},{5,{I(52)}},{6,{I(0)}},{8,{I(0)}},{12,{I(6)}},{13,{I(100)}},
                       {14,{I(100)}},{16,{I(100)}},{17,{I(100)}},{38,{I(0)}},{39,{I(0)}}};
        for(auto& [k,v]:extra){
            auto it=std::find_if(role.begin(),role.end(),[&](const auto& p){return p.first==k;});
            if(it!=role.end())it->second=v;else role.emplace_back(k,v);
        }
        receiver.world.bind(std::move(role));
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& q,const std::string&){journal.push_back("start");intents.push_back(q.intent_id);return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            journal.push_back(phase(o.phase));
            const bool saved=o.phase==c::RequestPhase::indeterminate||
                ((o.phase==c::RequestPhase::confirmed||o.phase==c::RequestPhase::rejected)&&
                 o.server_observed&&o.postcondition_verified&&!receipt.empty());
            if(!saved)++unsaved;
            return saved;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){
            sent.push_back({command,s::Bytes(body.begin(),body.end())});return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(g::Capability& cap,std::uint64_t step=600){
        now+=step;
        auto* old=std::cout.rdbuf(log.rdbuf());
        const auto r=with([&](c::GameIo& io){return cap.tick(io);});
        std::cout.rdbuf(old);
        return r;
    }
    void deliver(std::initializer_list<g::Capability*> caps,const s::Frame& frame){
        auto ev=receiver.world.receive(frame,schema,true,I(now));
        auto* old=std::cout.rdbuf(log.rdbuf());
        with([&](c::GameIo& io){for(auto* cap:caps)cap->observe(frame,ev,io);return 0;});
        std::cout.rdbuf(old);
    }
    void see(I other,const std::string& name,I map,I x,I y){
        receiver.world.character.peers[other]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{other}},{2,{name}},{12,{map}},{13,{x}},{14,{y}}});
    }
    // Người chơi đang thấy: cấp thẻ 5, đội thẻ 34, đội trưởng thẻ 35 (thẻ RoleData: ktmcore đổi từ RoleDataMini, remote.cpp).
    void stand(I other,I level,I team=-1,I leader=-1){
        receiver.world.character.peers[other]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{other}},{2,{std::string("P")+std::to_string(other)}},{5,{level}},{12,{I(6)}},{13,{I(200)}},{14,{I(100)}},
                      {34,{team}},{35,{leader}}});
    }
    [[nodiscard]] std::size_t count(int command)const{
        return std::size_t(std::count_if(sent.begin(),sent.end(),[&](const s::Frame& f){return f.command==command;}));
    }
    [[nodiscard]] std::string body(int command)const{
        for(auto it=sent.rbegin();it!=sent.rend();++it)if(it->command==command)return std::string(it->body.begin(),it->body.end());
        return {};
    }
    [[nodiscard]] std::size_t phases(const std::string& p)const{return std::size_t(std::count(journal.begin(),journal.end(),p));}
    [[nodiscard]] bool logged(const std::string& text)const{return log.str().find(text)!=std::string::npos;}
};

static s::Frame text(int command,const std::string& body){return {command,s::Bytes(body.begin(),body.end())};}
static s::Frame team_info(const s::Schema& schema,I team,I leader,std::initializer_list<std::pair<I,std::string>> members){
    s::List rows;
    for(const auto& [role,name]:members)rows.push_back(s::Value{s::Object{{2,{role}},{3,{name}}}});
    auto body=s::encode_message(schema,"team_info",s::Object{{1,{team}},{2,{leader}},{3,{rows}}});
    check(bool(body),"dựng team_info");
    return {50018,std::move(*body)};   // 50018: vào đội (50020 là bảng tìm đội, ktmcore không đổi đội)
}

static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& patch="{}"){return fixture::behavior(patch);}

static g::SquadGoal goal(int need=2,std::uint64_t until=600000){
    g::SquadGoal x;x.map=6;x.at={100,100};x.min_level=50;x.max_level=59;x.need=need;x.until_ms=until;x.why="pirate";return x;
}
struct Bot {
    Rig r;std::unique_ptr<g::Squad> squad;
    explicit Bot(const std::string& extra="",int need=2):squad(so::make_squad(std::make_shared<Data>())){
        squad->set_behavior_config(cfg(R"({"social_retry_ms":10000,"reply_ms":3000)"+extra+"}"));
        check(squad->gather(goal(need)),"nhận việc gom đội");
    }
    void run(int n){for(int i=0;i<n;++i)check(r.tick(*squad)!=c::TickResult::failed,"gom đội không làm bot dừng");}
    g::SquadView view(){return r.with([&](c::GameIo& io){return squad->view(io);});}
    void lead(){r.deliver({squad.get()},text(50017,"5"));}
};
// ----- Rao tìm tổ đội (KiemTheMobile#467) -----
constexpr std::uint64_t kUntil=600000,kHold=120000,kStep=600;
static g::SquadGoal called(int need=2){auto x=goal(need,kUntil);x.title="Hải Tặc";x.leave_server_ms=729166*86400000LL+(15*60+10)*60000LL;return x;}
static std::string words(const Rig& r,int nth=-1){   // nội dung câu chat đã gửi
    std::vector<std::string> all;
    for(const auto& f:r.sent)if(f.command==159){const auto row=s::decode_message(r.schema,"sprite_chat",f.body);check(bool(row),"đọc lại gói 159");
        for(const auto& [k,v]:*row)if(k==3)all.push_back(std::get<std::string>(v.data));}
    if(all.empty())return {};
    return nth<0?all.back():all.at(std::size_t(nth));
}
static I channel_of(const s::Schema& schema,const s::Frame& f){
    const auto row=s::decode_message(schema,"sprite_chat",f.body);check(bool(row),"đọc lại gói 159");
    for(const auto& [k,v]:*row)if(k==4)return std::get<I>(v.data);
    return 0;
}
static s::Frame chat(const s::Schema& schema,const std::string& from,const std::string& text,I channel=8){
    auto body=s::encode_message(schema,"sprite_chat",s::Object{{1,{from}},{2,{std::string()}},{3,{text}},{4,{channel}}});check(bool(body),"dựng chat");
    return {159,std::move(*body)};
}
// Một bot đang gom việc có title, config mặc định của repo (social_retry_ms 60 giây, reply_ms 15 giây) trừ phần đổi.
struct Caller : Bot {
    explicit Caller(const std::string& patch="{}",g::SquadGoal what=called(),s::Object role={}):Bot(){
        r=Rig(std::move(role));squad=so::make_squad(std::make_shared<Data>());squad->set_behavior_config(cfg(patch));check(squad->gather(what),"nhận việc");
    }
    void until(std::uint64_t at){while(r.now<at)run(1);}
    void hears(const std::string& from,const std::string& text){r.deliver({squad.get()},chat(r.schema,from,text));}
};
// Server giả cho nhiều bot cùng chỗ hẹn: chuyển gói đội và chat, mọi người thấy nhau. Người chơi (squad rỗng) nhận mọi lời mời ngay.
struct Square {
    struct Who {std::unique_ptr<Rig> rig;std::unique_ptr<g::Squad> squad;I team=-1;std::size_t served=0;std::uint64_t comes=0;bool here=false;int invited=0;bool formed=false,gave=false,picky=false;};
    std::map<I,Who> who;std::map<I,std::vector<I>> teams;I next=100;std::uint64_t now=1000;
    std::vector<std::pair<I,std::string>> said,talk;std::size_t biggest_before_hold=0;
    void add(I id,std::uint64_t comes=0,bool player=false,I level=55){
        auto& w=who[id];w.comes=comes;w.rig=std::make_unique<Rig>(s::Object{{1,{id}},{2,{"P"+std::to_string(id)}},{5,{level}}});w.rig->id.role_id=id;
        if(!player){w.squad=so::make_squad(std::make_shared<Data>());w.squad->set_behavior_config(cfg());}
    }
    void give(Who& w,const s::Frame& f){
        w.rig->now=now;
        if(w.squad)w.rig->deliver({w.squad.get()},f);else w.rig->deliver({},f);
    }
    void look(){
        for(auto& [me,w]:who){
            for(auto& [id,x]:who){
                if(id==me||!x.here||!w.here)continue;
                w.rig->stand(id,x.rig->receiver.world.character.role.number(5),x.team,x.team<0?-1:teams.at(x.team).front());
            }
        }
    }
    void roster(I team){
        s::List rows;for(const I id:teams.at(team))rows.push_back(s::Value{s::Object{{2,{id}},{3,{"P"+std::to_string(id)}}}});
        for(const I id:teams.at(team)){
            auto body=s::encode_message(who.at(id).rig->schema,"team_info",s::Object{{1,{team}},{2,{teams.at(team).front()}},{3,{rows}}});check(bool(body),"dựng team_info");
            give(who.at(id),{50018,std::move(*body)});
        }
        look();
    }
    void join(I id,I team){
        auto& w=who.at(id);const auto it=teams.find(team);
        if(w.team>=0||it==teams.end()||it->second.size()>=6)return;
        w.team=team;it->second.push_back(id);roster(team);
        if(it->second.size()>biggest_before_hold&&now+kHold<kUntil)biggest_before_hold=it->second.size();
    }
    void serve(I me,const s::Frame& f){
        auto& w=who.at(me);const std::string body(f.body.begin(),f.body.end());
        if(f.command==50017&&w.team<0){w.team=next++;teams[w.team]={me};give(w,text(50017,std::to_string(w.team)));look();}
        else if(f.command==50016){
            auto& x=who.at(std::stoll(body));++x.invited;
            if(x.team>=0||teams.at(w.team).size()>=6)return;
            if(x.picky)return;   // người chơi chỉ muốn vào đúng đội mình xin
            if(!x.squad)join(std::stoll(body),w.team);else give(x,text(50016,std::to_string(w.team)+":"+std::to_string(me)+":P"+std::to_string(me)));
        }else if(f.command==50018){
            const I other=std::stoll(body),team=std::stoll(body.substr(body.find('|')+1));join(other<0?me:other,team);
        }else if(f.command==50025&&w.team>=0){
            auto& t=teams.at(w.team);const I team=w.team;std::erase(t,me);w.team=-1;give(w,text(50025,""));
            if(t.empty())teams.erase(team);else roster(team);
            look();
        }else if(f.command==159){
            const auto line=s::decode_message(w.rig->schema,"sprite_chat",f.body);std::string t;for(const auto& [k,v]:*line)if(k==3)t=std::get<std::string>(v.data);
            std::string to;for(const auto& [k,v]:*line)if(k==2)to=std::get<std::string>(v.data);
            const auto channel=channel_of(w.rig->schema,f);(channel==4||channel==7?talk:said).push_back({me,t});
            for(auto& [id,x]:who)if((channel!=4||x.team==w.team)&&(channel!=7||to=="P"+std::to_string(id)||id==me))give(x,chat(x.rig->schema,"P"+std::to_string(me),t,channel));
        }
    }
    void run(std::uint64_t to){
        while(now<to){
            now+=kStep;
            for(auto& [id,w]:who)if(!w.here&&now>=w.comes){w.here=true;look();}
            for(auto& [id,w]:who){
                if(!w.squad||!w.here||w.gave)continue;
                w.rig->now=now;
                // Như các hoạt động: đủ người là chốt đội, từ đó chỉ tick khi Squad bận; vừa nhường chỗ thì thôi chuyến.
                if(w.rig->with([&](c::GameIo& io){return w.squad->view(io).gave_seat;})){w.gave=true;w.squad->leave();continue;}
                w.formed=w.formed||complete(id);
                if(w.formed&&!w.squad->status().busy)continue;
                if(!in_team(id))check(w.squad->gather(called()),"nhận việc gom");
                check(w.rig->tick(*w.squad,0)!=c::TickResult::failed,"không dừng bot");
                while(w.served<w.rig->sent.size()){const auto f=w.rig->sent[w.served++];serve(id,f);}
            }
        }
    }
    // Người chơi bấm "xin vào đội" ở một thành viên: server chuyển đơn cho đội trưởng, không xét đội đã đầy.
    void ask(I id,I member){
        const I lead=teams.at(who.at(member).team).front();
        auto body=s::encode_message(who.at(lead).rig->schema,"role_data_mini",s::Object{{2,{id}},{3,{"P"+std::to_string(id)}}});check(bool(body),"dựng đơn");
        give(who.at(lead),{50027,std::move(*body)});
    }
    void guest(I id,std::uint64_t comes){add(id,comes,true);who.at(id).picky=true;}
    std::set<I> gave()const{std::set<I> out;for(const auto& [id,w]:who)if(w.gave)out.insert(id);return out;}
    bool in_team(I id){auto& w=who.at(id);return w.squad&&w.rig->with([&](c::GameIo& io){return w.squad->view(io).in_team;});}
    bool complete(I id){auto& w=who.at(id);w.rig->now=now;return w.rig->with([&](c::GameIo& io){return w.squad->view(io).complete;});}
    std::vector<std::size_t> shape()const{std::vector<std::size_t> out;for(const auto& [id,t]:teams)out.push_back(t.size());std::sort(out.rbegin(),out.rend());return out;}
    std::string story()const{
        std::string out="đội:";for(const auto n:shape())out+=" "+std::to_string(n);
        for(const auto& [id,w]:who)out+="\n--- "+std::to_string(id)+" đội "+std::to_string(w.team)+"\n"+w.rig->log.str();
        return out;
    }
    std::size_t callers()const{std::set<I> out;for(const auto& [id,t]:said)out.insert(id);return out.size();}
    std::size_t unsaved()const{std::size_t n=0;for(const auto& [id,w]:who)n+=w.rig->unsaved;return n;}
};
static void shouting(){
    {   // Tới một mình: lập đội rồi rao ở kênh thế giới, đúng giờ máy chủ. Câu hai sau 5 phút, không có câu ba.
        Caller b;b.run(3);check(b.r.sent.empty(),"vừa tới: chờ xem có ai không");b.run(4);check(b.r.count(50017)==1,"một mình: lập đội");
        b.lead();b.until(b.r.now+so::shout_turn(17)+2*kStep);
        check(b.r.count(159)==1&&channel_of(b.r.schema,b.r.sent.back())==8,"rao ở kênh thế giới");
        check(words(b.r)=="Hải Tặc tìm đội: cấp 50 tới 59, còn 5 chỗ. Hẹn ở @GOTO_6_100_100, 15:10 đi. Tới nơi mình mời vào đội.","câu rao: "+words(b.r));
        b.hears("A",words(b.r));check(b.r.logged("squad=SHOUT-ECHO")&&!b.r.logged("squad=HEARD"),"nghe lại câu của mình: server đã nhận");
        check(b.squad->status().reason.find("đã rao lúc 15:00, còn 5 chỗ")!=std::string::npos,"lý do cho dashboard: "+b.squad->status().reason);
        const auto first=b.r.now;b.until(first+296000);check(b.r.count(159)==1,"chưa đủ 5 phút");b.until(first+302000);check(b.r.count(159)==2,"câu thứ hai");
        b.until(kUntil+5000);check(b.r.count(159)==2&&!b.view().complete,"không có câu ba; một mình thì chưa xong");
        check(b.r.logged("squad=SHOUT-LOST"),"câu hai không nghe lại được: ghi log, không gửi lại");
        b.squad->leave();b.run(2);check(b.r.count(50025)==1&&b.r.unsaved==0,"hết giờ: rời đội như cũ");
    }
    {   // Tắt party_shout, hoặc title rỗng: như trước. Kênh gia tộc khi có family.
        Caller off(R"({"party_shout":false})");off.until(60000);check(off.r.sent.empty(),"tắt: tới một mình thì đứng chờ");
        off.r.stand(18,55);off.run(1);off.lead();off.until(90000);check(off.r.count(50017)==1&&off.r.count(159)==0,"tắt: không rao");
        auto ours=called();ours.family=77;ours.any_size=true;ours.title="Vượt ải gia tộc";ours.max_level=2147483647;
        Caller kin("{}",ours,{{5,{I(19+33)}}});kin.run(8);kin.lead();kin.until(kin.r.now+20000);
        check(kin.r.count(159)==1&&channel_of(kin.r.schema,kin.r.sent.back())==3&&words(kin.r).find("càng đông càng tốt")!=std::string::npos,"kênh gia tộc");
    }
    {   // Dưới cấp 20: không chat thế giới mà vẫn lập đội, mời người.
        auto low=called();low.min_level=10;low.max_level=19;
        Caller b("{}",low,{{5,{I(15)}}});b.run(8);b.lead();b.r.stand(18,15);b.until(60000);
        check(b.r.count(159)==0&&b.r.count(50016)>=1,"dưới cấp 20");
    }
    {   // Nghe đội khác rao lúc còn đang đi tới: không lập đội ngay, chờ họ mời; không ai mời thì lập, và không rao nữa.
        Caller b;const std::string line="Hải Tặc tìm đội: cấp 50 tới 59, còn 3 chỗ. Hẹn ở <color=#3dfff9><link=\"GoTo_6_100_100\">[Ba Lăng (5, 5)]</link></color>, 15:10 đi. Tới nơi mình mời vào đội.";
        b.hears("Người Chơi",line);check(b.r.logged("squad=HEARD role=17 title=Hải Tặc from=Người Chơi seats=3"),"ghi câu nghe được");
        b.until(50000);check(b.r.sent.empty(),"chờ họ mời");b.until(70000);check(b.r.count(50017)==1,"không ai mời: tự lập");
        b.lead();b.until(590000);check(b.r.count(159)==0,"đã nghe đội khác rao, hết 10 phút mới được rao");
        Caller other;other.hears("X","Bí Cảnh tìm đội: cấp 80 trở lên, còn 3 chỗ. Hẹn ở @GOTO_6_100_100, 15:10 đi. Tới nơi mình mời vào đội.");
        other.hears("X","Hải Tặc tìm đội: cấp 50 tới 59, còn 3 chỗ. Hẹn ở @GOTO_7_100_100, 15:10 đi. Tới nơi mình mời vào đội.");
        other.run(8);other.lead();other.until(30000);check(other.r.count(159)==1,"việc khác, map khác: vẫn rao");
    }
    {   // Mười lăm giây một câu thế giới, tính cả câu của việc khác.
        Caller b;b.run(8);b.lead();b.until(b.r.now+15000);b.hears("A","Bí Cảnh");const auto at=b.r.now;   // lượt của role 17 là 18 giây
        b.until(at+14000);check(b.r.count(159)==0,"chưa đủ 15 giây");b.until(at+18000);check(b.r.count(159)==1,"đủ thì rao");
    }
    {   // Đội trưởng ở xa chỗ hẹn thì không rao. Mất kết nối rồi vào gom lại thì không rao lại từ đầu.
        Caller b;b.run(8);b.lead();b.r.receiver.world.character.role.set(13,I(900));b.until(60000);check(b.r.count(159)==0,"chưa đứng ở chỗ hẹn");
        b.r.receiver.world.character.role.set(13,I(100));b.run(2);check(b.r.count(159)==1,"về chỗ thì rao");
        b.squad->interrupted([](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;});
        b.r.receiver.world.team.clear();check(b.squad->gather(called()),"gom lại");b.run(8);b.lead();b.until(200000);check(b.r.count(159)==1,"vẫn là câu một");
    }
    {   // Đơn xin vào đội: hợp thì đồng ý, lệch cấp hoặc chưa thấy thì để nguyên.
        Caller b;b.run(8);b.lead();b.until(30000);
        const auto ask=[&](I id){auto body=s::encode_message(b.r.schema,"role_data_mini",s::Object{{2,{id}},{3,{"P"+std::to_string(id)}}});check(bool(body),"dựng đơn");b.r.deliver({b.squad.get()},{50027,std::move(*body)});};
        b.r.stand(30,80);ask(30);ask(31);b.run(3);check(b.r.count(50018)==0,"lệch cấp, chưa thấy: không trả lời");
        b.r.stand(31,55);b.run(1);check(b.r.count(50018)==1&&b.r.body(50018)=="31|5","tới nơi thì đồng ý: "+b.r.body(50018));
        b.r.deliver({b.squad.get()},team_info(b.r.schema,5,17,{{17,"A"},{31,"P31"}}));b.run(1);check(b.r.unsaved==0&&b.view().members.size()==2,"đã vào đội");
    }
    {   // Lời mời vào đội chỉ còn chỗ chừa: giữ lại, tới phần cuối giờ gom thì nhận.
        Caller b;for(I id=20;id<24;++id)b.r.stand(id,55,5,20);
        b.r.deliver({b.squad.get()},text(50016,"5:20:P20"));b.until(kUntil-kHold-2*kStep);
        check(b.r.sent.empty()&&b.r.logged("squad=HOLD role=17 team=5 size=4"),"đứng chờ, không lập đội khác");
        b.until(kUntil-kHold+2*kStep);check(b.r.count(50018)==1,"gần giờ đi mà còn trống: vào nốt");
        Caller human;human.r.stand(20,55,5,20);human.r.deliver({human.squad.get()},text(50016,"5:20:P20"));human.run(1);check(human.r.count(50018)==1,"đội còn rộng: vào ngay");
    }
}
static void crowd(){
    {   // Tám bot cùng tới: một đội rao, bốn người một đội, hai người chờ chỗ chừa rồi vào nốt; không đội nào lỡ giờ.
        Square q;for(I id:{11,12,13,14,15,16,17,18})q.add(id);
        q.run(kUntil-kHold-kStep);
        check(q.callers()==1&&q.said.size()==2,"chỉ một đội rao, hai câu: "+std::to_string(q.callers())+"/"+std::to_string(q.said.size()));
        check(q.biggest_before_hold==4,"chừa hai chỗ: "+std::to_string(q.biggest_before_hold));
        q.run(kUntil-kHold/2);check(q.shape()==std::vector<std::size_t>({6,2}),"gần giờ đi: sáu và hai, như trước khi có luật rao");
        int ready=0;for(I id=11;id<=18;++id)ready+=q.complete(id);check(ready==6,"đội đủ sáu đi ngay");
        q.run(kUntil);for(I id=11;id<=18;++id)check(q.complete(id),"tới giờ thì ai cũng có đội");
        check(q.unsaved()==0,"nhật ký đóng đúng");
    }
    {   // Tới lẻ tẻ, ID lộn xộn.
        Square q;std::uint64_t at=0;for(I id:{18,13,16,11,17,12,15,14}){q.add(id,at);at+=7000;}
        q.run(kUntil);check(q.callers()==1,"chỉ một đội rao: "+std::to_string(q.callers()));
        check(q.shape()==std::vector<std::size_t>({6,2})&&q.biggest_before_hold==4,"không ai bị bỏ lại\n"+q.story());for(I id=11;id<=18;++id)check(q.complete(id),"tới giờ thì đi");
    }
    {   // Năm và bốn bot: đủ người đi (Quân doanh cần năm).
        Square q;for(I id=11;id<=15;++id)q.add(id);q.run(kUntil);check(q.shape()==std::vector<std::size_t>({5}),"năm bot một đội");
        Square t;t.add(11);t.add(12,200000);t.run(kUntil);check(t.shape()==std::vector<std::size_t>({2})&&t.complete(12),"bot tới sau vào đội đang rao");
    }
    {   // Người chơi tới sau sáu bot: được mời ở lượt kế, có chỗ.
        Square q;for(I id=11;id<=16;++id)q.add(id);q.add(99,200000,true,50);q.add(98,300000,true,50);
        q.run(200000+20000);check(q.who.at(99).team>=0,"người chơi được mời trước bot đã được mời rồi");
        q.run(300000+20000);check(q.who.at(98).team==q.who.at(99).team,"người thứ hai cũng có chỗ");
        q.run(kUntil);check(q.shape().front()==6,"đội đủ sáu");
    }
}
// ----- Gom đội để giúp nhau (KiemTheMobile#468): radius, only -----
static void helping(){
    const auto place=[](Bot& b,I id,int x,I team=-1,I leader=-1,I level=90){b.r.stand(id,level,team,leader);b.r.receiver.world.character.peers.at(id)->set(13,I(x));};
    const auto with=[](Bot& b,int radius,I only){auto x=goal();x.why="help";x.min_level=1;x.max_level=1000;x.radius=radius;x.only=only;check(b.squad->gather(x),"nhận việc");};
    {   // Người nhờ: ai đứng gần, cấp nào cũng lập đội mời ngay, không chờ ID nhỏ hơn; người đứng xa thì không.
        Bot b;with(b,1000,0);place(b,5,1200);b.run(3);check(b.r.sent.empty(),"đứng xa 1100: không phải tới giúp");
        place(b,5,900);b.run(1);check(b.r.count(50017)==1,"lập đội ngay");b.lead();b.run(2);check(b.r.count(50016)==1,"mời");
        place(b,6,1900);auto form=[&](I id){auto body=s::encode_message(b.r.schema,"role_data_mini",s::Object{{2,{id}},{3,{"P"}}});check(bool(body),"đơn");b.r.deliver({b.squad.get()},{50027,std::move(*body)});};
        b.r.deliver({b.squad.get()},team_info(b.r.schema,5,17,{{17,"A"},{5,"P5"}}));form(6);b.run(2);check(b.r.count(50018)==0,"đơn của người ở xa: để nguyên");
        place(b,6,200);b.run(1);check(b.r.count(50018)==1&&b.r.body(50018)=="6|5","tới gần thì nhận đơn: "+b.r.body(50018));
        check(b.r.count(159)==0&&b.r.unsaved==0,"không rao");
    }
    {   // Người đi giúp, người nhờ có đội: xin vào đội đó đúng một lần, được nhận thì là đội của mình.
        Bot b;with(b,0,30);place(b,31,200);b.run(40);check(b.r.sent.empty(),"người khác ở đó không tính");
        place(b,30,200,7,30);b.run(1);check(b.r.count(50027)==1&&b.r.body(50027)=="30","xin vào đội: "+b.r.body(50027));b.run(20);check(b.r.count(50027)==1,"không xin dồn dập");
        b.r.deliver({b.squad.get()},team_info(b.r.schema,7,30,{{30,"P30"},{17,"A"}}));b.run(1);check(b.view().in_team&&b.view().members.size()==2,"người ta bấm nhận muộn vẫn tính");
        b.squad->leave();b.run(2);check(b.r.count(50025)==1&&b.r.unsaved==0,"xong việc thì rời được");
    }
    {   // Người nhờ chưa có đội: chờ họ mời 20 giây, rồi tự lập và chỉ mời họ. Lời mời của người lạ thì bỏ.
        Bot b;with(b,0,30);place(b,30,200);place(b,31,200);b.r.deliver({b.squad.get()},text(50016,"9:31:P31"));b.run(20);check(b.r.sent.empty(),"chờ được mời, không nhận của người lạ");
        b.run(20);check(b.r.count(50017)==1,"tự lập");b.lead();b.run(10);check(b.r.count(50016)==1&&b.r.body(50016).starts_with("30"),"chỉ mời người nhờ: "+b.r.body(50016));
        Bot h;with(h,0,30);place(h,30,200);h.r.deliver({h.squad.get()},text(50016,"9:30:P30"));h.run(1);check(h.r.count(50018)==1,"họ mời thì vào ngay");
    }
    {   // Vừa lập đội trống thì người nhờ vào đội khác: bỏ đội trống, xin sang đó.
        Bot b;with(b,0,30);place(b,30,200);b.run(40);b.lead();place(b,30,200,8,30);b.run(2);check(b.r.count(50025)==1,"bỏ đội trống");
        b.r.deliver({b.squad.get()},text(50025,""));b.run(2);check(b.r.count(50027)==1,"xin sang");
    }
}
// ----- Đội đầy mà có người chơi xin vào -----
static void swapping(){
    constexpr std::uint64_t full=kUntil-kHold+15000;
    {   // Sáu bot đã chốt đội, bot thứ bảy đứng ngoài giữ lời mời. Hai người chơi xin vào: mỗi người một bot nhường, ID lớn trước.
        Square q;for(I id=11;id<=17;++id)q.add(id);q.guest(99,full);q.guest(98,full);
        q.run(full);check(q.shape().front()==6&&q.who.at(99).team<0,"đội đã đầy\n"+q.story());
        const I lead=q.teams.begin()->second.front(),team=q.teams.begin()->first;
        q.ask(99,lead);q.run(full+12000);
        check(q.who.at(99).team==team&&q.teams.at(team).size()==6&&q.gave().size()==1,"đúng một bot nhường, người chơi vào\n"+q.story());
        check(q.talk.size()==1&&q.talk[0].first==lead&&q.talk[0].second==so::seat_ask_text("P99"),"đội trưởng nói một câu ở kênh đội");
        q.ask(98,99);q.run(full+40000);
        check(q.who.at(98).team==team&&q.who.at(99).team==team&&q.gave().size()==2&&!q.gave().contains(lead),"đơn thứ hai: thêm một bot nhường\n"+q.story());
        for(const I id:q.gave())check(q.who.at(id).team<0,"bot đã nhường không vào lại");
        check(q.complete(lead)&&q.unsaved()==0,"đội vẫn đủ, nhật ký đóng đúng");
    }
    {   // Hai đơn cùng lúc; một trong các thành viên là người chơi, ID lớn nhất.
        Square q;for(I id=11;id<=15;++id)q.add(id);q.add(90,0,true);q.guest(99,full);q.guest(98,full);
        q.run(full);const I team=q.who.at(90).team;check(team>=0&&q.teams.at(team).size()==6,"đội đầy có một người chơi\n"+q.story());
        q.ask(99,90);q.ask(98,90);q.run(full+60000);
        check(q.who.at(99).team==team&&q.who.at(98).team==team&&q.who.at(90).team==team&&q.gave().size()==2,"hai bot nhường, người chơi ở lại\n"+q.story());
    }
    {   // Mọi thành viên khác là người chơi: đội trưởng bot tự nhường, nhắn người xin; gửi lại đơn là việc của đội trưởng mới.
        Square q;q.add(11);for(I id=91;id<=95;++id)q.add(id,0,true);q.guest(99,30000);
        q.run(40000);const I team=q.who.at(91).team;check(team>=0&&q.teams.at(team).size()==6&&q.teams.at(team).front()==11,"năm người chơi và bot dẫn\n"+q.story());
        q.ask(99,91);q.run(40000+so::kSeatAskMs-2*kStep);check(q.gave().empty(),"còn chờ người khác");
        q.run(40000+so::kSeatAskMs+6*kStep);
        check(q.gave()==std::set<I>{11}&&q.teams.at(team).size()==5,"đội trưởng bot rời\n"+q.story());
        for(I id=91;id<=95;++id)check(q.who.at(id).team==team,"không người chơi nào bị đưa ra");
        check(q.talk.size()==2&&q.talk.back().second==so::seat_told_text("P99"),"nhắn người xin gửi lại đơn");
        check(q.unsaved()==0,"nhật ký đóng đúng");
    }
    {   // Đội trưởng là bot: lệch cấp, đã lên đường, đã rời chỗ hẹn thì không nhờ ai.
        const auto led=[](auto&& change){
            Caller b;b.run(8);b.lead();b.r.deliver({b.squad.get()},team_info(b.r.schema,5,17,{{17,"A"},{21,"P21"},{22,"P22"},{23,"P23"},{24,"P24"},{25,"P25"}}));b.run(2);
            b.r.stand(31,55);change(b);
            auto body=s::encode_message(b.r.schema,"role_data_mini",s::Object{{2,{I(31)}},{3,{std::string("P31")}}});check(bool(body),"dựng đơn");b.r.deliver({b.squad.get()},{50027,std::move(*body)});
            const bool busy=b.squad->status().busy;b.run(100);check(busy==(b.r.count(159)>0),"bận khi và chỉ khi có đơn phải lo");return b.r.count(159);};
        check(led([](Caller&){})==1,"hợp: nhờ một lần");
        check(led([](Caller& b){b.r.stand(31,80);})==0,"lệch cấp");
        check(led([](Caller& b){b.r.stand(31,55,9,40);})==0,"đã có đội khác");
        check(led([](Caller& b){b.squad->under_way();})==0,"đã lên đường");
        check(led([](Caller& b){b.r.receiver.world.character.role.set(13,I(900));})==0,"đã rời chỗ hẹn");
    }
    {   // Thành viên: chỉ nghe đội trưởng của mình; có người rời trước thì thôi; nhường rồi thì thôi cả chuyến.
        const auto member=[](Caller& b){for(I id=21;id<26;++id)b.r.stand(id,55,5,21);b.r.deliver({b.squad.get()},text(50016,"5:21:P21"));};
        const auto roster=[](Caller& b,bool five=false){
            if(five)b.r.deliver({b.squad.get()},team_info(b.r.schema,5,21,{{21,"P21"},{17,"A"},{22,"P22"},{23,"P23"},{24,"P24"}}));
            else b.r.deliver({b.squad.get()},team_info(b.r.schema,5,21,{{21,"P21"},{17,"A"},{22,"P22"},{23,"P23"},{24,"P24"},{25,"P25"}}));};
        const auto joined=[&]{auto b=std::make_unique<Caller>(R"({"party_seats_kept":0})");member(*b);b->r.stand(25,55);b->run(1);check(b->r.count(50018)==1,"nhận lời");roster(*b);b->run(1);return b;};
        const auto line=so::seat_ask_text("Khách");
        auto b=joined();b->run(100);b->r.deliver({b->squad.get()},chat(b->r.schema,"P22",line,4));b->r.deliver({b->squad.get()},chat(b->r.schema,"P21",line,8));
        b->r.deliver({b->squad.get()},chat(b->r.schema,"P21","đi thôi",4));b->run(60);check(b->r.count(50025)==0,"đội trưởng không nhờ thì không ai tự rời");
        b->r.deliver({b->squad.get()},chat(b->r.schema,"P21",line,4));check(b->squad->status().busy,"chờ tới lượt");
        const auto at=b->r.now;b->until(at+5*so::kSeatTurnMs-kStep);check(b->r.count(50025)==0,"ID nhỏ nhất: lượt cuối");b->until(at+5*so::kSeatTurnMs+kStep);check(b->r.count(50025)==1,"tới lượt thì rời");
        b->r.deliver({b->squad.get()},text(50025,""));b->run(2);check(b->view().gave_seat&&!b->view().in_team&&!b->squad->status().busy,"đã nhường");
        check(b->squad->gather(called()),"gom lại cùng chuyến");b->r.deliver({b->squad.get()},text(50016,"5:21:P21"));b->run(200);check(b->r.count(50018)==1&&b->r.count(50017)==0,"không vào lại, không lập đội trong chuyến này");
        auto next=called();next.until_ms=kUntil*2;check(b->squad->gather(next)&&!b->view().gave_seat,"chuyến sau như thường");
        auto other=joined();other->r.deliver({other->squad.get()},chat(other->r.schema,"P21",line,4));other->run(3);roster(*other,true);other->run(20);check(other->squad->status().busy,"chờ người xin vào, hoạt động chưa xét đội thiếu người");
        roster(*other);other->run(100);check(other->r.count(50025)==0&&!other->squad->status().busy,"người khác đã nhường");
    }
}
int main(){try{
    helping();shouting();crowd();swapping();
    {   // Đứng một mình thì chưa lập đội; thấy người hợp cấp mà mình có ID nhỏ nhất thì lập ngay, rồi mời.
        Bot b;b.run(3);check(b.r.sent.empty(),"chưa thấy ai: không gửi gì");
        b.r.stand(18,55);b.run(1);check(b.r.count(50017)==1,"ID nhỏ nhất: lập đội");
        b.lead();b.run(3);
        check(b.r.count(50016)==1&&b.r.body(50016).find("18")!=std::string::npos,"mời người đang thấy, không mời dày");
        b.r.deliver({b.squad.get()},team_info(b.r.schema,5,17,{{17,"A"},{18,"P18"}}));b.run(1);
        check(b.view().in_team&&b.view().leader&&b.view().members.size()==2&&!b.view().complete,"đủ need nhưng còn giờ: chờ thêm người");
        b.r.now=600000;b.run(1);check(b.view().complete,"hết giờ gom, đủ need: xong");
        b.squad->leave();b.run(2);check(b.r.count(50025)==1,"giải tán thì tự rời");
    }
    {   // Có người ID nhỏ hơn: chờ mời, không cùng lập; quá social_retry_ms không ai mời thì tự lập.
        Bot b;b.r.stand(16,55);b.run(5);check(b.r.count(50017)==0,"ID không nhỏ nhất: chờ");
        b.run(15);check(b.r.count(50017)==1,"chờ quá lâu: tự lập, không chờ mãi");
    }
    {   // Nhận lời mời của người đang thấy và hợp cấp; bỏ lời mời của người không thấy hoặc lệch cấp.
        Bot b;b.r.stand(16,55,5,16);b.r.stand(15,80,7,15);
        b.r.deliver({b.squad.get()},text(50016,"9:40:La"));b.run(1);check(b.r.count(50018)==0,"không thấy người mời: bỏ");
        b.r.deliver({b.squad.get()},text(50016,"7:15:P15"));b.run(1);check(b.r.count(50018)==0,"người mời lệch cấp: bỏ");
        b.r.deliver({b.squad.get()},text(50016,"5:16:P16"));b.run(1);check(b.r.count(50018)==1,"hợp: nhận lời");
    }
    {   // Hai đội trưởng một mình: ID lớn nhường, ID nhỏ không nhường.
        Bot b;b.r.stand(18,55);b.run(1);b.lead();b.r.stand(16,55,8,16);b.run(2);
        check(b.r.count(50025)==1,"thấy đội trưởng ID nhỏ hơn: rời để được mời");
        Bot k;k.r.stand(18,55);k.run(1);k.lead();k.r.stand(18,55,8,18);k.run(4);
        check(k.r.count(50025)==0,"ID nhỏ hơn: giữ đội");
    }
    {   // Không mời người lệch cấp hoặc đã có đội.
        Bot b;b.r.stand(18,55);b.run(1);b.lead();b.r.receiver.world.character.peers.clear();
        b.r.stand(19,70);b.r.stand(20,55,9,30);b.run(5);
        check(b.r.count(50016)==0,"lệch cấp, đã có đội: không mời");
    }
    {   // Hết giờ mà chưa đủ người: chưa complete.
        Bot b("",3);b.r.stand(18,55);b.run(1);b.lead();
        b.r.deliver({b.squad.get()},team_info(b.r.schema,5,17,{{17,"A"},{18,"P18"}}));b.r.now=600000;b.run(1);
        check(!b.view().complete,"2 người, cần 3: chưa đủ");
    }
    {   // Đội có từ trước: không gom, không bao giờ rời.
        Bot b;b.r.deliver({b.squad.get()},team_info(b.r.schema,5,30,{{30,"C"},{17,"A"}}));
        b.r.stand(18,55);b.run(3);b.squad->leave();b.run(3);check(b.r.sent.empty(),"đội của người khác: để yên");
    }
    {   // Người vận hành quản đội bằng party_mode: không gom.
        auto squad=so::make_squad(std::make_shared<Data>());
        squad->set_behavior_config(cfg(R"({"party_mode":"join","party_partner":["B"]})"));
        check(!squad->gather(goal())&&!squad->status().reason.empty(),"party_mode khác off: từ chối, có lý do");
    }
    {   // Thôi gom khi server chưa trả lời gói lập đội: trả lời muộn vẫn là đội của mình, phải rời.
        Bot b;b.r.stand(18,55);b.run(1);check(b.r.count(50017)==1,"đã xin lập");
        b.squad->leave();b.run(8);check(!b.squad->status().busy,"hết reply_ms: không kẹt bận");
        b.lead();check(b.squad->status().busy,"đội tới muộn: còn phải rời");b.run(2);
        check(b.r.count(50025)==1&&b.r.unsaved==0,"rời đội tới muộn, nhật ký đóng đúng");
        b.r.deliver({b.squad.get()},text(50025,""));b.run(2);
    }
    {   // Người được mời không trả lời: mời lại sau social_retry_ms, không dày hơn, không kẹt nhật ký.
        Bot b;b.r.stand(18,55);b.run(1);b.lead();b.run(16);check(b.r.count(50016)==1,"chưa tới social_retry_ms: chưa mời lại");
        b.run(6);check(b.r.count(50016)==2&&b.r.unsaved==0,"mời lại sau social_retry_ms");
    }
    {   // Map cấm rời đội: không gửi, không giữ nhịp của việc khác mãi.
        auto d=std::make_shared<Data>();d->maps[6].team.leave=false;
        Bot b;b.squad=so::make_squad(d);b.squad->set_behavior_config(cfg(R"({"reply_ms":3000})"));check(b.squad->gather(goal()),"nhận việc");
        b.r.stand(18,55);b.run(1);b.lead();b.run(1);b.squad->leave();b.run(8);
        check(b.r.count(50025)==0&&!b.squad->status().busy,"map cấm rời: thôi bận");
    }
    {   // KiemTheMobile#318: đội chỉ có 6 chỗ nên mời người cấp cao trước.
        Bot b;b.r.stand(18,52);b.r.stand(19,58);b.run(1);b.lead();b.run(1);
        check(b.r.count(50016)==1&&b.r.body(50016).find("19")!=std::string::npos,"mời người cấp 58 trước người cấp 52");
    }
    {   // Nhường đội trưởng.
        Bot b;check(!b.squad->promote(18),"chưa có đội: không nhường");
        b.r.stand(18,55);b.run(1);b.lead();b.r.deliver({b.squad.get()},team_info(b.r.schema,5,17,{{17,"A"},{18,"P18"}}));b.run(1);
        check(!b.squad->promote(99)&&b.r.count(50022)==0,"người ngoài đội: không nhường");
        check(b.squad->promote(18),"nhận việc nhường");b.run(1);
        check(b.r.count(50022)==1&&b.r.body(50022)=="18","gửi 50022 với role ID");
        b.r.deliver({b.squad.get()},text(50022,"18:P18"));b.run(1);
        check(b.view().in_team&&!b.view().leader&&!b.squad->status().busy&&b.r.unsaved==0,"server đổi đội trưởng: xong, vẫn ở trong đội");
        check(!b.squad->promote(18),"không còn là đội trưởng: không nhường được nữa");
    }
    {   // Hai Squad của một bot (Hải Tặc và chính tuyến): mã ý định không trùng.
        Bot a,b;b.squad=so::make_squad(std::make_shared<Data>());b.squad->set_behavior_config(cfg());
        auto main=goal();main.why="main";check(b.squad->gather(main),"nhận việc gom đội");
        a.r.stand(18,55);b.r.stand(18,55);a.run(1);b.run(1);
        check(a.r.intents.size()==1&&b.r.intents.size()==1&&a.r.intents[0]!=b.r.intents[0],"mã ý định có SquadGoal::why");
    }
    {   // Cùng cấp thì ID nhỏ trước. Server không đổi đội trưởng: đóng rejected, gọi lại được. Map cấm đổi thì không nhận.
        Bot same;same.r.stand(19,55);same.r.stand(18,55);same.run(1);same.lead();same.run(1);
        check(same.r.body(50016).find("18")!=std::string::npos,"cùng cấp: mời ID nhỏ trước");
        Bot b;b.r.stand(18,55);b.run(1);b.lead();b.r.deliver({b.squad.get()},team_info(b.r.schema,5,17,{{17,"A"},{18,"P18"}}));b.run(1);
        check(b.squad->promote(18)&&!b.squad->promote(18),"đang chờ: không nhận lần hai");b.run(8);
        check(b.r.count(50022)==1&&b.view().leader&&!b.squad->status().busy&&b.r.unsaved==0,"quá reply_ms: thôi chờ, vẫn là đội trưởng");
        check(b.squad->promote(18),"gọi lại được");b.run(1);check(b.r.count(50022)==2,"gửi lại");
        auto d=std::make_shared<Data>();d->maps[6].team.change_leader=false;
        Bot x;x.squad=so::make_squad(d);x.squad->set_behavior_config(cfg());check(x.squad->gather(goal()),"nhận việc");
        x.r.stand(18,55);x.run(1);x.lead();x.r.deliver({x.squad.get()},team_info(x.r.schema,5,17,{{17,"A"},{18,"P18"}}));x.run(1);
        check(!x.squad->promote(18),"map cấm đổi đội trưởng: không nhường");x.run(2);check(x.r.count(50022)==0,"không gửi gì");
    }
    {   // KiemTheMobile#395: SquadGoal::family. Chỉ lập, mời, nhận lời với người cùng gia tộc.
        const auto of=[](Bot& b,I who,I family){b.r.receiver.world.character.peers.at(who)->set(8,family);};
        auto ours=goal();ours.family=77;
        Bot b;check(b.squad->gather(ours),"nhận việc");
        b.r.stand(18,59);of(b,18,78);b.r.stand(20,55);b.run(20);check(b.r.sent.empty(),"chỉ có người ngoài gia tộc: không lập đội");
        b.r.deliver({b.squad.get()},text(50016,"5:18:P18"));b.run(1);check(b.r.count(50018)==0,"lời mời của người khác gia tộc: bỏ");
        b.r.stand(19,55);of(b,19,77);b.run(1);check(b.r.count(50017)==1,"thấy người cùng gia tộc: lập");
        b.lead();b.run(3);check(b.r.count(50016)==1&&b.r.body(50016).find("19")!=std::string::npos,"chỉ mời người cùng gia tộc");
    }
    {   // Mất kết nối giữa lúc ở đội: quên đội, đội cũ mà server còn giữ thì để yên.
        Bot b;b.r.stand(18,55);b.run(1);b.lead();b.run(1);
        b.squad->interrupted([](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;});
        check(!b.squad->status().busy&&!b.view().in_team,"phiên mới không nhận vơ đội cũ");
    }
    // Phần KTMBOT_PIRATE_RULES_CRITERIA mà AGENTS.md nhắc tới: nay luôn chạy.
    // ----- Thấy đội còn chỗ thì chờ được mời trước (contract KiemTheMobile#318). social_retry_ms của test là 10 giây, mỗi nhịp 0,6 giây. -----
    {   // Mình có ID nhỏ nhất vẫn chờ. Được mời thì vào, không lập đội thứ hai.
        Bot b;b.r.stand(20,55,5,20);b.r.stand(21,55);b.run(10);check(b.r.count(50017)==0,"thấy đội còn chỗ: chờ mời");
        b.r.deliver({b.squad.get()},text(50016,"5:20:P20"));b.run(2);
        check(b.r.count(50018)==1&&b.r.count(50017)==0,"được mời thì vào đội đó");
    }
    {   // Không ai mời: hết social_retry_ms thì lập. Thấy thêm đội khác không tính lại từ đầu.
        Bot b;b.r.stand(20,55,5,20);b.r.stand(21,55);b.run(10);b.r.stand(30,55,6,30);b.run(4);check(b.r.count(50017)==0,"chưa hết giờ chờ");
        b.run(6);check(b.r.count(50017)==1,"quá social_retry_ms: tự lập");
    }
    {   // Đội đủ 6 người, hoặc đội trưởng không hợp cấp: không có gì để chờ.
        Bot full;for(I id=20;id<26;++id)full.r.stand(id,55,5,20);full.r.stand(30,55);full.run(1);check(full.r.count(50017)==1,"đội đã đủ 6: lập ngay");
        Bot high;high.r.stand(20,65,5,20);high.r.stand(30,55);high.run(1);check(high.r.count(50017)==1,"đội khác khoảng cấp: lập ngay");
    }
    std::cout<<"gameplay-social-squad=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-social-squad=FAIL "<<e.what()<<"\n";return 1;}}
