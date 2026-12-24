// make_mover: nhận mục tiêu, kiểm tới được qua cổng đủ cấp, đã ở đích thì xong ngay; đi chặng NPC dịch chuyển
// (đi đường an toàn): 50004, 50006 theo selections cách nhau >= 500 ms, trả lời 162 bằng 123, chờ đổi map như cổng.
#include "../contract/movement.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
// Config hành vi của test: mặc định của repo với nhịp và sai số như các ca chạy nhanh (không có file
// movement-recovery nên stuck_recovery tắt), cộng ghi đè từng ca.
static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"move_wait_ms":10000,"reply_ms":3000,"search_limit":2000,)"
        R"("max_waypoints":64,"origin_tolerance":20,"arrival_tolerance":10,"stuck_recovery":false)"+
        (extra.empty()?"":","+extra)+"}");
}
static std::unique_ptr<g::Mover> mover(std::shared_ptr<const c::GameData> d,const std::string& extra=""){
    auto m=g::movement::make_mover(std::move(d));m->set_behavior_config(cfg(extra));return m;
}

// Map 6 (thôn) có Xa Phu 3698 đưa sang map 1 (thôn), cổng 1 -> 38 (bãi cấp 15). Đường cổng 6 -> 101 -> 38 qua map
// quái cấp 60. Mã chỉ là dữ liệu test.
static std::shared_ptr<Data> travel_data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(1);d->add_map(38);d->add_map(101);
    d->gate_list.push_back({6,1,{400,100},60,101,{100,100}});
    d->gate_list.push_back({101,2,{400,100},60,38,{100,100}});
    d->gate_list.push_back({1,8,{400,100},60,38,{100,100}});
    d->monsters.push_back({38,2204,15,"Quái bãi",true,{{{300,300},100,5}}});
    d->monsters.push_back({101,3000,60,"Quái mạnh",true,{{{300,300},100,5}}});
    d->npc_spots.push_back({6,3698,{120,100}});
    c::NpcService xa;xa.kind=c::NpcServiceKind::travel;xa.script=13;xa.npc=3698;xa.map=6;xa.selections={102,1};
    xa.to_map=1;xa.arrive={100,100};
    d->service_list.push_back(xa);
    return d;
}
static s::Schema travel_schema(){
    auto schema=s::build_schema({
        {"dialog_item_selection_info","int int int",{}},
        {"c2_g_lua_npcdialog","int int int dialog_item_selection_info %text",{}},
        {"g2_c_lua_npcdialog","int int text %text *dialog_item_selection_info bool %text",{}},
        {"scmap_change","int int int int int int int uint",{}}});
    if(!schema)throw std::runtime_error("schema");
    return *schema;
}
struct Log {
    std::ostringstream text;std::streambuf* old=std::cout.rdbuf(text.rdbuf());
    ~Log(){std::cout.rdbuf(old);}
    bool has(const std::string& s)const{return text.str().find(s)!=std::string::npos;}
};
static void receive(World& w,g::Capability& m,int command,s::Bytes body){
    auto ev=w.receiver.world.receive({command,body},w.schema,true);
    w.with([&](c::GameIo& io){m.observe({command,body},ev,io);return 0;});
}
static void message(World& w,g::Capability& m,int command,const char* layout,s::Object fields){
    auto body=s::encode_message(w.schema,layout,fields);check(bool(body),std::string("encode ")+layout);
    receive(w,m,command,*body);
}
static void dialog(World& w,g::Capability& m,I conversation,s::Object choices){
    message(w,m,50005,"g2_c_lua_npcdialog",{{1,{conversation}},{2,{I(7)}},{3,{std::string("Xa Phu")}},{4,{std::move(choices)}},{7,{s::Object{}}}});
}
static World travel_world(){
    World w;w.schema=travel_schema();w.receiver.context.active=true;w.bind(6,120,100,{},12);
    w.receiver.world.population.residents[7]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(7)}},{2,{I(3698)}},{5,{I(120)}},{6,{I(100)}}});
    return w;
}
static void travel_tests(){
    {
        // Đủ chặng: bấm NPC, hai lựa chọn cách nhau >= 500 ms, 162 -> 123, vào map 1, đăng nhập lại thì xác nhận.
        Log log;World w=travel_world();auto m=mover(travel_data());w.tick(*m);
        check(m->go({38,{100,100},0,"task=137 hunt"}),"tới được map 38");
        check(w.tick(*m)==c::TickResult::working&&w.sent==std::vector<int>{50004}&&w.started==1,"bấm Xa Phu (50004) sau khi ghi ý định");
        check(log.has("main-route=PLAN maps=6>1>38 legs=npc,gate"),"log đường an toàn");
        dialog(w,*m,1,{{-102,{std::string("Tân Thủ Thôn")}},{-101,{std::string("Thành Thị")}}});
        w.tick(*m,100);
        check(w.sent.size()==1,"chưa đủ 500 ms từ lần bấm: chưa trả lời");
        w.tick(*m,600);
        check(w.sent.size()==2&&w.sent[1]==50006,"trả lời lựa chọn 102 (50006)");
        dialog(w,*m,2,{{-1,{std::string("Vân Trung Trấn")}},{-5,{std::string("Giang Tân Thôn")}}});
        w.tick(*m,100);
        check(w.sent.size()==2,"hai lần trả lời cách nhau dưới 500 ms thì chờ");
        w.tick(*m,500);
        check(w.sent.size()==3&&w.sent[2]==50006&&w.sent_at[2]-w.sent_at[1]>=500,"trả lời lựa chọn 1 sau >= 500 ms");
        const std::string notice="17:1:100:100:0:0";
        receive(w,*m,162,s::Bytes(notice.begin(),notice.end()));
        w.tick(*m);
        check(w.sent.size()==4&&w.sent[3]==123,"trả lời gói đổi map 162 bằng 123");
        check(!m->region_entry(),"chưa có phản hồi đổi map");
        message(w,*m,123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(1)}},{4,{I(100)}},{5,{I(100)}},{6,{I(0)}},{7,{I(-1)}},{8,{I(0)}}});
        auto entry=m->region_entry();
        check(entry&&entry->destination_map==1&&m->status().busy,"region_entry tới map 1 như cổng");
        check(w.with([&](c::GameIo& io){return m->region_entered(io);})&&w.indeterminate==1,"vào map 1, chờ đăng nhập lại");
        w.id.connection_generation++;w.bind(1,100,100,{},12);
        w.tick(*m);
        check(w.confirmed==1&&log.has("main-travel=PASS npc=3698 from=6 to=1"),"đăng nhập lại ở map 1: xác nhận chặng NPC");
        w.tick(*m);
        check(log.has("main-route=PLAN maps=1>38 legs=gate")&&std::count(w.sent.begin(),w.sent.end(),50004)==1,"chặng sau: cổng 1 -> 38");
    }
    {
        // NPC đang giữ nhiệm vụ: hộp thoại không có lựa chọn của Lua -> REJECTED, bỏ cạnh, đi cổng và báo UNSAFE.
        Log log;World w=travel_world();auto m=mover(travel_data());w.tick(*m);
        check(m->go({38,{100,100},0,"task=137 hunt"}),"tới được map 38");
        w.tick(*m);
        dialog(w,*m,1,{{1370,{std::string("Nhiệm vụ")}}});
        check(w.tick(*m)==c::TickResult::working&&w.rejected==1&&log.has("main-travel=REJECTED npc=3698 from=6 to=1 reason=dialog-not-lua"),
              "hộp thoại nhiệm vụ: đóng rejected, không failed");
        w.tick(*m);
        // Schema thu nhỏ của test không có gói đi bộ nên chỉ kiểm đường đã lập và không bấm NPC lần nữa.
        check(log.has("main-route=UNSAFE maps=6>101>38 legs=gate,gate unsafe=101 reason=strongest=60")&&
              std::count(w.sent.begin(),w.sent.end(),50004)==1,"lập lại đường qua cổng");
    }
    {
        // route_travel = false: chỉ đi cổng, không bấm NPC.
        Log log;World w=travel_world();auto m=mover(travel_data(),R"("route_travel":false)");w.tick(*m);
        check(m->go({38,{100,100},0,"task=137 hunt"}),"tới được map 38 bằng cổng");
        w.tick(*m);
        check(log.has("main-route=UNSAFE maps=6>101>38")&&std::find(w.sent.begin(),w.sent.end(),50004)==w.sent.end(),"tắt NPC: không 50004");
    }
    {
        // route_danger_margin = 50: quái cấp 60 không vượt cấp 12 + 50, map 101 không còn nguy hiểm (PLAN, không UNSAFE).
        Log log;World w=travel_world();auto m=mover(travel_data(),R"("route_travel":false,"route_danger_margin":50)");w.tick(*m);
        check(m->go({38,{100,100},0,"task=137 hunt"}),"tới được map 38 bằng cổng");
        w.tick(*m);
        check(log.has("main-route=PLAN maps=6>101>38 legs=gate,gate"),"biên cấp từ config: map 101 không nguy hiểm");
    }
    {
        // route_travel_max_price: Xa Phu lấy 100 bạc. Trần 0 thì không dùng; trần 100 thì dùng.
        auto paid=[]{auto d=travel_data();d->service_list[0].price=100;d->service_list[0].currency="silver";return d;};
        Log log;World w=travel_world();auto m=mover(paid());w.tick(*m);
        check(m->go({38,{100,100},0,"task=137 hunt"}),"tới được map 38");
        w.tick(*m);
        check(std::find(w.sent.begin(),w.sent.end(),50004)==w.sent.end()&&log.has("main-route=UNSAFE maps=6>101>38"),
              "route_travel_max_price = 0: không dùng NPC thu phí");
        Log log2;World x=travel_world();auto n=mover(paid(),R"("route_travel_max_price":100)");x.tick(*n);
        check(n->go({38,{100,100},0,"task=137 hunt"})&&x.tick(*n)==c::TickResult::working&&x.sent==std::vector<int>{50004},
              "route_travel_max_price = 100: bấm Xa Phu");
    }
    {
        // Đổi config lúc chạy (không dựng lại Mover): tắt route_travel thì lần lập đường kế tiếp chỉ đi cổng.
        Log log;World w=travel_world();auto m=mover(travel_data());w.tick(*m);
        m->set_behavior_config(cfg(R"("route_travel":false)"));
        check(m->go({38,{100,100},0,"task=137 hunt"}),"tới được map 38");
        w.tick(*m);
        check(std::find(w.sent.begin(),w.sent.end(),50004)==w.sent.end()&&log.has("main-route=UNSAFE maps=6>101>38"),
              "config mới áp ở quyết định kế tiếp");
    }
    {
        // Không có 50005 trong reply_ms: REJECTED no-dialog, rồi đi cổng.
        Log log;World w=travel_world();auto m=mover(travel_data());w.tick(*m);
        check(m->go({38,{100,100},0,"task=137 hunt"}),"tới được map 38");
        w.tick(*m);w.tick(*m,3100);
        check(w.rejected==1&&log.has("reason=no-dialog"),"không có hộp thoại: rejected");
    }
}
// Đuổi quái (ca nghiệm thu PR #81, moc-qa/ca/nt-cfg, trace dòng 907-955): bot ở map 51 (8685, 2800), tốc 12, Hunter
// giao đi tới (8704, 2596) cạnh quái 2130775447. Log thật: "main-move-budget task=184 distance=204.883 speed=12
// wait-ms=4846", rồi sau 4846 ms "intent finish=... phase=indeterminate ... result=movement awaiting
// disconnect+fresh104; C413 delivery/ACK UNKNOWN; no replay", "send cmd=413", "phase disconnected: brain-reload".
// Server không gửi gì cho chính role khi nhận đường đi (KT_TCPHandler_Moving.cs:167-185), nên trước đây mọi chặng đi
// đều phải đăng nhập lại mới biết vị trí. Config: mặc định của repo (stuck_recovery bật, reply_ms 15000).
static s::Schema chase_schema(){
    auto schema=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},
                                 {"sprite_stop_move","int int int long int int",{}}});
    if(!schema)throw std::runtime_error("schema");
    return *schema;
}
static std::shared_ptr<Data> chase_data(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(51);
    m.width=9600;m.height=3200;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);   // lưới đệm lũy thừa 2 (map_route.hpp:77)
    return d;
}
static World chase_world(int x=8685,int y=2800){
    World w;w.schema=chase_schema();w.receiver.context.active=true;
    w.receiver.world.bind({{1,{I(17)}},{5,{I(21)}},{12,{I(51)}},{13,{I(x)}},{14,{I(y)}},{15,{I(0)}},
        {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{50,{I(12)}},{51,{I(1)}}});
    return w;
}
static void relocate(World& w,g::Capability& m,int x,int y){
    const std::string text="17:"+std::to_string(x)+":"+std::to_string(y)+":0";
    receive(w,m,161,s::Bytes(text.begin(),text.end()));
}
static std::unique_ptr<g::Mover> chaser(std::shared_ptr<const c::GameData> d,const std::string& extra="{}"){
    auto m=g::movement::make_mover(std::move(d));m->set_behavior_config(fixture::behavior(extra));return m;
}
static void chase_tests(){
    const g::MoveGoal goal{51,{8704,2596},0,"task=184 monster=2042 actor=2130775447"};
    {
        // Tới nơi: hết 4846 ms thì hỏi vị trí server cùng phiên (C107 gốc -1,-1), không C413, không đăng nhập lại.
        Log log;World w=chase_world();auto m=chaser(chase_data());
        check(m->go(goal),"Hunter giao điểm cạnh quái");
        check(w.tick(*m,0)==c::TickResult::working&&w.sent==std::vector<int>{107}&&w.started==1,"đi: một C107 sau khi ghi ý định");
        check(log.has("main-move-budget task=184 distance=204.883 speed=12 wait-ms=4846"),"cùng ngân sách với log thật");
        check(w.tick(*m,4000)==c::TickResult::working&&w.sent.size()==1,"chưa hết thời gian dự trù: chờ");
        const auto at_check=w.tick(*m,846);
        check(at_check!=c::TickResult::reload&&w.sent==std::vector<int>{107,107}&&w.indeterminate==0,
              "hết thời gian dự trù: hỏi vị trí bằng C107, không dừng/đăng nhập lại");
        auto probe=s::decode_message(w.schema,"sprite_move_data",w.bodies.back(),{1});
        check(probe&&ktmcore::state::Entity(*probe).number(1)==17&&ktmcore::state::Entity(*probe).number(2)==-1&&
              ktmcore::state::Entity(*probe).number(3)==-1,"gói hỏi có gốc ngoài map (-1, -1)");
        check(w.tick(*m,100)==c::TickResult::working&&w.confirmed==0,"chờ 161 của server");
        relocate(w,*m,8704,2596);
        const auto done=w.tick(*m,10);
        check(done==c::TickResult::done&&m->arrived()&&w.confirmed==1&&w.indeterminate==0&&w.rejected==0,
              "161 ở đích: xác nhận ý định ngay trong phiên");
        check(std::count(w.sent.begin(),w.sent.end(),413)==0&&log.has("main-step=CONFIRMED task=184 kind=move generation=3"),
              "không có C413, log CONFIRMED cùng thế hệ kết nối");
        // Chặng kế (quái đã chạy): đi tiếp từ vị trí server vừa trả, vẫn không đăng nhập lại.
        check(m->go({51,{8900,2596},0,"task=184 monster=2042 actor=2130775448"})&&w.tick(*m)==c::TickResult::working&&
              w.sent.size()==3&&w.started==2,"chặng sau đi từ vị trí 161, journal nhận ý định mới");
    }
    {
        // Server im lặng (ví dụ đang chờ chuyển map: KT_TCPHandler_Moving.cs:116-120): hết reply_ms mới dừng và đăng nhập lại.
        World w=chase_world();auto m=chaser(chase_data());
        check(m->go(goal),"giao điểm");w.tick(*m,0);w.tick(*m,4846);
        check(w.sent==std::vector<int>{107,107},"đã hỏi vị trí");
        check(w.tick(*m,14000)==c::TickResult::working&&w.indeterminate==0,"còn trong reply_ms: chờ");
        w.tick(*m,1000);
        check(w.sent.back()==413&&w.indeterminate==1,"không có 161: dừng (C413), ý định chờ đối chiếu");
        check(w.tick(*m,10)==c::TickResult::reload,"lỗi thật: đăng nhập lại để server đồng bộ vị trí");
    }
    {
        // 161 chưa tới đích (kẹt thật): gỡ kẹt như cũ, dừng rồi đăng nhập lại.
        World w=chase_world();auto m=chaser(chase_data());
        check(m->go(goal),"giao điểm");w.tick(*m,0);w.tick(*m,4846);
        relocate(w,*m,8690,2790);
        w.tick(*m,10);
        check(w.sent.back()==413&&w.indeterminate==1&&w.confirmed==0,"161 xa đích: không xác nhận, dừng");
        check(w.tick(*m,10)==c::TickResult::reload,"đăng nhập lại để gỡ kẹt");
    }
    {
        // 161 đến trước lúc hỏi (server từ chối gốc của chính đường đi) không phải câu trả lời cho gói hỏi.
        World w=chase_world();auto m=chaser(chase_data());
        check(m->go(goal),"giao điểm");w.tick(*m,0);
        relocate(w,*m,8704,2596);
        check(w.tick(*m,1000)==c::TickResult::working&&w.confirmed==0&&w.sent.size()==1,"chưa hỏi thì chưa xác nhận");
        w.tick(*m,3846);
        check(w.sent==std::vector<int>{107,107}&&w.confirmed==0,"vẫn hỏi khi hết thời gian dự trù");
        relocate(w,*m,8704,2596);
        check(w.tick(*m,10)==c::TickResult::done&&w.confirmed==1,"câu trả lời sau lúc hỏi mới xác nhận");
    }
    {
        // stuck_recovery tắt: cùng cách hỏi vị trí, tới nơi thì xác nhận cùng phiên.
        Log log;World w=chase_world();auto m=chaser(chase_data(),R"({"stuck_recovery":false})");
        check(m->go(goal),"giao điểm");w.tick(*m,0);
        check(w.tick(*m,4846)==c::TickResult::working&&w.sent==std::vector<int>{107,107}&&w.indeterminate==0,"hết hạn: hỏi vị trí");
        relocate(w,*m,8704,2596);
        check(w.tick(*m,10)==c::TickResult::done&&w.confirmed==1&&w.indeterminate==0,"161 ở đích: xác nhận cùng phiên");
        World x=chase_world();auto n=chaser(chase_data(),R"({"stuck_recovery":false})");
        check(n->go(goal),"giao điểm");x.tick(*n,0);x.tick(*n,4846);
        check(x.tick(*n,15000)==c::TickResult::reload&&x.indeterminate==1,"không có 161 trong reply_ms: đăng nhập lại");
    }
}
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(35,9);d->add_map(40);
    d->gate_list.push_back({6,7,{300,100},60,35,{100,100}});
    return d;
}
int main(){try{
    {
        World w;auto m=mover(data());w.bind(6,100,100);
        check(!m->go({77,{1,1},0,"x"}),"map không có lưới thì từ chối");
        check(m->go({6,{105,100},0,"task=1 npc=2"}),"cùng map nhận");
        check(w.tick(*m)==c::TickResult::done&&m->arrived()&&w.sent.empty(),"đã trong sai số tới nơi: xong, không gửi");
        check(!m->go({40,{100,100},0,"x"}),"không có cổng tới map 40");
        check(!m->go({35,{100,100},0,"x"}),"cấp 5 chưa vào được map cấp 9");
        w.bind(6,100,100,{},9);w.tick(*m);
        check(m->go({35,{100,100},0,"x"}),"đủ cấp thì tới được qua cổng");
    }
    {
        World w;auto m=g::movement::make_mover(data());w.bind(6,1,1);
        check(!m->go({6,{1,1},0,""})&&w.tick(*m)==c::TickResult::failed&&!m->status().reason.empty(),
              "chưa nhận config hành vi thì từ chối mục tiêu và dừng");
        auto j=mover(data(),R"("stuck_recovery":true)");
        check(w.tick(*j)==c::TickResult::idle,"stuck_recovery bật: nhận config, nghỉ khi không có mục tiêu");
        auto none=mover(nullptr);check(w.tick(*none)==c::TickResult::failed,"thiếu GameData");
    }
    {
        // arrival_tolerance từ config: đích cách 5 là đã tới khi sai số 10; sai số 2 thì phải đi (schema thử không có
        // gói đi nên Mover báo lý do và nghỉ, không xong).
        World w;auto m=mover(data());w.bind(6,100,100);
        check(m->go({6,{105,100},0,"x"})&&w.tick(*m)==c::TickResult::done,"arrival_tolerance 10: đã tới");
        auto n=mover(data(),R"("arrival_tolerance":2)");
        check(n->go({6,{105,100},0,"x"})&&w.tick(*n)!=c::TickResult::done&&!n->arrived(),"arrival_tolerance 2: chưa tới");
    }
    travel_tests();
    chase_tests();
    std::cout<<"gameplay-movement=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-movement=FAIL "<<e.what()<<"\n";return 1;}}
