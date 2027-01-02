// Tiêu chí xong của contract B6 cho module social (AGENTS.md mục "Contract B6"): tổ đội thật (không thư mục luật QA),
// đi theo đội trưởng (Follower) và gia tộc, bang hội (make_clan). Server giả là World của ktmcore nhận đúng gói
// GameServer gửi (dòng trích ở AGENTS.md); Mover giả ghi mục tiêu. Config hành vi dựng từ schema và mặc định thật
// (tests/behavior_fixture.hpp).
#include <utility>
#include "../contract/social.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <iostream>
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
                     {"family_member",{{"int","text","int","int"},{}}},
                     {"request_join",{{"int","int","text"},{}}},
                     {"family",{{"int","text","int","int","text","text","*family_member","-","*request_join"},{}}},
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

// Mover giả: ghi mục tiêu, đang đi cho tới khi test đặt walking = false.
struct FakeMover final : g::Mover {
    std::vector<g::MoveGoal> goals;unsigned ticks=0,cancels=0;bool accept=true,walking_=false;std::string reason;
    // Như Mover thật: đang đi bộ thì không nhận đích ở map khác (walk_map), và cancel chỉ dừng hẳn ở nhịp tick sau khi stop_late.
    int walk_map=0;bool stop_late=false,halting=false;
    bool go(const g::MoveGoal& goal)override{if(!accept||(walking_&&walk_map&&goal.map!=walk_map))return false;goals.push_back(goal);walking_=true;return true;}
    void cancel()override{++cancels;if(stop_late)halting=true;else walking_=false;}
    bool walking()const override{return walking_;}
    bool arrived()const override{return !walking_&&reason.empty();}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo&)override{++ticks;if(std::exchange(halting,false))walking_=false;return walking_?c::TickResult::working:c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walking_,reason};}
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
    // Lần đóng mà nhật ký ý định thật không ghi được, theo đúng luật của Store::finish_gameplay_intent
    // (src/persistence/store.hpp): Evidence::server chỉ ghi indeterminate, hoặc confirmed/rejected kèm server_observed,
    // postcondition_verified và receipt không rỗng. Không ghi được thì ý định kẹt pending và bot bị khóa.
    std::size_t unsaved=0;
    std::uint64_t now=1000;
    std::ostringstream log;
    explicit Rig(s::Object extra={}){
        s::Object role{{1,{I(17)}},{2,{std::string("A")}},{5,{I(10)}},{6,{I(0)}},{8,{I(0)}},{12,{I(6)}},{13,{I(100)}},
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
        const c::StartIntent start=[&](const c::ProtocolRequest&,const std::string&){journal.push_back("start");return true;};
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
    bool following(const so::Follower& f){return with([&](c::GameIo& io){return f.following(io);});}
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
// 50023: RoleID, MapCode, PosX, PosY, HP, MaxHP, ảnh, phái (KT_TCPHandler_Team.cs:1040-1058).
static s::Frame team_change(const s::Schema& schema,std::initializer_list<std::array<I,4>> rows){
    s::List list;
    for(const auto& r:rows)list.push_back(s::Value{s::Object{{1,{r[0]}},{2,{r[1]}},{3,{r[2]}},{4,{r[3]}},{5,{I(100)}},
                                                            {6,{I(100)}},{7,{I(1)}},{8,{I(1)}}}});
    auto body=s::encode_message(schema,"team_change",s::Object{{1,{list}}});
    check(bool(body),"dựng team_change");
    return {50023,std::move(*body)};
}
static s::Frame families(const s::Schema& schema,std::initializer_list<std::pair<I,std::string>> rows){
    s::List list;
    for(const auto& [id,name]:rows)list.push_back(s::Value{s::Object{{1,{id}},{2,{name}},{3,{std::string("Lao")}},
        {4,{I(0)}},{5,{std::string()}},{6,{I(1)}},{7,{I(5)}},{8,{std::string()}}}});
    auto body=s::encode_message(schema,"families",s::Object{{1,{list}}});
    check(bool(body),"dựng families");
    return {50085,std::move(*body)};
}
static s::Frame family_roster(const s::Schema& schema,I family,std::initializer_list<std::pair<I,std::string>> applicants={}){
    s::List members{s::Value{s::Object{{1,{I(17)}},{2,{std::string("A")}},{4,{I(0)}}}},
                    s::Value{s::Object{{1,{I(40)}},{2,{std::string("Lao")}},{4,{I(1)}}}}};
    s::List asking;   // RequestJoin: 2 RoleID, 3 RoleName
    for(const auto& [role,name]:applicants)asking.push_back(s::Value{s::Object{{1,{role}},{2,{role}},{3,{name}}}});
    auto body=s::encode_message(schema,"family",s::Object{{1,{family}},{2,{std::string("ThienHa")}},{3,{I(40)}},
        {4,{I(0)}},{5,{std::string()}},{6,{std::string()}},{7,{members}},{9,{asking}}});
    check(bool(body),"dựng family");
    return {50092,std::move(*body)};
}

static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& patch="{}"){return fixture::behavior(patch);}

// ----- Tổ đội thật -----
static void party_cases(){
    auto data=std::make_shared<Data>();
    {   // party_mode = off (mặc định): không gửi gì.
        Rig r;auto p=so::make_party(data,{""});p->set_behavior_config(cfg());
        for(int i=0;i<10;++i)check(r.tick(*p)==c::TickResult::idle,"off thì idle");
        check(r.sent.empty(),"off thì không gửi gì");
    }
    {   // lead: tạo đội, thấy đối tác cùng map thì mời, đối tác vào đội thì xác nhận.
        Rig r;auto p=so::make_party(data,{""});
        p->set_behavior_config(cfg(R"({"party_mode":"lead","party_partner":["B"]})"));
        r.tick(*p);
        check(r.count(50017)==1&&r.journal==std::vector<std::string>{"start"},"chưa có đội: ghi ý định rồi gửi 50017");
        r.deliver({p.get()},text(50017,"5"));
        for(int i=0;i<3;++i)r.tick(*p);
        check(r.phases("confirmed")==1,"tạo đội xác nhận bằng bảng đội của server");
        check(r.count(50016)==0,"chưa thấy B thì không mời");
        r.see(18,"B",6,300,100);
        r.tick(*p);
        check(r.count(50016)==1&&r.phases("start")==2,"thấy B cùng map thì mời đúng một lần, có ý định trước khi gửi");
        r.deliver({p.get()},team_info(r.schema,5,17,{{17,"A"},{18,"B"}}));
        r.tick(*p);
        check(r.phases("confirmed")==2,"B vào đội thì lời mời confirmed");
        check(r.logged("party=CONFIRMED kind=invite"),"log party=CONFIRMED kind=invite");
        for(int i=0;i<5;++i)r.tick(*p);
        check(r.count(50016)==1&&r.count(50025)==0,"đủ người: không mời thêm, không rời");
    }
    {   // Map không cho lập đội: không gửi gì, có lý do.
        auto closed=std::make_shared<Data>();closed->maps[6].team.create=false;
        Rig r;auto p=so::make_party(closed,{""});
        p->set_behavior_config(cfg(R"({"party_mode":"lead","party_partner":["B"]})"));
        for(int i=0;i<5;++i)check(r.tick(*p)!=c::TickResult::failed,"map cấm lập đội không làm bot dừng");
        check(r.sent.empty(),"team.create = false thì không gửi 50017");
    }
    {   // Không có GameData: không thao tác đội.
        Rig r;auto p=so::make_party(nullptr,{""});
        p->set_behavior_config(cfg(R"({"party_mode":"lead","party_partner":["B"]})"));
        for(int i=0;i<5;++i)r.tick(*p);
        check(r.sent.empty(),"không có GameData thì không gửi gói đội");
    }
    {   // join: nhận lời mời của đối tác, bỏ qua lời mời của người khác.
        Rig r;auto p=so::make_party(data,{""});
        p->set_behavior_config(cfg(R"({"party_mode":"join","party_partner":["B"]})"));
        r.deliver({p.get()},text(50016,"6:19:C"));
        for(int i=0;i<3;++i)r.tick(*p);
        check(r.sent.empty(),"lời mời của C (không trong party_partner): không trả lời");
        r.deliver({p.get()},text(50016,"5:18:B"));
        r.tick(*p);
        check(r.count(50018)==1&&r.phases("start")==1,"lời mời của B: ghi ý định rồi gửi 50018");
        r.deliver({p.get()},team_info(r.schema,5,18,{{18,"B"},{17,"A"}}));
        r.tick(*p);
        check(r.phases("confirmed")==1,"vào đội thì nhận lời confirmed");
        p->set_behavior_config(cfg(R"({"party_mode":"off"})"));
        for(int i=0;i<5;++i)r.tick(*p);
        check(r.count(50025)==0,"đổi về off không tự rời đội");
    }
    {   // Mời không ai vào: rejected sau reply_ms (nhật ký ghi được, bot không bị khóa), không mời lại trước social_retry_ms.
        // Ca thật #101: đóng timed_out thì Store không ghi, ý định kẹt pending, đội trưởng bị khóa.
        Rig r;auto p=so::make_party(data,{""});
        p->set_behavior_config(cfg(R"({"party_mode":"lead","party_partner":["B"],"reply_ms":5000,"social_retry_ms":20000})"));
        r.tick(*p);r.deliver({p.get()},text(50017,"5"));r.tick(*p);
        r.see(18,"B",6,300,100);
        r.tick(*p);
        check(r.count(50016)==1,"mời B");
        r.tick(*p,6000);
        check(r.phases("rejected")==1&&r.phases("timed_out")==0,"B không vào trong reply_ms: rejected");
        check(r.unsaved==0,"lời mời không ai trả lời: nhật ký ý định ghi được, bot không bị khóa");
        for(int i=0;i<5;++i)r.tick(*p,2000);
        check(r.count(50016)==1,"chưa qua social_retry_ms thì không mời lại");
        r.tick(*p,20000);
        check(r.count(50016)==2,"qua social_retry_ms thì mời lại");
    }
    {   // party_partner rỗng: idle có lý do, không failed.
        Rig r;auto p=so::make_party(data,{""});
        p->set_behavior_config(cfg(R"({"party_mode":"lead"})"));
        check(r.tick(*p)==c::TickResult::idle&&r.sent.empty(),"thiếu party_partner: idle, không gửi");
        check(p->status().reason.find("party_partner")!=std::string::npos,"lý do nêu party_partner");
    }
}

// ----- Đi theo đội trưởng -----
struct FollowRig {
    std::shared_ptr<Data> data=std::make_shared<Data>();
    FakeMover mover;
    std::vector<std::array<int,5>> entries;   // from_map, x, y, to_map, level
    std::optional<c::Point> entry_point=c::Point{15,15};
    Rig r;
    std::unique_ptr<so::Follower> f;
    explicit FollowRig(const std::string& patch,s::Object extra={}):r(std::move(extra)){
        f=so::make_follower(data,{mover,[this](int from,c::Point here,int to,int level){
            entries.push_back({from,here.x,here.y,to,level});return entry_point;}});
        if(!patch.empty())f->set_behavior_config(cfg(patch));
    }
    void team(I leader,I lx,I ly,I lmap=6){
        r.deliver({f.get()},team_info(r.schema,5,leader,{{18,"B"},{17,"A"}}));
        r.deliver({f.get()},team_change(r.schema,{{18,lmap,lx,ly},{17,6,100,100}}));
    }
};
static bool goal_is(const g::MoveGoal& g,int map,int x,int y,int tol){
    return g.map==map&&g.at.x==x&&g.at.y==y&&g.tolerance==tol;
}
static void follow_cases(){
    const std::string on=R"({"follow_leader":true})";
    {   // Chưa có config: không theo, tick failed.
        FollowRig t("");t.team(18,1000,100);
        check(!t.r.following(*t.f),"chưa có config thì following = false");
        check(t.r.tick(*t.f)==c::TickResult::failed,"chưa có config thì tick failed");
    }
    {   // Mặc định follow_leader = false: không theo.
        FollowRig t("{}");t.team(18,1000,100);
        check(!t.r.following(*t.f)&&t.mover.goals.empty(),"follow_leader = false thì không theo");
    }
    {   // Không có đội; mình là đội trưởng; đã chết.
        FollowRig a(on);check(!a.r.following(*a.f),"không có đội thì không theo");
        FollowRig b(on);b.r.deliver({b.f.get()},team_info(b.r.schema,5,17,{{17,"A"},{18,"B"}}));
        check(!b.r.following(*b.f),"mình là đội trưởng thì không theo");
        FollowRig d(on,s::Object{{16,{I(0)}}});d.team(18,1000,100);
        check(!d.r.following(*d.f),"đã chết thì không theo (Survival lo hồi sinh)");
    }
    {   // Cùng map: xa thì đi tới, gần thì đứng; đội trưởng đi xa thì đổi đích, đi ít thì không.
        FollowRig t(on);t.team(18,1000,100);
        check(t.r.following(*t.f),"đội trưởng cùng map xa 900: following");
        t.r.tick(*t.f);
        check(t.mover.goals.size()==1&&goal_is(t.mover.goals[0],6,1000,100,300),"go tới vị trí đội trưởng, sai số follow_distance");
        check(t.mover.ticks>=1,"Follower tick Mover như Looter");
        check(t.r.logged("follow=MOVE leader=18"),"log follow=MOVE");
        t.r.deliver({t.f.get()},team_change(t.r.schema,{{18,6,1200,100},{17,6,400,100}}));
        t.r.tick(*t.f);
        check(t.mover.goals.size()==1,"đội trưởng lệch đích 200 < follow_distance: không đổi đích");
        t.r.deliver({t.f.get()},team_change(t.r.schema,{{18,6,1600,100},{17,6,500,100}}));
        t.r.tick(*t.f);
        check(t.mover.goals.size()==2&&goal_is(t.mover.goals[1],6,1600,100,300),"lệch 600 > follow_distance: đổi đích");
    }
    {   // Trong follow_distance: vẫn đang theo (bộ não dừng hoạt động) nhưng không đi.
        FollowRig t(on);t.team(18,300,100);
        check(t.r.following(*t.f),"đội trưởng gần: vẫn following");
        check(t.r.tick(*t.f)==c::TickResult::idle&&t.mover.goals.empty(),"trong follow_distance: idle, không go");
    }
    {   // Thấy thực thể đội trưởng thì dùng vị trí thực thể (mới hơn 50023 mỗi 5 s).
        FollowRig t(on);t.team(18,1000,100);t.r.see(18,"B",6,700,100);
        t.r.tick(*t.f);
        check(t.mover.goals.size()==1&&goal_is(t.mover.goals[0],6,700,100,300),"vị trí thực thể được ưu tiên");
    }
    {   // Khác map, follow_cross_map = true: entry đúng tham số, go tới điểm vào map đội trưởng.
        FollowRig t(on);t.team(18,-1,-1,35);
        check(t.r.following(*t.f),"đội trưởng ở map 35: following");
        t.r.tick(*t.f);
        check(!t.entries.empty()&&t.entries.back()==std::array<int,5>{6,100,100,35,10},"entry(6, (100,100), 35, cấp 10)");
        check(t.mover.goals.size()==1&&goal_is(t.mover.goals[0],35,15,15,300),"go tới điểm vào map 35");
        check(t.r.logged("follow=MAP from=6 to=35"),"log follow=MAP");
    }
    {   // follow_cross_map = false: không theo sang map khác.
        FollowRig t(R"({"follow_leader":true,"follow_cross_map":false})");t.team(18,-1,-1,35);
        check(!t.r.following(*t.f),"follow_cross_map = false: không theo");
    }
    {   // Không có đường tới map đội trưởng: không theo.
        FollowRig t(on);t.entry_point.reset();t.team(18,-1,-1,35);
        check(!t.r.following(*t.f),"entry trả nullopt: không theo");
    }
    {   // Mover không nhận mục tiêu: chờ social_retry_ms rồi mới theo lại.
        FollowRig t(R"({"follow_leader":true,"social_retry_ms":10000})");t.mover.accept=false;t.team(18,1000,100);
        t.r.tick(*t.f);
        check(!t.r.following(*t.f),"go trả false: thôi theo trong social_retry_ms");
        check(t.r.logged("follow=WAIT reason=no-route"),"log follow=WAIT reason=no-route");
        t.mover.accept=true;t.r.now+=11000;
        check(t.r.following(*t.f),"qua social_retry_ms thì theo lại");
    }
    {   // Đội trưởng cùng mã map nhưng ở phụ bản khác (tọa độ -1): không biết vị trí, không theo.
        FollowRig t(on);t.team(18,-1,-1,6);
        check(!t.r.following(*t.f),"cùng map mà tọa độ -1: không theo");
    }
    {   // Thôi theo khi Mover đang đi theo lệnh của Follower: cancel một lần.
        FollowRig t(on);t.team(18,1000,100);
        t.r.tick(*t.f);
        check(t.mover.walking_&&t.f->status().busy,"đang đi theo: Follower bận");
        t.r.deliver({t.f.get()},text(50025,""));
        check(!t.r.following(*t.f),"rời đội: không theo");
        t.r.tick(*t.f);t.r.tick(*t.f);
        check(t.mover.cancels==1&&!t.f->status().busy,"thôi theo: cancel Mover đúng một lần");
        check(t.r.logged("follow=STOP"),"log follow=STOP");
    }
    {   // Đổi config giữa chừng: tắt follow_leader thì thôi theo ngay ở nhịp sau.
        FollowRig t(on);t.team(18,1000,100);
        check(t.r.following(*t.f),"đang theo");
        t.f->set_behavior_config(cfg("{}"));
        check(!t.r.following(*t.f),"tắt follow_leader: thôi theo");
    }
    {   // Đội tự lập (KiemTheMobile#318): escort theo đội trưởng dù follow_leader, follow_cross_map đang tắt.
        const auto escort=[](FollowRig& t){return t.r.with([&](c::GameIo& io){return t.f->escort(io);});};
        FollowRig t("{}");t.team(18,1000,100);escort(t);
        check(!t.r.following(*t.f)&&t.mover.goals.size()==1&&goal_is(t.mover.goals[0],6,1000,100,300),"escort: đi tới đội trưởng, following vẫn sai");
        FollowRig far(R"({"follow_cross_map":false})");far.team(18,-1,-1,35);escort(far);
        check(far.mover.goals.size()==1&&goal_is(far.mover.goals[0],35,15,15,300),"escort: sang map khác cũng theo");
        FollowRig near("{}");near.team(18,300,100);
        check(escort(near)==c::TickResult::idle&&near.mover.goals.empty(),"escort: đã ở gần thì đứng yên");
        escort(t);t.r.tick(*t.f);
        check(!t.f->status().busy,"thôi gọi escort: nhịp tick sau dừng Mover");
    }
    {   // Đội trưởng sang map khác lúc đang đi theo: Mover chưa nhận đích mới. Phải dừng bước đi dở rồi đi tiếp, không bỏ mặc
        // (KiemTheMobile#318: hai bot đứng im hơn hai giờ vì ý định đi treo).
        const auto escort=[](FollowRig& t){return t.r.with([&](c::GameIo& io){return t.f->escort(io);});};
        FollowRig t("{}");t.mover.walk_map=6;t.mover.stop_late=true;t.team(18,1000,100);escort(t);
        t.r.deliver({t.f.get()},team_change(t.r.schema,{{18,35,-1,-1},{17,6,400,100}}));
        check(escort(t)==c::TickResult::working&&t.mover.cancels==1&&t.f->status().busy,"đích mới bị từ chối: cancel bước đi dở, Follower vẫn bận");
        t.r.now+=100;escort(t);
        check(!t.mover.walking_&&!t.f->status().busy,"Follower tick Mover tới khi dừng hẳn");
        t.r.now+=100;escort(t);
        check(t.mover.goals.size()==2&&goal_is(t.mover.goals[1],35,15,15,300),"dừng xong thì đi ngay sang map đội trưởng, không chờ social_retry_ms");
        // Đội tan đúng lúc đang dừng: thôi gọi escort, bộ não gọi tick vì Follower còn bận.
        FollowRig u("{}");u.mover.walk_map=6;u.mover.stop_late=true;u.team(18,1000,100);escort(u);
        u.r.deliver({u.f.get()},team_change(u.r.schema,{{18,35,-1,-1},{17,6,400,100}}));escort(u);
        u.r.deliver({u.f.get()},text(50025,""));u.r.tick(*u.f);
        check(!u.mover.walking_&&!u.f->status().busy&&u.mover.cancels==1,"đội tan lúc đang dừng: bước đi vẫn được đóng");
    }
    {   // Follower không gửi gói nào trực tiếp.
        FollowRig t(on);t.team(18,1000,100);
        for(int i=0;i<5;++i)t.r.tick(*t.f);
        check(t.r.sent.empty(),"Follower chỉ đi qua Mover, không tự gửi gói");
    }
}

// ----- Gia tộc và bang hội -----
static void clan_cases(){
    auto data=std::make_shared<Data>();
    {   // Chưa có config: failed. Mặc định: không gửi gì.
        Rig r;auto k=so::make_clan(data);
        check(r.tick(*k)==c::TickResult::failed,"chưa có config: failed");
        Rig d;auto m=so::make_clan(data);m->set_behavior_config(cfg());
        for(int i=0;i<10;++i)check(d.tick(*m)==c::TickResult::idle,"mặc định off: idle");
        check(d.sent.empty(),"mặc định off: không gửi gì");
    }
    const std::string join=R"({"family_mode":"join","family_name":["ThienHa"],"social_retry_ms":20000})";
    {   // Xin vào gia tộc theo tên: danh sách -> đơn đúng mã -> chờ duyệt -> JOINED khi thẻ 8 đổi.
        Rig r;auto k=so::make_clan(data);k->set_behavior_config(cfg(join));
        r.tick(*k);
        check(r.count(50085)==1&&r.body(50085)=="17","xin danh sách gia tộc 50085 \"roleID\"");
        r.deliver({k.get()},families(r.schema,{{78,"Khac"},{77,"ThienHa"}}));
        r.tick(*k);
        check(r.count(50083)==1&&r.body(50083)=="17:77","gửi đơn 50083 đúng mã của tên trong config");
        check(r.phases("start")>=1,"đơn có ý định trước khi gửi");
        r.deliver({k.get()},text(50083,"0"));
        r.tick(*k);
        check(r.phases("confirmed")>=1&&r.logged("family=APPLY id=77"),"server nhận đơn: confirmed, log family=APPLY");
        for(int i=0;i<5;++i)r.tick(*k,2000);
        check(r.count(50083)==1,"chưa qua social_retry_ms thì không xin lại");
        r.deliver({k.get()},text(50122,"17:0:0:77:0:0"));
        r.tick(*k);
        check(r.logged("family=JOINED id=77"),"thẻ 8 thành 77: log family=JOINED");
        const auto before=r.sent.size();
        for(int i=0;i<5;++i)r.tick(*k,30000);
        check(r.sent.size()==before,"đã ở đúng gia tộc: không gửi gì nữa");
    }
    {   // Câu trả lời có ký tự thừa phía sau số vẫn đọc được (KiemTheMobile#487).
        Rig r;auto k=so::make_clan(data);k->set_behavior_config(cfg(join));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));r.tick(*k);
        r.deliver({k.get()},text(50083,"-1'"));r.tick(*k);
        check(r.phases("confirmed")>=1&&r.logged("family=APPLY id=77 reply=-1"),"đã xin rồi: confirmed");
    }
    {   // Đơn xin vào không ai trả lời trong reply_ms: rejected, nhật ký ghi được (không khóa bot).
        Rig r;auto k=so::make_clan(data);
        k->set_behavior_config(cfg(R"({"family_mode":"join","family_name":["ThienHa"],"social_retry_ms":20000,"reply_ms":5000})"));
        r.tick(*k);
        r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));
        r.tick(*k);
        check(r.count(50083)==1,"gửi đơn 50083");
        r.tick(*k,6000);
        check(r.phases("rejected")==1&&r.phases("timed_out")==0,"đơn không ai trả lời trong reply_ms: rejected");
        check(r.unsaved==0,"đơn không ai trả lời: nhật ký ý định ghi được, bot không bị khóa");
    }
    {   // Đang chờ duyệt mà đổi map thì World::family mất danh sách: xin lại danh sách rồi gửi đơn tiếp (KiemTheMobile#487).
        Rig r;auto k=so::make_clan(data);k->set_behavior_config(cfg(join));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));r.tick(*k);
        r.deliver({k.get()},text(50083,"0"));r.tick(*k);
        r.receiver.world.family.clear();
        r.tick(*k,21000);r.tick(*k);
        check(r.count(50085)==2&&!r.logged("not-joinable"),"mất danh sách: xin lại");
        r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));r.tick(*k);
        check(r.count(50083)==2,"rồi gửi đơn tiếp");
    }
    {   // Không có gia tộc tên đó: không gửi đơn, sau social_retry_ms xin lại danh sách.
        Rig r;auto k=so::make_clan(data);k->set_behavior_config(cfg(R"({"family_mode":"join","family_name":["KhongCo"],"social_retry_ms":20000})"));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.count(50083)==0&&r.logged("family=SKIP reason=not-found"),"không tìm thấy: không gửi đơn, log not-found");
        r.tick(*k,21000);
        check(r.count(50085)==2,"qua social_retry_ms: xin lại danh sách");
    }
    {   // Đang ở gia tộc khác: không tự rời, không gửi đơn.
        Rig r(s::Object{{8,{I(78)}}});auto k=so::make_clan(data);k->set_behavior_config(cfg(join));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{78,"Khac"},{77,"ThienHa"}}));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.count(50083)==0&&r.count(50091)==0&&r.logged("family=SKIP reason=other-family"),"gia tộc khác: không đơn, không rời");
    }
    {   // family_name rỗng: idle có lý do.
        Rig r;auto k=so::make_clan(data);k->set_behavior_config(cfg(R"({"family_mode":"join"})"));
        check(r.tick(*k)==c::TickResult::idle&&r.sent.empty(),"thiếu family_name: idle");
        check(k->status().reason.find("family_name")!=std::string::npos,"lý do nêu family_name");
    }
    {   // Rời gia tộc khi là thành viên: mở bảng 50092 rồi 50091.
        Rig r(s::Object{{8,{I(77)}}});auto k=so::make_clan(data);k->set_behavior_config(cfg(R"({"family_mode":"leave"})"));
        r.tick(*k);
        check(r.count(50092)==1&&r.body(50092)=="77","mở bảng gia tộc 50092");
        r.deliver({k.get()},family_roster(r.schema,77));
        r.tick(*k);
        check(r.count(50091)==1&&r.body(50091)=="17:77","rời gia tộc 50091 \"roleID:familyID\"");
        r.deliver({k.get()},text(50122,"17:0:0:0:0:0"));
        r.tick(*k);
        check(r.phases("confirmed")==1&&r.logged("family=LEFT id=77"),"thẻ 8 về 0: confirmed, log family=LEFT");
    }
    {   // Tộc trưởng không tự rời.
        Rig r(s::Object{{8,{I(77)}},{39,{I(1)}}});auto k=so::make_clan(data);k->set_behavior_config(cfg(R"({"family_mode":"leave"})"));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.count(50091)==0&&r.logged("family=SKIP reason=master"),"tộc trưởng: không gửi 50091");
    }
    const std::string accept=R"({"guild_mode":"accept","guild_name":["BangA"]})";
    {   // Tộc trưởng nhận đúng lời chiêu mộ của guild_name, bỏ bang khác.
        Rig r(s::Object{{8,{I(77)}},{39,{I(1)}}});auto k=so::make_clan(data);k->set_behavior_config(cfg(accept));
        r.deliver({k.get()},text(50118,"91:BangChuB:301:BangB"));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.count(50119)==0,"lời mời của BangB: không trả lời");
        r.deliver({k.get()},text(50118,"90:BangChuA:300:BangA"));
        r.tick(*k);
        check(r.count(50119)==1&&r.body(50119)=="1:90:300:77:17","trả 50119 đồng ý \"1:bangChủ:guild:family:role\"");
        r.deliver({k.get()},text(50122,"17:300:0:77:1:0"));
        r.tick(*k);
        check(r.phases("confirmed")==1&&r.logged("guild=JOINED id=300"),"thẻ 6 thành 300: confirmed, log guild=JOINED");
    }
    {   // Không phải tộc trưởng: không trả lời lời chiêu mộ.
        Rig r(s::Object{{8,{I(77)}}});auto k=so::make_clan(data);k->set_behavior_config(cfg(accept));
        r.deliver({k.get()},text(50118,"90:BangChuA:300:BangA"));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.count(50119)==0&&r.logged("guild=SKIP reason=not-family-master"),"thành viên thường: không trả lời");
    }
    {   // Tộc trưởng không phải bang chủ đưa gia tộc rời bang: 50101 rồi 50121, không bao giờ 50112.
        Rig r(s::Object{{8,{I(77)}},{39,{I(1)}},{6,{I(300)}},{38,{I(0)}}});auto k=so::make_clan(data);
        k->set_behavior_config(cfg(R"({"guild_mode":"leave"})"));
        r.tick(*k);
        check(r.count(50101)==1&&r.body(50101)=="17:300","mở thông tin bang 50101");
        auto info=s::encode_message(r.schema,"guild_infomation",s::Object{{1,{I(300)}},{2,{std::string("BangA")}}});
        check(bool(info),"dựng guild_infomation");
        r.deliver({k.get()},{50101,std::move(*info)});
        r.tick(*k);
        check(r.count(50121)==1&&r.body(50121)=="300"&&r.count(50112)==0,"rời bang bằng 50121 \"guildID\", không 50112");
        r.deliver({k.get()},text(50122,"17:0:0:77:1:0"));
        r.tick(*k);
        check(r.phases("confirmed")==1&&r.logged("guild=LEFT id=300"),"thẻ 6 về 0: confirmed, log guild=LEFT");
    }
    {   // Bang chủ không rời (rời của bang chủ là giải tán).
        Rig r(s::Object{{8,{I(77)}},{39,{I(1)}},{6,{I(300)}},{38,{I(1)}}});auto k=so::make_clan(data);
        k->set_behavior_config(cfg(R"({"guild_mode":"leave"})"));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.sent.empty()&&r.logged("guild=SKIP reason=guild-master"),"bang chủ: không gửi gì");
    }
    {   // Không bao giờ gửi gói tạo, giải tán, quản lý.
        Rig r(s::Object{{8,{I(77)}},{39,{I(1)}},{6,{I(300)}},{38,{I(1)}}});auto k=so::make_clan(data);
        k->set_behavior_config(cfg(R"({"family_mode":"leave","guild_mode":"leave"})"));
        for(int i=0;i<10;++i)r.tick(*k,5000);
        for(int cmd:{50082,50086,50100,50112,50084,50089,50090,50103,50104,50117})
            check(r.count(cmd)==0,"không gửi gói "+std::to_string(cmd));
    }
}

// KiemTheMobile#395: lập gia tộc và duyệt đơn (AGENTS.md mục "Gia tộc và bang hội").
static void found_cases(){
    auto data=std::make_shared<Data>();
    const std::string found=R"({"family_mode":"found","family_name":["ThienHa"],"family_member":["B","C"],"social_retry_ms":20000,"reply_ms":5000})";
    const s::Object ready{{4,{I(3)}},{5,{I(30)}}};
    {   // Mặc định là found mà chưa có tên: như cũ, không gửi gì.
        Rig r(ready);auto k=so::make_clan(data);k->set_behavior_config(cfg());
        for(int i=0;i<10;++i)check(r.tick(*k)==c::TickResult::idle,"chưa có family_name: idle");
        check(r.sent.empty()&&cfg()->choice("family_mode")=="found","chưa có family_name: không gửi gì");
    }
    {   // Chưa có gia tộc tên đó: lập, có ý định trước khi gửi.
        Rig r(ready);auto k=so::make_clan(data);k->set_behavior_config(cfg(found));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{78,"Khac"}}));r.tick(*k);
        check(r.count(50082)==1&&r.body(50082)=="17:ThienHa"&&r.count(50083)==0&&r.phases("start")==1,"lập gia tộc 50082 \"roleID:tên\"");
        r.deliver({k.get()},text(50082,"0"));r.tick(*k);
        check(r.phases("confirmed")==1&&r.logged("family=CREATE name=ThienHa")&&r.unsaved==0,"server nhận: confirmed");
    }
    {   // Server báo thẻ gia tộc trước câu trả lời lập (KiemTheMobile#487): nhận danh sách mới, biết mình đã vào, mở bảng để duyệt đơn.
        Rig r(ready);auto k=so::make_clan(data);k->set_behavior_config(cfg(found));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{78,"Khac"}}));r.tick(*k);
        r.deliver({k.get()},text(50122,"17:0:0:77:1:0"));r.deliver({k.get()},text(50082,"0"));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.count(50085)==2,"lập xong: xin danh sách mới");
        r.deliver({k.get()},families(r.schema,{{78,"Khac"},{77,"ThienHa"}}));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.logged("family=JOINED id=77")&&r.count(50092)==1,"biết mình là tộc trưởng ngay, không phải đăng nhập lại");
    }
    {   // Người khác vừa lập trước: server trả -1 kèm dấu nháy, bot xin lại danh sách rồi gửi đơn.
        Rig r(ready);auto k=so::make_clan(data);k->set_behavior_config(cfg(found));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{}));r.tick(*k);
        r.deliver({k.get()},text(50082,"-1'"));
        for(int i=0;i<3;++i)r.tick(*k);
        check(r.phases("rejected")==1&&r.count(50085)==2,"tên đã có: xin lại danh sách ngay");
        r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));r.tick(*k);
        check(r.count(50083)==1&&r.body(50083)=="17:77"&&r.count(50082)==1,"rồi xin vào, không lập nữa");
    }
    {   // Server từ chối vì lý do khác: không thử lại dồn dập.
        Rig r(ready);auto k=so::make_clan(data);k->set_behavior_config(cfg(found));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{}));r.tick(*k);r.deliver({k.get()},text(50082,"-500"));
        for(int i=0;i<5;++i){r.tick(*k,21000);r.deliver({k.get()},families(r.schema,{}));}
        check(r.count(50082)==1&&r.logged("family=SKIP reason=create-refused reply=-500"),"bị từ chối: chờ lâu mới thử lại");
    }
    {   // Chưa đủ cấp, chưa vào phái, hoặc chỉ là join: không lập.
        const std::pair<s::Object,std::string> cases[]={{{{4,{I(3)}},{5,{I(29)}}},found},{{{4,{I(0)}},{5,{I(30)}}},found},
            {ready,R"({"family_mode":"join","family_name":["ThienHa"],"social_retry_ms":20000})"}};
        for(const auto& [role,patch]:cases){
            Rig r(role);auto k=so::make_clan(data);k->set_behavior_config(cfg(patch));
            r.tick(*k);r.deliver({k.get()},families(r.schema,{}));for(int i=0;i<3;++i)r.tick(*k);
            check(r.count(50082)==0,"không đủ điều kiện hoặc không được phép: không lập");
        }
    }
    {   // Tộc trưởng duyệt đúng người có tên, mỗi lúc một đơn; đơn của người lạ để nguyên, không từ chối.
        Rig r(s::Object{{8,{I(77)}},{39,{I(1)}}});auto k=so::make_clan(data);k->set_behavior_config(cfg(found));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));r.tick(*k);
        check(r.count(50092)==1&&r.body(50092)=="77","mở bảng gia tộc");
        r.deliver({k.get()},family_roster(r.schema,77,{{17,"B"},{60,"La"},{61,"B"},{62,"C"}}));r.tick(*k);
        check(r.count(50090)==1&&r.body(50090)=="61:1:77","đồng ý cho B: \"roleID:1:familyID\"");
        r.deliver({k.get()},text(50090,"200:61:B:3:0:30:0:0"));r.tick(*k);r.tick(*k);
        check(r.count(50090)==2&&r.body(50090)=="62:1:77"&&r.logged("family=ADMIT role=61"),"rồi tới C");
        r.deliver({k.get()},text(50090,"200:62:C:3:0:30:0:0"));
        for(int i=0;i<20;++i)r.tick(*k,60000);
        check(r.count(50090)==2&&r.count(50092)==1&&r.unsaved==0,"ai được phép cũng đã vào: thôi hỏi bảng gia tộc");
    }
    {   // Chưa thấy đơn thì hỏi lại bảng, nhưng thưa. Đơn hết hạn không ai trả lời thì đóng rejected.
        Rig r(s::Object{{8,{I(77)}},{39,{I(1)}}});auto k=so::make_clan(data);k->set_behavior_config(cfg(found));
        r.tick(*k);r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));r.tick(*k);
        r.deliver({k.get()},family_roster(r.schema,77));
        for(int i=0;i<10;++i)r.tick(*k,20000);
        check(r.count(50092)==1,"chưa đủ 5 phút: không hỏi lại");
        r.tick(*k,150000);r.tick(*k);
        check(r.count(50092)==2,"quá 5 phút: hỏi lại");
        r.deliver({k.get()},family_roster(r.schema,77,{{61,"B"}}));r.tick(*k);r.tick(*k,6000);
        check(r.count(50090)==1&&r.phases("rejected")==1&&r.unsaved==0,"server im lặng: rejected");
    }
    {   // Thành viên thường, hoặc chưa ghi tên ai: không mở bảng, không duyệt.
        const std::pair<s::Object,std::string> cases[]={{{{8,{I(77)}}},found},{{{8,{I(77)}},{39,{I(1)}}},R"({"family_mode":"found","family_name":["ThienHa"]})"}};
        for(const auto& [role,patch]:cases){
            Rig r(role);auto k=so::make_clan(data);k->set_behavior_config(cfg(patch));
            r.tick(*k);r.deliver({k.get()},families(r.schema,{{77,"ThienHa"}}));for(int i=0;i<5;++i)r.tick(*k);
            check(r.count(50092)==0&&r.count(50090)==0,"không duyệt");
        }
    }
}

int main(){try{
    party_cases();
    follow_cases();
    clan_cases();
    found_cases();
    std::cout<<"gameplay-social-b6-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-social-b6-criteria=FAIL "<<e.what()<<"\n";return 1;}}
