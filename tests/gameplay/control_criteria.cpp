// Tiêu chí xong của contract người điều khiển bot (KiemTheMobile#294) cho bộ não thật (make_brain, Mover thật): đang đi tới NPC thì
// nhường ngay bằng một gói 413, không mở việc mới; nhận lại thì đi tiếp từ chỗ người chơi để nhân vật. src/gameplay/AGENTS.md, mục
// cùng tên.
#include "../../src/gameplay/contract/gameplay.hpp"
#include "../../src/session/gameplay_catalog.hpp"
#include "fake_game_data.hpp"
#include <algorithm>
#include <fstream>
#include <functional>
#include <set>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
constexpr int quest_id=117,next_quest=118,npc=3583,other_npc=3584,town=35,food_item=128,far_quest=119,field=36;
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static std::string slurp(const std::string& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}

static std::shared_ptr<ktmbot::tests::FakeGameData> game(){
    auto d=std::make_shared<ktmbot::tests::FakeGameData>();
    c::SkillDef skill;skill.id=194;skill.type=1;skill.damage=skill.target_enemy=true;skill.require_level=1;skill.max_level=20;skill.range=80;d->skill_list[194]=skill;
    c::FactionRoute route;route.id=1;route.skills={194};c::FactionDef faction;faction.id=4;faction.routes={route};d->faction_list={faction};
    d->add_map(town);d->npc_spots.push_back({town,npc,{150,100}});
    d->monsters.push_back({town,2201,5,"Quái thử",true,{{{300,300},100,5}}});
    c::QuestDef q;q.id=quest_id;q.min_level=1;q.max_level=20;q.accept_npc=npc;q.accept_map=town;q.finish_npc=npc;q.finish_map=town;
    q.target=c::QuestTarget::kill_monster;q.target_map=town;q.target_id=2201;q.target_count=2;q.reward.exp=100;
    q.next=next_quest;d->quests[quest_id]=q;
    // Nhiệm vụ kế tiếp nhận ở NPC khác: nhìn đích của gói đi là biết bot đang làm nhiệm vụ nào.
    q.id=next_quest;q.prev=quest_id;q.next=0;q.accept_npc=q.finish_npc=other_npc;d->quests[next_quest]=q;
    d->npc_spots.push_back({town,other_npc,{500,600}});d->chain={quest_id,next_quest};
    // Chỉ có khi role đang làm sẵn: săn ở map khác, qua cổng (100,600).
    q.id=far_quest;q.prev=0;q.target_map=field;q.target_id=2202;d->quests[far_quest]=q;
    d->add_map(field);d->monsters.push_back({field,2202,5,"Quái xa",true,{{{300,300},100,5}}});
    d->gate_list.push_back({town,1,{100,600},50,field,{100,100}});
    // Thôn: ngồi hồi được, chết thì hồi sinh về đúng thôn này; có NPC bán thức ăn bằng bạc khóa.
    d->maps[town].type="village";d->villages={{town,{100,300}}};
    c::ItemDef food;food.id=food_item;food.genre=17;food.buff=100020;food.consumed=true;food.stack=50;
    food.effects={{"lifegrow_v",15,1800000},{"managrow_v",15,1800000}};d->item_list[food_item]=food;
    d->npc_spots.push_back({town,6782,{600,100}});d->shop={{town,6782,201,201,821,food_item,50,"bound_silver"}};
    return d;
}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& extra={}){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(KTMBOT_CONFIG_DIR "/behavior.schema.json"),schema,error),"schema");
    // Tắt nhận quà hằng ngày (#386): ca ở đây đếm từng nhịp, từng gói; phần quà có gifts_brain_test.cpp.
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(KTMBOT_CONFIG_DIR "/behavior.default.json")},{"test","test.json",R"({"gift_claim":false,"mail_claim":false})"},
        {"bot:bot","bots/bot.json",R"({"decision_ms":500,"move_wait_ms":10000,"reply_ms":3000,"search_limit":2000,
          "max_waypoints":64,"origin_tolerance":20,"arrival_tolerance":10)"+(extra.empty()?"":","+extra)+"}"}};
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
    std::set<std::string> ids;                       // kho không nhận hai ý định trùng mã
    std::vector<std::string> trace;                  // ý định đã mở và gói đã gửi, để so hai bộ não
    std::uint64_t now=1000;
    explicit Driver(const std::string& extra={}){
        receiver.context.active=true;
        g::BrainConfig cfg;cfg.bot.id="bot";
        brain=g::make_brain(cfg,game());brain->set_behavior_config(behavior(extra));
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{5,{I(5)}},{7,{I(0)}},{9,{I(0)}},{10,{I(0)}},{12,{I(town)}},{13,{I(500)}},{14,{I(100)}},{15,{I(0)}},{16,{I(100)}},
            {17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(30)}},{50,{I(10)}},{51,{I(1)}},{26,{s::List{}}},{36,{s::List{}}},{41,{I(1000)}},{28,{std::move(skills)}},
            {61,{s::List{}}}});
        receiver.world.population.residents[7]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(7)}},{2,{I(npc)}},{5,{I(150)}},{6,{I(100)}}});
    }
    template<class F> void with_io(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){
            check(ids.insert(r.intent_id).second,"mã ý định không trùng trong một phiên");
            ++open;++started;trace.push_back("+"+r.capability_id);return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& why,bool){
            open-=o.phase!=c::RequestPhase::indeterminate;evidence=why;return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){
            trace.push_back(std::to_string(command)+(command==107?" "+target({command,{body.begin(),body.end()}}):""));sent.push_back({command,{body.begin(),body.end()}});return true;};
        c::GameIo io{view,budget,receiver,*schema,now,start,finish,send,nullptr};
        f(io);
    }
    // Sau nhịp đầu: server ghi lại cả túi (237) một lần, như khi vào game thật (Survival mở cửa sổ chờ 237 ở nhịp đầu của phiên, nên
    // 237 tới trước nhịp đó không được tính). Bộ não mới vì vậy đã qua phần chỉ có lúc đăng nhập, như bộ não nhận lại.
    bool entered=false;
    void tick(){
        now+=600;with_io([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng");});
        if(!std::exchange(entered,true)){ktmcore::session::WorldEvent ev;ev.goods.reload=true;event(237,ev);}
    }
    // Gói đi (107): điểm đầu và điểm cuối, không lấy mốc giờ.
    std::string target(const s::Frame& f)const{
        const auto row=s::decode_message(*schema,"sprite_move_data",f.body);std::string out;
        if(row)for(const auto& [tag,v]:*row)if(tag>=2&&tag<=5)if(const auto* n=std::get_if<I>(&v.data))out+=std::to_string(*n)+",";
        return out;
    }
    void event(int command,ktmcore::session::WorldEvent ev){
        with_io([&](c::GameIo& io){brain->observe({command,{}},ev,io);});
    }
    void quest(int command,int id,I db,int progress){
        ktmcore::session::WorldEvent ev;
        if(command==139)ev.task=std::vector<std::int32_t>{std::int32_t(db),id,progress,0,0};
        else ev.task=s::Object{{1,{db}},{2,{I(id)}},{3,{I(progress)}}};
        event(command,ev);
    }
    void bag(int db,int count){
        receiver.world.goods.storage.replace(0,{s::Object{{1,{I(db)}},{2,{I(food_item)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{I(count)}},{10,{I(1)}},{11,{I(0)}}}});
    }
    void drop(I id){   // đồ của mình rơi ngay chỗ đứng
        const auto& role=receiver.world.character.role;
        const auto raw=s::encode_message(*schema,"new_goods_pack_data",{{1,{I(17)}},{2,{id}},{3,{role.number(13)}},{4,{role.number(14)}},
            {5,{I(food_item)}},{6,{I(12345)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
        check(bool(raw),"gói rơi đồ 147");(void)receiver.world.receive({147,*raw},*schema,true,I(now));
    }
    void role(int tag,s::Value v){
        for(auto& [key,value]:receiver.world.character.role.fields)if(key==tag){value=std::move(v);return;}
        receiver.world.character.role.fields.emplace_back(tag,std::move(v));
    }
    // Nhường, chờ bot nghỉ.
    void hand_over(){
        brain->yield_control(true);
        for(int i=0;i<20&&open;++i)tick();
        check(open==0,"đã nhường: không còn thao tác dở");
    }
    void give_back(){brain->yield_control(false);with_io([&](c::GameIo& io){brain->control_returned(io);});}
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

// Bộ não vừa nhận lại phải làm đúng như một bộ não mới vào game ở cùng trạng thái: cùng ý định, cùng gói, cùng chỗ đi tới.
static void same_as_fresh(Driver& back,Driver& fresh,const char* why,const std::function<void(Driver&,int)>& meanwhile={}){
    fresh.now=back.now;back.trace.clear();fresh.trace.clear();
    for(int i=0;i<25;++i)for(auto* d:{&back,&fresh}){if(meanwhile)meanwhile(*d,i);d->tick();}
    check(!fresh.trace.empty(),"bộ não mới có việc để làm");
    if(back.trace==fresh.trace)return;
    std::string text=why;
    for(const auto* list:{&back.trace,&fresh.trace}){text+=list==&back.trace?"\nnhận lại:":"\nmới vào: ";for(const auto& x:*list)text+=" ["+x+"]";}
    check(false,text.c_str());
}
static s::Value active(int id,I db,int progress){return {s::List{s::Value{s::Object{{1,{db}},{2,{I(id)}},{3,{I(progress)}}}}}};}
static void place(Driver& d,I x,I y){d.role(13,{x});d.role(14,{y});}

static void quests_changed_by_the_player(){
    {   // Người nhận rồi trả xong nhiệm vụ bot đang đi nhận: làm nhiệm vụ kế tiếp.
        Driver d,fresh;for(int i=0;i<3;++i)d.tick();
        d.hand_over();
        d.quest(125,quest_id,900,0);d.quest(139,quest_id,900,1);d.quest(139,quest_id,900,2);d.quest(139,quest_id,900,-2);
        place(d,300,400);d.give_back();
        fresh.role(61,{s::List{s::Value{s::Object{{1,{I(1)}},{2,{I(quest_id)}}}}}});place(fresh,300,400);
        same_as_fresh(d,fresh,"nhiệm vụ người đã trả");
        check(!d.ids.empty()&&d.count(107)>=2,"có đi tiếp");
    }
    {   // Người nhận nhiệm vụ và giết được một con: đi săn tiếp, không đi nhận lại.
        Driver d,fresh;for(int i=0;i<3;++i)d.tick();
        d.hand_over();
        d.quest(125,quest_id,900,0);d.quest(139,quest_id,900,1);
        place(d,300,400);d.give_back();
        fresh.role(26,active(quest_id,900,1));place(fresh,300,400);
        same_as_fresh(d,fresh,"nhiệm vụ người đã nhận");
    }
    {   // Bot đang săn thì người hủy nhiệm vụ.
        Driver d,fresh;d.role(26,active(quest_id,900,0));for(int i=0;i<3;++i)d.tick();
        d.hand_over();
        d.quest(139,quest_id,900,-1);place(d,300,400);d.give_back();
        place(fresh,300,400);
        same_as_fresh(d,fresh,"nhiệm vụ người đã hủy");
    }
}
static void searching_when_asked(){
    // Bãi trống, bot đã đi tìm quái đi lạc (#297): nhận lại thì tìm từ đầu, không nhớ chỗ đã xem hay mốc chờ của lượt trước.
    const std::string only_hunt="\"food_eat\":false,\"food_buy\":false";
    Driver d(only_hunt),fresh(only_hunt);d.role(26,active(quest_id,900,0));
    for(int i=0;i<30;++i)d.tick();
    check(d.count(107)>=3,"bot đang đi tìm quanh bãi");
    d.hand_over();place(d,300,400);d.give_back();
    fresh.role(26,active(quest_id,900,0));place(fresh,300,400);
    same_as_fresh(d,fresh,"đang tìm quái đi lạc");
}
// Bước đi đầu tiên là tới tiệm thức ăn (600,100).
static bool shop_first(const Driver& d){
    const auto move=std::find_if(d.trace.begin(),d.trace.end(),[](const auto& x){return x.starts_with("107 ");});
    return move!=d.trace.end()&&move->ends_with(",600,100,");
}
static void bag_and_money_changed_by_the_player(){
    const auto hunting=[](Driver& d){d.role(26,active(quest_id,900,0));};
    {   // Bot có đủ thức ăn, người ăn hết: đi mua. Người tiêu hết tiền: không đi mua.
        for(const I money:{I(1000),I(0)}){
            Driver d,fresh;hunting(d);d.bag(9001,5);for(int i=0;i<3;++i)d.tick();
            d.hand_over();
            d.receiver.world.goods.storage.replace(0,{});d.role(41,{money});place(d,300,400);d.give_back();
            hunting(fresh);fresh.role(41,{money});place(fresh,300,400);
            same_as_fresh(d,fresh,"túi và tiền sau khi người dùng");
            check(shop_first(d)==(money>0)&&shop_first(fresh)==(money>0),"còn tiền thì đi mua ngay, không đi săn trước; hết tiền thì không đi mua");
        }
    }
    {   // Bot đang đi mua, người mua xong rồi: đi săn, không mua nữa.
        Driver d,fresh;hunting(d);for(int i=0;i<4;++i)d.tick();
        d.hand_over();
        d.bag(9001,5);place(d,300,400);d.give_back();
        hunting(fresh);fresh.bag(9001,5);place(fresh,300,400);
        same_as_fresh(d,fresh,"người đã mua thức ăn");
    }
}
static void hungry_far_from_the_hunt(){
    // Bãi săn ở map khác, túi hết thức ăn, tiệm ở ngay map này (175 ngày 26/12/2026: trả lại ở map có tiệm thì bot về bãi săn hết một
    // chặng rồi mới quay lại mua). Cả bộ não nhận lại lẫn bộ não mới vào game đều phải đi mua trước.
    const auto far=[](Driver& d){d.role(26,active(far_quest,900,0));place(d,300,400);};
    Driver d,fresh;far(d);for(int i=0;i<6;++i)d.tick();
    d.hand_over();place(d,300,400);d.give_back();
    far(fresh);
    same_as_fresh(d,fresh,"bãi săn ở map khác");
    check(shop_first(fresh),"mới vào game: đi mua trước khi sang map săn");
    check(shop_first(d),"nhận lại: đi mua trước khi sang map săn");
}
static void bag_already_rewritten(){
    // Server chỉ ghi lại túi (237) một lần, lúc vào game. Nhận lại rồi 8 giây sau có đồ rơi: nhặt ngay, không ngồi chờ gói đó lần nữa.
    const auto idle=[](Driver& d){
        d.role(61,{s::List{s::Value{s::Object{{1,{I(1)}},{2,{I(quest_id)}}}},s::Value{s::Object{{1,{I(1)}},{2,{I(next_quest)}}}}}});
        d.receiver.world.goods.storage.replace(0,{});place(d,300,400);
    };
    Driver d,fresh;idle(d);for(int i=0;i<3;++i)d.tick();
    d.hand_over();d.give_back();idle(fresh);
    same_as_fresh(d,fresh,"đồ rơi sau khi nhận lại",[](Driver& one,int i){
        if(i==14)one.drop(301);
        if(i==17)check(one.count(150)==1,"nhặt ngay, không chờ server ghi lại túi lần nữa");
    });
}
static void death_during_control(){
    // Người để nhân vật chết, bảng hồi sinh (50010) mở lúc đang chơi tay và chế độ PK khác hòa bình: nhận lại thì về thành.
    Driver d("\"revive_per_hour\":2");for(int i=0;i<3;++i)d.tick();
    d.hand_over();
    d.role(16,{I(0)});d.role(10,{I(1)});d.event(50010,{});
    d.give_back();
    for(int i=0;i<4&&!std::count(d.trace.begin(),d.trace.end(),"+b1.revive.town");++i)d.tick();
    check(std::count(d.trace.begin(),d.trace.end(),"+b1.revive.town")==1,"bảng hồi sinh còn mở: bot tự hồi sinh");
    // Hồi sinh xong, chết lần nữa trong lúc người chơi: vẫn hồi sinh, rồi nghỉ ở thành vì đủ hai lần trong giờ (#308), kể cả khi bộ não được lập lại.
    ktmcore::session::WorldEvent alive;alive.close_revival=true;
    d.brain->yield_control(true);
    for(int i=0;i<20&&d.open;++i)d.tick();
    check(d.open==0,"hồi sinh đã đóng");
    d.role(16,{I(100)});d.event(123,alive);   // người tự hồi sinh: bot chỉ thấy qua gói, không có nhịp nào
    d.role(16,{I(0)});d.event(50010,{});d.give_back();
    for(int i=0;i<4&&std::count(d.trace.begin(),d.trace.end(),"+b1.revive.town")<2;++i)d.tick();
    check(std::count(d.trace.begin(),d.trace.end(),"+b1.revive.town")==2,"không nằm chết: vẫn hồi sinh");
    d.role(16,{I(100)});d.event(123,alive);
    for(int i=0;i<10;++i)d.tick();
    const auto moves=d.count(107);for(int i=0;i<30;++i)d.tick();
    check(d.open==0&&d.count(107)==moves,"hạn mức mỗi giờ vẫn tính: nghỉ");
    d.now+=3600000;for(int i=0;i<10&&d.count(107)==moves;++i)d.tick();
    check(d.count(107)>moves,"hết giờ nghỉ thì đi tiếp");
}
static void sitting_is_cut_short(){
    Driver d;d.role(16,{I(20)});
    for(int i=0;i<10&&d.trace.empty();++i)d.tick();
    check(!d.trace.empty()&&d.trace.front()=="+b1.recover.sit"&&d.open==1,"bot đang ngồi hồi máu");
    const auto asked=d.now;
    d.hand_over();
    check(d.now-asked<=2*600,"không chờ hết lượt ngồi (sit_timeout_ms 180 giây)");
    const auto quiet=d.sent.size();
    // Xin rồi thôi: bot ngồi lại, không coi là một lần hụt.
    d.brain->yield_control(false);
    for(int i=0;i<4&&d.sent.size()==quiet;++i)d.tick();
    check(d.trace.size()==4&&d.trace[2]=="+b1.recover.sit","thôi nhường: làm lại việc đang dở");
}
static void changed_mind(){
    Driver d;for(int i=0;i<3;++i)d.tick();
    d.hand_over();const auto moves=d.count(107);
    d.brain->yield_control(false);
    for(int i=0;i<5;++i)d.tick();
    check(d.count(107)==moves+1&&d.open==1,"thôi nhường: đi tiếp tới NPC");
}

// Thanh kỹ năng (KiemTheMobile#336): người đang điều khiển thì bot không gửi 45002; nhận lại thì chỉ xếp vào ô người để trống.
static void skill_bar(){
    Driver d("\"food_eat\":false,\"food_buy\":false,\"skill_auto\":false,\"potential_auto\":false");d.role(26,active(quest_id,900,0));d.role(4,{I(4)});
    s::List skills;for(I id:{1,194})skills.push_back(s::Value{s::Object{{2,{id}},{3,{I(1)}}}});d.role(28,{std::move(skills)});
    const auto bar=[&](const std::string& first){d.role(30,{first+"|-1|-1|-1|-1|-1|-1|-1|-1"});};
    const auto last=[&]{const auto& b=d.sent.back();(void)b;for(auto it=d.sent.rbegin();it!=d.sent.rend();++it)if(it->command==45002)return std::string(it->body.begin(),it->body.end());return std::string{};};
    bar("-1|-1");d.brain->yield_control(true);
    for(int i=0;i<10;++i)d.tick();
    check(d.count(45002)==0,"người đang điều khiển: không gửi thanh kỹ năng");
    bar("6|-1");d.give_back();
    for(int i=0;i<10;++i)d.tick();
    check(d.count(45002)==1&&last()=="6|194|-1|-1|-1|-1|-1|-1|-1|-1","trả bot: giữ ô người đặt, gửi một lần");
}

int main(){
    std::ostringstream logs;auto* old=std::cout.rdbuf(logs.rdbuf());
    std::string failed;
    try{run();quests_changed_by_the_player();searching_when_asked();bag_and_money_changed_by_the_player();hungry_far_from_the_hunt();bag_already_rewritten();death_during_control();sitting_is_cut_short();changed_mind();skill_bar();}catch(const std::exception& e){failed=e.what();}
    std::cout.rdbuf(old);
    if(!failed.empty()){std::cerr<<"FAIL "<<failed<<"\n--- log ---\n"<<logs.str();return 1;}
    std::cout<<"gameplay-control-criteria=PASS\n";
}
