// Tiêu chí xong của contract di-nhu-client cho Mover (ports.hpp, protocol.hpp, AGENTS.md "Đi như client thật").
// Ca gốc là log thật của ca nghiệm thu PR #81 (moc-qa/ca/nt-cfg, trace dòng 907-955): bot ở map 51 (8685, 2800), tốc
// chạy 12, Hunter giao đi tới (8704, 2596). Trước đây: "main-move-budget task=184 distance=204.883 speed=12
// wait-ms=4846", 4846 ms sau "movement awaiting disconnect+fresh104; C413 delivery/ACK UNKNOWN", "phase disconnected:
// brain-reload". Như client thật: vận tốc 12 × 15 = 180 px/s, tới nơi sau 204.883 / 180 = 1138 ms, không gói server nào.
#include "../contract/movement.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
using namespace t;
namespace g=ktmbot::gameplay;

static s::Schema schema(){
    auto out=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},
                              {"sprite_stop_move","int int int long int int",{}},
                              {"monster_realive_data","int int int int int int int int",{}}});
    if(!out)throw std::runtime_error("schema");
    return *out;
}
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(51);
    m.width=9600;m.height=3200;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);   // lưới đệm lũy thừa 2
    return d;
}
static World world(){
    World w;w.schema=schema();w.receiver.context.active=true;
    w.receiver.world.bind({{1,{I(17)}},{5,{I(21)}},{12,{I(51)}},{13,{I(8685)}},{14,{I(2800)}},{15,{I(0)}},
        {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{50,{I(12)}},{51,{I(1)}}});
    return w;
}
static std::unique_ptr<g::Mover> mover(const std::string& extra="{}"){
    auto m=g::movement::make_mover(data());m->set_behavior_config(fixture::behavior(extra));return m;
}
static I x(World& w){return w.receiver.world.character.role.number(13);}
static I y(World& w){return w.receiver.world.character.role.number(14);}
static ktmcore::state::Entity decoded(World& w,std::size_t i,const char* layout){
    auto row=s::decode_message(w.schema,layout,w.bodies.at(i),{1});check(bool(row),layout);return ktmcore::state::Entity(*row);
}
// Vị trí dự tính trên đoạn thẳng (8685, 2800) -> (8704, 2596) sau ms mili giây, vận tốc 180 px/s.
static bool near(World& w,double ms,double slack=3){
    const double dx=19,dy=-204,len=std::sqrt(dx*dx+dy*dy),k=std::min(1.0,180.0*ms/1000.0/len);
    return std::abs(double(x(w))-(8685+dx*k))<=slack&&std::abs(double(y(w))-(2800+dy*k))<=slack;
}
static bool predicted(const c::ProtocolOutcome& o,c::RequestPhase phase){
    return o.phase==phase&&o.evidence==c::Evidence::client_prediction&&!o.server_observed&&o.postcondition_verified&&
           o.request.capability_id=="b1.move";
}
static void relocate(World& w,g::Capability& m,int px,int py){
    const std::string text="17:"+std::to_string(px)+":"+std::to_string(py)+":0";
    const s::Bytes body(text.begin(),text.end());
    auto ev=w.receiver.world.receive({161,body},w.schema,true);
    w.with([&](c::GameIo& io){m.observe({161,body},ev,io);return 0;});
}
static const g::MoveGoal goal{51,{8704,2596},0,"task=184 monster=2042 actor=2130775447"};

int main(){try{
    {
        // 1. Tới nơi theo dự tính: một C107, vị trí role đi theo thời gian, hết 1138 ms thì confirmed, không C413/nạp lại.
        World w=world();auto m=mover();
        check(m->go(goal)&&w.tick(*m,0)==c::TickResult::working&&w.sent==std::vector<int>{107},"một C107 cho cả đường");
        check(m->walking()&&m->status().busy,"đang đi bộ");
        auto first=decoded(w,0,"sprite_move_data");
        check(first.number(2)==8685&&first.number(3)==2800&&first.number(4)==8704&&first.number(5)==2596,"gốc là vị trí hiện tại");
        check(w.tick(*m,600)==c::TickResult::working&&near(w,600)&&w.outcomes.empty(),"600 ms: role ở vị trí dự tính, chưa đóng");
        const auto r=w.tick(*m,600);
        check(r==c::TickResult::done&&m->arrived()&&!m->walking(),"1200 ms >= 1138 ms: tới nơi");
        check(w.outcomes.size()==1&&predicted(w.outcomes[0],c::RequestPhase::confirmed)&&!w.reconciled[0]&&
              w.receipts[0].starts_with("client-prediction"),"đóng confirmed theo dự tính, cùng phiên");
        check(x(w)==8704&&y(w)==2596&&w.sent==std::vector<int>{107},"role ở đích, không gói nào khác");
    }
    {
        // 2. Đuổi quái: quái chạy, Hunter đổi đích giữa đường. Chặng cũ superseded tại vị trí dự tính, C107 mới từ đó.
        World w=world();auto m=mover();
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,600);
        check(m->go({51,{8900,2596},0,"task=184 monster=2042 actor=2130775447"}),"đang đi bộ: nhận đích mới");
        check(w.tick(*m,10)==c::TickResult::working&&w.sent==std::vector<int>{107,107}&&w.started==2,"gửi C107 mới");
        check(w.outcomes.size()==1&&predicted(w.outcomes[0],c::RequestPhase::superseded)&&!w.reconciled[0],"chặng cũ superseded");
        auto next=decoded(w,1,"sprite_move_data");
        check(near(w,610)&&next.number(2)==x(w)&&next.number(3)==y(w)&&next.number(4)==8900,"gốc C107 mới là vị trí dự tính");
        for(int i=0;i<6;++i)check(w.tick(*m,300)!=c::TickResult::failed,"không dừng khi đuổi");
        check(m->arrived()&&x(w)==8900&&y(w)==2596&&predicted(w.outcomes.back(),c::RequestPhase::confirmed),"chặng mới tới nơi");
        check(std::count(w.sent.begin(),w.sent.end(),413)==0,"đổi đích không gửi C413");
    }
    {
        // 2b. Đổi đích đúng lúc kho bận (#275): chặng cũ đóng đúng một lần, chưa gửi C107; nhịp sau đi tiếp tới đích mới.
        World w=world();auto m=mover();
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,600);
        check(m->go({51,{8900,2596},0,"task=184 monster=2042 actor=2130775447"}),"nhận đích mới");
        w.store_busy=true;bool threw=false;
        try{w.tick(*m,10);}catch(const c::StoreBusy&){threw=true;}
        check(threw&&w.sent==std::vector<int>{107}&&w.outcomes.size()==1,"kho bận: đóng chặng cũ, chưa gửi chặng mới");
        w.store_busy=false;
        for(int i=0;i<8;++i)check(w.tick(*m,300)!=c::TickResult::failed,"không hỏng sau khi hết bận");
        check(m->arrived()&&x(w)==8900&&w.outcomes.size()==2&&w.started==2&&predicted(w.outcomes.back(),c::RequestPhase::confirmed)&&
              w.outcomes[0].request.intent_id!=w.outcomes[1].request.intent_id,"mỗi ý định đóng một lần, tới đích mới");
    }
    {
        // 3. Server kéo về (161) giữa đường: dừng như client, đóng theo 161 (server), đi lại từ vị trí server.
        World w=world();auto m=mover();
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,600);
        relocate(w,*m,8690,2790);
        check(w.tick(*m,10)!=c::TickResult::failed&&!w.outcomes.empty(),"161: đóng chặng");
        const auto& o=w.outcomes[0];
        check(o.evidence==c::Evidence::server&&o.server_observed&&o.phase==c::RequestPhase::rejected&&
              w.receipts[0].find("161")!=std::string::npos,"đóng rejected bằng bằng chứng server");
        check(x(w)==8690&&y(w)==2790&&std::count(w.sent.begin(),w.sent.end(),413)==0,"vị trí role theo 161, không C413");
        bool again=false;
        for(int i=0;i<4&&!again;++i){
            check(w.tick(*m,100)!=c::TickResult::failed,"không dừng");
            for(std::size_t k=1;k<w.sent.size();++k)if(w.sent[k]==107){
                auto row=decoded(w,k,"sprite_move_data");again=row.number(2)==8690&&row.number(3)==2790;
            }
        }
        check(again,"stuck_recovery bật: đi lại từ vị trí 161 (sau stuck_retry_ms)");
    }
    {
        World w=world();auto m=mover(R"({"stuck_recovery":false})");
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,600);
        relocate(w,*m,8690,2790);
        for(int i=0;i<4;++i)check(w.tick(*m,300)!=c::TickResult::failed,"không dừng");
        check(!m->walking()&&!m->status().busy&&!m->arrived()&&!m->status().reason.empty()&&w.sent.size()==1,
              "stuck_recovery tắt: 161 thì dừng, nêu lý do, không tự đi lại");
    }
    // KiemTheMobile#506, trận Tống Kim thật 02/01/2027: 119 của chính role là server dời nhân vật, có hay không có ngã.
    const auto revived=[](World& w,g::Mover& m,I px,I py){
        const auto body=s::encode_message(w.schema,"monster_realive_data",
            {{1,{I(17)}},{2,{px}},{3,{py}},{4,{I(0)}},{5,{I(0)}},{6,{I(100)}},{7,{I(100)}},{8,{I(100)}}});
        check(bool(body),"119");
        auto ev=w.receiver.world.receive({119,*body},w.schema,true);
        w.with([&](c::GameIo& io){m.observe({119,*body},ev,io);return 0;});
    };
    const auto hurt=[](World& w,g::Mover& m,I hp){
        w.receiver.world.character.role.set(16,hp);
        w.with([&](c::GameIo& io){m.observe({166,{}},{},io);return 0;});
    };
    {
        // 3b. 200113: hết trận, server dồn về khu an toàn lúc đang đuổi quái. Chỗ dự tính không được ghi đè chỗ server.
        World w=world();auto m=mover();
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,300);
        revived(w,*m,9000,3000);m->cancel();
        check(w.tick(*m,10)!=c::TickResult::failed&&x(w)==9000&&y(w)==3000&&!m->walking(),"ở chỗ server đặt");
        check(w.sent==std::vector<int>{107},"đường cũ đã hết, không C413");
    }
    {
        // Gói máu 166 cũng bật close_revival, khoảng nửa giây một lần: không được ngắt đường đang đi.
        World w=world();auto m=mover();
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,300);
        ktmcore::session::WorldEvent health;health.close_revival=true;
        w.with([&](c::GameIo& io){m->observe({166,{}},health,io);return 0;});
        w.tick(*m,10);check(m->walking()&&w.sent==std::vector<int>{107},"cập nhật máu: vẫn đi tiếp đường cũ");
    }
    {
        // 3c. 200162: ngã rồi sống lại ngay. Server bỏ C107 trong 1 giây kể từ lúc ngã nên phải chờ hết rồi mới gửi.
        World w=world();auto m=mover();
        hurt(w,*m,0);w.now+=100;revived(w,*m,8685,2800);
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,800);
        check(w.sent.empty()&&m->status().busy,"trong 1 giây sau lúc ngã: chưa gửi");
        w.tick(*m,200);w.tick(*m,10);check(w.sent==std::vector<int>{107},"hết 1 giây thì đi");
    }
    {
        // 4. Dừng tay giữa đường: C413 tại vị trí dự tính, chặng superseded.
        World w=world();auto m=mover();
        check(m->go(goal),"giao đích");w.tick(*m,0);w.tick(*m,600);
        m->cancel();
        check(w.tick(*m,10)!=c::TickResult::failed&&w.sent.size()==2&&w.sent[1]==413,"gửi C413");
        auto stop=decoded(w,1,"sprite_stop_move");
        check(near(w,610)&&stop.number(2)==x(w)&&stop.number(3)==y(w),"C413 tại vị trí dự tính");
        check(w.outcomes.size()==1&&predicted(w.outcomes[0],c::RequestPhase::superseded)&&!m->walking()&&!m->status().busy,
              "chặng superseded, Mover rảnh");
    }
    std::cout<<"client-move-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"client-move-criteria=FAIL "<<e.what()<<"\n";return 1;}}
