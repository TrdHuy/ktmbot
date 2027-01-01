// make_mover: nhận mục tiêu, kiểm tới được qua cổng đủ cấp, đã ở đích thì xong ngay; đi chặng NPC dịch chuyển
// (đi đường an toàn): 50004, 50006 theo selections cách nhau >= 500 ms, trả lời 162 bằng 123, chờ đổi map như cổng.
#include "../contract/movement.hpp"
#include "../grid.hpp"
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
        // Đủ chặng: bấm NPC, hai lựa chọn cách nhau >= 500 ms, 162 -> 123, vào map 1, xác nhận ngay trong phiên.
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
        check(w.with([&](c::GameIo& io){return m->region_entered(io);})&&w.indeterminate==0,"vào map 1 trên cùng phiên");
        w.tick(*m);
        check(w.confirmed==1&&!w.reconciled.back()&&log.has("main-travel=PASS npc=3698 from=6 to=1"),"cùng phiên: xác nhận chặng NPC");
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
// Server trả ErrorCode 5 (ngoài tầm cổng, KT_TCPHandler_Map.cs:94-112) kèm đúng mã lần thử: vị trí phía server chưa
// tới bán kính dù vị trí dự tính đã ở tâm cổng (ca 175 B5: map 55 cổng 2, vừa tới tâm sau 35 s đi bộ). Đóng rejected
// bằng phản hồi đó, thử lại; hết stuck_max_repaths lần thì bước đồng bộ rồi mới đóng cổng (stuck_test.cpp), không failed.
static void portal_out_of_range(){
    auto reject=[](World& w,g::Capability& m,I attempt){
        message(w,m,123,"scmap_change",{{1,{I(17)}},{2,{I(8)}},{3,{I(38)}},{4,{I(0)}},{5,{I(0)}},{6,{I(0)}},{7,{I(5)}},{8,{attempt}}});
    };
    {
        Log log;World w;w.schema=travel_schema();w.receiver.context.active=true;w.bind(1,400,100,{},12);
        auto m=mover(travel_data(),R"("stuck_recovery":true,"stuck_max_repaths":1,"stuck_retry_ms":250)");w.tick(*m);
        check(m->go({38,{100,100},0,"task=1"}),"tới được map 38 qua cổng 8");
        check(w.tick(*m)==c::TickResult::working&&w.sent==std::vector<int>{123}&&w.started==1,"đứng ở tâm cổng: gửi 123");
        reject(w,*m,1);
        check(!m->region_entry(),"bị từ chối: không vào map");
        check(w.tick(*m)==c::TickResult::working&&w.rejected==1&&w.indeterminate==0&&m->status().busy,
              "ngoài tầm cổng: rejected, không indeterminate, chờ thử lại");
        check(log.has("main-portal=REJECTED")&&log.has("reason=out-of-range from=1 gate=8 to=38 attempt=1"),"log REJECTED");
        check(w.tick(*m,300)==c::TickResult::working&&w.sent.size()==2&&w.sent[1]==123&&w.started==2,
              "sau stuck_retry_ms: gửi lại 123 với ý định mới");
        reject(w,*m,2);
        check(w.tick(*m)==c::TickResult::working&&w.rejected==2&&m->status().busy&&w.sent.size()==2&&
              m->status().reason.find("ngoài tầm cổng 8")!=std::string::npos,"hết lượt gõ lại: chưa bỏ mục tiêu, còn bước đồng bộ");
    }
    {
        // Mã lần thử không khớp: không phải phản hồi của lần gửi này, giữ luật cũ (failed, không gửi lại).
        Log log;World w;w.schema=travel_schema();w.receiver.context.active=true;w.bind(1,400,100,{},12);
        auto m=mover(travel_data(),R"("stuck_recovery":true,"stuck_max_repaths":1,"stuck_retry_ms":250)");w.tick(*m);
        check(m->go({38,{100,100},0,"task=1"})&&w.tick(*m)==c::TickResult::working,"gửi 123");
        reject(w,*m,99);
        check(w.tick(*m)==c::TickResult::failed&&w.indeterminate==1,"mã lần thử lạ: failed như trước");
    }
}
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(35,9);d->add_map(40);
    d->gate_list.push_back({6,7,{300,100},60,35,{100,100}});
    return d;
}
// Mất kết nối giữa chặng đi bộ (contract luôn ở trong game): phiên kết thúc, ý định đóng indeterminate, không gửi lại.
// Bộ não này không có phiên sau: Mover bỏ mục tiêu (có lý do), không còn chờ đối chiếu.
static void walk_disconnect(){
    auto d=std::make_shared<Data>();d->add_map(6);
    World w;w.bind(6,100,100);
    auto schema=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}}});
    check(bool(schema),"schema");w.schema=*schema;w.receiver.context.active=true;
    auto m=g::movement::make_mover(d);m->set_behavior_config(fixture::behavior("{}"));
    check(m->go({6,{400,100},0,"task=1"})&&w.tick(*m,0)==c::TickResult::working&&m->walking(),"đi bộ");
    w.with([&](c::GameIo& io){m->interrupted(io.finish);return 0;});
    check(w.indeterminate==1&&!m->walking()&&!m->status().busy&&!m->status().reason.empty(),"mất kết nối: đóng indeterminate, bỏ mục tiêu");
    check(w.tick(*m)==c::TickResult::idle&&w.outcomes.size()==1&&w.sent.size()==1,"không gửi lại, không đối chiếu phiên mới");
}
// Nhật ký từ chối, đường không đi được, đường dài hơn move_wait_ms (b1_combat_guards move_journal_refusal,
// b1_hunt_route_selection all_unroutable_no_admission, nearest_route_exceeds_wait_budget của đường worker cũ).
static void admission_guards(){
    auto schema=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}}});
    check(bool(schema),"schema");
    {   // Nhật ký từ chối ý định đi: dừng có lý do, không gửi gói đi.
        auto d=std::make_shared<Data>();d->add_map(6);
        World w;w.bind(6,100,100);w.schema=*schema;w.receiver.context.active=true;w.start_ok=false;
        auto m=g::movement::make_mover(d);m->set_behavior_config(fixture::behavior("{}"));
        check(m->go({6,{400,100},0,"task=1"}),"nhận mục tiêu");
        check(w.tick(*m,0)==c::TickResult::failed&&w.sent.empty()&&m->status().reason.find("journal admission rejected")!=std::string::npos,
              "nhật ký từ chối: không gửi, dừng có lý do");
    }
    {   // Đích bị tường bao kín: không có đường, không ghi ý định, không gửi.
        auto d=std::make_shared<Data>();auto& map=d->add_map(6);
        for(int x=18;x<=22;++x)for(int y=3;y<=7;++y)if(x==18||x==22||y==3||y==7)map.walkable[std::size_t(x*32+y)]=0;
        World w;w.bind(6,100,100);w.schema=*schema;w.receiver.context.active=true;
        auto m=g::movement::make_mover(d);m->set_behavior_config(fixture::behavior("{}"));
        (void)m->go({6,{410,100},0,"task=1"});
        for(int i=0;i<3;++i)check(w.tick(*m)!=c::TickResult::failed,"không có đường: không dừng hẳn");
        check(w.started==0&&w.sent.empty()&&!m->status().reason.empty(),"không có đường: không ghi ý định, không gửi, có lý do");
    }
    {   // Đường dài hơn move_wait_ms: chỉ đi một chặng còn kịp trong move_wait_ms, chặng sau mới đi tiếp.
        auto d=std::make_shared<Data>();d->add_map(6);
        World w;w.bind(6,100,100);w.schema=*schema;w.receiver.context.active=true;
        auto m=g::movement::make_mover(d);m->set_behavior_config(fixture::behavior(R"({"move_wait_ms":1000})"));
        const bool accepted=m->go({6,{400,100},0,"task=1"});
        const auto r=w.tick(*m,0);
        check(accepted&&r==c::TickResult::working&&w.started==1,"đi chặng đầu; lý do: "+m->status().reason);
        const auto& before=w.befores.front();const auto at=before.find("walk-ms=");
        check(at!=std::string::npos&&std::stoul(before.substr(at+8))<=1000,"chặng đầu không quá move_wait_ms: "+before);
    }
}
// KiemTheMobile#308: đi vòng vùng quái tự đánh khi vòng không quá hai lần đường thẳng.
static void detour(){
    using g::movement::Grid;using Position=ktmcore::gameplay::Position;
    const auto length=[](const auto& path){double sum=0;for(std::size_t i=1;i<path.size();++i)sum+=(path[i]-path[i-1]).length();return sum;};
    const auto near=[](const auto& path,Position p){return Grid::enters(path,{p,740});};
    std::vector<std::uint8_t> cells(512*512,1);
    const Grid open(8200,7400,cells);
    // Cổng vào map 87, hải tặc 3002 và bãi (6034, 5313): đường thẳng cách hải tặc 336.
    const Position gate{1727,4661},camp{6034,5313},pirate{3526,5715};const std::vector<Grid::Zone> zones{{pirate,741}};
    const auto plain=g::movement::safer_journey(open,{},gate,camp,100000,64),safe=g::movement::safer_journey(open,zones,gate,camp,100000,64);
    check(plain.path&&plain.path->size()==2&&safe.path&&!near(*safe.path,pirate)&&length(*safe.path)<1.2*length(*plain.path),"đi vòng");
    const auto there=g::movement::safer_journey(open,zones,gate,pirate,100000,64);
    check(there.path&&there.path->size()==2,"đích nằm trong vùng thì đi thẳng tới");
    const auto away=g::movement::safer_journey(open,zones,{3500,5700},camp,100000,64);
    check(away.path&&away.path->size()==2,"đang ở trong vùng thì đi thẳng ra");
    // Hành lang hẹp, chỉ có một đường: vẫn đi qua, không đứng yên.
    for(int x=0;x<512;++x)for(int y=0;y<512;++y)if(y<240||y>280)cells[std::size_t(x)*512+std::size_t(y)]=0;
    const auto only=g::movement::safer_journey(Grid(8200,7400,cells),{{{3526,5200},741}},{1727,5200},{6034,5200},100000,64);
    check(only.path&&only.path->size()==2,"không có đường vòng thì đi đường cũ");
}
// Tầm đuổi của từng con (KiemTheMobile#322, AGENTS.md "Đi vòng quái tự đánh"). Từ cổng (1727, 4661): đường thẳng tới (6500, 6300) cách hải tặc
// 3002 là 413, tới bãi (6034, 5313) là 773, tới (5325, 6769) là 0. Vùng né rộng bằng tầm cộng 141 (góc của vùng xuất hiện).
static void seek_detour(){
    const auto detours=[](int seek,int x,int y){
        auto d=std::make_shared<Data>();auto& map=d->add_map(87);map.width=8200;map.height=7400;map.cols=map.rows=512;map.walkable.assign(512*512,1);
        d->monsters.push_back({87,3002,55,"Hải tặc",false,{{{3526,5715},100,1}}});
        d->monsters.push_back({87,2132,55,"Quái thường",true,{{{6034,5313},300,20}}});d->seeks={{3002,seek},{2132,700}};
        World w;auto schema=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}}});check(bool(schema),"schema");w.schema=*schema;
        w.receiver.context.active=true;w.bind(87,1727,4661,{},55);auto m=mover(d);
        m->set_behavior_config(fixture::behavior(R"({"move_wait_ms":10000,"search_limit":100000,"max_waypoints":64,"stuck_recovery":false})"));Log log;
        check(m->go({87,{x,y},0,"x"}),"nhận đích");w.tick(*m);
        const auto text=log.text.str();const auto at=text.find(" total=");
        check(at!=std::string::npos,"có đường đi\n"+text+m->status().reason);
        return std::stod(text.substr(at+7))>std::hypot(x-1727,y-4661)+20;};
    check(detours(600,6500,6300)&&!detours(600,6034,5313),"tầm 600: né và không né như nay");
    check(!detours(200,6500,6300),"tầm 200: đường thẳng đã ở ngoài tầm");
    check(detours(900,6034,5313),"tầm 900: né cả đường mà tầm 600 không phải né");
    check(!detours(0,6500,6300)&&!detours(0,5325,6769),"tầm 0: không có vùng né, kể cả khi đường đi qua đúng chỗ nó đứng");
    check(!detours(2000000000,6500,6300),"tầm phủ cả map: đi đường thường, không đứng yên");
    check(detours(-1,6034,5313),"mã không có trong danh mục: lấy tầm xa nhất trong các quái của map (700)");
}
// Server đưa bot sang map không có đường nào tới (phụ bản) khi Mover đang nghỉ: go() trong map mới phải nhận ngay (KiemTheMobile#387, #389).
static void carried_elsewhere(){
    auto d=travel_data();d->add_map(1665);
    auto w=travel_world();auto m=mover(d);w.tick(*m);
    check(!m->go({1665,{300,100},0,"x"}),"không có đường đi bộ vào phụ bản");
    message(w,*m,123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(1665)}},{4,{I(100)}},{5,{I(100)}},{6,{I(0)}},{7,{I(-1)}},{8,{I(0)}}});
    check(w.receiver.world.character.role.number(12)==1665,"server đã đưa vào phụ bản");
    check(m->go({1665,{300,100},0,"x"}),"trong phụ bản: đi được ngay, chưa cần tick");
}
// Vùng phải tránh do người gọi đưa (Mover::avoid, KiemTheMobile#396): không có đường vòng thì không đi, vùng chứa đích thì bỏ qua, danh sách rỗng thì đi như thường.
static void avoid(){
    const auto route=[](std::vector<c::SpawnArea> areas,int x,bool corridor){   // độ dài đường; 0: không đi
        auto d=std::make_shared<Data>();auto& map=d->add_map(87);map.width=map.height=4000;map.cols=map.rows=256;map.walkable.assign(256*256,1);
        if(corridor)for(int col=0;col<256;++col)for(int row=0;row<256;++row)if(row<45||row>55)map.walkable[std::size_t(col)*256+std::size_t(row)]=0;
        World w;auto schema=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}}});check(bool(schema),"schema");w.schema=*schema;
        w.receiver.context.active=true;w.bind(87,500,1000,{},55);auto m=mover(d);
        m->set_behavior_config(fixture::behavior(R"({"move_wait_ms":10000,"search_limit":100000,"max_waypoints":64,"stuck_recovery":false})"));
        m->avoid(87,{{{1500,1000},300,0}});m->avoid(87,std::move(areas));Log log;
        check(m->go({87,{x,1000},0,"x"}),"nhận đích");w.tick(*m);
        const auto text=log.text.str();const auto at=text.find(" total=");
        return at==std::string::npos?0.0:std::stod(text.substr(at+7));};
    const std::vector<c::SpawnArea> trap{{{1500,1000},200,0}};
    const auto plain=route({},2500,false),around=route(trap,2500,false);
    check(plain>1990&&plain<2010&&around>plain+20,"đi vòng: "+std::to_string(plain)+" "+std::to_string(around));
    check(route({},2500,true)>1990&&route(trap,2500,true)==0,"không có đường vòng thì không đi");
    check(route({{{2500,1000},200,0}},2500,true)>1990,"đích ở trong vùng thì đi tới");
}
int main(){try{
    avoid();
    carried_elsewhere();
    detour();
    seek_detour();
    walk_disconnect();
    admission_guards();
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
    portal_out_of_range();
    std::cout<<"gameplay-movement=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-movement=FAIL "<<e.what()<<"\n";return 1;}}
