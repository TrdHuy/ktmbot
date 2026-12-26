// Tiêu chí xong của contract người điều khiển bot (KiemTheMobile#294) cho bộ não thật (make_brain, Mover thật): đang đi tới NPC thì
// nhường ngay bằng một gói 413, không mở việc mới; nhận lại thì đi tiếp từ chỗ người chơi để nhân vật. src/gameplay/AGENTS.md, mục
// cùng tên. PR cài đặt bỏ cờ KTMBOT_CONTROL_CRITERIA.
#include "../../src/gameplay/contract/gameplay.hpp"
#include "../../src/session/gameplay_catalog.hpp"
#include "fake_game_data.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
constexpr int quest_id=117,npc=3583,town=35;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static std::string slurp(const std::string& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}

static std::shared_ptr<ktmbot::tests::FakeGameData> game(){
    auto d=std::make_shared<ktmbot::tests::FakeGameData>();
    d->add_map(town);d->npc_spots.push_back({town,npc,{150,100}});
    d->monsters.push_back({town,2201,5,"Quái thử",true,{{{300,300},100,5}}});
    c::QuestDef q;q.id=quest_id;q.min_level=1;q.max_level=20;q.accept_npc=npc;q.accept_map=town;q.finish_npc=npc;q.finish_map=town;
    q.target=c::QuestTarget::kill_monster;q.target_map=town;q.target_id=2201;q.target_count=2;q.reward.exp=100;
    d->quests[quest_id]=q;d->chain={quest_id};
    return d;
}
static std::shared_ptr<const c::BehaviorConfig> behavior(){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(KTMBOT_CONFIG_DIR "/behavior.schema.json"),schema,error),"schema");
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(KTMBOT_CONFIG_DIR "/behavior.default.json")},
        {"bot:bot","bots/bot.json",R"({"decision_ms":500,"move_wait_ms":10000,"reply_ms":3000,"search_limit":2000,
          "max_waypoints":64,"origin_tolerance":20,"arrival_tolerance":10})"}};
    auto r=c::merge_behavior(schema,layers);check(r.ok(),"config");
    return r.config;
}

struct Driver {
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    std::unique_ptr<c::Brain> brain;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<s::Frame> sent;
    int open=0,started=0;
    std::string evidence;
    std::uint64_t now=1000;
    Driver(){
        receiver.context.active=true;
        g::BrainConfig cfg;cfg.bot.id="bot";
        brain=g::make_brain(cfg,game());brain->set_behavior_config(behavior());
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{5,{I(5)}},{9,{I(0)}},{12,{I(town)}},{13,{I(500)}},{14,{I(100)}},{15,{I(0)}},{16,{I(100)}},
            {17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(30)}},{50,{I(10)}},{51,{I(1)}},{26,{s::List{}}},{28,{std::move(skills)}},
            {61,{s::List{}}}});
        receiver.world.population.residents[7]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(7)}},{2,{I(npc)}},{5,{I(150)}},{6,{I(100)}}});
    }
    template<class F> void with_io(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest&,const std::string&){++open;++started;return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string& why,bool){--open;evidence=why;return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){sent.push_back({command,{body.begin(),body.end()}});return true;};
        c::GameIo io{view,budget,receiver,*schema,now,start,finish,send,nullptr};
        f(io);
    }
    void tick(){now+=600;with_io([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng");});}
    [[nodiscard]] long count(int cmd)const{return std::count_if(sent.begin(),sent.end(),[&](const auto& f){return f.command==cmd;});}
};

static void run(){
    Driver d;
    for(int i=0;i<10&&!d.count(107);++i)d.tick();
    check(d.count(107)>=1&&d.open==1,"bot đang đi tới NPC, còn một bước đi dở");
    d.brain->yield_control(true);
    d.tick();
    check(d.count(413)==1&&d.sent.back().command==413,"đang nhường: dừng bằng 413 ngay nhịp sau");
    check(d.open==0,"bước đi dở được đóng");
    const auto quiet=d.sent.size();const auto started=d.started;
    for(int i=0;i<10;++i)d.tick();
    check(d.sent.size()==quiet&&d.started==started,"đang nhường: không gửi gói, không mở việc mới");
    // Người chơi đưa nhân vật sang chỗ khác rồi trả.
    d.now+=60000;
    d.receiver.world.character.role.set(13,I(300));d.receiver.world.character.role.set(14,I(400));
    d.brain->yield_control(false);
    d.with_io([&](c::GameIo& io){d.brain->control_returned(io);});
    const auto before=d.sent.size();
    for(int i=0;i<10&&d.count(107)<2;++i)d.tick();
    const auto next=std::find_if(d.sent.begin()+long(before),d.sent.end(),[](const auto& f){return f.command==107;});
    check(next!=d.sent.end(),"nhận lại: đi tiếp tới NPC");
    const auto move=s::decode_message(*d.schema,"sprite_move_data",next->body);
    const auto field=[&](int tag){for(const auto& [k,v]:*move)if(k==tag)return std::get<I>(v.data);return I(-1);};
    check(move&&field(2)==300&&field(3)==400,"đường mới bắt đầu từ chỗ người chơi để nhân vật");
}

int main(){
    std::ostringstream logs;auto* old=std::cout.rdbuf(logs.rdbuf());
    std::string failed;
    try{run();}catch(const std::exception& e){failed=e.what();}
    std::cout.rdbuf(old);
    if(!failed.empty()){std::cerr<<"FAIL "<<failed<<"\n--- log ---\n"<<logs.str();return 1;}
    std::cout<<"gameplay-control-criteria=PASS\n";
}
