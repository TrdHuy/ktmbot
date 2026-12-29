// Chính tuyến thật và Hunter thật khi bãi duy nhất bị một con quái khác chắn hết đòn (KiemTheMobile#276): trở ngại tạm thời, không phải
// quái quá sức. Bot thôi ra đòn, nhường lượt cho hoạt động khác, tự thử lại thưa dần, và làm xong nhiệm vụ khi con chắn đi khỏi.
// Mover, server và phần chọn hoạt động là bản giả. Đối số 1: thư mục config/ của repo.
#include "../combat/contract/combat.hpp"
#include "../quest/contract/quest.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
namespace g=ktmbot::gameplay;
namespace c=ktmbot::contracts;
namespace s=ktmcore::serialization;
namespace {
using I=std::int64_t;
unsigned checks=0;
void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
// Dữ liệu và thế giới giả chép từ harness của module con, vì test không include module khác.
struct Data final : c::GameData {
    std::string sha=std::string(64,'d');
    std::map<int,c::MapInfo> maps;std::vector<c::NpcSpot> npc_spots;std::vector<c::Gate> gate_list;
    std::vector<c::MonsterSpawn> monsters;std::optional<c::AttackSkill> attack=c::AttackSkill{1,200,0};
    std::map<int,c::QuestDef> quests;std::vector<int> chain;
    // B4: phái, kỹ năng, vật phẩm giả.
    std::vector<c::FactionDef> faction_list;std::map<int,c::SkillDef> skill_list;std::map<int,c::ItemDef> item_list;
    c::MapInfo& add_map(int id,int level=0){
        auto& m=maps[id];m.id=id;m.level=level;m.allow_attack=true;m.width=m.height=640;m.cols=m.rows=32;m.walkable.assign(32*32,1);return m;
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{std::vector<c::NpcSpot> o;for(auto& n:npc_spots)if(n.npc==npc)o.push_back(n);return o;}
    const std::vector<c::Gate>& gates()const override{return gate_list;}
    std::vector<c::MonsterSpawn> spawns(int m)const override{std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.monster==m)o.push_back(x);return o;}
    std::optional<int> seek_range(int)const override{return 600;}   // KiemTheMobile#322: như dữ liệu server
    std::vector<c::MonsterSpawn> map_spawns(int map)const override{std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.map==map)o.push_back(x);return o;}
    const c::AttackSkill* basic_attack()const override{return attack?&*attack:nullptr;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return chain;}
    std::vector<c::FactionDef> factions()const override{return faction_list;}
    const c::SkillDef* skill(int id)const override{auto it=skill_list.find(id);return it==skill_list.end()?nullptr:&it->second;}
    const c::ItemDef* item(int id)const override{auto it=item_list.find(id);return it==item_list.end()?nullptr:&it->second;}
};
struct World {
    ktmcore::session::Receiver receiver;
    s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<int> sent;
    std::vector<s::Frame> frames;   // gói đã gửi kèm thân gói
    std::uint64_t now=1000;
    // Ca biên nhận: nhật ký từ chối nhận ý định, gửi gói thất bại, trạng thái chờ đồng bộ lại; pha đã đóng của ý định.
    bool start_ok=true,send_ok=true,resync=false;
    std::vector<c::RequestPhase> finished;
    void bind(int map,int x,int y,s::List active={},I level=5,I faction=0){
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{4,{faction}},{5,{level}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(active)}},{28,{std::move(skills)}}});
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,resync};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest&,const std::string&){return start_ok;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){
            finished.push_back(o.phase);return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){
            if(!send_ok)return false;
            sent.push_back(command);frames.push_back({command,s::Bytes(body.begin(),body.end())});return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
};
struct MockClicks final : ktmbot::gameplay::ClickClock {
    unsigned notes=0;bool open=true;
    bool ready(std::uint64_t)const override{return open;}
    void note(std::uint64_t)override{++notes;}
};
constexpr I blocker=9001;constexpr int bolt=175,task=139,monster=2203;
struct Spot{double x=0,y=0;};
double gap(Spot a,Spot b){return std::hypot(a.x-b.x,a.y-b.y);}
std::filesystem::path g_config;
std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream o;o<<in.rdbuf();return o.str();}
std::shared_ptr<const c::BehaviorConfig> behavior(){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},{"bot:bot","bots/bot.json",R"({"build_branch":1})"}};
    auto r=c::merge_behavior(schema,layers);check(r.ok(),"config hành vi hợp lệ");return r.config;
}
struct Walker final : g::Mover {   // đi thẳng 240 đơn vị/giây
    World* w=nullptr;Spot to;bool walk=false,there=false,halt=false;std::uint64_t last=0;
    Spot at()const{const auto& r=w->receiver.world.character.role;return {double(r.number(13)),double(r.number(14))};}
    bool go(const g::MoveGoal& goal)override{to={double(goal.at.x),double(goal.at.y)};walk=true;there=false;last=w->now;return true;}
    void cancel()override{if(walk)halt=true;}
    bool walking()const override{return walk;}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo& io)override{
        if(halt||!walk){halt=walk=false;return c::TickResult::idle;}
        const auto from=at();const double left=gap(from,to),step=0.24*double(io.now_ms-last);last=io.now_ms;
        const Spot p=left<=step?to:Spot{from.x+(to.x-from.x)*step/left,from.y+(to.y-from.y)*step/left};
        auto& r=w->receiver.world.character.role;r.set(13,I(std::lround(p.x)));r.set(14,I(std::lround(p.y)));
        if(left<=step){walk=false;there=true;}
        return c::TickResult::working;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {walk||halt,""};}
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
    int faction()const override{return 10;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();auto& m=d->add_map(38,10);m.width=8000;m.height=7200;m.cols=m.rows=512;m.walkable.assign(512*512,1);
    d->monsters.push_back({38,monster,15,"Cường Tặc",true,{{{2715,3076},300,20}}});d->monsters.push_back({38,2204,15,"Sơn Tặc",true,{{{6000,6000},300,20}}});
    d->attack=c::AttackSkill{1,140,0};
    c::SkillDef k;k.id=bolt;k.type=5;k.damage=k.target_enemy=true;k.require_level=10;k.weapon_limit=13;k.range=520;k.max_level=20;d->skill_list[bolt]=k;
    c::FactionRoute blade;blade.id=1;blade.skills={bolt};c::FactionDef f;f.id=10;f.routes={blade};d->faction_list={f};
    c::ItemDef sword;sword.id=3001;sword.genre=1;sword.category=13;d->item_list[3001]=sword;
    c::QuestDef q;q.id=task;q.kind=0;q.min_level=1;q.accept_npc=q.finish_npc=3583;q.accept_map=q.finish_map=38;q.target=c::QuestTarget::kill_monster;
    q.target_map=38;q.target_id=monster;q.target_count=5;d->quests[task]=q;d->chain={task};return d;
}
struct Sim {
    Walker mover;NoBuyer buyer;NoBuilder builder;MockClicks clicks;World w;std::unique_ptr<g::Hunter> hunter;std::unique_ptr<g::Activity> quest;
    std::ostringstream out;std::streambuf* old;
    struct Shot{std::uint64_t at;bool hit;};std::vector<Shot> shots;std::size_t seen=0;I next=100,bullet=5000;int kills=0;
    std::uint64_t other=0,total=0;bool active=true,power=false;
    Sim(){
        auto schema=s::build_schema({{"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},{"skill_result","int int int int int",{}},
            {"g2_c_create_bullet","int int int int int int int int float bool float int",{}},{"g2_c_bullet_explode","int int int int float int",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;mover.w=&w;
        const auto d=data();hunter=g::combat::make_hunter(d,{mover});quest=g::quest::make_main_quest(d,{mover,*hunter,buyer,builder,clicks});
        hunter->set_behavior_config(behavior());quest->set_behavior_config(behavior());
        w.bind(38,2762,3049,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(task)}},{3,{I(0)}}}}},12,10);w.receiver.context.active=true;
        auto& role=w.receiver.world.character.role;std::erase_if(role.fields,[](const auto& f){return f.first==28;});
        role.fields.emplace_back(28,s::Value{s::List{s::Value{s::Object{{2,{I(bolt)}},{3,{I(1)}}}}}});
        check(w.receiver.world.goods.storage.replace(0,{{{1,{I(9001)}},{2,{I(3001)}},{3,{I(3)}},{4,{I(0)}},{7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"túi đồ thử");
        mob(blocker,{2796,3097},100000000,2204);
        for(int i=0;i<4;++i)spawn();
        old=std::cout.rdbuf(out.rdbuf());
    }
    ~Sim(){std::cout.rdbuf(old);}
    void mob(I id,Spot p,I hp,I code){
        w.receiver.world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(p.x)}},{7,{I(p.y)}},{9,{hp}},{11,{code}},{12,{I(2)}},{17,{I(0)}}});}
    void spawn(){const I id=++next;mob(id,{2600+double(id%4)*80,3300},300,monster);}
    ktmcore::state::Entity* get(I id){auto& all=w.receiver.world.population.monsters;const auto it=all.find(id);return it==all.end()?nullptr:it->second.get();}
    int count(const std::string& what)const{int n=0;const auto all=out.str();for(auto i=all.find(what);i!=all.npos;i=all.find(what,i+1))++n;return n;}
    void observe(int command,const s::Frame& frame,const ktmcore::session::WorldEvent& ev){
        (void)command;w.with([&](c::GameIo& io){hunter->observe(frame,ev,io);quest->observe(frame,ev,io);return 0;});}
    void message(int command,std::string_view name,s::Object values){
        auto body=s::encode_message(w.schema,name,values);check(bool(body),"gói server thử");
        s::Frame frame{command,std::move(*body)};const auto ev=w.receiver.world.receive(frame,w.schema,true,I(w.now));observe(command,frame,ev);}
    void serve(){
        while(seen<w.frames.size()){
            const auto frame=w.frames[seen++];if(frame.command!=45009)continue;
            auto row=s::decode_message(w.schema,"c2_g_use_skill",frame.body,{1});check(bool(row),"gói đánh");
            I target=0;for(auto& [tag,v]:*row)if(tag==3)target=std::get<I>(v.data);
            const I victim=get(blocker)?blocker:target;const auto from=mover.at();   // con chắn sát bot hứng mọi đòn
            shots.push_back({w.now,victim==target});w.now+=60;
            message(45009,"g2_c_use_skill_result",{{1,{I(19)}},{2,{I(from.x)}},{3,{I(from.y)}}});
            const I id=++bullet;
            message(45012,"g2_c_create_bullet",{{1,{id}},{2,{I(117)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{I(from.x)}},{6,{I(from.y)+100}},{7,{I(-1)}},
                {8,{I(600)}},{9,{100.0}},{10,{true}},{11,{0.0}},{12,{I(17)}}});
            message(45013,"g2_c_bullet_explode",{{1,{id}},{2,{I(117)}},{3,{I(from.x)}},{4,{I(from.y)}},{5,{0.0}},{6,{victim}}});
            auto* e=get(victim);const I damage=std::min<I>(100,e->number(9)),hp=e->number(9)-damage;w.now+=300;e->set(9,hp);
            message(45014,"skill_result",{{1,{I(17)}},{2,{victim}},{3,{I(4)}},{4,{damage}},{5,{hp}}});
            if(hp>0)continue;
            ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,task,++kills,0,0};observe(139,{139,{}},ev);
            w.receiver.world.population.monsters.erase(victim);spawn();
        }
    }
    void step(){   // như bộ não: đưa tình trạng sức mạnh, hỏi ready, tick hoạt động được chọn
        w.now+=50;total+=50;
        const bool ready=w.with([&](c::GameIo& io){
            const auto mark=hunter->power_mark(io);
            if(power)quest->set_power({mark,false,true,hunter->usual_rate(),false});   // đã nâng hết cỡ, không còn việc nào khác để đo
            return quest->ready(io);});
        if(!quest->status().busy)active=ready;
        quest->set_active(active);
        if(active)check(w.with([&](c::GameIo& io){return quest->tick(io);})!=c::TickResult::failed,"không dừng hẳn: "+quest->status().reason);
        else other+=50;
        serve();
        if(auto* e=get(blocker)){   // giữ bãi: bot vào bãi thì bám sát, ra xa thì về chỗ
            const auto at=mover.at();const Spot home{2796,3097},p=gap(at,home)<900?Spot{at.x+34,at.y+48}:home;
            e->set(6,I(std::lround(p.x)));e->set(7,I(std::lround(p.y)));
        }
    }
    void run(double seconds){for(const auto end=w.now+std::uint64_t(seconds*1000);w.now<end&&kills<5;)step();}
    std::vector<std::vector<Shot>> bouts()const{   // các đợt ra đòn, cách nhau hơn 60 giây
        std::vector<std::vector<Shot>> all;
        for(const auto& x:shots){if(all.empty()||x.at-all.back().back().at>60000)all.emplace_back();all.back().push_back(x);}return all;}
    std::string state()const{std::ostringstream o;o<<" | đòn="<<shots.size()<<" đợt="<<bouts().size()<<" hạ="<<kills<<" việc khác="<<other/1000<<"/"<<total/1000<<"s lý do="<<quest->status().reason;
        std::istringstream log(out.str());for(std::string line;std::getline(log,line);)if(line.find("STUCK")!=line.npos||line.find("REST")!=line.npos||line.find("PAUSE")!=line.npos||line.find("main-power")!=line.npos)o<<"\n  "<<line;
        return o.str();}
};
void comes_back(){   // Con chắn đi khỏi sau 4 phút, sức mạnh không đổi: bot tự quay lại và làm xong.
    Sim f;f.run(240);
    check(f.kills==0&&f.count("main-quest=PAUSE")>=1,"bị chắn: đã tạm thôi"+f.state());
    check(f.quest->status().reason.find("vì bị quái Sơn Tặc 2204 chắn ở map 38")!=std::string::npos,"lý do cho người đọc"+f.state());
    f.w.receiver.world.population.monsters.erase(blocker);f.run(900);
    check(f.kills==5,"tự quay lại hạ đủ 5 con"+f.state());
    check(!f.count("main-power=")&&!f.quest->power_need(),"không coi là quái quá sức"+f.state());
}
void never_leaves(){   // Con chắn không bao giờ đi: thử lại thưa, giữa các lần không ra đòn, hoạt động khác chiếm phần lớn thời gian.
    Sim f;f.run(3600);const auto all=f.bouts();
    check(all.size()>=4&&all.size()<=20,"vẫn thử lại, nhưng thưa"+f.state());
    for(std::size_t i=0;i<all.size();++i){
        check(all[i].size()<=25&&all[i].back().at-all[i].front().at<=120000,"mỗi đợt có giới hạn: "+std::to_string(all[i].size())+f.state());
        if(i)check(all[i].front().at-all[i-1].back().at>=110000,"hai đợt cách nhau ít nhất gần 2 phút"+f.state());
    }
    check(f.other*2>=f.total,"hoạt động khác được chạy hơn nửa thời gian"+f.state());
    check(!f.count("main-power=")&&!f.quest->power_need(),"không coi là quái quá sức"+f.state());
}
// KiemTheMobile#298, bot ktt6216719 trên QA 175, 27/12/2026: trùm 524 quá sức, bot về thành, lên ngựa thì mọi chiêu +1 cấp, `RETRY by=stronger`,
// xuống ngựa đánh lại, lặp 119 lần.
void mounting_is_not_stronger(){
    Sim f;f.power=true;auto& all=f.w.receiver.world.population.monsters;all.clear();f.mob(7001,{2700,3100},142684,monster);
    const auto skills=[&](I level,I bonus){
        auto& fields=f.w.receiver.world.character.role.fields;std::erase_if(fields,[](const auto& x){return x.first==28;});
        fields.emplace_back(28,s::Value{s::List{s::Value{s::Object{{2,{I(bolt)}},{3,{level}},{6,{bonus}}}}}});};
    skills(10,1);f.run(60);
    check(f.count("main-power=REFUSE")==1&&f.count("main-power=SHELVE")==1,"quá sức: để lại"+f.state());
    const auto hits=f.shots.size();
    for(int i=0;i<5;++i){skills(10,2);f.run(20);skills(10,1);f.run(20);}
    check(f.count("main-power=RETRY")==0&&f.shots.size()==hits,"lên xuống ngựa: không đánh lại"+f.state());
    skills(11,1);f.run(5);check(f.count("main-power=RETRY")==1&&f.count("by=stronger")==1,"học thêm chiêu thì đánh lại"+f.state());
    f.run(60);check(f.count("main-power=REFUSE")==2&&f.shots.size()>hits,"vẫn quá sức: lại để lại"+f.state());
}
// KiemTheMobile#298: con quái hồi máu nhanh bằng sát thương của bot (hai đòn mỗi 5 giây không hạ nổi 5.000 máu hồi). Bot thôi sớm, ghi lý do
// rồi làm việc khác; không lúc nào quá 1 phút mà vừa không ra đòn vừa không làm việc khác.
void healing_monster_is_left(){
    Sim f;f.power=true;auto& all=f.w.receiver.world.population.monsters;all.clear();
    constexpr I full=142684;f.mob(7001,{2700,3100},full,monster);
    std::uint64_t healed=f.w.now,idle_since=f.w.now,longest=0;auto shots=f.shots.size();auto other=f.other;
    for(const auto end=f.w.now+900000;f.w.now<end;){
        f.step();
        if(f.w.now-healed>=5000){healed=f.w.now;if(auto* e=f.get(7001))e->set(9,std::min(full,e->number(9)+5000));}
        if(f.shots.size()!=shots||f.other!=other){shots=f.shots.size();other=f.other;idle_since=f.w.now;}
        longest=std::max(longest,f.w.now-idle_since);
    }
    check(!f.shots.empty()&&f.shots.back().at-f.shots.front().at<=60000,"đánh thử chưa tới 1 phút rồi thôi"+f.state());
    check(longest<=60000,"không đứng im quá 1 phút, lâu nhất "+std::to_string(longest)+" ms"+f.state());
    check(f.other>=f.total*8/10,"phần lớn 15 phút là làm việc khác"+f.state());
    check(f.count("main-power=REFUSE")==1&&f.count("main-power=SHELVE")==1&&f.count("why=healing")>=1,"log ghi vì sao để lại"+f.state());
    check(f.quest->status().reason.find("máu không giảm vì nó hồi nhanh")!=std::string::npos,"lý do cho người đọc"+f.state());
}
}
int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: blocked_quest_test <repo>/config\n";return 2;}
    g_config=argv[1];comes_back();never_leaves();mounting_is_not_stronger();healing_monster_is_left();
    std::cout<<"gameplay-blocked-quest=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-blocked-quest=FAIL "<<e.what()<<"\n";return 1;}}
