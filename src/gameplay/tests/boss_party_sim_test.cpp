// Đội hạ trùm chính tuyến (KiemTheMobile#318) khi chơi thật: ba bot, mỗi bot có chính tuyến, Hunter, Squad, Follower thật, cùng một server giả. Dựng theo lần
// chạy ngày 27/12/2026: trùm không hồi máu sau khi bị đánh dở, hai con cùng mã đứng gần nhau, xác nằm lại với máu 0, ai đứng gần cũng thấy máu trùm.
// Chuyến 28/12/2026: đòn lan sang trùm bên cạnh, ai đứng gần thấy đội trưởng ra chiêu (45010) nhưng không thấy kết quả đòn, vị trí người khác trên client đứng
// yên từ lúc họ vào tầm nhìn (ktmcore không sửa theo 107), lời mời tới lúc còn đang đi.
// Ca same_quest và with_pirates có cả hội thoại: bot tự tới NPC, tự bấm nhận và trả; server chỉ trả lời gói bot gửi.
// Mover là bản giả đi thẳng. Đối số 1: thư mục config/ của repo.
#include "../combat/contract/combat.hpp"
#include "../quest/contract/quest.hpp"
#include "../social/contract/social.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/gameplay/motion.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
// Contract "Đội trưởng quyết số người", "Đánh dở một mình" (quest/AGENTS.md, KiemTheMobile#363). PR cài đặt bỏ cờ.
#ifdef KTMBOT_PIRATE_TEAM_CRITERIA
static constexpr bool kTeamRules=true;
#else
static constexpr bool kTeamRules=false;
#endif
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
constexpr std::uint64_t minute=60000;
constexpr int kMap=55,kBoss=1220,kTask=390,kNext=1221,kTrash=77,kPirate=3003,kPirateTask=6000;constexpr I kMainNpc=800,kPirateNpc=900;   // kNext: trùm của nhiệm vụ kế, kTask+1
struct Spot{double x=0,y=0;};
static double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}

struct Data final : c::GameData {
    std::string sha=std::string(64,'d');std::map<int,c::MapInfo> maps;std::vector<c::Gate> none;c::AttackSkill attack{1,140,0};
    c::MonsterSpawn boss{kMap,kBoss,52,"Quản đốc thợ mỏ",true,{{{1500,500},100,1},{{1500,620},100,1}},142200};
    c::MonsterSpawn next{kMap,kNext,52,"Phó quản đốc",true,{{{1500,700},100,1}},73375};c::MonsterSpawn trash{kMap,kTrash,52,"Lính mỏ",true,{{{1300,900},100,3}},5000};
    c::MonsterSpawn sea{kMap,kPirate,52,"Hải tặc",true,{{{500,3500},100,1}},40000};c::QuestDef quest_,second,pirate;
    Data(){
        auto& m=maps[kMap];m.id=kMap;m.allow_attack=true;m.width=m.height=4000;m.cols=m.rows=256;m.walkable.assign(256*256,1);
        m.team={true,true,true,true,true,true,true};
        quest_.id=kTask;quest_.kind=0;quest_.min_level=52;quest_.max_level=150;quest_.accept_npc=quest_.finish_npc=18;quest_.accept_map=quest_.finish_map=kMap;
        quest_.target=c::QuestTarget::kill_monster;quest_.target_map=kMap;quest_.target_id=kBoss;quest_.target_count=1;quest_.reward.exp=1000;
        second=quest_;second.id=kTask+1;second.prev=kTask;second.target_id=kNext;quest_.next=kTask+1;
        pirate=quest_;pirate.next=0;pirate.id=6000;pirate.kind=int(c::QuestKind::pirate);pirate.accept_npc=pirate.finish_npc=2994;pirate.min_level=50;pirate.target_id=kPirate;
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{const auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{
        if(npc==18)return {{kMap,18,{300,500}}};
        if(npc==2994)return {{kMap,2994,{500,500}}};
        return {};
    }
    const std::vector<c::Gate>& gates()const override{return none;}
    std::vector<c::MonsterSpawn> spawns(int m)const override{return m==kBoss?std::vector{boss}:m==kNext?std::vector{next}:m==kTrash?std::vector{trash}:m==kPirate?std::vector{sea}:std::vector<c::MonsterSpawn>{};}
    std::optional<int> seek_range(int)const override{return 600;}   // KiemTheMobile#322: như dữ liệu server
    std::vector<c::MonsterSpawn> map_spawns(int m)const override{return m==kMap?std::vector{boss,next,trash,sea}:std::vector<c::MonsterSpawn>{};}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{return id==kTask?&quest_:id==kTask+1?&second:id==kPirateTask?&pirate:nullptr;}
    std::vector<int> main_line()const override{return {kTask,kTask+1};}
    std::vector<int> quests_of_kind(int kind)const override{return kind==int(c::QuestKind::pirate)?std::vector{kPirateTask}:std::vector<int>{};}
};
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& bot_layer){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},{"bot:bot","bots/bot.json",bot_layer}};
    auto r=c::merge_behavior(schema,layers);check(r.ok(),"config hành vi hợp lệ: "+bot_layer);return r.config;
}
// Mover giả: đi thẳng 180 đơn vị/giây.
struct Walker final : g::Mover {
    ktmcore::session::Receiver* w=nullptr;g::MoveGoal to;bool walk=false,there=false,halt=false;std::uint64_t last=0;const std::uint64_t* now=nullptr;
    Spot at()const{const auto& r=w->world.character.role;return {double(r.number(13)),double(r.number(14))};}
    void put(Spot p){auto& r=w->world.character.role;r.set(13,I(std::lround(p.x)));r.set(14,I(std::lround(p.y)));}
    bool go(const g::MoveGoal& goal)override{to=goal;walk=true;there=halt=false;last=*now;return true;}
    void cancel()override{if(walk)halt=true;}
    bool walking()const override{return walk;}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo& io)override{
        if(walk){
            const Spot goal{double(to.at.x),double(to.at.y)},from=at();const double left=gap(from,goal),step=0.18*double(io.now_ms-last);
            if(left<=std::max(1.0,double(to.tolerance))){walk=false;there=true;}
            else if(left<=step){put(goal);walk=false;there=true;}
            else if(step>=2){put({from.x+(goal.x-from.x)*step/left,from.y+(goal.y-from.y)*step/left});last=io.now_ms;}
        }
        if(halt)halt=walk=false;
        return walk?c::TickResult::working:c::TickResult::idle;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walk||halt,""};}
};
struct Mob{Spot at;double hp=0,full=0;int code=kBoss;std::uint64_t dead_at=0;};
struct Hit{std::uint64_t at=0;I bot=0,target=0;double hurt=0;};
struct Bot {
    I role=0;bool has_quest=false;ktmcore::session::Receiver receiver;std::ostringstream log;std::vector<s::Frame> sent;
    Walker mover;std::unique_ptr<g::Hunter> hunter;std::unique_ptr<g::Squad> squad;std::unique_ptr<g::social::Follower> follower;std::unique_ptr<g::Activity> quest;
    std::unique_ptr<g::Squad> crew;std::unique_ptr<g::Activity> pirate;g::Activity* doing=nullptr;   // Hải Tặc: Squad riêng, như bộ não dựng; doing: việc đang chạy
    bool escorting=false;std::size_t served=0;int progress=0,task=kTask;
    std::uint64_t leaves_at=0;
    int talk=0,stage=0,turned=0,hunted=-1,left=6;   // hội thoại đang mở với NPC nào, bước mấy; số lần đã trả; tiến độ nhiệm vụ Hải Tặc (-1: không giữ), lượt còn lại
    int count(const std::string& what)const{const auto all=log.str();int n=0;for(auto i=all.find(what);i!=all.npos;i=all.find(what,i+1))++n;return n;}
};
struct NoBuyer final : g::Buyer {
    bool buy(const g::PurchaseGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct NoBuilder final : g::Builder {
    bool points_pending(const c::GameIo&)const override{return false;}
    bool join_faction(const g::FactionGoal&)override{return false;}
    int faction()const override{return 11;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct Clicks final : g::ClickClock {
    bool ready(std::uint64_t)const override{return true;}
    void note(std::uint64_t)override{}
};
static g::PowerMark strong(){g::PowerMark m;m.level=52;return m;}
struct Server {
    s::Schema schema;std::uint64_t now=20*minute;std::vector<std::unique_ptr<Bot>> bots;std::map<I,Mob> mobs;std::vector<Hit> hits;int promotes=0,teams=0;double power=350,splash=0;std::map<I,double> powers;   // powers: đòn riêng của từng bot; splash: phần sát thương lan sang trùm khác trong 250
    I team=-1,leader=-1;std::vector<I> members;NoBuyer buyer;NoBuilder builder;Clicks clicks;
    std::shared_ptr<Data> data=std::make_shared<Data>();
    Server(){
        schema=*s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},{"g2_c_use_skill","int int int int int",{}},{"skill_result","int int int int int",{}},
            {"gift","int int int",{}},{"g2_c_lua_npcdialog","int int text %text *gift bool %text",{}},{"c2_g_lua_npcdialog","int int int gift %text",{}}});
        ktmcore::session::install_world_layouts(schema);
    }
    bool talks=false,pirates=false,army=false;std::function<void()> each;   // talks: NPC có hội thoại; pirates: bật cả Hải Tặc; each: kiểm sau mỗi nhịp
    Bot& add(I role,bool has_quest,Spot at){
        bots.push_back(std::make_unique<Bot>());auto& b=*bots.back();b.role=role;b.has_quest=has_quest;
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}},active;
        if(has_quest)active.push_back(s::Value{s::Object{{1,{I(33)}},{2,{I(kTask)}},{3,{I(0)}}}});
        b.receiver.world.bind({{1,{role}},{2,{"P"+std::to_string(role)}},{4,{I(3)}},{5,{I(has_quest?52:50)}},{12,{I(kMap)}},{13,{I(at.x)}},{14,{I(at.y)}},{16,{I(100)}},{17,{I(100)}},
            {18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{47,{I(21)}},{50,{I(10)}},{51,{I(1)}},{26,{std::move(active)}},{28,{std::move(skills)}}});
        b.receiver.context.active=true;b.mover.w=&b.receiver;b.mover.now=&now;
        b.hunter=g::combat::make_hunter(data,{b.mover});b.squad=g::social::make_squad(data);
        b.follower=g::social::make_follower(data,{b.mover,{}});
        g::quest::Ports ports{b.mover,*b.hunter,buyer,builder,clicks};ports.squad=b.squad.get();
        ports.escort=[&b](c::GameIo& io){b.escorting=true;return b.follower->escort(io);};
        b.quest=g::quest::make_main_quest(data,ports);b.quest->set_active(true);
        if(pirates){
            b.crew=g::social::make_squad(data);g::quest::Ports own{b.mover,*b.hunter,buyer,builder,clicks};own.squad=b.crew.get();
            b.pirate=g::quest::make_pirate(data,own);
        }
        const auto config=behavior(R"({"boss_party":true,"activity_main_quest":true,"npc_probe_attempts":0)"+std::string(pirates?
            R"(,"activity_pirate":true,"pirate_party":true,"pirate_party_every_ms":1200000,"pirate_party_wait_ms":300000,"pirate_fight_goal_ms":60000)":"")+"}");
        for(g::Capability* x:all(b))x->set_behavior_config(config);
        return b;
    }
    static std::vector<g::Capability*> all(Bot& b){
        std::vector<g::Capability*> out{b.hunter.get(),b.squad.get(),b.quest.get(),b.follower.get()};
        if(b.pirate){out.push_back(b.crew.get());out.push_back(b.pirate.get());}
        return out;
    }
    template<class F> auto with(Bot& b,F&& f){
        const c::SessionIdentity id{"bot"+std::to_string(b.role),"qa",int(b.role),2,3};
        const c::CoreStateView view{id,&b.receiver.world,now,false};const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[](const c::ProtocolRequest&,const std::string&){return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){b.sent.push_back({command,s::Bytes(body.begin(),body.end())});return true;};
        c::GameIo io{view,budget,b.receiver,schema,now,start,finish,send};
        auto* old=std::cout.rdbuf(b.log.rdbuf());
        try{if constexpr(std::is_void_v<decltype(f(io))>){f(io);std::cout.rdbuf(old);}else{auto r=f(io);std::cout.rdbuf(old);return r;}}
        catch(...){std::cout.rdbuf(old);throw;}
    }
    void show(Bot& b,const s::Frame& frame,const ktmcore::session::WorldEvent& ev={}){with(b,[&](c::GameIo& io){for(auto* x:all(b))x->observe(frame,ev,io);});}
    void message(Bot& b,int command,std::string_view name,s::Object values){
        auto body=s::encode_message(schema,name,values);check(bool(body),"gói server thử");s::Frame frame{command,std::move(*body)};
        const auto ev=b.receiver.world.receive(frame,schema,true,I(now));show(b,frame,ev);
    }
    Bot& bot(I role){return **std::ranges::find_if(bots,[&](const auto& b){return b->role==role;});}
    Spot at(const Bot& b)const{return b.mover.at();}
    // Bảng đội gửi cho mọi người trong đội.
    void roster(){
        for(auto& b:bots){
            auto& t=b->receiver.world.team;
            if(std::ranges::find(members,b->role)==members.end()){if(t.id()>=0)t.clear();continue;}
            std::vector<ktmcore::protocol::Person> rows;
            for(I id:members){const auto& x=bot(id);const auto& r=x.receiver.world.character.role;
                rows.push_back({id,"P"+std::to_string(id),r.number(5),kMap,r.number(13),r.number(14),r.number(16),100,0,3});}
            t.load(team,leader,rows,false,b->role);
        }
    }
    void team_command(Bot& b,const s::Frame& f){
        const std::string body(f.body.begin(),f.body.end());
        if(f.command==50017)++teams;
        if(f.command==50017&&team<0){team=5;leader=b.role;members={b.role};}
        else if(f.command==50016){const std::string text="5:"+std::to_string(b.role)+":P"+std::to_string(b.role);
            show(bot(std::stoll(body)),{50016,s::Bytes(text.begin(),text.end())});}
        else if(f.command==50018)members.push_back(b.role);
        else if(f.command==50022){leader=std::stoll(body);++promotes;if(hits.empty())first_promotes=promotes;}
        else if(f.command==50025&&leave_lag&&!b.leaves_at){b.leaves_at=now+leave_lag;return;}   // server xử lý việc rời đội chậm hơn một nhịp
        else if(f.command==50025){b.leaves_at=0;std::erase(members,b.role);if(members.empty())team=leader=-1;else if(leader==b.role)leader=members.front();}
        else return;
        roster();for(auto& x:bots)show(*x,{f.command==50016?0:f.command,{}});
    }
    void strike(Bot& b,const s::Frame& f){
        const auto row=s::decode_message(schema,"c2_g_use_skill",f.body,{1});check(bool(row),"gói đánh");
        I target=0;for(const auto& [tag,v]:*row)if(tag==3)target=std::get<I>(v.data);
        auto& x=mobs.at(target);const bool was=x.hp>0;const auto own=powers.find(b.role);const double hurt=std::min(own==powers.end()?power:own->second,x.hp);
        const Spot from=at(b);const int facing=ktmcore::gameplay::Motion::heading({float(x.at.x-from.x),float(x.at.y-from.y)});
        for(auto& o:bots)if(o.get()!=&b&&gap(at(*o),from)<=780)message(*o,45010,"g2_c_use_skill",{{1,{b.role}},{2,{I(facing)}},{3,{I(1)}},{4,{I(from.x)}},{5,{I(from.y)}}});
        x.hp-=hurt;for(auto& [id,o]:mobs)if(id!=target&&o.hp>1&&gap(o.at,x.at)<=250)o.hp=std::max(1.0,o.hp-hurt*splash);
        hits.push_back({now,b.role,target,hurt});
        world();
        message(b,45009,"g2_c_use_skill_result",{{1,{I(19)}}});
        message(b,45014,"skill_result",{{1,{b.role}},{2,{target}},{3,{I(hurt>0?4:1)}},{4,{I(hurt)}},{5,{I(x.hp)}}});
        if(!was||x.hp>0)return;
        x.dead_at=now;
        for(auto& other:bots)if(x.code==kPirate&&other->hunted==0&&(other->role==b.role||(std::ranges::count(members,b.role)&&std::ranges::count(members,other->role)))&&
            gap(at(*other),x.at)<=2000){other->hunted=1;task(*other,{77,kPirateTask,1,0,0});}
        for(auto& other:bots){   // MonsterDeadHelper: người đánh đòn cuối và đồng đội trong 2000 đang giữ nhiệm vụ
            const bool mate=other->role==b.role||(std::ranges::count(members,b.role)&&std::ranges::count(members,other->role));
            if(!mate||!other->has_quest||other->progress||x.code!=(other->task==kTask?kBoss:kNext)||gap(at(*other),x.at)>2000)continue;
            credit(*other);
        }
    }
    void credit(Bot& b){
        b.progress=1;ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,b.task,1,0,0};show(b,{139,{}},ev);
    }
    void task(Bot& b,std::vector<std::int32_t> row){ktmcore::session::WorldEvent ev;ev.task=std::move(row);show(b,{139,{}},ev);}
    void give(Bot& b,I db,int id){ktmcore::session::WorldEvent ev;ev.task=s::Object{{1,{db}},{2,{I(id)}},{3,{I(0)}}};show(b,{125,{}},ev);}
    void menu(Bot& b,I npc,const std::vector<int>& choices,const std::string& words={},const std::string& param={}){
        s::Object options,params;for(int x:choices)options.push_back({x,{std::string("lựa chọn")}});
        if(!param.empty())params.push_back({choices.front(),{param}});
        message(b,50005,"g2_c_lua_npcdialog",{{1,{I(11)}},{2,{npc}},{3,{words}},{4,{options}},{7,{params}}});
    }
    // Bấm NPC (50004) và chọn trong hội thoại (50006). Server chỉ làm đúng điều bot bấm.
    void converse(Bot& b,const s::Frame& f){
        if(f.command==50004){
            const auto npc=std::stoll(std::string(f.body.begin(),f.body.end()));b.talk=0;
            const Spot stand=npc==kMainNpc?Spot{300,500}:Spot{500,500};if(gap(at(b),stand)>100)return;
            b.talk=int(npc);b.stage=1;
            if(npc==kPirateNpc)return menu(b,npc,{b.hunted<0?1:b.hunted?2:3,5,4},"Tổng số lượt còn lại "+std::to_string(b.left)+" nhiệm vụ<br>");
            if(b.has_quest&&b.progress)menu(b,npc,{b.task},"trả",("END|STEP1"));
            return;
        }
        if(f.command!=50006||!b.talk)return;
        const auto row=s::decode_message(schema,"c2_g_lua_npcdialog",f.body);check(bool(row),"gói trả lời hội thoại");
        I choice=0;for(const auto& [tag,v]:*row)if(tag==3)choice=std::get<I>(v.data);
        const int npc=std::exchange(b.talk,0);
        if(npc==kMainNpc){
            if(choice!=b.task||!b.has_quest||!b.progress)return;
            if(b.stage==1){b.talk=npc;b.stage=2;return menu(b,npc,{b.task},"nhận thưởng");}
            b.has_quest=false;++b.turned;ktmcore::session::WorldEvent xp;xp.changes.gains.push_back({ktmcore::state::Gain::experience,1000});
            show(b,{0,{}},xp);return task(b,{33,b.task,-2,0,0});
        }
        if(choice==2&&b.hunted==1){b.hunted=-1;--b.left;return task(b,{77,kPirateTask,-2,0,0});}
        if(choice==3&&b.hunted==0){b.hunted=-1;--b.left;return task(b,{77,kPirateTask,-1,0,0});}
        if(choice!=1)return;
        std::vector<Bot*> all;for(auto& x:bots)if(x.get()==&b||(std::ranges::count(members,b.role)&&std::ranges::count(members,x->role)))all.push_back(x.get());
        if(std::ranges::any_of(all,[](const Bot* x){return x->hunted>=0||x->left<=0;}))return;   // một người hỏng thì không ai nhận
        for(auto* x:all){x->hunted=0;give(*x,77,kPirateTask);}
    }
    // Trả nhiệm vụ đầu và nhận nhiệm vụ kế ngay khi tới NPC, bỏ phần hội thoại.
    void npc(Bot& b){
        if(talks||!b.has_quest||!b.progress||b.task!=kTask||gap(at(b),{300,500})>20)return;
        ktmcore::session::WorldEvent done,next;done.task=std::vector<std::int32_t>{33,kTask,-2,0,0};show(b,{139,{}},done);
        b.task=kTask+1;b.progress=0;next.task=s::Object{{1,{I(33)}},{2,{I(kTask+1)}},{3,{I(0)}}};show(b,{125,{}},next);
    }
    void gone(I id){mobs.erase(id);for(auto& b:bots)b->receiver.world.population.monsters.erase(id);}
    void world(){
        for(auto& b:bots){
            auto& w=b->receiver.world;const Spot me=at(*b);auto& seen=w.population.monsters;
            if(talks&&w.population.residents.empty()){
                w.population.residents[kMainNpc]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{kMainNpc}},{2,{I(18)}},{5,{I(300)}},{6,{I(500)}}});
                w.population.residents[kPirateNpc]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{kPirateNpc}},{2,{I(2994)}},{5,{I(500)}},{6,{I(500)}}});
            }
            for(const auto& [id,x]:mobs){
                if(gap(me,x.at)>780){seen.erase(id);continue;}   // xác thì vẫn thấy, máu 0
                if(!seen.contains(id))seen[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(x.at.x)}},{7,{I(x.at.y)}},{9,{I(x.hp)}},{10,{I(x.full)}},
                    {11,{I(x.code)}},{12,{I(2)}}});
                seen[id]->set(9,I(x.hp));
            }
            for(auto& o:bots)if(o!=b){
                const Spot p=at(*o);if(gap(me,p)>780){w.character.peers.erase(o->role);continue;}
                const bool mate=std::ranges::count(members,o->role)>0;const auto& r=o->receiver.world.character.role;
                auto& peer=w.character.peers[o->role];Spot old=p;if(peer)old={double(peer->number(13)),double(peer->number(14))};   // đứng yên từ lúc vào tầm nhìn
                peer=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{o->role}},{2,{"P"+std::to_string(o->role)}},{5,{r.number(5)}},{12,{I(kMap)}},
                    {13,{I(old.x)}},{14,{I(old.y)}},{16,{r.number(16)}},{17,{I(100)}},{34,{mate?team:I(-1)}},{35,{mate?leader:I(-1)}}});
            }
        }
    }
    std::uint64_t leave_lag=0;
    bool respawn=false;std::uint64_t listed=0;int first_promotes=0;   // số lần nhường trước đòn đầu tiên của đội
    void step(std::uint64_t ms=50){
        now+=ms;
        if(respawn)for(auto& [id,x]:mobs)if(x.hp<=0&&x.dead_at&&now-x.dead_at>=20000){x.hp=x.full;x.dead_at=0;}
        world();for(auto& b:bots)npc(*b);
        for(auto& b:bots)if(b->leaves_at&&now>=b->leaves_at)team_command(*b,{50025,{}});
        if(team>=0&&now-listed>=5000){listed=now;roster();}   // 50023 mỗi 5 giây
        for(auto& p:bots){
            auto& b=*p;show(b,{0,{}});
            const auto r=with(b,[&](c::GameIo& io){
                g::PowerState full;full.mark=strong();full.maxed=full.can_measure=true;full.rate=b.hunter->usual_rate();b.quest->set_power(full);
                if(const bool escorted=std::exchange(b.escorting,false);b.follower->status().busy&&!escorted)
                    if(const auto x=b.follower->tick(io);x!=c::TickResult::idle)return x;
                if(b.pirate)return choose(b,io);
                b.quest->set_active(b.quest->ready(io));return b.quest->tick(io);   // không có việc nào thì bộ não vẫn tick chính tuyến ở trạng thái tắt
            });
            check(r!=c::TickResult::failed,"bot "+std::to_string(b.role)+" dừng hẳn: "+b.quest->status().reason+"\n"+state());
            for(;b.served<b.sent.size();++b.served){
                const auto f=b.sent[b.served];
                if(f.command==45009)strike(b,f);else{team_command(b,f);converse(b,f);}
            }
        }
        if(each)each();
    }
    // Thứ tự của bộ não (brain.cpp; ca riêng ở boss_party_test.cpp): việc đang bận làm nốt, có hẹn thì đi trước (cái đang chạy được giữ), rồi
    // activity_order: chính tuyến, Nghĩa Quân (army: sẵn sàng, bot đứng yên làm việc đó), Hải Tặc.
    c::TickResult choose(Bot& b,c::GameIo& io){
        g::Activity *main=b.quest.get(),*pirate=b.pirate.get();
        if(!b.doing||!b.doing->status().busy){
            if(!(b.doing&&b.doing->meeting(io)))b.doing=main->meeting(io)?main:pirate->meeting(io)?pirate:main->ready(io)?main:army?nullptr:pirate->ready(io)?pirate:nullptr;
        }
        main->set_active(b.doing==main);pirate->set_active(b.doing==pirate);
        for(auto* a:{main,pirate})if(a!=b.doing&&a->status().busy)return a->tick(io);
        return (b.doing?b.doing:main)->tick(io);
    }
    template<class F> bool until(F&& done,double seconds,std::uint64_t ms=50){
        for(const auto from=now;!done()&&double(now-from)<seconds*1000;)step(ms);
        return done();
    }
    int count(const std::string& what)const{int n=0;for(const auto& b:bots)n+=b->count(what);return n;}
    // Hạ ba con quái thường để có số đo sức riêng, như bot đã chơi một lúc.
    void practice(I role,std::uint64_t least=0){
        auto& b=bot(role);for(I id:{951,952,953})mobs[id]={{1300,900},8000,8000,kTrash};
        for(const auto from=now;now-from<120000&&(b.hunter->usual_rate()<=0||now-from<least);){
            for(I id:{951,952,953})if(auto& x=mobs[id];x.hp<=0&&now-x.dead_at>3000)x.hp=x.full;
            now+=50;world();show(b,{0,{}});with(b,[&](c::GameIo& io){(void)b.hunter->hunt({kMap,kTrash,0,0,0,"0"});return b.hunter->tick(io);});
            for(;b.served<b.sent.size();++b.served)if(b.sent[b.served].command==45009)strike(b,b.sent[b.served]);
        }
        b.hunter->stop();for(I id:{951,952,953})mobs.erase(id);for(auto& x:bots)for(I id:{951,952,953})x->receiver.world.population.monsters.erase(id);
        hits.clear();check(b.hunter->usual_rate()>0,"có số đo sức riêng: "+b.log.str());
    }
    // Đánh một mình tới khi để trùm lại; trùm giữ nguyên máu đã mất.
    void alone(I role){
        auto& b=bot(role);must(until([&]{return b.count("main-power=SHELVE")>0;},200),"đánh một mình quá sức");
        hits.clear();
    }
    // Tới giờ hẹn, gom đủ mọi bot, đội trưởng tới cạnh trùm.
    void gather(){
        now=30*minute;must(until([&]{return count("main-party=SQUAD")==int(bots.size());},11*60,250),"gom đội");
        must(until([&]{return leader>0&&gap(at(bot(leader)),{1500,500})<=400;},60),"đội trưởng tới trùm");
    }
    void must(bool ok,const std::string& why)const{check(ok,ok?why:why+"\n"+state());}   // state() tính sau khi điều kiện đã chạy xong
    std::string state()const{
        std::ostringstream o;o<<"  lúc "<<now/1000<<" s, đội trưởng "<<leader;
        for(const auto& [id,x]:mobs)o<<", trùm "<<id<<" máu "<<x.hp;
        for(const auto& b:bots){
            o<<"\n  bot "<<b->role<<" ("<<int(at(*b).x)<<","<<int(at(*b).y)<<"): "<<b->quest->status().reason;int lines=0;
            std::istringstream log(b->log.str());for(std::string line;std::getline(log,line)&&lines<40;)if(line.find("main-party=")==0||line.find("main-power=")==0||line.find("squad=")==0||line.find("pirate=")==0){o<<"\n    "<<line;++lines;}
        }
        return o.str();
    }
};
// Cả đội đánh đúng một con, đội trưởng ra đòn trước, mọi người đều đánh.
static I one_target(const Server& w,std::size_t fighters){
    check(!w.hits.empty(),"có đánh\n"+w.state());std::map<I,int> bots,targets;
    for(const auto& h:w.hits){++bots[h.bot];++targets[h.target];}
    std::string who;for(const auto& [id,n]:bots)who+=" bot "+std::to_string(id)+"="+std::to_string(n);for(const auto& [id,n]:targets)who+=" trùm "+std::to_string(id)+"="+std::to_string(n);
    check(targets.size()==1,"cả đội đánh một con:"+who+"\n"+w.state());check(bots.size()==fighters,"ai cũng đánh:"+who+"\n"+w.state());
    return w.hits.front().target;
}
static void damaged_boss(){   // Trùm còn máu dở từ lúc đánh một mình: đội trưởng ra đòn trước, cả đội hạ được trong 2 phút.
    Server w;w.mobs[901]={{1500,500},142200,142200};w.add(17,true,{1300,500});w.alone(17);
    const double left=w.mobs[901].hp;check(left<142200&&left>100000,"trùm mất máu dở và không hồi");
    w.add(18,false,{520,500});w.add(19,false,{480,500});w.gather();
    // Dòng cho dashboard lúc gom: trùm nào, có mấy người, cần mấy; mỗi lần đổi số người ghi một dòng.
    {const auto& me=w.bot(17);const auto log=me.log.str();
     check(me.count("main-party=SEEK task=390 monster=1220 need=")==3&&log.find(" have=1 ")<log.find(" have=2 ")&&log.find(" have=2 ")<log.find(" have=3 ")
           &&log.find(" have=3 ")<log.find("main-party=SQUAD size=3"),"SEEK theo số người\n"+w.state());}
    w.must(w.until([&]{return w.mobs[901].hp<=0;},300),"hạ được trùm");for(int i=0;i<100;++i)w.step();
    const auto from=w.hits.front().at,took=w.hits.back().at-from;
    check(w.hits.front().bot==17,"đội trưởng ra đòn trước\n"+w.state());check(took<=132000,"trong 2 phút, lố tối đa 10 %");(void)one_target(w,3);
    check(w.count("main-party=START")==3&&w.promotes<=3,"mỗi bot vào một trận, nhường nhiều nhất một vòng\n"+w.state());
    check(w.count("main-party=WIN")==3&&w.bot(17).progress==1,"cả ba biết là thắng\n"+w.state());
    // took-ms và rate là của cả trận.
    const auto text=w.bot(17).log.str();const auto line=text.substr(text.find("main-party=WIN"));
    const auto number=[&](const std::string& key){return std::stod(line.substr(line.find(key)+key.size()));};
    const double real=left*1000/double(took);
    check(std::abs(number("took-ms=")-double(took))<5000&&std::abs(number(" rate=")-real)<real*0.2,"số đo trận: "+line.substr(0,line.find('\n'))+", thật "+std::to_string(real));
}
static void two_bosses(){   // Hai con cùng mã, đều còn máu dở. Một bot tới từ phía con kia: vẫn đánh con của đội trưởng.
    Server w;w.mobs[901]={{1500,500},120000,142200};w.mobs[902]={{1500,620},118000,142200};w.add(17,true,{1300,500});w.alone(17);
    w.add(18,false,{520,500});w.add(19,false,{480,500});w.gather();w.bot(19).mover.put({1500,800});
    w.must(w.until([&]{return w.count("main-party=WIN")==3;},300),"hạ được trùm");(void)one_target(w,3);
}
static void too_weak(bool leader_stuck){   // Cả đội không kịp 2 phút: mỗi bot đánh một trận, thua, tan sau hai vòng.
    Server w;w.power=120;w.mobs[901]={{1500,500},142200,142200};w.mobs[902]={{1500,620},130000,142200};
    const I stuck=leader_stuck?17:18;w.add(stuck,true,{1300,500});w.alone(stuck);
    w.add(leader_stuck?18:17,false,{520,500});w.add(19,false,{480,500});w.gather();
    w.must(w.until([&]{return w.members.empty();},600),"tan đội");for(int i=0;i<200;++i)w.step();
    check(w.count("main-party=START")==3&&w.count("main-party=LOSE")==3,"mỗi bot đánh một trận, thua một lần: START "+std::to_string(w.count("main-party=START"))+", LOSE "+
        std::to_string(w.count("main-party=LOSE"))+"\n"+w.state());
    check(w.promotes-w.first_promotes==6&&w.count("main-party=DISBAND")==3&&w.count("main-party=DISBAND reason=over")>=2,"thua xong nhường đúng hai vòng rồi cùng tan, thật "+std::to_string(w.promotes-w.first_promotes)+"\n"+w.state());
    check(w.hits.back().at-w.hits.front().at<=132000,"không đánh quá 2 phút");(void)one_target(w,3);
}
#ifdef KTMBOT_MEMORY_CRITERIA
constexpr bool kMemory=true;
#else
constexpr bool kMemory=false;   // contract trí nhớ qua lần khởi động lại chưa cài (KiemTheMobile#363)
#endif
// Cả đội vừa thua thì mọi bot khởi động lại: gặp lại đúng đội cũ, không ai mạnh lên, thì không đánh lại y như cũ.
static void remembered_loss(){
    if(!kMemory)return;
    std::map<I,std::string> saved;
    const auto setup=[](Server& w){w.power=120;w.mobs[901]={{1500,500},142200,142200};};
    const auto others=[](Server& w){w.add(18,false,{520,500});w.add(19,false,{480,500});};
    {
        Server w;setup(w);w.add(17,true,{1300,500});w.alone(17);others(w);w.gather();
        w.must(w.until([&]{return w.members.empty();},600),"tan đội");check(w.count("main-party=LOSE")>=1,"đội đã thua\n"+w.state());
        for(auto& b:w.bots)saved[b->role]=b->quest->memory();
    }
    for(const bool keep:{true,false}){
        Server w;setup(w);w.add(17,true,{1300,500});if(!keep)w.alone(17);
        others(w);if(keep)for(auto& b:w.bots)if(!saved[b->role].empty())w.must(w.with(*b,[&](c::GameIo& io){return b->quest->recall(saved[b->role],io);}),"đọc lại được");
        w.now=30*minute;w.must(w.until([&]{return w.count("main-party=SQUAD")==3;},11*60,250),"gom đội");
        w.must(w.until([&]{return w.members.empty();},600),"tan đội");
        if(keep)check(w.count("main-party=START")==0&&w.hits.empty(),"nhớ đã thua: không đánh lại y như cũ\n"+w.state());
        else check(w.count("main-party=START")>0,"đối chứng: không nhớ thì đánh lại\n"+w.state());
    }
}
static void lucky_credit(){   // Con cùng tên đứng cạnh chết vì đòn lan, đội trưởng đủ nhiệm vụ và đi trả khi con chính còn máu: đội mạnh, không phải thua (đo thật 27/12).
    Server w;w.mobs[901]={{1500,500},142200,142200};w.mobs[902]={{1500,620},142200,142200};w.add(17,true,{1300,500});w.alone(17);w.power=500;
    w.add(18,false,{520,500});w.add(19,false,{480,500});w.gather();
    w.must(w.until([&]{return w.count("main-party=START")==3;},60),"cả ba vào trận");
    const I main=w.hits.front().target;
    w.must(w.until([&]{return w.mobs[main].hp<60000;},120),"đang hạ kịp");
    for(auto& [id,x]:w.mobs)if(id!=main)x.hp=0;
    auto& lead=w.bot(17);w.credit(lead);
    w.must(w.until([&]{return w.members.empty();},300),"tan đội");
    check(w.bot(17).count("main-party=WIN")==1,"đội trưởng thắng\n"+w.state());
    check(w.count("main-party=LOSE")==0,"không ai nhớ nhầm là đội đã thua\n"+w.state());
}
// Đòn lan làm trùm kế bên mất máu; đội trưởng đi trả nhiệm vụ rồi dẫn đánh trùm kế; trùm cũ sống lại sau 20 giây ngay cạnh. Thành viên chỉ đánh con đội trưởng
// đang đánh: không tự mở trận khi đội trưởng đi vắng, không quay lại trùm cũ.
static void next_boss(){
    Server w;w.splash=0.05;w.respawn=true;w.mobs[901]={{1500,500},142200,142200};w.mobs[903]={{1500,700},73375,73375,kNext};w.add(17,true,{1300,500});w.practice(17);w.alone(17);
    w.add(18,false,{520,500});w.add(19,false,{480,500});w.gather();
    auto& lead=w.bot(17);
    w.must(w.until([&]{return lead.count("main-party=WIN task=390")==1;},300),"hạ được trùm đầu");
    const auto from=w.hits.size();
    w.must(w.until([&]{return lead.count("main-party=START task=391")==1;},120),"đội trưởng dẫn đi đánh trùm kế");
    for(auto i=from;i<w.hits.size();++i)check(w.hits[i].hurt<=0||w.hits[i].bot==17||w.hits[i].at<w.hits[from].at+2000,"đội trưởng chưa đánh thì thành viên không đánh con nào\n"+w.state());
    w.must(w.until([&]{return lead.count("main-party=WIN task=391")+lead.count("main-party=LOSE")==1;},200),"xong trận với trùm kế");
    check(w.count("main-party=LOSE")==0&&w.count("main-party=START task=390")==3&&w.count("main-party=START task=391")==3,"cả đội đánh mỗi trùm đúng một trận\n"+w.state());
}
// Đội trưởng đủ nhiệm vụ khi con chính còn nhiều máu (con cùng tên chết vì đòn lan) và dẫn đi trùm kế: thành viên bỏ con cũ, vào đánh cùng.
static void follow_the_leader(){
    Server w;w.power=500;w.mobs[901]={{1500,500},142200,142200};w.data->next.areas={{{1500,1150},100,1}};w.mobs[903]={{1500,1150},73375,73375,kNext};
    w.add(17,true,{1300,500});w.practice(17);w.alone(17);w.mobs[901].hp=100000;
    w.add(18,false,{520,500});w.add(19,false,{480,500});w.gather();
    w.must(w.until([&]{return w.count("main-party=START")==3;},60),"cả ba vào trận");
    auto& lead=w.bot(17);w.credit(lead);
    w.must(w.until([&]{return lead.count("main-party=START task=391")==1;},120),"đội trưởng đánh trùm kế");const auto at=w.now;
    w.must(w.until([&]{std::map<I,I> last;for(const auto& h:w.hits)if(h.at>at)last[h.bot]=h.target;return last.size()==3&&std::ranges::all_of(last,[](const auto& x){return x.second==903;});},20),
        "cả đội sang đánh cùng đội trưởng");
    w.must(w.until([&]{return lead.count("main-party=WIN task=391")==1;},120),"hạ được trùm kế");check(w.count("main-party=LOSE")==0,"không ai thua\n"+w.state());
}
// Lời mời tới lúc bot đi giúp còn đang đi: tới nơi thì vào đội đó, dù mình có ID nhỏ nhất và đang thấy một người chưa có đội.
static void one_squad(){
    Server w;w.mobs[901]={{1500,500},142200,142200};w.add(18,true,{1300,500});w.alone(18);
    w.add(20,false,{520,500});w.now=30*minute;w.must(w.until([&]{return w.members.size()==2;},8*60,250),"hai người vào đội");
    w.now=std::max(w.now,36*minute);w.add(16,false,{1400,500});w.add(21,false,{1410,500});
    w.must(w.until([&]{return w.members.size()==4;},3*60),"cả bốn vào một đội");
    check(w.teams==1,"không ai lập đội thứ hai\n"+w.state());
}
// Hai bot cùng giữ một nhiệm vụ trùm: đội hạ một lần, server tính cho cả hai, cả hai tự trả trong lúc đội còn nguyên, không ai phải đánh lại.
static void same_quest(){
    Server w;w.talks=true;w.mobs[901]={{1500,500},142200,142200};
    w.add(17,true,{1300,500});w.practice(17);w.alone(17);w.add(18,true,{1300,500});w.practice(18);w.alone(18);
    w.add(19,false,{480,500});w.gather();
    auto &one=w.bot(17),&two=w.bot(18);
    w.must(w.until([&]{return one.progress&&two.progress;},300),"hạ trùm, cả hai được tính");
    (void)one_target(w,3);check(w.hits.back().at-w.hits.front().at<=132000,"trong 2 phút");
    check(one.count("main-party=WIN task=390")==1&&two.count("main-party=WIN task=390")==1,"cả hai biết nhiệm vụ của mình xong\n"+w.state());
    check(!one.turned&&!two.turned,"chưa ai trả");const auto lead=w.leader;const auto hits=w.hits.size();const int promotes=w.promotes;
    w.must(w.until([&]{return one.turned&&two.turned;},60),"cả hai tự trả nhiệm vụ");
    check(w.members.size()==3&&w.leader==lead&&w.promotes==promotes,"trả trong lúc đi cùng đội, không chờ tới lượt làm đội trưởng\n"+w.state());
    check(w.hits.size()<=hits+3&&one.turned==1&&two.turned==1,"một trận cho cả hai\n"+w.state());
}
// Bật cả hai loại đội. Giờ hẹn Hải Tặc mở lúc đội hạ trùm còn đi, rồi giờ hẹn hạ trùm mở lúc đội Hải Tặc còn đi: không ai bỏ đội đang đi, không đội nào
// có người của loại kia.
static void with_pirates(){
    Server w;w.talks=w.pirates=true;w.now=45*minute+1000;w.data->second.min_level=100;w.mobs[901]={{1500,500},142200,142200};w.mobs[904]={{500,3500},40000,40000,kPirate};
    w.add(18,false,{520,500});w.practice(18,70000);w.add(19,false,{480,500});w.practice(19,70000);w.add(17,true,{1300,500});w.practice(17,70000);w.alone(17);
    check(w.now<50*minute,"chuẩn bị xong trước giờ hẹn hạ trùm");w.gone(901);
    int boss=0,pirate=0;   // số nhịp có đội mỗi loại
    w.each=[&]{
        int a=0,b=0;
        for(auto& x:w.bots)w.with(*x,[&](c::GameIo& io){
            const bool main=x->squad->view(io).in_team,crew=x->crew->view(io).in_team;a+=main;b+=crew;
            if(crew)check(!x->quest->meeting(io)&&!x->quest->ready(io),"đang ở đội Hải Tặc: không có hẹn hạ trùm");
            if(main)check(!x->pirate->ready(io),"đang ở đội hạ trùm: Hải Tặc không sẵn sàng");
        });
        if(a&&b)check(false,"một đội có người của cả hai loại\n"+w.state());
        boss+=a>0;pirate+=b>0;
    };
    w.now=50*minute;w.must(w.until([&]{return w.count("main-party=SQUAD")==3;},6*60,250),"giờ hẹn hạ trùm: cả ba vào một đội");
    w.must(!w.until([&]{return w.members.size()!=3;},59*60-double(w.now)/1000,250),"chờ trùm");
    w.mobs[901]={{1500,500},120000,142200};
    w.must(!w.until([&]{return w.members.size()!=3;},60.5*60-double(w.now)/1000),"giờ hẹn Hải Tặc mở (phút 60): đội hạ trùm đi tiếp");
    check(w.count("main-party=START")==3&&w.count("pirate=SEEK")==0&&pirate==0,"không ai đi gom đội Hải Tặc\n"+w.state());
    w.must(w.until([&]{return w.bot(17).turned==1&&w.members.empty();},240,100),"hạ trùm, trả nhiệm vụ, tan đội");
    check(w.count("main-party=WIN")==3&&w.now<65*minute,"cả ba thắng, còn giờ hẹn Hải Tặc\n"+w.state());
    const int trips=w.count("main-party=SQUAD");boss=0;w.gone(901);w.respawn=true;
    w.must(w.until([&]{return w.count("pirate=SQUAD size=3")==3;},300,250),"cũng ba bot đó lập đội Hải Tặc");
    w.must(!w.until([&]{return w.members.size()!=3;},73*60-double(w.now)/1000,250),"giờ hẹn hạ trùm mở (phút 70): đội Hải Tặc đi tiếp");
    check(w.count("main-party=SQUAD")==trips&&boss==0&&pirate>0,"không ai sang đội hạ trùm\n"+w.state());
    w.must(std::ranges::all_of(w.bots,[](const auto& b){return b->count("pirate=PASS")>=2;}),"đội Hải Tặc hạ và trả được nhiệm vụ");
}
// Dựng lại 21:17–21:26 ngày 28/12/2026 trên QA 175 (KiemTheMobile#363): đội Hải Tặc đang đánh dở thì Nghĩa Quân, đứng trước trong activity_order, sẵn sàng lại.
static void army_waits(){
    Server w;w.talks=w.pirates=true;w.now=56*minute;w.data->second.min_level=100;w.mobs[904]={{500,3500},40000,40000,kPirate};
    w.add(17,false,{500,520});w.practice(17,70000);w.add(18,false,{520,500});w.practice(18,70000);w.add(19,false,{480,500});w.practice(19,70000);
    w.now=std::max(w.now,60*minute);
    w.must(w.until([&]{return w.count("pirate=SQUAD size=3")==3;},310,250),"lập đội Hải Tặc");
    w.must(w.until([&]{return w.mobs[904].hp<30000;},300),"đang đánh dở");
    w.army=true;
    w.must(w.until([&]{return w.count("pirate=PASS")==3;},300),"cả ba cùng hạ và trả nhiệm vụ dù Nghĩa Quân sẵn sàng giữa trận");
    check(w.count("pirate=DISBAND")==0&&w.count("pirate=STOLEN")==0&&w.count("pirate=LOSE")==0,"không ai bỏ đội\n"+w.state());
}
// Phần KTMBOT_PIRATE_RULES_CRITERIA mà AGENTS.md nhắc tới: nay luôn chạy.
// Đứng ngay cạnh trùm nhưng còn đang đánh con quái khác: chưa có mặt, đội trưởng chờ (contract KiemTheMobile#318).
static void busy_member(){
    Server w;w.mobs[901]={{1500,500},142200,142200};w.mobs[903]={{1300,900},1000000,1000000,kTrash};
    w.add(17,true,{1300,500});w.practice(17);w.alone(17);w.mobs[901].hp=w.mobs[901].full;w.add(18,false,{520,500});w.add(19,false,{480,500});
    // Bot 19 ra chiêu vào con quái mỗi giây; trạng thái bot không quan trọng, đội trưởng chỉ thấy gói server gửi.
    bool busy=true;std::uint64_t last=0;
    w.each=[&]{
        if(!busy||w.now-last<1000)return;
        last=w.now;const Spot from=w.at(w.bot(19));auto& x=w.mobs.at(903);
        const int facing=ktmcore::gameplay::Motion::heading({float(x.at.x-from.x),float(x.at.y-from.y)});x.hp-=100;
        for(auto& o:w.bots)if(o->role!=19&&gap(w.at(*o),from)<=780)
            w.message(*o,45010,"g2_c_use_skill",{{1,{I(19)}},{2,{I(facing)}},{3,{I(1)}},{4,{I(from.x)}},{5,{I(from.y)}}});
    };
    w.gather();const auto at_boss=[&]{return gap(w.at(w.bot(19)),{1500,500})<=800;};
    w.must(w.until(at_boss,60),"bot 19 tới cạnh trùm");
    (void)w.until([]{return false;},60);
    check(at_boss()&&std::ranges::none_of(w.hits,[](const Hit& h){return h.target==901;}),"một người còn bận: đội trưởng chờ\n"+w.state());
    busy=false;w.must(w.until([&]{return std::ranges::any_of(w.hits,[](const Hit& h){return h.target==901;});},40),"người đó xong thì đánh");
}
// Dựng lại ngày 29/12/2026 trên QA 175 (KiemTheMobile#363): các bot giữ nhiệm vụ Hải Tặc từ trước, tới giờ hẹn để nhận chung.
static void hold(Server& w,I role,int left){
    auto& b=w.bot(role);b.left=left;b.hunted=0;w.give(b,77,kPirateTask);
}
static void heart(Server& w,I server_ms){
    const s::Schema one{{"heart",{{"int","int","long","long"},{}}}};
    for(auto& b:w.bots){const auto body=s::encode_message(one,"heart",{{1,{b->role}},{2,{I(1)}},{3,{server_ms}},{4,{I(0)}}});check(bool(body),"gói nhịp tim");w.show(*b,{23,*body});}
}
// 10:17:50: ktb01d764f1 hủy nhiệm vụ cuối rồi mới thấy hết lượt, đội tan, ktt391b118 cũng mất một lượt.
static void last_turn(){
    Server w;w.talks=w.pirates=true;w.now=56*minute;w.data->second.min_level=100;w.data->sea.max_hp=30000;w.mobs[904]={{500,3500},40000,40000,kPirate};
    for(I id:{17,18,19}){w.add(id,false,{500.0+double(id-18)*20,500});w.practice(id,70000);}
    constexpr I day=86400000;heart(w,100*day);
    w.now=60*minute-1000;hold(w,17,1);hold(w,18,3);hold(w,19,3);auto& last=w.bot(17);
    w.must(w.until([&]{return w.count("pirate=PASS")==2;},900,100),"hai bot còn lượt vẫn lập đội, hạ và trả được");
    w.must(last.left==1&&last.hunted==0&&last.count("squad=")==0&&last.count("pirate=CANCEL")==0,"bot giữ lượt cuối không vào đội, không mất nhiệm vụ");
    w.must(last.count("kind=talk")==1,"chỉ hỏi NPC một lần");
    w.now=80*minute;w.until([]{return false;},60,250);w.must(last.count("kind=talk")==1,"giờ hẹn sau cùng ngày: không tới hỏi lại");
    for(auto& b:w.bots)b->left=6;heart(w,101*day+1);w.now=100*minute;
    w.must(w.until([&]{return last.count("pirate=SQUAD")==1;},310,250),"sang ngày: vào đội như thường");
}
// 08:17:49 và 11:17:49: ktt521c663 cần 2 người, đồng đội cần 4 (ở đây 3). Hết giờ gom, đồng đội rời ngay vì chưa đủ, ktt521c663 vẫn hủy nhiệm vụ rồi mới biết còn một mình.
static void teammate_leaves(){
    for(const I needy:{17,18}){
        Server w;w.talks=w.pirates=true;w.now=56*minute;w.leave_lag=600;w.data->second.min_level=100;w.data->sea.max_hp=40000;
        for(I id:{17,18}){w.add(id,false,{500.0+double(id-17)*20,500});w.power=id==needy?250:350;w.practice(id,70000);}
        const I keeper=35-needy;auto& b=w.bot(keeper);
        w.now=60*minute-1000;hold(w,keeper,3);
        if(kTeamRules){   // người cần đông hơn không bỏ về nữa: ai làm đội trưởng trước thì đội cũng đi
            w.mobs[904]={{500,3500},40000,40000,kPirate};
            w.must(w.until([&]{return w.count("pirate=PASS")==2;},900,50),"cả hai cùng hạ và trả nhiệm vụ");
            w.must(b.count("pirate=CANCEL")==1&&w.count("pirate=DISBAND reason=not-enough-people")==0,"chỉ mất lượt của nhiệm vụ cũ");
            continue;
        }
        w.must(w.until([&]{return w.count("pirate=DISBAND")==2;},330,50),"hết giờ gom, cả hai rời đội");
        w.must(b.count("pirate=SQUAD size=2")==1&&w.bot(needy).count("DISBAND reason=not-enough-people")==1,"một bot thấy đủ, một bot thấy thiếu");
        w.must(b.count("pirate=CANCEL")==0&&b.hunted==0&&b.left==3,"đội không còn đủ người: giữ nhiệm vụ và lượt");
    }
}
// 10:17:48: ktb01d764f1 cần 2 người, ktt391b118 cần 2, ktt6216719 và ktt521c663 cần 5. Bốn bot đã vào một đội rồi tan trong ba giây vì người yếu tự bỏ về.
// Chỉ một người thấy đủ là đội đi, dù người đó có làm đội trưởng từ đầu hay không. Không ai thấy đủ thì tan, không ai mất lượt.
static void uneven_team(){
    for(const I strong:{17,20,0}){
        Server w;w.talks=w.pirates=true;w.now=46*minute;w.data->second.min_level=100;w.data->sea.max_hp=65000;w.mobs[904]={{500,3500},65000,65000,kPirate};
        for(I id:{17,18,19,20}){w.powers[id]=id==strong?677:220;w.add(id,false,{500.0+double(id-17)*10,500});w.practice(id,70000);}
        w.now=60*minute-1000;for(I id:{17,18,19,20})hold(w,id,3);
        if(!strong){
            w.must(w.until([&]{return w.count("pirate=DISBAND")==4;},420,50),"không ai thấy đủ: tan");
            w.must(w.count("pirate=HANDOVER")==4,"mỗi người cầm đội trưởng một lượt");
            w.must(w.count("pirate=CANCEL")==0&&std::ranges::all_of(w.bots,[](const auto& b){return b->left==3&&b->hunted==0;}),"không ai mất lượt");
            continue;
        }
        w.must(w.until([&]{return w.count("pirate=PASS")==4;},1200,50),"cả bốn cùng hạ và trả nhiệm vụ");
        w.must(w.bot(strong).count("pirate=SEEK need=2")==1&&w.count("pirate=SEEK need=5")+w.count("pirate=SEEK need=6")==3,"một người cần 2, ba người cần 5 hoặc 6");
        w.must(w.count("pirate=HANDOVER")==int(strong-17)&&w.count("pirate=CANCEL")==4&&w.count("pirate=LOSE")==0,"nhường tới người mạnh, mỗi người chỉ mất lượt của nhiệm vụ cũ");
        w.must(w.count("pirate=DISBAND reason=too-few")==0&&w.count("pirate=DISBAND reason=not-enough-people")==0,"không ai bỏ về trước trận");
    }
}
// Hẹn hạ trùm: bot đang kẹt trùm cần chuyến đó (helping sai), bot còn lại chỉ đi giúp (helping đúng).
static void who_needs_it(){
    Server w;w.mobs[901]={{1500,500},142200,142200};w.add(17,true,{1300,500});w.alone(17);w.add(18,false,{520,500});w.step();w.now=36*minute;
    const auto ask=[&](I role){return w.with(w.bot(role),[&](c::GameIo& io){const auto& q=*w.bot(role).quest;return std::pair{q.meeting(io),q.helping(io)};});};
    w.must(ask(17)==std::pair{true,false},"kẹt trùm: hẹn của mình");w.must(ask(18)==std::pair{true,true},"không kẹt trùm: đi giúp");
    w.must(w.until([&]{return w.count("main-party=SQUAD")==2;},11*60,250),"vào đội");
    w.must(ask(17)==std::pair{true,false}&&ask(18)==std::pair{true,true},"đang đi: vẫn vậy");
}
int main(int argc,char** argv){
    if(argc<2){std::cerr<<"usage: boss_party_sim_test <repo>/config\n";return 2;}
    g_config=argv[1];int bad=0;
    const std::pair<const char*,std::function<void()>> cases[]={{"remembered_loss",remembered_loss},{"damaged_boss",damaged_boss},{"two_bosses",two_bosses},{"lucky_credit",lucky_credit},{"next_boss",next_boss},{"follow_the_leader",follow_the_leader},{"one_squad",one_squad},{"same_quest",same_quest},{"with_pirates",with_pirates},{"army_waits",army_waits},{"last_turn",last_turn},{"teammate_leaves",teammate_leaves},{"too_weak",[]{too_weak(true);}},{"too_weak_helper_leads",[]{too_weak(false);}},
        {"busy_member",busy_member},
    };
    std::vector<std::pair<const char*,std::function<void()>>> all(std::begin(cases),std::end(cases));
    if(kTeamRules){all.push_back({"uneven_team",uneven_team});all.push_back({"who_needs_it",who_needs_it});}
    for(const auto& [name,run]:all)
        try{run();}catch(const std::exception& e){++bad;std::cerr<<"boss-party-sim=FAIL "<<name<<": "<<e.what()<<"\n";}
    if(!bad)std::cout<<"boss-party-sim=PASS checks="<<checks<<"\n";
    return bad?1:0;
}
