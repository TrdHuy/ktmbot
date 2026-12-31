// Bộ não gameplay (make_brain) chạy trên GameData giả: nhận nhiệm vụ săn quái ở NPC, đánh đủ số quái
// theo xác nhận của server, trả nhiệm vụ, xong ngay trong phiên khi đủ max_completed=1 (contract luôn ở trong game).
// Gói server dựng bằng schema thật của core; bộ não chỉ thấy GameIo (architecture §8). Config hành vi dựng từ
// config/ của repo (KTMBOT_CONFIG_DIR) cộng lớp bot của từng ca, đưa vào như worker trước nhịp đầu.
#include "../../src/gameplay/contract/gameplay.hpp"
#include "../../src/session/gameplay_catalog.hpp"
#include "fake_game_data.hpp"
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static std::ostringstream logs;
static void check(bool ok,const std::string& why){
    ++checks;if(!ok)throw std::runtime_error(why+"\n--- log ---\n"+logs.str());
}

constexpr int quest_id=117,npc=3583,monster=2201,town=35;

static std::shared_ptr<ktmbot::tests::FakeGameData> game(){
    auto d=std::make_shared<ktmbot::tests::FakeGameData>();
    d->add_map(6);d->add_map(town);
    d->npc_spots.push_back({town,npc,{150,100}});
    d->gate_list.push_back({6,7,{300,100},60,town,{100,100}});
    d->monsters.push_back({town,monster,5,"Quái thử",true,{{{300,300},100,5}}});
    c::QuestDef q;q.id=quest_id;q.kind=0;q.min_level=1;q.accept_npc=npc;q.accept_map=town;q.finish_npc=npc;q.finish_map=town;
    q.target=c::QuestTarget::kill_monster;q.target_map=town;q.target_id=monster;q.target_count=2;
    q.max_level=20;q.prev=0;q.reward.exp=100;q.reward.bound_silver=50;   // thưởng dùng để xác nhận trả nhiệm vụ
    d->quests[quest_id]=q;d->chain={quest_id};
    return d;
}

static std::string slurp(const std::string& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
// Lớp nhóm của ca s4: giới hạn nhịp và đường đi của bot thử.
constexpr const char* kBotLayer=R"({"decision_ms": 500, "move_wait_ms": 10000, "reply_ms": 3000, "search_limit": 2000,
  "max_waypoints": 64, "origin_tolerance": 20, "arrival_tolerance": 10, "quest_max_completed": 1})";
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& extra="{}"){
    c::BehaviorSchema schema;std::string error;
    if(!c::parse_behavior_schema(slurp(KTMBOT_CONFIG_DIR "/behavior.schema.json"),schema,error))
        throw std::runtime_error("nạp schema: "+error);
    // Tắt nhận quà hằng ngày (#386): ca ở đây đếm từng nhịp, từng gói; phần quà có gifts_brain_test.cpp.
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(KTMBOT_CONFIG_DIR "/behavior.default.json")},{"test","test.json",R"({"gift_claim":false,"mail_claim":false})"},
                                     {"group:s4","groups/s4.json",kBotLayer},{"bot:bot","bots/bot.json",extra}};
    auto r=c::merge_behavior(schema,layers);
    if(!r.ok())throw std::runtime_error("config hành vi sai: "+r.problems.front().reason);
    return r.config;
}

static g::BrainConfig config(){
    g::BrainConfig cfg;cfg.bot.id="bot";
    return cfg;
}

// Vết ghi lại theo loại (dialog, hit, cast, hunt).
struct Tracer final : c::BotTracer {
    std::map<std::string,unsigned> kinds;
    bool enabled()const override{return true;}
    void enable(bool)override{}
    void add(std::string_view kind,std::string_view)override{++kinds[std::string(kind)];}
    void fault(std::string_view)override{}
    void flush()override{}
};

struct Driver {
    Tracer tracer;
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    std::unique_ptr<c::Brain> brain;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<s::Frame> sent;
    std::vector<c::ProtocolRequest> started;
    unsigned confirmed=0,rejected=0,indeterminate=0;
    std::uint64_t now=1000;
    Driver(std::shared_ptr<const c::GameData> data,g::BrainConfig cfg=config(),const std::string& bot_layer="{}"){
        receiver.context.active=true;   // worker bật khi phiên đã vào thế giới
        brain=g::make_brain(cfg,std::move(data));
        brain->set_behavior_config(behavior(bot_layer));
        bind(town,150,100,{},{});
        resident(7,npc,150,100);
    }
    // Role như server gửi (RoleData): có hướng (15), máu (16, 17). Mover theo stuck_recovery (mặc định bật) chụp đủ
    // các trường này trước khi gửi 107.
    void bind(int map,int x,int y,s::List active,s::List completed,I level=5,I xp=0){
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{5,{level}},{9,{xp}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},{15,{I(0)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(30)}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(active)}},{28,{std::move(skills)}},{61,{std::move(completed)}}});
    }
    void resident(I actor,I code,I x,I y){
        receiver.world.population.residents[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{actor}},{2,{code}},{5,{x}},{6,{y}}});
    }
    void mob(I actor,I x,I y,I hp){
        receiver.world.population.monsters[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{actor}},{6,{x}},{7,{y}},{9,{hp}},{11,{I(monster)}},{12,{I(2)}}});
    }
    template<class F> auto with_io(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){started.push_back(r);return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){
            if(o.phase==c::RequestPhase::confirmed)++confirmed;
            else if(o.phase==c::RequestPhase::rejected)++rejected;
            else if(o.phase==c::RequestPhase::indeterminate)++indeterminate;
            return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){sent.push_back({command,{body.begin(),body.end()}});return true;};
        c::GameIo io{view,budget,receiver,*schema,now,start,finish,send,&tracer};
        return f(io);
    }
    c::TickResult tick(std::uint64_t step=600){
        now+=step;
        auto* old=std::cout.rdbuf(logs.rdbuf());
        auto r=with_io([&](c::GameIo& io){return brain->tick(io);});
        std::cout.rdbuf(old);
        return r;
    }
    void receive(int command,s::Bytes body){
        auto event=receiver.world.receive({command,body},*schema,true);
        auto* old=std::cout.rdbuf(logs.rdbuf());
        with_io([&](c::GameIo& io){brain->observe({command,body},event,io);return 0;});
        std::cout.rdbuf(old);
    }
    void message(int command,const char* layout,s::Object fields){
        auto body=s::encode_message(*schema,layout,fields);check(bool(body),std::string("encode ")+layout);
        receive(command,*body);
    }
    void dialog(I conversation,s::Object choices,s::Object params){
        message(50005,"g2_c_lua_npcdialog",{{1,{conversation}},{2,{I(7)}},{3,{std::string("hội thoại")}},
            {4,{std::move(choices)}},{7,{std::move(params)}}});
    }
    void text(int command,const std::string& value){receive(command,s::Bytes(value.begin(),value.end()));}
    std::string log()const{return logs.str();}
};

static void accept_hunt_and_turn_in(){
    logs.str("");
    Driver d(game());
    // 1. Mở hội thoại với NPC nhận nhiệm vụ (đứng sẵn cạnh NPC nên không cần đi).
    d.tick();
    check(d.brain->activity()=="main_quest","hoạt động mặc định là chính tuyến");
    check(d.sent.size()==1&&d.log().find("main-step=QUEUED task=117 kind=open npc=3583")!=std::string::npos,"mở hội thoại NPC nhận nhiệm vụ");
    d.dialog(1,{{quest_id,{std::string("Nhận")}}},{{quest_id,{std::string("ACCPECT|STEP1")}}});
    d.tick();check(d.confirmed==1,"server mở đúng hội thoại nhận");
    d.tick();check(d.sent.size()==2&&d.sent.back().command==50006,"chọn nhiệm vụ trong hội thoại");
    d.dialog(2,{{quest_id,{std::string("Đồng ý")}}},{{quest_id,{std::string("ACCPECT|STEP2")}}});
    d.tick();check(d.confirmed==2,"server đưa bước xác nhận");
    d.tick();check(d.sent.size()==3&&d.sent.back().command==50006,"đồng ý nhận");
    d.message(125,"task_data",{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(0)}}});
    d.tick();check(d.confirmed==3&&d.log().find("kind=accept generation")!=std::string::npos,"server xác nhận đã nhận nhiệm vụ");
    // 2. Săn quái: hai con, mỗi đòn hạ một con, tiến độ theo gói 139 của server.
    d.mob(101,160,100,10);
    d.tick();
    check(d.sent.size()==4&&d.sent.back().command==45009,"đánh quái nhìn thấy trong tầm");
    check(d.log().find("main-step=QUEUED task=117 kind=hunt-cast monster=2201 actor=101")!=std::string::npos,"dòng log săn giữ định dạng cũ");
    d.message(45009,"g2_c_use_skill_result",{{1,{I(19)}}});
    d.message(45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(10)}},{5,{I(0)}}});
    d.tick(10);check(d.confirmed==4&&d.log().find("main-hunt=HIT skill=1 task=117 target=101")!=std::string::npos,"đòn trúng được server xác nhận");
    d.receiver.world.population.monsters.erase(101);
    d.text(139,"33:117:1:0:0");
    d.mob(102,170,100,10);
    for(int i=0;i<6&&d.sent.back().command!=45009;++i)d.tick();
    d.tick(1500);
    check(d.sent.back().command==45009&&d.started.back().capability_id=="b1.combat.cast","đánh con thứ hai sau thời gian hồi");
    d.message(45009,"g2_c_use_skill_result",{{1,{I(19)}}});
    d.message(45014,"skill_result",{{1,{I(17)}},{2,{I(102)}},{3,{I(4)}},{4,{I(10)}},{5,{I(0)}}});
    d.tick(10);check(d.confirmed==5,"đòn thứ hai được xác nhận");
    d.receiver.world.population.monsters.erase(102);
    d.text(139,"33:117:2:0:0");
    // 3. Đủ tiến độ: về NPC trả nhiệm vụ.
    const auto before=d.sent.size();
    for(int i=0;i<4&&d.sent.size()==before;++i)d.tick();
    check(d.sent.size()==before+1&&d.log().find("kind=open npc=3583")!=std::string::npos,"mở hội thoại trả nhiệm vụ");
    d.dialog(3,{{quest_id,{std::string("Trả")}}},{{quest_id,{std::string("END|STEP1")}}});
    d.tick();d.tick();
    check(d.sent.back().command==50006,"chọn trả nhiệm vụ");
    // Túi đầy: không trả (reward_capacity) — chỉ áp dụng khi có thưởng vật phẩm, ở đây kiểm tiếp bằng thưởng exp/bạc.
    d.dialog(4,{{quest_id,{std::string("Nhận thưởng")}}},{});
    // 7-12 giây sau đăng nhập server ghi lại cả túi: không click trong khoảng đó (như đường cũ).
    const auto turned=d.sent.size();
    for(int i=0;i<12&&d.sent.size()==turned;++i)d.tick();
    check(d.log().find("waiting for post-login bag rewrite before click")!=std::string::npos,"chờ server ghi lại túi trước khi click");
    check(d.sent.back().command==50006&&d.log().find("kind=complete npc=3583")!=std::string::npos,"xác nhận hoàn thành");
    d.text(139,"33:117:-2:0:0");
    check(d.tick()==c::TickResult::working&&d.log().find("main-task=COMPLETE")==std::string::npos,"server báo xong nhưng chưa thấy thưởng: chưa xác nhận");
    d.text(141,"17:5:100:0");      // exp +100 như reward.exp
    d.text(138,"17:0:50");         // bạc khóa +50 như reward.bound_silver
    const auto generation=d.id.connection_generation;
    check(d.tick()==c::TickResult::done,"đủ max_completed thì xong ngay trong phiên, không đăng nhập lại");
    check(d.log().find("main-task=COMPLETE task=117 count=1")!=std::string::npos,"dòng main-task giữ định dạng cũ");
    check(d.log().find("main-quest=PASS count=1 last=117")!=std::string::npos&&
          d.log().find("evidence=server-turn-in")!=std::string::npos&&d.id.connection_generation==generation,
          "PASS bằng bằng chứng server của lần trả nhiệm vụ, cùng phiên");
    check(d.indeterminate==0&&d.rejected==0,"không ý định nào bỏ dở");
    check(d.tracer.kinds["dialog"]>=4&&d.tracer.kinds["hit"]>=2&&d.tracer.kinds["cast"]>=2&&d.tracer.kinds["hunt"]>=2,"vết dialog/hit/cast/hunt ghi qua GameIo::trace");
}

// KiemTheMobile#284 qua bộ não thật: đủ tiến độ, túi carried món cộng 10 món đang mặc trên 100 ô, thưởng 186,1.
static void turn_in_with_worn_gear(int carried,bool pays){
    logs.str("");
    auto data=game();data->quests[quest_id].reward.items={{186,1}};
    Driver d(data,config(),R"({"sell":false,"equip":false})");
    d.bind(town,150,100,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(2)}}}}},{});
    d.receiver.world.character.role.set(25,I(100));
    std::vector<s::Object> rows;
    for(int i=0;i<carried+10;++i)rows.push_back({{1,{I(9001+i)}},{2,{I(500)}},{3,{I(i<carried?-1:i-carried)}},{4,{I(0)}},{7,{I(0)}},
        {9,{I(1)}},{10,{I(1)}},{11,{I(0)}}});
    check(d.receiver.world.goods.storage.replace(0,std::move(rows)),"túi thử");
    d.now+=12000;
    d.tick();check(d.sent.size()==1,"mở hội thoại trả nhiệm vụ");
    d.dialog(3,{{quest_id,{std::string("Trả")}}},{{quest_id,{std::string("END|STEP1")}}});d.tick();d.tick();
    d.dialog(4,{{quest_id,{std::string("Nhận thưởng")}}},{});
    for(int i=0;i<4;++i)check(d.tick()!=c::TickResult::failed,"không dừng");
    const bool sent=d.log().find("kind=complete npc=3583")!=std::string::npos;
    check(sent==pays,"túi "+std::to_string(carried)+" món, mặc 10: "+(pays?"trả được":"chưa trả"));
    if(!pays)check(d.log().find("free="+std::to_string(100-carried)+" need=1")!=std::string::npos,"lý do ghi số ô trống và số ô cần");
}

// KiemTheMobile#284 phần bán: thưởng 7 món, còn 6 ô trống (trên sell_free_slots 5). Bot bán một món thừa rồi trả nhiệm vụ.
static void sells_to_fit_reward(){
    logs.str("");
    auto data=game();data->maps[town].type="village";
    data->quests[quest_id].reward.items.assign(7,{186,1});
    c::ItemDef hat;hat.id=500;hat.genre=1;hat.detail=9;hat.price=20;hat.value=10;hat.level=1;
    hat.requirements.push_back({8,1});data->item_list[500]=hat;   // chỉ giới tính 1: không bao giờ mặc được
    Driver d(data,config(),R"({"equip":false,"enhance":false,"buy_gear":false,"food_eat":false,"food_buy":false})");
    d.bind(town,150,100,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(2)}}}}},{});
    auto& role=d.receiver.world.character.role;role.set(25,I(100));role.set(41,I(0));
    auto bag=[&](int count,bool junk){
        std::vector<s::Object> rows;
        for(int i=0;i<count+10;++i)rows.push_back({{1,{I(9001+i)}},{2,{I(501)}},{3,{I(i<count?-1:i-count)}},{4,{I(0)}},{7,{I(0)}},
            {9,{I(1)}},{10,{I(1)}},{11,{I(0)}}});
        if(junk)rows.push_back({{1,{I(8000)}},{2,{I(500)}},{3,{I(-1)}},{4,{I(0)}},{6,{std::string("1900-01-01 12:00:00")}},{7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(99)}}});
        check(d.receiver.world.goods.storage.replace(0,std::move(rows)),"túi thử");
    };
    auto count=[&](int cmd){return std::count_if(d.sent.begin(),d.sent.end(),[&](const s::Frame& f){return f.command==cmd;});};
    bag(93,true);d.now+=12000;
    for(int i=0;i<8&&count(129)==0;++i)check(d.tick()!=c::TickResult::failed,"không dừng");
    check(count(129)==1,"thiếu một ô: bán món thừa");
    bag(93,false);role.set(41,I(10));
    auto opens=[&]{return std::count_if(d.started.begin(),d.started.end(),[](const auto& r){return r.capability_id=="main.quest.open";});};
    for(int i=0;i<8&&opens()==0;++i)d.tick();
    check(opens()==1,"bán xong thì mở hội thoại trả nhiệm vụ");
    d.dialog(3,{{quest_id,{std::string("Trả")}}},{{quest_id,{std::string("END|STEP1")}}});d.tick();d.tick();
    d.dialog(4,{{quest_id,{std::string("Nhận thưởng")}}},{});for(int i=0;i<4;++i)d.tick();
    check(d.started.back().capability_id=="main.quest.complete"&&count(129)==1,"đủ ô: trả nhiệm vụ");
}

// Qua cổng cùng socket: Mover giữ ý định cổng, bộ não báo region_entry cho worker, xác nhận ngay trong phiên.
static void portal_region(){
    logs.str("");
    Driver d(game());d.bind(6,300,100,{},{});
    check(d.with_io([&](c::GameIo& io){return d.brain->role_loaded(io);}),"phiên mới: role_loaded");
    d.tick();
    check(d.sent.size()==1&&d.sent[0].command==123,"đứng ở cổng: gửi yêu cầu qua cổng");
    check(!d.brain->region_entry(),"chưa có phản hồi map thì chưa chờ chuyển vùng");
    d.message(123,"scmap_change",{{1,{I(17)}},{2,{I(7)}},{3,{I(town)}},{4,{I(100)}},{5,{I(100)}},{7,{I(-1)}}});
    auto entry=d.brain->region_entry();
    check(entry&&entry->destination_map==town&&c::same_authority(entry->session,d.id),"phản hồi map đúng cửa ra: chờ chuyển vùng sang map đích");
    check(!d.brain->scene_pulse_allowed(),"không gửi xung vị trí khi đang qua cổng");
    check(d.with_io([&](c::GameIo& io){return d.brain->region_entered(io);}),"server đặt bot lên map đích: ghi nhận");
    check(d.indeterminate==0&&!d.brain->region_entry(),"đã vào map đích: không còn chờ, không indeterminate");
    const auto generation=d.id.connection_generation;
    d.tick();
    check(d.confirmed==1&&d.id.connection_generation==generation&&
          d.log().find("main-portal=PASS task=117 from=6 to=35 entry=100,100 same-socket=1")!=std::string::npos,"xác nhận cổng trong phiên");
}

// Mất phản hồi cổng (contract luôn ở trong game): không bao giờ đăng nhập lại để đối chiếu.
// - disconnect: phiên kết thúc, ý định cổng đóng indeterminate, không gửi lại; bộ não này không có phiên sau.
// - timeout: hết reply_ms + stuck_reload_timeout_ms không có 123 thì main-portal=REJECTED reason=no-map-change, bỏ chặng,
//   không failed; mỗi lần thử lại là một ý định mới trong cùng phiên.
enum class PortalLoss{disconnect,timeout};
static void portal_lost_reply(PortalLoss loss){
    logs.str("");
    Driver d(game());d.bind(6,300,100,{},{});
    check(d.with_io([&](c::GameIo& io){return d.brain->role_loaded(io);}),"phiên mới: role_loaded");
    d.tick();
    check(d.sent.size()==1&&d.sent[0].command==123&&d.log().find("main-step=QUEUED task=117 kind=portal")!=std::string::npos,
          "đứng ở cổng: gửi yêu cầu qua cổng");
    const auto generation=d.id.connection_generation;
    if(loss==PortalLoss::disconnect){
        auto finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){
            if(o.phase==c::RequestPhase::indeterminate)++d.indeterminate;return true;};
        d.brain->interrupted(finish);
        d.brain->socket_closed(d.id,d.now,finish);
        check(d.indeterminate==1&&d.sent.size()==1,"mất kết nối: ý định cổng đóng indeterminate, không gửi lại");
        check(!d.brain->region_entry(),"không còn chờ đổi map sau khi phiên kết thúc");
        return;
    }
    c::TickResult r=c::TickResult::working;
    for(int i=0;i<60&&d.log().find("main-portal=REJECTED")==std::string::npos;++i){
        r=d.tick();
        check(r!=c::TickResult::failed,"chờ phản hồi cổng: không failed");
    }
    check(d.log().find("main-portal=REJECTED task=117 reason=no-map-change")!=std::string::npos,
          "hết chờ thêm: REJECTED no-map-change trong phiên");
    check(d.indeterminate==1&&d.rejected==1&&d.id.connection_generation==generation,
          "đóng indeterminate rồi đối chiếu rejected bằng snapshot, cùng phiên");
    check(std::count_if(d.sent.begin(),d.sent.end(),[](const s::Frame& f){return f.command==123;})==1,
          "chưa gửi lại 123 trong cùng ý định");
}

// Một ý định dở mỗi lúc (b1_potion_parent cast_pending_owns_slot của đường worker cũ): đòn đánh đang chờ server thì
// sống sót không uống thuốc dù máu dưới ngưỡng; server xác nhận đòn xong mới tới lượt bình máu.
static void cast_pending_owns_slot(){
    logs.str("");
    auto data=game();data->maps[town].type="fight";
    c::ItemDef potion;potion.id=100;potion.genre=17;potion.buff=100021;potion.effects={{"lifepotion_v",100,5000}};
    potion.consumed=true;potion.stack=50;data->item_list[100]=potion;
    Driver d(data,config(),R"({"food_eat":false,"food_buy":false})");
    d.bind(town,150,100,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(0)}}}}},{});
    auto& role=d.receiver.world.character.role;
    role.set(10,I(0));role.set(19,I(100));role.set(21,I(100));role.set(41,I(1000));
    role.fields.emplace_back(36,s::Value{s::List{}});
    d.receiver.world.goods.storage.replace(0,{});
    d.mob(101,160,100,10);
    d.now+=12000;   // qua cửa sổ server ghi lại túi sau đăng nhập
    for(int i=0;i<6&&(d.sent.empty()||d.sent.back().command!=45009);++i)d.tick();
    check(!d.sent.empty()&&d.sent.back().command==45009,"đánh quái của nhiệm vụ đang làm");
    role.set(16,I(20));   // máu 20% dưới potion_hp_percent mặc định 50
    check(d.receiver.world.goods.storage.replace(0,{{{1,{I(9002)}},{2,{I(100)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},
        {9,{I(10)}},{10,{I(1)}},{11,{I(0)}}}}),"túi có bình máu");
    auto uses=[&]{return std::count_if(d.sent.begin(),d.sent.end(),[](const s::Frame& f){return f.command==160;});};
    for(int i=0;i<3;++i)check(d.tick(100)!=c::TickResult::failed,"đang chờ đòn: không dừng");
    check(uses()==0,"đòn đang chờ server: không uống thuốc");
    d.message(45009,"g2_c_use_skill_result",{{1,{I(19)}}});
    d.message(45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(5)}},{5,{I(5)}}});
    for(int i=0;i<6&&uses()==0;++i)d.tick();
    check(d.confirmed>=1&&uses()==1,"đòn đã xác nhận: tới lượt bình máu");
}

// Nhặt đồ đang chờ server thì không đánh (b1_loot_parent "pending pickup blocks hunt and duplicate sends"): gói nhặt 150
// gửi đúng một lần, quái trong tầm vẫn không bị đánh tới khi biên nhận nhặt đóng.
static void pending_pickup_blocks_hunt(){
    logs.str("");
    auto data=game();
    data->monsters[0].areas={{{150,100},100,5}};   // bot đứng trong bãi: chờ quái, không đi chỗ khác (#252)
    c::ItemDef stuff;stuff.id=2950;stuff.genre=18;stuff.stack=10;data->item_list[2950]=stuff;
    Driver d(data,config(),R"({"food_eat":false,"food_buy":false})");
    d.bind(town,150,100,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(0)}}}}},{});
    d.receiver.world.goods.storage.replace(0,{});
    d.now+=12000;
    d.tick();   // GameData nạp danh mục vật phẩm vào core trước khi nhận gói rơi đồ
    d.message(147,"new_goods_pack_data",{{1,{I(17)}},{2,{I(301)}},{3,{I(150)}},{4,{I(100)}},
        {5,{I(2950)}},{6,{I(12345)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
    auto count=[&](int cmd){return std::count_if(d.sent.begin(),d.sent.end(),[&](const s::Frame& f){return f.command==cmd;});};
    for(int i=0;i<6&&count(150)==0;++i)d.tick();
    check(count(150)==1,"nhặt món rơi của mình đứng cạnh");
    d.mob(101,160,100,10);
    for(int i=0;i<4;++i)check(d.tick()!=c::TickResult::failed,"đang chờ biên nhận nhặt: không dừng");
    check(count(150)==1&&count(45009)==0,"đang chờ nhặt: không gửi lại 150, không đánh quái trong tầm");
    // KiemTheMobile#283: không có biên nhận tới hết hạn thì đóng, bỏ qua món đó, đánh tiếp.
    check(d.tick(60000)!=c::TickResult::failed&&d.indeterminate==1&&d.rejected==1,"nhặt hết hạn: đóng rejected, không dừng");
    for(int i=0;i<6&&count(45009)==0;++i)check(d.tick()!=c::TickResult::failed,"vẫn chạy");
    check(count(150)==1&&count(45009)==1,"đánh tiếp, không nhặt lại món đó");
}

// KiemTheMobile#283: server im lặng ở từng bước nhận nhiệm vụ. Hết hạn thì đóng ý định, mở lại hội thoại, không dừng bot.
static void silent_quest_steps(){
    logs.str("");
    Driver d(game());
    auto count=[&](int cmd){return std::count_if(d.sent.begin(),d.sent.end(),[&](const s::Frame& f){return f.command==cmd;});};
    auto offer=[&](I id){d.dialog(id,{{quest_id,{std::string("Nhận")}}},{{quest_id,{std::string("ACCPECT|STEP1")}}});};
    d.tick();check(d.sent.size()==1,"mở hội thoại");
    check(d.tick(60000)!=c::TickResult::failed&&d.rejected==1,"không trả lời: đóng, không dừng");
    d.tick();check(d.sent.size()==2&&count(50006)==0,"mở lại");
    offer(1);d.tick();d.tick();check(count(50006)==1,"chọn nhiệm vụ");
    check(d.tick(60000)!=c::TickResult::failed&&d.rejected==2,"lần chọn bị bỏ: đóng, không dừng");
    const auto sent=d.sent.size();
    d.tick();d.tick();check(d.sent.size()==sent+1&&count(50006)==1,"mở lại từ đầu, không trả lời hội thoại cũ");
    offer(2);d.tick();d.tick();check(count(50006)==2,"chọn lại");
    d.dialog(3,{{quest_id,{std::string("Đồng ý")}}},{{quest_id,{std::string("ACCPECT|STEP2")}}});d.tick();d.tick();
    check(d.started.back().capability_id=="main.quest.accept","gửi đồng ý nhận");
    check(d.tick(60000)!=c::TickResult::failed&&d.rejected==3,"nhận bị bỏ: đóng, không dừng");
    d.message(125,"task_data",{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(0)}}});   // server làm muộn
    const auto after=d.started.size();
    for(int i=0;i<8;++i)check(d.tick()!=c::TickResult::failed,"vẫn chạy");
    check(count(50006)==3&&std::none_of(d.started.begin()+long(after),d.started.end(),[](const auto& r){return r.capability_id.starts_with("main.quest.");}),"nhận tới muộn: đã có trong danh sách nhiệm vụ, không nhận lần hai");
}

// Di chuyển, hồi phục, thức ăn đang chờ server thì việc khác đợi (b1_potion_parent movement/recovery/food_pending_owns_slot).
static c::ItemDef medicine(int id,int buff,std::vector<c::ItemEffect> effects){
    c::ItemDef i;i.id=id;i.genre=17;i.buff=buff;i.effects=std::move(effects);i.consumed=true;i.stack=50;return i;
}
static s::Object bag_row(I db,I item,I count){
    return {{1,{db}},{2,{item}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{count}},{10,{I(1)}},{11,{I(0)}}};
}
// Trường role survival cần (như role_data thật) và túi cho trước.
static void vitals(Driver& d,I hp,std::vector<s::Object> bag){
    auto& role=d.receiver.world.character.role;
    role.set(10,I(0));role.set(19,I(100));role.set(21,I(100));role.set(41,I(1000));role.set(16,hp);
    std::erase_if(role.fields,[](const auto& f){return f.first==36;});role.fields.emplace_back(36,s::Value{s::List{}});
    check(d.receiver.world.goods.storage.replace(0,std::move(bag)),"túi thử");
}
static long sent_count(const Driver& d,int cmd){
    return std::count_if(d.sent.begin(),d.sent.end(),[&](const s::Frame& f){return f.command==cmd;});
}
static void movement_pending_owns_slot(){
    logs.str("");
    auto data=game();data->item_list[100]=medicine(100,100021,{{"lifepotion_v",100,5000}});
    Driver d(data,config(),R"({"food_eat":false,"food_buy":false})");d.bind(6,300,100,{},{});
    check(d.with_io([&](c::GameIo& io){return d.brain->role_loaded(io);}),"phiên mới");
    d.now+=12000;
    d.tick();
    check(sent_count(d,123)==1,"đứng ở cổng: gửi yêu cầu qua cổng");
    vitals(d,20,{bag_row(9002,100,10)});
    for(int i=0;i<3;++i)d.tick(100);
    check(sent_count(d,160)==0,"cổng đang chờ server: không uống thuốc dù máu thấp");
    d.message(123,"scmap_change",{{1,{I(17)}},{2,{I(7)}},{3,{I(town)}},{4,{I(100)}},{5,{I(100)}},{7,{I(-1)}}});
    check(d.with_io([&](c::GameIo& io){return d.brain->region_entered(io);}),"server đặt bot lên map đích");
    // Cùng phiên (contract luôn ở trong game): nhịp sau xác nhận cổng rồi tới lượt bình máu.
    for(int i=0;i<6&&sent_count(d,160)==0;++i)d.tick();
    check(d.log().find("main-portal=PASS")!=std::string::npos&&sent_count(d,160)==1,"cổng đã xác nhận: tới lượt bình máu");
}
static void food_pending_owns_slot(){
    logs.str("");
    auto data=game();data->maps[town].type="fight";
    data->item_list[128]=medicine(128,100020,{{"lifegrow_v",15,1800000},{"managrow_v",15,1800000}});
    Driver d(data,config(),R"({"food_buy":false,"potion":false})");
    d.bind(town,150,100,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(0)}}}}},{});
    vitals(d,100,{bag_row(9003,128,5)});
    d.mob(101,160,100,10);
    d.now+=12000;
    // Nhịp đầu nhiệm vụ mới giao săn (đòn đầu); xong đòn đó survival mới thấy đang săn và ăn.
    for(int i=0;i<6&&sent_count(d,45009)==0;++i)d.tick();
    check(sent_count(d,45009)==1,"đòn đầu của nhiệm vụ săn");
    d.message(45009,"g2_c_use_skill_result",{{1,{I(19)}}});
    d.message(45014,"skill_result",{{1,{I(17)}},{2,{I(101)}},{3,{I(4)}},{4,{I(5)}},{5,{I(5)}}});
    for(int i=0;i<8&&sent_count(d,160)==0&&sent_count(d,45009)==1;++i)d.tick();
    check(sent_count(d,160)==1&&sent_count(d,45009)==1,"đang săn, thiếu hiệu ứng thức ăn: ăn trước đòn kế");
    for(int i=0;i<3;++i)check(d.tick(100)!=c::TickResult::failed,"thức ăn đang chờ: không dừng");
    check(sent_count(d,45009)==1&&sent_count(d,160)==1,"thức ăn đang chờ server: không đánh, không ăn lại");
}
static void recovery_pending_owns_slot(){
    // Cùng cảnh, chỉ khác máu: đủ máu thì đánh ngay; máu dưới sit_hp_percent ở thôn thì survival nắm quyền ngồi hồi
    // (chờ ổn định, ngồi, chờ server báo hồi máu) và suốt lúc đó không đánh quái trong tầm.
    for(I hp:{I(100),I(30)}){
        logs.str("");
        auto data=game();data->maps[town].type="village";
        Driver d(data,config(),R"({"food_eat":false,"food_buy":false,"potion":false})");
        d.bind(town,150,100,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(0)}}}}},{});
        vitals(d,hp,{});
        d.mob(101,160,100,10);
        d.now+=12000;
        for(int i=0;i<8&&sent_count(d,45009)==0;++i)check(d.tick()!=c::TickResult::failed,"không dừng; máu "+std::to_string(hp)+" lý do: "+d.brain->status().reason);
        if(hp==100)check(sent_count(d,45009)==1,"đủ máu: đánh quái trong tầm");
        else check(sent_count(d,45009)==0,"hồi phục đang làm: không đánh quái trong tầm");
    }
}

static void blocked_reasons(){
    // Không có GameData: bộ não báo lỗi rõ, không gửi gói.
    logs.str("");
    Driver none(nullptr);
    check(none.tick()==c::TickResult::failed&&none.sent.empty(),"thiếu GameData thì dừng");
    check(none.brain->status().reason.find("game data")!=std::string::npos,"lý do dừng nêu GameData");
    // Config hành vi sai: bị từ chối khi hợp nhất theo schema, trước khi tới bộ não (worker đánh dấu config_invalid).
    bool rejected=false;
    try{(void)behavior(R"({"decision_ms": 10})");}catch(const std::runtime_error&){rejected=true;}
    check(rejected,"config ngoài khoảng bị schema từ chối");
    // Hoạt động bị tắt: không bắt đầu việc mới.
    Driver idle(game(),config(),R"({"activity_main_quest": false})");
    idle.tick();
    check(idle.sent.empty()&&idle.brain->activity().empty(),"tắt chính tuyến thì không làm gì");
    // NPC ở map khác: Mover đi tới cổng trước.
    logs.str("");
    Driver far(game());far.bind(6,100,100,{},{});
    far.tick();
    check(far.sent.size()==1&&far.sent[0].command==107,"NPC ở map khác: đi tới cổng");
    check(far.log().find("main-step=QUEUED task=117 kind=move npc=3583")!=std::string::npos,"dòng log di chuyển giữ định dạng cũ");
    check(far.brain->scene_pulse_allowed(),"đang đi bộ: vẫn gửi xung vị trí như client (GScene.cs:37-42)");
}


// Ca chạy thật (bot cấp 12 chết ở map 101 trên đường tới map 38): role chết giữa lúc di chuyển không làm bộ não dừng.
// Mover đóng ý định đi (rejected theo snapshot server), bỏ mục tiêu; Survival hồi sinh về thôn; nhiệm vụ săn giao lại
// việc và Mover tránh map vừa chết (đi đường vòng 6>51>52>35 thay vì 6>50>35).
static std::shared_ptr<ktmbot::tests::FakeGameData> deadly_route(){
    auto d=game();
    d->maps[6].type="village";d->maps[town].type="fight";
    d->add_map(50).type="fight";d->add_map(51).type="city";d->add_map(52).type="city";
    d->gate_list={{6,1,{300,100},60,50,{100,100}},{50,2,{300,300},60,town,{100,100}},
                  {6,3,{100,300},60,51,{100,100}},{51,4,{300,300},60,52,{100,100}},{52,5,{300,300},60,town,{100,100}}};
    d->villages={{6,{200,200}}};
    return d;
}
// home: map server đưa về khi hồi sinh. 6 là NewbieVillages, map khác là điểm người chơi đã lưu ở Thủ Khố (KiemTheMobile#381).
static void death_mid_move(bool journey,int home=6){
    logs.str("");
    auto cfg=config();
    Driver d(deadly_route(),cfg,journey?R"({"stuck_recovery": true, "stuck_max_repaths": 2, "stuck_reload_timeout_ms": 15000,
                                             "stuck_retry_ms": 250})":"{}");
    const s::List active{s::Value{s::Object{{1,{I(33)}},{2,{I(quest_id)}},{3,{I(0)}}}}};
    auto bind=[&](int map,int x,int y,I hp){
        d.bind(map,x,y,active,{});
        auto& role=d.receiver.world.character.role;
        role.set(16,hp);role.set(10,I(0));role.set(15,I(0));role.set(7,I(0));role.set(41,I(1000));
        role.set(19,I(100));role.set(21,I(100));role.fields.emplace_back(36,s::Value{s::List{}});
        d.receiver.world.goods.storage.replace(0,{});
    };
    bind(50,100,100,100);
    for(int i=0;i<4&&d.sent.empty();++i)check(d.tick()!=c::TickResult::failed,"săn ở map khác: đi tới cổng");
    check(!d.sent.empty()&&d.sent.back().command==107,"đi tới cổng 50>35 (107)");
    check(d.log().find("kind=move monster=2201")!=std::string::npos,"Hunter giao Mover đi tới map săn");
    // Bị đánh chết giữa đường (hp 0 trong snapshot server).
    d.receiver.world.character.role.set(16,I(0));
    // Server mở bảng hồi sinh khi role chết (S50010, GameObject_FightProperties.cs:922).
    d.message(50010,"g2_c_show_revive_frame",{{1,{std::string("Địa điểm trọng thương")}},{2,{false}}});
    for(int i=0;i<3;++i)check(d.tick()!=c::TickResult::failed,"chết giữa lúc đi không làm bộ não dừng");
    check(d.log().find("main-move=DEAD task=117")!=std::string::npos,"Mover ghi lý do chết");
    check(d.rejected==1&&d.indeterminate==0,"ý định đi đóng rejected bằng snapshot, không để indeterminate chặn nhật ký");
    check(d.brain->status().reason.find("brain")==std::string::npos,"không có lỗi bộ não");
    check(std::count_if(d.sent.begin(),d.sent.end(),[](const s::Frame& f){return f.command==50011;})==1,"Survival gửi hồi sinh về thành (50011)");
    check(d.started.back().capability_id!="b1.move","không đi tiếp khi đang chết");
    // Server chọn nơi hồi sinh, bot vào vùng mới.
    d.message(119,"monster_realive_data",{{1,{I(17)}},{2,{I(200)}},{3,{I(200)}},{4,{I(0)}},{5,{I(100)}},{6,{I(100)}},{7,{I(100)}},{8,{I(100)}}});
    d.text(162,"17:"+std::to_string(home)+":200:200:0:0");
    for(int i=0;i<3&&d.sent.back().command!=123;++i)check(d.tick()!=c::TickResult::failed,"server đổi map hồi sinh");
    check(d.sent.back().command==123,"trả lời đổi map về thôn (123)");
    d.message(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(home)}},{4,{I(200)}},{5,{I(200)}},{6,{I(0)}},{7,{I(-1)}}});
    auto entry=d.brain->region_entry();
    check(entry&&entry->destination_map==home,"chờ vào vùng ở nơi hồi sinh");
    auto* out=std::cout.rdbuf(logs.rdbuf());
    const bool entered=d.with_io([&](c::GameIo& io){return d.brain->region_entered(io);});
    std::cout.rdbuf(out);
    check(entered,"hồi sinh xác nhận ở nơi server chọn");
    check(d.log().find("main-recovery=CONFIRMED kind=town-revive")!=std::string::npos,"Survival xác nhận hồi sinh");
    // Nhiệm vụ giao lại việc: đi lại tới map săn, tránh map 50 vừa chết.
    const auto before=d.sent.size();
    for(int i=0;i<6&&d.sent.size()==before;++i)check(d.tick()!=c::TickResult::failed,"sau hồi sinh săn tiếp");
    check(d.sent.size()>before&&d.sent.back().command==107,"đi lại tới map săn");
    check(d.log().find(home==6?"main-route=PLAN maps=6>51>52>35 legs=gate,gate,gate avoid=50 task=117":
                                 "main-route=PLAN maps=51>52>35 legs=gate,gate avoid=50 task=117")!=std::string::npos,"tránh map vừa chết khi còn đường khác");
}

int main(){try{accept_hunt_and_turn_in();turn_in_with_worn_gear(92,true);turn_in_with_worn_gear(99,true);turn_in_with_worn_gear(100,false);sells_to_fit_reward();portal_region();
    for(auto loss:{PortalLoss::disconnect,PortalLoss::timeout})portal_lost_reply(loss);
    cast_pending_owns_slot();pending_pickup_blocks_hunt();silent_quest_steps();
    movement_pending_owns_slot();food_pending_owns_slot();recovery_pending_owns_slot();blocked_reasons();death_mid_move(false);death_mid_move(true);
    death_mid_move(false,51);   // đi tiếp từ nơi đã lưu
    std::cout<<"s4-brain=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"s4-brain=FAIL "<<e.what()<<"\n";return 1;}}
