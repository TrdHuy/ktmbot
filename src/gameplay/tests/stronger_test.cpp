// Tiêu chí xong của contract "Thua thì mạnh lên rồi mới đánh lại" cho bộ não (KiemTheMobile#308, AGENTS.md mục cùng tên): chính tuyến,
// Hunter, Mover, Rider, Sống sót, Builder thật; Outfitter, Nghĩa Quân, đội giả. Hình theo ca 175 ngày 26/12/2026 (bot ktt521c663): chết ở
// quái nhiệm vụ, hồi sinh về thành rồi đi thẳng lại. Mã map, quái, chiêu chỉ là dữ liệu test. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../economy/contract/economy.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
static s::Value n(I v){return s::Value{v};}
constexpr int horse=900,town=6,wild=86,target=87;
constexpr c::Point spawn{1000,1000},to_wild{6000,1000},to_target{1000,2900};   // cổng trong thành sang bãi luyện, sang map nhiệm vụ

struct Data final : c::GameData {
    std::string sha=std::string(64,'a');std::vector<c::Gate> gate_list;std::map<int,c::MapInfo> maps;std::map<int,c::ItemDef> list;
    std::map<int,c::SkillDef> skills;std::vector<c::FactionDef> all;c::AttackSkill basic{1,140,0};std::map<int,c::QuestDef> quests;
    std::vector<c::MonsterSpawn> monsters;
    Data(){
        for(int id:{town,wild,target}){auto& m=maps[id];m.id=id;m.type=id==town?"village":"fight";m.allow_attack=id!=town;m.width=9600;m.height=3200;
            m.cell=20;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);}
        gate_list={{town,1,to_wild,60,wild,{500,500}},{town,2,to_target,60,target,{500,500}},{wild,3,{100,100},60,town,{1000,1000}},{target,4,{100,100},60,town,{1000,1000}}};
        monsters={{target,2132,52,"Quái đích",true,{{{6000,1000},100,5}},5770},{wild,2120,50,"Quái luyện",true,{{{3000,1000},100,5}},5000}};
        c::QuestDef q;q.id=361;q.min_level=1;q.accept_npc=q.finish_npc=3583;q.accept_map=q.finish_map=town;
        q.target=c::QuestTarget::kill_monster;q.target_map=target;q.target_id=2132;q.target_count=10;quests[361]=q;
        c::ItemDef d;d.id=horse;d.genre=1;d.detail=12;d.ride_speed=30;list[horse]=d;
        c::ItemDef mana;mana.id=111;mana.genre=17;mana.buff=100022;mana.consumed=true;mana.stack=999;mana.effects={{"manapotion_v",100,5000}};list[111]=mana;
        c::SkillDef k;k.id=1;k.type=1;k.damage=k.target_enemy=true;k.range=200;k.max_level=20;skills[1]=k;
        k.id=21;k.cost_type=1;k.cost={150};skills[21]=k;
        c::FactionRoute r;r.id=1;r.skills={21};c::FactionDef f;f.id=11;f.routes={r};all={f};
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int id)const override{if(id==3583)return {{town,3583,{1200,1000}}};return {};}
    const std::vector<c::Gate>& gates()const override{return gate_list;}
    std::vector<c::MonsterSpawn> spawns(int id)const override{std::vector<c::MonsterSpawn> o;for(const auto& m:monsters)if(m.monster==id)o.push_back(m);return o;}
    std::vector<c::MonsterSpawn> map_spawns(int id)const override{std::vector<c::MonsterSpawn> o;for(const auto& m:monsters)if(m.map==id)o.push_back(m);return o;}
    const c::AttackSkill* basic_attack()const override{return &basic;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return {361};}
    std::vector<c::FactionDef> factions()const override{return all;}
    const c::SkillDef* skill(int id)const override{auto it=skills.find(id);return it==skills.end()?nullptr:&it->second;}
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
    std::vector<c::ItemDef> items()const override{std::vector<c::ItemDef> o;for(const auto& [id,i]:list)o.push_back(i);return o;}
    std::vector<c::RevivePoint> revive_points()const override{return {{town,spawn}};}
};
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& extra){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},
        {"bot:bot","bots/bot.json",R"({"activity_army":true,"activity_order":["main_quest","army"],"food_eat":false,"food_buy":false,"loot":false,
          "potential_auto":false,"skill_auto":false)"+(extra.empty()?"":","+extra)+"}"}};
    auto r=c::merge_behavior(schema,layers);check(r.ok(),"config hành vi hợp lệ: "+extra);return r.config;
}
template<class Base> struct Quiet : Base {
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {};}
};
struct QuietOutfit final : Quiet<g::Outfitter> {
    g::OutfitSignals* seen;explicit QuietOutfit(g::OutfitSignals* s):seen(s){}
    void set_signals(const g::OutfitSignals& s)override{*seen=s;}
    bool wants_turn(const c::GameIo&)const override{return false;}
};
struct QuietCrafter final : Quiet<g::Crafter> {
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
};
struct Work {bool ready=false,active=false,trains=false;g::Lacks lacks;int ticks=0;};
struct FakeArmy final : Quiet<g::Activity> {
    std::string id_="army";Work* w;explicit FakeArmy(Work* x):w(x){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return w->ready;}
    bool can_train(const c::GameIo&)const override{return w->trains;}
    void set_active(bool on)override{w->active=on;}
    void set_lacks(const g::Lacks& l)override{w->lacks=l;}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo&)override{++w->ticks;return c::TickResult::idle;}
};
struct Rig {
    std::uint64_t now=1000,last=0;
    Work army;g::OutfitSignals signals;std::string open;unsigned refused=0;std::vector<int> wire;std::vector<c::Point> moves;
    ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::unique_ptr<c::Brain> brain;std::vector<std::pair<int,s::Bytes>> out;
    std::ostringstream text;std::streambuf* old=std::cout.rdbuf(text.rdbuf());
    explicit Rig(const std::string& extra="",std::shared_ptr<Data> data=std::make_shared<Data>(),bool owns=false){
        schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},{"c2_g_client_revive","int",{}},
            {"g2_c_show_revive_frame","text bool",{}},{"monster_realive_data","int int int int int int int int",{}},{"scmap_change","int int int int int int int uint",{}},
            {"sprite_stop_move","int int int long int int",{}},{"c2_g_use_skill","int int int int int",{}},{"c2_g_sprite_change_action","int int int int long",{}}});
        ktmcore::session::install_world_layouts(schema);receiver.context.active=true;
        g::brain_detail::Children k;
        k.outfitter=[this](std::shared_ptr<const c::GameData>,g::Mover&,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Outfitter>{return std::make_unique<QuietOutfit>(&signals);};
        k.crafter=[](std::shared_ptr<const c::GameData>,g::Buyer&)->std::unique_ptr<g::Crafter>{return std::make_unique<QuietCrafter>();};
        k.army=[this](std::shared_ptr<const c::GameData>,g::quest::Ports)->std::unique_ptr<g::Activity>{return std::make_unique<FakeArmy>(&army);};
        brain=g::brain_detail::make_brain({},std::move(data),k);brain->set_behavior_config(behavior(extra));
        s::List learned;for(int x:{1,21})learned.push_back(s::Value{s::Object{{2,n(x)},{3,n(1)}}});
        const s::List doing{s::Value{s::Object{{1,n(33)},{2,n(361)},{3,n(0)}}}};
        receiver.world.bind({{1,n(17)},{3,n(0)},{4,n(11)},{5,n(52)},{7,n(0)},{9,n(0)},{10,n(0)},{12,n(target)},{13,n(500)},{14,n(500)},{15,n(0)},{16,n(100)},{17,n(100)},
            {18,n(200)},{19,n(200)},{20,n(100)},{21,n(100)},{25,n(60)},{26,s::Value{doing}},{28,s::Value{learned}},{36,s::Value{s::List{}}},{41,n(0)},{45,n(1)},
            {48,n(0)},{50,n(12)},{51,n(1)},{54,s::Value{false}},{55,n(0)}});
        std::vector<s::Object> rows;
        if(owns)rows.push_back({{1,n(9)},{2,n(horse)},{3,n(10)},{4,n(0)},{7,n(0)},{9,n(1)},{10,n(1)},{11,n(0)}});
        check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi giả");
        receiver.world.population.monsters[500]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,n(500)},{6,n(6000)},{7,n(1000)},{9,n(9000)},{11,n(2132)},{12,n(2)}});
    }
    ~Rig(){std::cout.rdbuf(old);}
    template<class F> void with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){
            if(!open.empty()){++refused;return false;}
            open=r.intent_id;return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){
            if(o.request.intent_id!=open)return false;
            if(o.phase!=c::RequestPhase::indeterminate)open.clear();
            return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> b){
            out.push_back({command,s::Bytes(b.begin(),b.end())});if(command!=112)wire.push_back(command);
            if(command==107)if(const auto row=s::decode_message(schema,"sprite_move_data",b)){
                c::Point to;for(const auto& [tag,v]:*row)if(const auto* x=std::get_if<I>(&v.data)){if(tag==4)to.x=int(*x);if(tag==5)to.y=int(*x);}
                moves.push_back(to);
            }
            return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        f(io);
    }
    ktmcore::state::Entity& role(){return receiver.world.character.role;}
    void feed(int command,s::Bytes body){
        s::Frame frame{command,std::move(body)};const auto event=receiver.world.receive(frame,schema,true,I(now));
        with([&](c::GameIo& io){brain->observe(frame,event,io);});
    }
    void message(int command,std::string_view name,s::Object values){
        auto body=s::encode_message(schema,name,values);check(bool(body),"gói server thử");feed(command,std::move(*body));
    }
    void serve(){   // lên xuống ngựa: server báo lại
        for(const auto& [command,body]:std::exchange(out,std::vector<std::pair<int,s::Bytes>>{}))if(command==50046){
            const bool on=role().number(50)!=15;role().set(50,on?15:12);
            const std::string t=std::string("17:")+(on?"1":"0");feed(50046,s::Bytes(t.begin(),t.end()));}
        feed(116,{});
    }
    void run(std::uint64_t ms){
        for(const auto end=now+ms;now<end;){now+=50;with([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng: "+brain->status().reason);});serve();}
    }
    void hit(I from,I to,I amount){
        ktmcore::session::WorldEvent ev;ev.combat.hits.push_back({{from,to,1,amount,100},to==17,false,to!=17,500,500});
        with([&](c::GameIo& io){brain->observe({45014,{}},ev,io);});
    }
    void blows(I amount){for(int i=0;i<4;++i){hit(17,500,amount);run(1000);}}
    bool sent(int command)const{return std::count(wire.begin(),wire.end(),command)>0;}
    // Chết ở map đang đứng; server mở bảng hồi sinh, nhận lệnh về thành rồi đưa về thành như thật.
    bool die(){
        role().set(16,0);hit(500,17,100);out.clear();wire.clear();
        message(50010,"g2_c_show_revive_frame",{{1,{std::string("Trọng thương")}},{2,{false}}});
        run(5000);const bool revived=sent(50011);
        message(119,"monster_realive_data",{{1,n(17)},{2,n(spawn.x)},{3,n(spawn.y)},{4,n(0)},{5,n(100)},{6,n(100)},{7,n(200)},{8,n(100)}});
        const std::string forced="17:"+std::to_string(town)+":"+std::to_string(spawn.x)+":"+std::to_string(spawn.y)+":0:0";
        feed(162,s::Bytes(forced.begin(),forced.end()));run(1000);   // server báo đổi map, bot trả lời 123
        message(123,"scmap_change",{{1,n(17)},{2,n(-1)},{3,n(town)},{4,n(spawn.x)},{5,n(spawn.y)},{6,n(0)},{7,n(-1)}});
        with([&](c::GameIo& io){(void)brain->region_entered(io);});
        role().set(12,town);role().set(13,spawn.x);role().set(14,spawn.y);role().set(16,100);
        receiver.world.population.monsters.clear();wire.clear();moves.clear();
        return revived;
    }
    void lose(){run(1000);blows(50);check(die(),"chết ở quái nhiệm vụ: hồi sinh về thành");}
    // Đích của bước đi gần nhất: cổng nào.
    bool toward(c::Point gate)const{return !moves.empty()&&std::hypot(float(moves.back().x-gate.x),float(moves.back().y-gate.y))<200;}
    void hand_back(){   // người chơi cầm rồi trả nhân vật
        brain->yield_control(true);run(2000);check(open.empty(),"đã nhường, không còn việc dở");
        brain->yield_control(false);moves.clear();with([&](c::GameIo& io){brain->control_returned(io);});
    }
    std::string log(){auto t=text.str();text.str("");return t;}
};
static bool has(const std::string& all,const std::string& part){return all.find(part)!=std::string::npos;}

static void scenarios(std::string& at){
    {   at="chết ở quái nhiệm vụ: không quay lại ngay, đi luyện cấp";
        Rig r;r.run(1000);
        check(r.army.lacks==g::Lacks{false,true,false},"nối Hunter::mana_need -> Sống sót -> hoạt động: chiêu chính tốn nội lực mà túi hết bình");
        r.lose();
        r.run(60000);
        check(r.signals.lost_fights==1,"báo Outfitter một lần thua");
        check(r.toward(to_wild),"đi về bãi luyện, không về map nhiệm vụ");
        check(r.brain->activity()=="main_quest"&&r.army.ticks==0,"không hoạt động nào sẵn sàng: chính tuyến luyện cấp");
        check(!has(r.log(),"main-fight=RETRY"),"chưa đánh lại");
        at="có hoạt động khác sẵn sàng thì nhường";
        r.army.ready=true;r.moves.clear();r.role().set(12,wild);r.role().set(13,I(3000));r.role().set(14,I(1000));r.run(120000);
        check(r.brain->activity()=="army"&&r.army.active&&r.army.ticks>0,"đổi sang hoạt động sẵn sàng");
        check(r.refused==0,"không ý định nào bị từ chối");
    }
    {   at="luyện cấp xong, mạnh hơn: quay lại mục tiêu";
        Rig r;r.lose();r.run(3000);check(r.toward(to_wild),"đang đi luyện");
        r.role().set(5,I(53));r.role().set(17,I(200));r.role().set(13,spawn.x);r.moves.clear();
        r.run(60000);const auto log=r.log();
        check(has(log,"main-fight=RETRY task=361 monster=2132 by=stronger")&&has(log,"level:52>53"),"đánh lại, nói rõ đổi gì");
        r.role().set(12,town);r.role().set(13,spawn.x);r.role().set(14,spawn.y);r.run(60000);
        check(r.toward(to_target),"đi về map nhiệm vụ");
    }
    {   at="cưỡi ngựa tới bãi luyện";
        Rig r("",std::make_shared<Data>(),true);r.lose();
        if(r.role().number(50)==15){r.out.push_back({50046,{}});r.serve();}   // server cho xuống ngựa
        r.wire.clear();r.moves.clear();r.now+=20000;r.run(30000);
        const auto mount=std::find(r.wire.begin(),r.wire.end(),50046);
        check(r.role().number(50)==15&&r.toward(to_wild),"đang cưỡi, đi về bãi luyện");
        check(mount!=r.wire.end()&&std::count(r.wire.begin(),r.wire.end(),50046)==1,"lên ngựa đúng một lần");
        check(r.refused==0,"không ý định nào bị từ chối");
    }
    {   at="hết hướng: dừng nhiệm vụ, bot vẫn chạy";
        auto d=std::make_shared<Data>();std::erase_if(d->monsters,[](const auto& m){return m.monster!=2132;});
        Rig r("",d);r.lose();r.run(5000);
        check(has(r.log(),"main-fight=STOP")&&r.brain->activity().empty()&&r.moves.empty(),"đứng ở thành, không đi đâu");
        check(has(r.brain->status().reason,"2132"),"bộ não báo thua con nào: "+r.brain->status().reason);
        r.army.trains=true;r.run(2000);check(r.brain->activity()=="army","hoạt động khác luyện cấp được thì chọn nó");
    }
    {   at="hết revive_per_hour: vẫn về thành, nghỉ rồi mới đi tiếp";
        Rig r(R"("revive_per_hour":1)");r.army.ready=true;r.lose();r.run(3000);
        check(r.brain->activity().empty()&&!r.army.active&&r.army.ticks==0&&r.moves.empty(),"nghỉ: không hoạt động nào chạy, kể cả hoạt động sẵn sàng");
        check(r.signals.resting,"Outfitter được báo đang nghỉ để không rời map");
        check(has(r.log(),"main-recovery=REST until-ms="),"ghi lúc bắt đầu nghỉ");
        r.role().set(12,I(target));check(r.die(),"chết thêm trong giờ: vẫn hồi sinh, không nằm im");r.run(3000);
        const auto log=r.log();check(!has(log,"REST")&&!has(log,"hourly revival limit reached"),"đang nghỉ sẵn: không ghi lại");
        at="trả nhân vật lúc đang nghỉ: vẫn nghỉ";
        r.hand_back();r.run(3000);check(r.brain->activity().empty()&&r.army.ticks==0,"hạn mức hồi sinh còn sau khi trả nhân vật");
        r.now+=3600000;r.run(10000);check(r.brain->activity()=="main_quest"&&r.toward(to_target),"hết một giờ: làm việc lại");check(!r.signals.resting,"Outfitter được báo hết nghỉ");
    }
    {   at="người điều khiển trả nhân vật lúc đang luyện: quên lần thua (contract #294: không con nào giữ số liệu cũ)";
        Rig r;r.lose();r.run(3000);check(r.toward(to_wild),"đang đi luyện");
        r.hand_back();r.run(3000);
        check(r.toward(to_target)&&r.signals.lost_fights==0,"như bộ não mới: săn mục tiêu nhiệm vụ");
    }
}

int main(int argc,char** argv){
    if(argc<2){std::cerr<<"usage: stronger_test <repo>/config\n";return 2;}
    g_config=argv[1];std::string at;
    try{scenarios(at);}catch(const std::exception& e){std::cerr<<"brain-stronger=FAIL ["<<at<<"] "<<e.what()<<"\n";return 1;}
    std::cout<<"brain-stronger=PASS checks="<<checks<<"\n";
}
