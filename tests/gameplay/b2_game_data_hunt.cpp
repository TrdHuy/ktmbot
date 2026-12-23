// QuestResources dựng từ contracts::GameData (architecture §7): quái, cổng, NPC, đòn đánh thường lấy
// thẳng từ config server, không từ file sinh sẵn. Ca chính: server đổi quái của nhiệm vụ monster_drop
// sang mã mới ("Gấu Bố", không có trong danh sách nào) thì bot vẫn nhận là săn được.
#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include "fake_game_data.hpp"
#include <ktmcore/session/batch.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace w=ktmbot::worker;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}

constexpr int gau_bo=29999; // mã quái mới, không có trong bất kỳ danh sách duyệt tay nào
static std::string tasks_xml(int monster){
    return R"(<Tasks><Task ID="120" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="2" TargetNPC=")"+
        std::to_string(monster)+R"(" TargetNum="8" TargetMapCode="-1"/></Tasks>)";
}

struct Directory {
    std::filesystem::path path=std::filesystem::temp_directory_path()/("ktmbot-game-data-hunt-"+
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Directory(){std::filesystem::create_directory(path);}~Directory(){std::filesystem::remove_all(path);}
    void put(const char* name,const std::string& value)const{std::ofstream file(path/name,std::ios::binary);file<<value;}
};

static std::shared_ptr<ktmbot::tests::FakeGameData> game(){
    auto g=std::make_shared<ktmbot::tests::FakeGameData>();
    g->add_map(6);g->add_map(35,3);g->add_map(40,0,false,false);g->add_map(50,0,true);
    g->npc_spots.push_back({6,3583,{150,100}});
    g->gate_list.push_back({6,7,{300,100},60,35,{100,100}});  // cổng thường 6 -> 35
    g->gate_list.push_back({6,8,{300,400},60,50,{100,100}});  // phụ bản: bỏ
    g->gate_list.push_back({6,9,{300,200},30,35,{100,100}});  // bán kính quá nhỏ: bỏ
    g->monsters.push_back({35,gau_bo,5,"Gấu Bố",true,{{{200,200},100,10},{{200,200},50,3}}});
    g->monsters.push_back({35,2998,9,"Boss",false,{{{300,300},100,1}}});
    g->monsters.push_back({40,2997,1,"Quái map cấm đánh",true,{{{300,300},100,1}}});
    return g;
}

static void resources(){
    Directory dir;auto g=game();
    dir.put("SystemTasks.xml",tasks_xml(gau_bo));
    dir.put("policy.txt","750 10000 3000 2000 128 20 40\n");
    auto r=w::QuestResources::load(dir.path,g,dir.path/"SystemTasks.xml");
    check(r->config_sha==w::QuestResources::hash(tasks_xml(gau_bo)),"config_sha là SHA thật của SystemTasks.xml đang đọc");
    check(r->max_completed==0,"không ghi max_completed = không giới hạn");
    check(r->hunts.size()==1&&r->hunts.contains({35,gau_bo}),"quái mới trên map cho đánh thành hunt");
    const auto& h=r->hunts.at({35,gau_bo});
    check(h.rule.skill==1&&h.rule.range==200&&h.rule.min_level==0&&h.rule.map==35&&h.rule.monster==gau_bo,"luật đánh lấy từ basic_attack()");
    check(h.spawns.size()==1&&h.spawns[0].x==200&&h.spawns[0].y==200&&h.source_sha==g->sha,"spawn là tâm vùng đi được, không trùng");
    check(r->gates.size()==1,"bỏ cổng sang phụ bản và cổng quá nhỏ");
    const auto& e=r->gates.front();
    check(e.from==6&&e.gate.id==7&&e.gate.destination==35&&e.min_level==3,"cổng: min_level là cấp của map đích");
    check((e.approach-e.gate.position).length()+40<60&&r->grids.walkable(6,e.approach),"approach đi được, nằm trong bán kính");
    check(r->grids.contains(6)&&r->grids.contains(35)&&!r->grids.contains(77)&&r->grids.built()==0,"lưới dựng lười");
    check(r->grids.at(35)->walkable({200,200})&&r->grids.built()==1,"dựng lưới khi cần");
    check(r->landmark(6,3583,{100,100}).has_value()&&!r->landmark(35,3583,{100,100}),"NPC lấy từ GameData");
    const auto* t=r->tasks.find(120);check(t,"nhiệm vụ 120 có trong catalog");
    check(r->can_hunt(35,5,*t,{100,100}),"map có quái săn được");
    check(r->can_hunt(6,5,*t,{100,100}),"map khác tới được qua cổng cũng nhận săn");
    check(!r->can_hunt(6,2,*t,{100,100}),"cấp chưa đủ vào map đích thì không nhận");

    // policy.txt: định dạng cũ có SHA ghim bị từ chối, max_completed tuỳ chọn.
    auto loads=[&](const std::string& policy){
        dir.put("policy.txt",policy);
        try{(void)w::QuestResources::load(dir.path,g,dir.path/"SystemTasks.xml");return true;}catch(const std::runtime_error&){return false;}
    };
    check(loads("750 10000 3000 2000 128 20 40 5\n"),"có max_completed");
    check(!loads(std::string(64,'a')+" "+std::string(64,'b')+" "+std::string(64,'c')+" 750 10000 3000 2000 128 20 40 5\n"),"định dạng cũ bị từ chối");
    check(!loads("750 10000 3000 2000 128 20 40 5 9\n"),"thừa trường bị từ chối");
    check(!loads("750 10000 3000 2000 128 20\n"),"thiếu trường bị từ chối");
    check(!loads("750 10000 3000 2000 128 20 40 1001\n"),"max_completed vượt giới hạn");
    dir.put("policy.txt","750 10000 3000 2000 128 20 40\n");
    bool refused=false;try{(void)w::QuestResources::load(dir.path,nullptr,dir.path/"SystemTasks.xml");}catch(const std::runtime_error&){refused=true;}
    check(refused,"không có GameData thì từ chối");
}

// Chạy MainQuest thật trên nhiệm vụ chưa nhận, bắt stdout để xem lý do chặn.
static std::string tick_unaccepted(int monster){
    Directory dir;auto g=game();
    dir.put("SystemTasks.xml",tasks_xml(monster));
    dir.put("policy.txt","500 10000 3000 2000 64 20 10\n");
    auto cfg=w::QuestResources::load(dir.path,g,dir.path/"SystemTasks.xml");
    ktmcore::session::Receiver receiver;
    auto schema=ktmbot::protocol::gameplay_reference_catalog();
    w::MainQuest quest;c::SessionIdentity id{"bot","qa",17,2,3};
    s::List tasks,skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
    receiver.world.bind({{1,{I(17)}},{5,{I(5)}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},
        {16,{I(100)}},{18,{I(100)}},{20,{I(100)}},{50,{I(10)}},{51,{I(1)}},
        {26,{std::move(tasks)}},{28,{std::move(skills)}}});
    quest.bind(receiver.world,id,*cfg);
    std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
    try{
        c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        for(std::uint64_t now:{100u,700u})(void)quest.tick(*cfg,{id,&receiver.world,now,false},budget,receiver,*schema,now,
            [](const auto&,const std::string&){return true;},
            [](const auto&,const auto&,const auto&,bool){return true;},
            [](int,std::span<const std::uint8_t>){return true;});
    }catch(...){std::cout.rdbuf(old);throw;}
    std::cout.rdbuf(old);
    return out.str();
}

static void dispatch(){
    const auto changed=tick_unaccepted(gau_bo);
    check(changed.find("hunt capability not enabled")==std::string::npos,"quái mới không bị chặn hunt capability");
    const auto missing=tick_unaccepted(31111); // quái không có trong config: vẫn chặn
    check(missing.find("hunt capability not enabled")!=std::string::npos,"quái không có trong config vẫn bị chặn");
}

int main(){try{resources();dispatch();
    std::cout<<"b2-game-data-hunt=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"b2-game-data-hunt=FAIL reason="<<e.what()<<"\n";return 1;}}
