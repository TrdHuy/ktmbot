// Ba chỗ bot từng đứng kẹt trên đường (AGENTS.md "Lệch vị trí ở cổng", "Cổng đóng tạm", "Đoạn đường sượt góc vật cản"):
// lưới có đường mà tìm không ra; cổng không đi bộ tới được; vị trí bot tin lệch với server nên cổng từ chối mãi.
#include "../contract/movement.hpp"
#include "../grid.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <queue>
#include <random>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
using g::movement::Grid;
using Position=ktmcore::gameplay::Position;

struct Log {
    std::ostringstream text;std::streambuf* old=std::cout.rdbuf(text.rdbuf());
    ~Log(){std::cout.rdbuf(old);}
    bool has(const std::string& s)const{return text.str().find(s)!=std::string::npos;}
};
// Hành lang xiên hẹp, bờ bậc thang như chân núi ở map 28: hễ hai ô nối với nhau (đi bốn hướng) thì phải có đường, và mọi đoạn của đường không chạm vật cản.
static void every_connected_cell_has_a_path(){
    constexpr int side=64;unsigned pairs=0;
    for(unsigned seed=1;seed<=40;++seed){
        std::mt19937 random(seed);std::vector<std::uint8_t> cells(side*side,0);
        double middle=side/2.0,slope=0;
        for(int x=1;x<side-2;++x){
            if(x==1||random()%5==0)slope=(int(random()%200)-100)/80.0;
            middle=std::clamp(middle+slope,4.0,side-8.0);
            const int half=1+int(random()%3)+int(std::abs(slope));
            for(int y=std::max(1,int(middle)-half);y<=std::min(side-2,int(middle)+half);++y)cells[std::size_t(x*side+y)]=1;
        }
        const Grid grid(side*20,side*20,cells);
        const auto at=[](int c){return Position{float(c/side*20+10),float(c%side*20+10)};};
        std::vector<int> open;
        for(int c=0;c<side*side;++c)if(grid.walkable(at(c)))open.push_back(c);
        const int start=open[random()%open.size()];
        std::vector<char> seen(side*side);std::queue<int> queue;queue.push(start);seen[std::size_t(start)]=1;
        while(!queue.empty()){
            const int c=queue.front();queue.pop();
            for(int n:{c-side,c+side,c%side?c-1:-1,c%side<side-1?c+1:-1})
                if(n>=0&&n<side*side&&!seen[std::size_t(n)]&&grid.walkable(at(n))){seen[std::size_t(n)]=1;queue.push(n);}
        }
        for(int k=0;k<60;++k){
            const int goal=open[random()%open.size()];
            if(!seen[std::size_t(goal)]||goal==start)continue;
            const auto journey=grid.journey(at(start),at(goal),100000);++pairs;
            check(bool(journey.path),"có lối đi mà không tìm ra: seed="+std::to_string(seed)+" "+std::to_string(start)+" -> "+std::to_string(goal));
            for(std::size_t i=1;i<journey.path->size();++i)check(grid.clear((*journey.path)[i-1],(*journey.path)[i]),"đoạn đường chạm vật cản");
        }
    }
    check(pairs>1000,"đủ cặp điểm");
}

static s::Schema schema(){
    auto out=s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},
        {"sprite_stop_move","int int int long int int",{}},
        {"g2_c_sprite_series_state","int int float int int int",{}},
        {"dialog_item_selection_info","int int int",{}},
        {"c2_g_lua_npcdialog","int int int dialog_item_selection_info %text",{}},
        {"g2_c_lua_npcdialog","int int text %text *dialog_item_selection_info bool %text",{}},
        {"scmap_change","int int int int int int int uint",{}}});
    if(!out)throw std::runtime_error("schema");
    return *out;
}
// Map 28 có cổng 3 sang map 6; Xa Phu 3698 ở map 28 đưa sang map 15, map 15 có cổng 1 sang map 6.
static std::shared_ptr<Data> data(bool other=true){
    auto d=std::make_shared<Data>();
    for(int id:{28,6,15}){auto& m=d->add_map(id);m.width=m.height=1280;m.cols=m.rows=64;m.walkable.assign(64*64,1);}
    d->gate_list.push_back({28,3,{900,200},100,6,{300,300}});
    if(other){
        d->gate_list.push_back({15,1,{400,200},100,6,{300,300}});
        d->npc_spots.push_back({28,3698,{200,900}});
        c::NpcService xa;xa.kind=c::NpcServiceKind::travel;xa.script=13;xa.npc=3698;xa.map=28;xa.selections={102,1};
        xa.to_map=15;xa.arrive={100,100};d->service_list.push_back(xa);
    }
    return d;
}
struct Game {
    Log log;World w;std::unique_ptr<g::Mover> m;
    Position real;            // chỗ server đang giữ nhân vật
    std::size_t seen=0;       // số gói đã xử lý
    unsigned portals=0;bool open=true;
    explicit Game(std::shared_ptr<Data> d,int x=200,int y=200,const std::string& extra=""):real{float(x),float(y)}{
        w.schema=schema();w.receiver.context.active=true;w.bind(28,x,y,{},55);
        w.receiver.world.population.residents[7]=std::make_shared<ktmcore::state::Entity>(
            s::Object{{1,{I(7)}},{2,{I(3698)}},{5,{I(200)}},{6,{I(900)}}});
        m=g::movement::make_mover(std::move(d));
        m->set_behavior_config(fixture::behavior(R"({"arrival_tolerance":10,"move_wait_ms":20000)"+(extra.empty()?"":","+extra)+"}"));
        w.tick(*m,0);
    }
    void receive(int command,s::Bytes body){
        auto ev=w.receiver.world.receive({command,body},w.schema,true);
        w.with([&](c::GameIo& io){m->observe({command,body},ev,io);return 0;});
    }
    void message(int command,const char* layout,s::Object fields){
        auto body=s::encode_message(w.schema,layout,fields);check(bool(body),layout);receive(command,*body);
    }
    ktmcore::state::Entity body(std::size_t i,const char* layout){
        auto row=s::decode_message(w.schema,layout,w.bodies.at(i),{1});check(bool(row),layout);return ktmcore::state::Entity(*row);
    }
    // Server như KT_TCPHandler_Moving/SpeedCheatDetector và KT_TCPHandler_Map: gốc C107 lệch quá 200 thì trả 161 với chỗ thật, không thì
    // nhận đường; cổng chỉ mở khi chỗ thật trong bán kính 100, không thì trả ErrorCode 5 kèm mã lần thử. obey=false: bỏ gói 107 im lặng.
    bool obey=true;
    void serve(){
        for(;seen<w.sent.size();++seen){
            if(w.sent[seen]==107){
                const auto row=body(seen,"sprite_move_data");
                const Position from{float(row.number(2)),float(row.number(3))},to{float(row.number(4)),float(row.number(5))};
                if(!obey)continue;
                if((from-real).length()>200){
                    const auto text="17:"+std::to_string(int(real.x))+":"+std::to_string(int(real.y))+":0";
                    receive(161,s::Bytes(text.begin(),text.end()));
                }else real=to;
            }else if(w.sent[seen]==123){
                ++portals;const auto row=body(seen,"scmap_change");
                const bool near=open&&(real-Position{900,200}).length()<=100;
                if(near)message(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(6)}},{4,{I(300)}},{5,{I(300)}},{6,{I(0)}},{7,{I(-1)}},{8,{I(0)}}});
                else message(123,"scmap_change",{{1,{I(17)}},{2,{I(3)}},{3,{I(6)}},{4,{I(0)}},{5,{I(0)}},{6,{I(0)}},{7,{I(5)}},{8,{row.number(8)}}});
                if(near)w.with([&](c::GameIo& io){return m->region_entered(io);});
            }
        }
    }
    int map(){return int(w.receiver.world.character.role.number(12));}
    void run(std::uint64_t ms,std::uint64_t step=200){
        for(std::uint64_t at=0;at<ms;at+=step){check(w.tick(*m,step)!=c::TickResult::failed,"không failed: "+m->status().reason);serve();}
    }
};
static const g::MoveGoal goal{6,{600,600},0,"army npc=3573"};

// Tường kín chắn trước cổng (đứng ngoài không có lối vào).
static void wall_around_gate(Data& d){
    auto& cells=d.maps.at(28).walkable;
    for(int x=36;x<=54;++x)for(int y=1;y<=19;++y)if(x==36||x==54||y==1||y==19)cells[std::size_t(x*64+y)]=0;
}
static void unreachable_gate_uses_another_way(){
    auto d=data();wall_around_gate(*d);Game game(d);
    check(game.m->go(goal),"nhận đích ở map 6");
    game.run(10000);
    check(game.log.has("main-gate=CLOSED")&&game.log.has("maps=28>15>6 legs=npc,gate"),"cổng không đi bộ tới được: đi Xa Phu qua map 15");
    check(std::count(game.w.sent.begin(),game.w.sent.end(),50004)>=1&&game.portals==0,"đã tới bấm Xa Phu");
}
static void unreachable_gate_without_other_way(){
    auto d=data(false);wall_around_gate(*d);Game game(d);
    check(game.m->go(goal),"nhận đích");
    game.run(2000);
    check(!game.m->status().busy&&!game.m->arrived()&&game.m->status().reason.find("cổng 3")!=std::string::npos&&game.w.sent.empty(),
          "hết đường: bỏ đích, lý do nêu cổng: "+game.m->status().reason);
    check(!game.m->go(goal),"giao lại ngay thì từ chối, để cha tạm thôi việc đó");
    game.run(21000);
    check(game.m->go(goal),"hết hạn đóng tạm thì thử lại được");
}
// Ca C: chỗ bot tin là tâm cổng, server vẫn giữ nhân vật ở bãi săn. Vài lần từ chối, một bước đồng bộ, 161, đi lại rồi qua cổng.
static void drifted_position_is_synced(){
    Game game(data(),900,200);game.real={300,900};
    check(game.m->go(goal),"nhận đích");
    game.run(30000);
    check(game.log.has("main-position=SYNCED")&&game.map()==6,"161 cho biết chỗ thật, đi lại từ đó và qua được cổng");
    check(game.portals<=4,"số lần gõ cổng: "+std::to_string(game.portals));
}
// Server từ chối mãi (bỏ cả C107): không quá một lần gõ mỗi giây tính trung bình, có trần kể cả khi cha giao lại đích, rồi đi đường khác.
static void refused_gate_has_a_ceiling(){
    for(const bool other:{true,false}){
        Game game(data(other),900,200);game.open=false;game.obey=false;
        check(game.m->go(goal),"nhận đích");
        for(int i=0;i<300;++i){game.run(200);if(!game.m->status().busy)(void)game.m->go(goal);}
        const auto first=game.portals;
        check(first>=3&&first<=9*3,"60 giây, số lần gõ cổng: "+std::to_string(first));
        std::vector<std::uint64_t> gaps;
        for(std::size_t i=0,last=0;i<game.w.sent.size();++i)if(game.w.sent[i]==123){
            check(!last||game.w.sent_at[i]-last>=400,"hai lần gõ cách nhau quá ngắn");if(last)gaps.push_back(game.w.sent_at[i]-last);last=game.w.sent_at[i];
        }
        // KiemTheMobile#317: tới lúc đóng cổng, lần sau không bao giờ sát hơn lần trước, và lần cuối thưa hơn hẳn lần đầu.
        std::string all;for(auto x:gaps)all+=std::to_string(x)+" ";
        const std::size_t turn=std::min<std::size_t>(gaps.size(),8);   // một lượt có 9 lần gõ
        for(std::size_t i=1;i<turn;++i)check(gaps[i]>=gaps[i-1],"các lần gõ phải thưa dần: "+all);
        check(turn>=2&&gaps[turn-1]>=gaps[0]*4,"lần cuối thưa hơn hẳn lần đầu: "+all);
        check(game.log.has("main-gate=CLOSED"),"đóng cổng tạm");
        if(other)check(game.log.has("maps=28>15>6"),"đi đường khác");
    }
}
// Bị choáng giữa đường: server dừng nhân vật tại chỗ và chỉ báo 45021. Mover dừng dự tính, chờ hết choáng rồi đi tiếp từ đó.
static void stun_stops_the_walk(){
    Game game(data(),200,200);
    check(game.m->go({28,{1100,200},0,"task=1"}),"nhận đích");
    game.w.tick(*game.m,0);game.w.tick(*game.m,1000);
    const auto speed=double(game.w.receiver.world.character.role.number(50))*15;
    const auto state=[&](I kind,double seconds,I op){
        game.message(45021,"g2_c_sprite_series_state",{{1,{I(17)}},{2,{kind}},{3,{seconds}},{4,{op}},{5,{I(0)}},{6,{I(0)}}});};
    state(4,3,1);   // làm chậm: không chặn đi
    game.w.tick(*game.m,200);check(game.m->walking(),"trạng thái không chặn đi thì cứ đi");
    state(6,2,1);   // choáng 2 giây
    game.w.tick(*game.m,400);
    const auto x=game.w.receiver.world.character.role.number(13);
    check(!game.m->walking()&&game.w.rejected==1&&std::abs(double(x)-(200+speed*1.2))<=3,"dừng ở chỗ lúc bị choáng, x="+std::to_string(x));
    check(game.m->status().busy&&game.w.sent.size()==1,"đang choáng: chưa gửi C107");
    check(game.m->go({28,{1000,200},0,"task=1"}),"đang choáng vẫn nhận đích mới");
    game.w.tick(*game.m,1000);check(game.w.sent.size()==1,"vẫn choáng");
    game.w.tick(*game.m,1000);
    check(game.w.sent==std::vector<int>({107,107}),"hết choáng: đi tiếp");
    const auto again=game.body(1,"sprite_move_data");
    check(again.number(2)==x&&again.number(4)==1000,"từ chỗ bị choáng tới đích mới");
}
int main(){
    // Chạy hết mọi ca rồi mới báo, để thấy từng lỗi riêng.
    int failed=0;
    for(const auto& [name,run]:std::initializer_list<std::pair<const char*,void(*)()>>{
            {"có lối thì có đường",every_connected_cell_has_a_path},
            {"cổng không tới được, còn Xa Phu",unreachable_gate_uses_another_way},
            {"cổng không tới được, hết cách",unreachable_gate_without_other_way},
            {"vị trí lệch thì đồng bộ",drifted_position_is_synced},
            {"cổng từ chối mãi thì có trần",refused_gate_has_a_ceiling},
            {"bị choáng thì dừng dự tính",stun_stops_the_walk}}){
        try{run();}catch(const std::exception& e){++failed;std::cerr<<"gameplay-movement-stuck=FAIL ["<<name<<"] "<<e.what()<<"\n";}
    }
    if(!failed)std::cout<<"gameplay-movement-stuck=PASS checks="<<checks<<"\n";
    return failed?1:0;
}
