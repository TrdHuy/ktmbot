// Tiêu chí xong của contract đội Hải Tặc cho module social (AGENTS.md mục "Đội tự lập"). Khung thử như b6_criteria_test: World
// của ktmcore nhận đúng gói server. Bot là role 17, cấp 52.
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
int main(){try{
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
#ifdef KTMBOT_FAMILY_FUBEN_CRITERIA
    {   // KiemTheMobile#395: SquadGoal::family. Chỉ lập, mời, nhận lời với người cùng gia tộc.
        const auto of=[](Bot& b,I who,I family){b.r.receiver.world.character.peers.at(who)->set(8,family);};
        auto ours=goal();ours.family=77;
        Bot b;check(b.squad->gather(ours),"nhận việc");
        b.r.stand(18,59);of(b,18,78);b.r.stand(20,55);b.run(20);check(b.r.sent.empty(),"chỉ có người ngoài gia tộc: không lập đội");
        b.r.deliver({b.squad.get()},text(50016,"5:18:P18"));b.run(1);check(b.r.count(50018)==0,"lời mời của người khác gia tộc: bỏ");
        b.r.stand(19,55);of(b,19,77);b.run(1);check(b.r.count(50017)==1,"thấy người cùng gia tộc: lập");
        b.lead();b.run(3);check(b.r.count(50016)==1&&b.r.body(50016).find("19")!=std::string::npos,"chỉ mời người cùng gia tộc");
    }
#endif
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
