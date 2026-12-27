// Lane tổ đội (thay integration_b6_party.py và nhánh party của integration_b_local.py đã xóa ở ca6ac9e): hai bot thật
// sự là hai make_party (lead, join) với config hành vi từ schema và mặc định thật; một server giả chuyển gói đội
// 50016-50025 và chat 159 qua World của core giữa hai bên, đúng đường gói tin của GameServer.
// Kiểm: lập đội -> mời -> nhận lời -> chào/đáp trên kênh đội -> b6-party=PASS hai bên -> tín hiệu xong việc ->
// join bị chặn rời sớm rồi rời đội -> b6-party-leave=PASS hai bên. Mọi gói đổi đội được ghi nhật ký trước khi gửi.
// Mất kết nối khi ý định đang chờ: đóng indeterminate, không gửi lại.
#include "../contract/social.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/session/batch.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}

static s::Schema team_schema(){
    s::Schema schema{{"role_data_mini",{{"int","int","text"},{}}},
                     {"team_info",{{"int","int","*role_data_mini"},{}}},
                     {"team_member_changed",{{"int","int","int","int","int","int","int","text"},{}}},
                     {"sprite_chat",{{"text","text","text","int"},{}}}};
    ktmcore::session::install_world_layouts(schema);
    return schema;
}

struct Journal {
    std::vector<std::string> rows;   // "start" / "confirmed" / "indeterminate:<lý do>"
};

// Một bot: World của core, nhật ký ý định và các gói đã gửi.
struct Bot {
    I role;std::string name;
    ktmcore::session::Receiver receiver;
    s::Schema schema=team_schema();
    c::SessionIdentity id;
    std::vector<s::Frame> sent;
    Journal journal;
    std::unique_ptr<g::Capability> cap;
    bool send_ok=true;
    Bot(I r,std::string n,const std::string& dir,const std::string& patch):role(r),name(std::move(n)),id{name,"qa",r,2,3}{
        receiver.world.bind({{1,{r}},{2,{name}},{5,{I(10)}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},{17,{I(100)}}});
        cap=g::social::make_party(nullptr,{dir});
        cap->set_behavior_config(fixture::behavior(patch));
    }
    void see(I other,const std::string& other_name){
        receiver.world.character.peers[other]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{other}},{2,{other_name}},{12,{I(6)}}});
    }
    template<class F> auto with(std::uint64_t now,F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest&,const std::string&){journal.rows.push_back("start");return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& why,bool){
            journal.rows.push_back(o.phase==c::RequestPhase::confirmed?"confirmed":"indeterminate:"+why);return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){
            if(!send_ok)return false;
            sent.push_back({command,s::Bytes(body.begin(),body.end())});return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(std::uint64_t now){return with(now,[&](c::GameIo& io){return cap->tick(io);});}
    void deliver(std::uint64_t now,const s::Frame& frame){
        auto ev=receiver.world.receive(frame,schema,true,I(now));
        with(now,[&](c::GameIo& io){cap->observe(frame,ev,io);return 0;});
    }
    std::size_t starts()const{return std::size_t(std::count(journal.rows.begin(),journal.rows.end(),"start"));}
};

static s::Frame text(int command,const std::string& body){return {command,s::Bytes(body.begin(),body.end())};}

// Server giả: đọc gói bot gửi (theo số lệnh, thân gói do core dựng) và trả gói đội như GameServer cho đúng người.
struct Server {
    Bot& lead;Bot& join;
    I team=5;bool formed=false;
    std::size_t lead_seen=0,join_seen=0;
    s::Frame info()const{
        auto body=s::encode_message(lead.schema,"team_info",s::Object{{1,{team}},{2,{lead.role}},{3,{s::List{
            s::Value{s::Object{{2,{lead.role}},{3,{lead.name}}}},s::Value{s::Object{{2,{join.role}},{3,{join.name}}}}}}}});
        check(bool(body),"dựng team_info");
        return {50018,std::move(*body)};
    }
    void pump(std::uint64_t now){
        while(lead_seen<lead.sent.size()){
            const auto f=lead.sent[lead_seen++];
            if(f.command==50017)lead.deliver(now,text(50017,std::to_string(team)));
            else if(f.command==50016)join.deliver(now,text(50016,std::to_string(team)+":"+std::to_string(lead.role)+":"+lead.name));
            else if(f.command==159)join.deliver(now,f);   // kênh đội: chuyển nguyên gói cho thành viên còn lại
        }
        while(join_seen<join.sent.size()){
            const auto f=join.sent[join_seen++];
            if(f.command==50018){formed=true;const auto i=info();lead.deliver(now,i);join.deliver(now,i);}
            else if(f.command==159)lead.deliver(now,f);
            else if(f.command==50025){
                join.deliver(now,text(50025,""));
                auto body=s::encode_message(lead.schema,"team_member_changed",s::Object{{1,{join.role}},{7,{I(0)}},{8,{join.name}}});
                check(bool(body),"dựng team_member_changed");
                lead.deliver(now,{50024,std::move(*body)});
            }
        }
    }
};

static std::string run_lane(const std::string& dir,bool& lead_done,bool& join_done,Bot& a,Bot& b){
    Server server{a,b};
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    std::uint64_t now=1000;
    for(int i=0;i<200&&!(lead_done&&join_done);++i){
        now+=600;
        const auto ra=a.tick(now);server.pump(now);
        const auto rb=b.tick(now);server.pump(now);
        if(ra==c::TickResult::failed||rb==c::TickResult::failed)break;
        lead_done=ra==c::TickResult::done;join_done=rb==c::TickResult::done;
    }
    std::cout.rdbuf(old);
    (void)dir;
    return out.str();
}

static bool has(const std::string& log,const std::string& line){return log.find(line)!=std::string::npos;}

int main(){try{
    namespace fs=std::filesystem;
    const auto dir=fs::temp_directory_path()/("ktmbot-party-lane-"+std::to_string(::getpid()));
    fs::create_directories(dir);
    // Luật tổ đội QA (định dạng party_session.hpp): policy rồi quyền theo map (6: tạo, mời, vào, rời, sức chứa 2).
    std::ofstream(dir/"party.txt")<<std::string(64,'a')<<" 5000 1000 64 256 2 100\n6 1 1 1 1 2\n";
    std::ofstream(dir/"chat.txt")<<"xin chao\nchao ban\n";
    std::ofstream(dir/"party-leave.txt")<<"xong viec\n";
    {   // Toàn trình: lập đội, chào/đáp, xong việc thì rời đội.
        Bot a(17,"A",dir.string(),R"({"party_mode":"lead","party_partner":["B"]})");
        Bot b(18,"B",dir.string(),R"({"party_mode":"join","party_partner":["A"]})");
        a.see(18,"B");b.see(17,"A");
        bool ld=false,jd=false;
        const auto log=run_lane(dir.string(),ld,jd,a,b);
        check(ld&&jd,"hai bên xong lane tổ đội; log:\n"+log+"lý do A="+a.cap->status().reason+" B="+b.cap->status().reason);
        check(has(log,"b6-party-step=CONFIRMED role=17 kind=create team=5")&&
              has(log,"b6-party-step=CONFIRMED role=17 kind=invite team=5 members=2")&&
              has(log,"b6-party-step=CONFIRMED role=18 kind=accept team=5 members=2"),"tạo, mời, nhận lời được server xác nhận");
        check(has(log,"b6-chat=GREETING role=17 team=5")&&has(log,"b6-chat=REPLY role=18 team=5"),"chào và đáp trên kênh đội");
        check(has(log,"b6-party=PASS role=17 peer=18 team=5 leader=17 mode=lead members=2")&&
              has(log,"b6-party=PASS role=18 peer=17 team=5 leader=17 mode=join members=2"),"b6-party=PASS hai bên");
        check(has(log,"b6-party-goal=RELEASE_SIGNAL role=17 team=5")&&
              has(log,"b6-party-commitment=DENIED_EARLY_LEAVE role=18 team=5"),"rời sớm bị chặn tới khi có tín hiệu xong việc");
        check(has(log,"b6-party-leave=PASS role=18 peer=17 old_team=5 team=-1 members=0 mode=join")&&
              has(log,"b6-party-leave=PASS role=17 peer=18 old_team=5 team=5 members=1 mode=lead"),"rời đội được xác nhận hai bên");
        check(!has(log,"b6-party=FAIL"),"không lỗi");
        // Nhật ký: mỗi gói đổi đội có start trước khi gửi và một biên nhận confirmed.
        auto count=[](const std::vector<s::Frame>& f,std::initializer_list<int> cmds){
            std::size_t n=0;for(auto& x:f)for(int k:cmds)n+=x.command==k;return n;};
        check(a.starts()==2&&count(a.sent,{50017,50016})==2,"lead: tạo và mời, mỗi gói một ý định");
        check(b.starts()==2&&count(b.sent,{50018,50025})==2,"join: nhận lời và rời đội, mỗi gói một ý định");
        check(std::count(a.journal.rows.begin(),a.journal.rows.end(),"confirmed")==2&&
              std::count(b.journal.rows.begin(),b.journal.rows.end(),"confirmed")==2,"mọi ý định có biên nhận server");
        check(count(a.sent,{159})==2&&count(b.sent,{159})==1,"lead: chào và tín hiệu; join: một lời đáp");
    }
    {   // Mất kết nối khi lời mời đang chờ: indeterminate, failed, không gửi lại gói đội.
        Bot a(17,"A",dir.string(),R"({"party_mode":"lead","party_partner":["B"]})");
        a.see(18,"B");
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        std::uint64_t now=1600;
        a.tick(now);                                     // gửi tạo đội, chưa có trả lời
        const auto sent=a.sent.size();
        a.cap->interrupted([&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& why,bool){
            a.journal.rows.push_back(std::string(o.phase==c::RequestPhase::indeterminate?"indeterminate:":"other:")+why);return true;});
        for(int i=0;i<5;++i){now+=600;a.tick(now);}
        std::cout.rdbuf(old);
        check(sent==1&&a.sent.front().command==50017,"đã gửi tạo đội");
        check(std::find(a.journal.rows.begin(),a.journal.rows.end(),"indeterminate:party receipt lost; no replay")!=a.journal.rows.end(),
              "ý định chờ đóng indeterminate");
        check(a.sent.size()==sent,"không gửi lại sau khi mất kết nối");
        check(has(out.str(),"b6-party=FAIL reason=party connection interrupted"),"báo lỗi cần đối chiếu");
    }
    {   // Gửi lỗi: ý định đóng indeterminate, không thử lại.
        Bot a(17,"A",dir.string(),R"({"party_mode":"lead","party_partner":["B"]})");
        a.see(18,"B");a.send_ok=false;
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        const auto r=a.tick(1600);a.send_ok=true;
        const auto again=a.tick(2200);
        std::cout.rdbuf(old);
        check(r==c::TickResult::failed&&again==c::TickResult::failed&&a.sent.empty()&&a.starts()==1,
              "gửi lỗi: failed, không gửi lại");
        check(std::find(a.journal.rows.begin(),a.journal.rows.end(),"indeterminate:party send ambiguous")!=a.journal.rows.end(),
              "gửi lỗi ghi indeterminate");
    }
    {   // Đối tác chưa hiện trên map (server chưa báo): không lập đội, không gửi gì.
        Bot a(17,"A",dir.string(),R"({"party_mode":"lead","party_partner":["B"]})");
        for(std::uint64_t now=1600;now<6000;now+=600)a.tick(now);
        check(a.sent.empty()&&a.starts()==0,"chưa thấy đối tác thì không gửi");
    }
    fs::remove_all(dir);
    std::cout<<"gameplay-social-party-lane=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-social-party-lane=FAIL "<<e.what()<<"\n";return 1;}}
