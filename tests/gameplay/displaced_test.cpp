// KiemTheMobile#279: server dời nhân vật bằng chiêu xông (45016) hoặc khinh công (45020). Gói đi đúng đường của worker:
// SessionMonitor -> WorldProjection -> observe của Mover và Hunter thật; xung 112 cũng lấy từ SessionMonitor.
// Ca chính lấy số liệu của ticket (ktb01d764f1, 26/12/2026 00:07:03, map 63), thứ tự gói theo trace của bot đó:
// 45009 (ACK 19) -> 45016 -> 45022 (trúng).
#include "../../src/session/gameplay_catalog.hpp"
#include "../../src/session/session_monitor.hpp"
#include "../../src/gameplay/combat/contract/combat.hpp"
#include "../../src/gameplay/combat/tests/behavior_fixture.hpp"
#include "../../src/gameplay/combat/tests/harness.hpp"
#include "../../src/gameplay/movement/contract/movement.hpp"
#include <algorithm>
using namespace t;
namespace g=ktmbot::gameplay;
using Entity=ktmcore::state::Entity;

static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(63,30);
    m.width=m.height=6400;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    d->monsters.push_back({63,2300,35,"Quái",true,{{{5350,5770},100,5}}});
    d->attack=c::AttackSkill{1,140,0};
    auto skill=[&](int id,int require,int weapon,int range){
        c::SkillDef k;k.id=id;k.type=1;k.damage=true;k.target_enemy=true;k.require_level=require;k.weapon_limit=weapon;
        k.range=range;k.max_level=20;d->skill_list[id]=k;
    };
    skill(1,0,11,140);skill(194,10,16,80);skill(199,30,0,520);   // Chùy Minh: 194 tầm gần, 199 xông tới
    c::FactionRoute mace;mace.id=1;mace.skills={194,199};
    c::FactionDef f;f.id=11;f.routes={mace};d->faction_list={f};
    c::ItemDef item;item.id=3727;item.genre=1;item.category=16;d->item_list[3727]=item;
    return d;
}
struct Rig {
    std::shared_ptr<const s::Schema> schema=ktmbot::protocol::gameplay_reference_catalog();
    ktmcore::session::Receiver receiver;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;
    std::unique_ptr<WorldProjection> projection;std::unique_ptr<SessionMonitor> monitor;
    std::unique_ptr<g::Mover> mover;std::unique_ptr<g::Hunter> hunter;
    std::vector<s::Frame> sent;std::vector<c::ProtocolOutcome> outcomes;std::vector<std::string> receipts;
    unsigned open=0;
    Rig(){
        s::List skills;
        for(int k:{1,194,199})skills.push_back(s::Value{s::Object{{2,{I(k)}},{3,{I(1)}}}});
        s::Object role{{1,{I(17)}},{4,{I(11)}},{5,{I(35)}},{12,{I(63)}},{13,{I(5202)}},{14,{I(5588)}},{15,{I(0)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{21,{I(100)}},{28,{std::move(skills)}},{50,{I(12)}},{51,{I(1)}}};
        check(receiver.pulse.heart.sign_in("19")==19,"mã phiên");
        projection=std::make_unique<WorldProjection>(std::move(role),receiver,schema,id,now);
        check(receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3727)}},{3,{I(3)}},{4,{I(0)}},{7,{I(0)}},
            {9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"đang cầm chùy");
        monitor=std::make_unique<SessionMonitor>(receiver,17,63,5202,5588,std::int64_t(now),projection.get());
        auto d=data();
        auto cfg=fixture::behavior(R"({"decision_ms":500,"reply_ms":15000})");
        mover=g::movement::make_mover(d);mover->set_behavior_config(cfg);
        hunter=g::combat::make_hunter(d,{*mover});hunter->set_behavior_config(cfg);
        projection->set_observer([this](const s::Frame& f,const ktmcore::session::WorldEvent& ev,std::uint64_t){deliver(f,ev);});
    }
    template<class F> auto with(F&& f){
        const auto view=projection->view(id);
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest&,const std::string&){return open++==0;};   // như Store
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& text,bool){
            check(open==1,"mỗi ý định đóng đúng một lần");open=0;outcomes.push_back(o);receipts.push_back(text);return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){
            sent.push_back({command,s::Bytes(body.begin(),body.end())});return true;};
        c::GameIo io{view,budget,receiver,*schema,now,start,finish,send};
        return f(io);
    }
    void deliver(const s::Frame& f,const ktmcore::session::WorldEvent& ev){
        with([&](c::GameIo& io){mover->observe(f,ev,io);hunter->observe(f,ev,io);return 0;});
    }
    void packet(int command,std::string_view layout,s::Object values){
        auto body=s::encode_message(*schema,layout,values);check(bool(body),"gói server thử");
        monitor->observe({command,std::move(*body)},std::int64_t(now),std::int64_t(now));
    }
    // 45022 gộp nhiều kết quả: trường 1 lặp lại, mỗi phần tử là một skill_result.
    void hit(){
        auto one=s::encode_message(*schema,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(48)}},{5,{I(272)}}});
        check(bool(one)&&one->size()<128,"gói trúng thử");
        s::Bytes body{10,std::uint8_t(one->size())};body.insert(body.end(),one->begin(),one->end());
        monitor->observe({45022,std::move(body)},std::int64_t(now),std::int64_t(now));
    }
    void fly(int command,I who,I x,I y,double seconds,I direction=1){
        packet(command,command==45016?"g2_c_blink_to_position":"g2_c_fly_to_position",
               {{1,{who}},{2,{x}},{3,{y}},{4,{seconds}},{5,{direction}}});
    }
    c::TickResult tick(g::Capability& cap,std::uint64_t step=100){now+=step;return with([&](c::GameIo& io){return cap.tick(io);});}
    Entity& role(){return receiver.world.character.role;}
    bool at(I x,I y){return role().number(13)==x&&role().number(14)==y;}
    std::size_t count(int command)const{return std::size_t(std::count_if(sent.begin(),sent.end(),[&](const auto& f){return f.command==command;}));}
    Entity last(int command,const char* layout){
        const auto it=std::find_if(sent.rbegin(),sent.rend(),[&](const auto& f){return f.command==command;});
        check(it!=sent.rend(),"có gói "+std::to_string(command));
        auto row=s::decode_message(*schema,layout,it->body,{1});check(bool(row),layout);return Entity(*row);
    }
    // Xung 112 kế tiếp: vị trí bot báo cho server.
    std::pair<I,I> pulse(){
        const auto before=count(112);
        check(monitor->tick_scene(std::int64_t(now+=800),std::int64_t(now),[&](int command,std::span<const std::uint8_t> body){
            sent.push_back({command,s::Bytes(body.begin(),body.end())});return true;}),"xung vị trí");
        check(count(112)==before+1,"gửi 112");
        const auto row=last(112,"sprite_position_data");return {row.number(3),row.number(4)};
    }
};
static void dash(int command){
    // Chiêu xông trúng, quái ở sát bên: báo đúng chỗ mới và đánh tiếp bằng chiêu tầm gần, không chờ 199 hồi.
    Rig r;
    r.receiver.world.population.monsters[101]=std::make_shared<Entity>(s::Object{
        {1,{I(101)}},{6,{I(5350)}},{7,{I(5770)}},{9,{I(320)}},{11,{I(2300)}},{12,{I(2)}}});
    check(r.hunter->hunt({63,2300,5,0,0,"244"}),"nhận mục tiêu săn");
    for(int i=0;i<10&&!r.count(45009);++i)r.tick(*r.hunter);
    check(r.last(45009,"c2_g_use_skill").number(1)==199,"cách quái 235: chỉ 199 với tới");
    r.now+=85;r.packet(45009,"g2_c_use_skill_result",{{1,{I(19)}}});
    r.packet(45011,"g2_c_skill_cooldown",{{1,{I(199)}},{2,{I(5000)}},{3,{I(5000)}}});
    r.now+=300;r.fly(command,17,5340,5760,0.2);
    check(r.at(5340,5760)&&r.role().number(15)==1,"lấy ngay vị trí và hướng server gửi");
    r.now+=560;r.hit();
    check(r.pulse()==std::pair<I,I>{5340,5760},"112 báo vị trí mới");
    for(int i=0;i<20&&r.count(45009)<2;++i)r.tick(*r.hunter);
    check(r.count(45009)==2,"đánh tiếp trong 2 giây, khi 199 còn hồi");
    const auto next=r.last(45009,"c2_g_use_skill");
    check(next.number(1)==194&&next.number(4)==5340&&next.number(5)==5760,"chiêu tầm gần 194, từ vị trí mới");
    check(r.count(107)==0&&r.outcomes.size()==1&&r.outcomes[0].phase==c::RequestPhase::confirmed,"không phải đi lại; đòn 199 xác nhận");
}
static const g::MoveGoal far{63,{5602,5588},0,"task=244"};
// Đi được 1 giây trên đường 400 px (tốc 12: 180 px/s, hết 2223 ms).
static void walk(Rig& r){
    check(r.mover->go(far),"giao đích");r.tick(*r.mover,0);r.tick(*r.mover,1000);
    check(r.count(107)==1&&r.at(5382,5588)&&r.open==1,"đang đi giữa đường");
}
static void interrupted_walk(int command,std::uint64_t flight){
    {   // Đường cũ bỏ, ý định đóng bằng bằng chứng server, đáp xuống rồi đi tiếp từ chỗ mới tới đích cũ.
        Rig r;walk(r);
        r.fly(command,17,5300,5900,double(flight)/1000);
        check(r.tick(*r.mover)==c::TickResult::working&&r.at(5300,5900),"không ghi đè bằng vị trí dự tính của đường cũ");
        check(r.open==0&&r.outcomes.size()==1&&r.outcomes[0].phase==c::RequestPhase::rejected&&
              r.outcomes[0].evidence==c::Evidence::server&&r.outcomes[0].server_observed&&
              r.receipts[0].starts_with("server-"+std::to_string(command)+"-correction"),"đóng chặng có căn cứ");
        for(std::uint64_t t=100;t+100<flight;t+=100)r.tick(*r.mover);
        check(r.count(107)==1&&r.mover->status().busy,"đang bay: chưa gửi đường mới, vẫn bận");
        r.tick(*r.mover);
        const auto next=r.last(107,"sprite_move_data");
        check(r.count(107)==2&&next.number(2)==5300&&next.number(3)==5900&&next.number(4)==5602&&next.number(5)==5588,
              "đáp xuống: đường mới từ chỗ server đặt");
        for(int i=0;i<40&&!r.mover->arrived();++i)check(r.tick(*r.mover)!=c::TickResult::failed,"không dừng");
        check(r.mover->arrived()&&r.at(5602,5588)&&r.open==0&&r.count(413)==0,"tới đích, không gói dừng, không ý định treo");
    }
    {   // Bị dời đúng tới đích.
        Rig r;walk(r);r.fly(command,17,5602,5588,double(flight)/1000);
        check(r.tick(*r.mover)==c::TickResult::done&&r.mover->arrived()&&r.outcomes.size()==1&&
              r.outcomes[0].phase==c::RequestPhase::confirmed&&r.receipts[0].find("-arrival")!=std::string::npos,"tới nơi");
    }
    {   // Lệnh dừng đang chờ vẫn có hiệu lực; server đã bỏ đường nên không gửi C413.
        Rig r;walk(r);r.mover->cancel();r.fly(command,17,5300,5900,double(flight)/1000);
        check(r.tick(*r.mover)==c::TickResult::idle&&r.open==0,"dừng, đóng ý định");
        for(int i=0;i<20;++i)r.tick(*r.mover);
        check(!r.mover->status().busy&&!r.mover->arrived()&&r.sent.size()==1&&r.at(5300,5900),"không đi tiếp");
    }
    {   // Đích mới đang chờ vẫn có hiệu lực.
        Rig r;walk(r);check(r.mover->go({63,{5300,5500},0,"task=244"}),"đổi đích");r.fly(command,17,5300,5900,double(flight)/1000);
        for(std::uint64_t t=0;t<=flight;t+=100)r.tick(*r.mover);
        const auto next=r.last(107,"sprite_move_data");
        check(r.count(107)==2&&next.number(3)==5900&&next.number(5)==5500,"đi tới đích mới từ chỗ mới");
    }
}
static void others(){
    // Gói của người khác và quái: cập nhật đúng đối tượng, không đụng vị trí và đường đi của mình.
    Rig r;auto& world=r.receiver.world;
    world.character.peers[88]=std::make_shared<Entity>(s::Object{{1,{I(88)}},{12,{I(63)}},{13,{I(5000)}},{14,{I(5000)}}});
    world.population.monsters[101]=std::make_shared<Entity>(s::Object{{1,{I(101)}},{6,{I(5350)}},{7,{I(5770)}},{9,{I(320)}}});
    walk(r);
    r.fly(45016,88,5100,5200,0.2);
    check(world.character.peers[88]->number(13)==5100&&world.character.peers[88]->number(14)==5200,"người khác xông");
    r.fly(45020,88,5110,5210,1);
    check(world.character.peers[88]->number(13)==5110&&world.character.peers[88]->number(14)==5210,"người khác khinh công");
    // Đi và dừng (KiemTheMobile#395).
    world.character.peers[88]->set(16,I(100));
    r.packet(107,"sprite_notify_other_move_data",{{1,{I(88)}},{2,{I(5110)}},{3,{I(5210)}},{4,{I(5300)}},{5,{I(5250)}}});
    check(world.character.peers[88]->number(13)==5300&&world.character.peers[88]->number(14)==5250,"người khác đi: ghi điểm đến");
    r.packet(413,"sprite_stop_move",{{1,{I(88)}},{2,{I(5200)}},{3,{I(5230)}}});
    check(world.character.peers[88]->number(13)==5200&&world.character.peers[88]->number(14)==5230,"người khác dừng: ghi chỗ dừng");
    r.fly(45016,101,5400,5800,0.2);
    check(world.population.monsters[101]->number(6)==5400&&world.population.monsters[101]->number(7)==5800,"quái xông");
    r.fly(45016,999,1,1,0.2);
    check(r.at(5382,5588),"vị trí mình giữ nguyên");
    r.tick(*r.mover);
    check(r.at(5400,5588)&&r.outcomes.empty()&&r.sent.size()==1,"vẫn đi đường cũ");
    for(int i=0;i<20&&!r.mover->arrived();++i)r.tick(*r.mover);
    check(r.mover->arrived()&&r.outcomes.size()==1&&r.outcomes[0].evidence==c::Evidence::client_prediction,"tới nơi như thường");
}
// KiemTheMobile#496, ca thật kttcd55374 02/01/2027 05:35:34: có người khác tới gần (gói 110) thì server đặt cả nhóm quái về chỗ cũ mà không
// gửi gói nào. Bot đứng ngay chỗ nó nhớ mà đòn nào cũng bị ack 2. Hỏi lại bằng 211 thì biết chỗ thật của cả nhóm.
static void silent_reset(){
    Rig r;auto& mobs=r.receiver.world.population.monsters;
    std::erase_if(r.role().fields,[](const auto& f){return f.first==28;});
    r.role().fields.emplace_back(28,s::Value{s::List{s::Value{s::Object{{2,{I(194)}},{3,{I(1)}}}}}});
    const std::map<I,I> truth{{101,5402},{102,5442}};   // server; bot nhớ 5240 và 5260
    for(const auto& [id,x]:std::map<I,I>{{101,5240},{102,5260}})mobs[id]=std::make_shared<Entity>(s::Object{
        {1,{id}},{6,{x}},{7,{I(5588)}},{9,{I(320)}},{11,{I(2300)}},{12,{I(2)}}});
    check(r.hunter->hunt({63,2300,5,0,0,"7156"}),"nhận mục tiêu săn");
    unsigned far=0;bool struck=false;
    for(std::size_t i=0,seen=0;i<100&&!struck;++i){
        check(r.tick(*r.hunter)!=c::TickResult::failed,"không dừng săn");
        for(;seen<r.sent.size();++seen){
            const auto f=r.sent[seen];
            if(f.command==211){
                const std::string body(f.body.begin(),f.body.end());check(body.starts_with("17:"),"211: <role>:<quái>");
                const I id=std::stoll(body.substr(3));
                r.packet(211,"load_already_data",{{1,{id}},{2,{truth.at(id)}},{3,{I(5588)}},{4,{I(2)}},{7,{truth.at(id)}},{8,{I(5588)}}});
            }else if(f.command==45009){
                const I at=r.last(45009,"c2_g_use_skill").number(4);
                struck=std::any_of(truth.begin(),truth.end(),[&](const auto& m){return std::abs(m.second-at)<=80;});
                if(struck)break;
                ++far;r.packet(45009,"g2_c_use_skill_result",{{1,{I(2)}}});
            }
        }
    }
    check(far==1&&struck,"một lần ack 2 rồi đánh đúng chỗ thật của quái, ack 2: "+std::to_string(far));
    check(r.count(211)==2,"hỏi lại cả nhóm, mỗi con một lần");
    check(mobs.at(102)->number(6)==5442&&mobs.at(101)->number(7)==5588,"ghi chỗ đứng server trả");
}
int main(){try{
    dash(45016);dash(45020);
    interrupted_walk(45016,200);interrupted_walk(45020,1000);
    others();silent_reset();
    std::cout<<"displaced=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"displaced=FAIL "<<e.what()<<"\n";return 1;}}
