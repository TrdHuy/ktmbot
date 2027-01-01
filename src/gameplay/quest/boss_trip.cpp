// Chuyến đi hạ trùm chính tuyến cùng đội; xem boss_trip.hpp. Số người, lượt đội trưởng, mục tiêu của thành viên: contract/boss_party.hpp.
#include "boss_trip.hpp"
#include "meeting_spot.hpp"
#include <algorithm>
#include <climits>
#include <cmath>
#include <iostream>
#include <utility>

namespace ktmbot::gameplay::quest {
namespace {
using contracts::Point;
constexpr float kShare=2000;                // MonsterDeadHelper.cs:739: xa hơn thì không được tính
constexpr float kBeside=400;                // đã đứng cạnh trùm
constexpr float kJoin=600;                  // đội trưởng đứng cách trùm chừng này thì trận đó là của đội
constexpr float kInSight=1000;              // đứng gần thế này mà không thấy trùm là nó không còn ở đó
constexpr float kReachSlack=100;            // vị trí quái trên client chậm hơn server
constexpr float kFacing=35;                 // hướng ra chiêu chỉ có 8 nấc (lệch tối đa 22,5 độ), thêm phần quái đang di chuyển
constexpr std::uint64_t kLateCastMs=1000;   // chiêu đội trưởng ra vào con vừa chết có thể tới muộn chừng này
constexpr std::uint64_t kSettledMs=10000;   // loại dao động của gói tin (như Hải Tặc): không thấy trùm, cả đội chết, trùm thôi mất máu

float apart(Point a,Point b){return std::hypot(float(a.x-b.x),float(a.y-b.y));}
Point place(const ktmcore::state::Entity& role){return {int(role.number(13)),int(role.number(14))};}
std::uint64_t minutes(std::uint64_t ms){return (ms+59999)/60000;}
std::string spell(std::uint64_t ms){   // "2 giờ 5 phút"
    const auto all=minutes(ms),hours=all/60,rest=all%60;
    std::string out=hours?std::to_string(hours)+" giờ":"";
    if(rest||!hours)out+=(out.empty()?"":" ")+std::to_string(rest)+" phút";
    return out;
}
} // namespace

BossTrip::BossTrip(const Ports& ports,std::shared_ptr<const contracts::GameData> data,const PowerWall& wall,Host host)
    :ports_(ports),data_(std::move(data)),wall_(wall),host_(std::move(host)){
    if(data_)for(int id:data_->quests_of_kind(int(contracts::QuestKind::pirate)))
        if(const auto* q=data_->quest(id);q&&q->accept_npc>0)pirate_npcs_.push_back(q->accept_npc);
}
std::string BossTrip::who(const Boss& b){return (b.name.empty()?"quái":b.name)+" ("+std::to_string(b.fight.monster)+")";}

// ----- Giờ hẹn, ai đi -----
bool BossTrip::enabled()const{
    return config_&&data_&&ports_.squad&&ports_.escort&&config_->flag("boss_party")&&config_->flag("activity_main_quest");
}
std::uint64_t BossTrip::slot(std::uint64_t now)const{
    const auto every=ms("pirate_party_every_ms");
    return now<every/2?0:(now-every/2)/every;
}
bool BossTrip::may_help_now(std::uint64_t now)const{
    auto spans=helps_;
    if(trip_.formed&&trip_.helper)spans.push_back({trip_.formed_at,now});
    return may_help(spans,now,ms("boss_party_help_ms"));
}
std::optional<contracts::NpcSpot> BossTrip::spot(const GameIo& io)const{
    return meeting_spot(*data_,pirate_npcs_,io.view.server_state->character.role.number(5));
}
bool BossTrip::may_start(const GameIo& io)const{
    if(!enabled()||leaving_||!io.view.server_state)return false;
    const auto& world=*io.view.server_state;const auto now=io.now_ms;
    if(world.character.role.number(16)<=0||world.team.id()>=0)return false;
    const auto m=boss_meeting(now,ms("pirate_party_every_ms"),ms("pirate_party_wait_ms"));
    if(!m||slot(now)==skip_slot_)return false;
    // Bot đi giúp: không vướng trùm nào, còn mức giúp, và không bỏ dở con đang đánh.
    if(!wall_.shelved()&&(wall_.task()||now<m->helpers||!may_help_now(now)||ports_.hunter.fight_ms(now)>0))return false;
    return spot(io).has_value();
}
bool BossTrip::meeting(const GameIo& io)const{
    now_=io.now_ms;
    if(!enabled()||!io.view.server_state)return false;
    return active()||(!leaving_&&ports_.squad->view(io).in_team)||may_start(io);
}
bool BossTrip::busy()const{
    return ports_.squad&&(ports_.squad->status().busy||(active()&&!enabled()));
}
std::string BossTrip::waiting()const{
    const auto* fight=wall_.shelved();
    if(!enabled()||!fight||active())return {};
    const auto every=ms("pirate_party_every_ms"),half=every/2;
    const auto next=now_<half?half:(slot(now_)+1)*every+half;
    const auto when="lập đội sau "+std::to_string(minutes(next-now_))+" phút.";
    if(const auto it=lost_words_.find(fight->monster);it!=lost_words_.end())return " "+it->second+" Hẹn "+when;
    return " Cần "+std::to_string(need({*fight,0,{}},{}))+" người, hẹn "+when;
}

// ----- Công cụ -----
double BossTrip::own_rate(const TooStrong& fight)const{return power_.rate>0?expected_rate(fight,power_.rate):fight.rate;}
int BossTrip::need(const Boss& b,const std::optional<TeamPace>& pace)const{
    const int people=people_needed(b.fight.hp,b.fight.limit_ms,own_rate(b.fight),pace);
    return b.fight.why==PowerWhy::defeat?std::max(2,people):people;   // đủ sát thương mà một mình đã chết (#308): cần thêm ít nhất một người
}
std::optional<BossTrip::Mob> BossTrip::see(const World& world,int monster,std::int64_t actor)const{
    std::optional<Mob> best;const auto here=place(world.character.role);
    for(const auto& [id,mob]:world.population.monsters){
        if(!mob||mob->number(11)!=monster||mob->number(9)<=0||(actor&&id!=actor))continue;
        const Mob x{id,mob->number(9),mob->number(10),{int(mob->number(6)),int(mob->number(7))}};
        if(!best||apart(x.at,here)<apart(best->at,here))best=x;
    }
    return best;
}
void BossTrip::turn(std::int64_t leader){
    if(leader<=0||leader==trip_.leader)return;
    if(trip_.leader>0)++trip_.handovers;
    trip_.leader=leader;trip_.boss.reset();trip_.led={0,Round::over};
    trip_.passing.clear();trip_.passes=0;trip_.pass_at=trip_.rally_since=trip_.waited=trip_.wait_at=0;trip_.present=-1;
    trip_.casts.clear();trip_.felled.clear();
}
void BossTrip::watch(const World& world,std::uint64_t now){
    const auto& all=world.population.monsters;   // mọi quái, để biết đồng đội đang đánh con nào
    std::erase_if(watched_,[&](const auto& x){const auto it=all.find(x.first);return it==all.end()||!it->second||it->second->number(9)<=0;});
    for(const auto& [id,mob]:all){
        if(!mob)continue;
        const Mob x{id,mob->number(9),mob->number(10),{}};
        if(x.hp<=0){trip_.spent.erase(id);continue;}
        auto& w=watched_.try_emplace(id,Watch{x.hp,now,0}).first->second;
        if(x.hp<w.hp)w.fell_at=now;
        w.hp=x.hp;
        if(quiet(x,now))trip_.spent.erase(id);   // yên rồi: đội trưởng sau đánh lại nó thì vào được
    }
}
bool BossTrip::losing(std::int64_t actor,std::uint64_t now)const{
    const auto it=watched_.find(actor);
    return it!=watched_.end()&&it->second.fell_at&&now-it->second.fell_at<kSettledMs;
}
bool BossTrip::quiet(const Mob& mob,std::uint64_t now)const{
    if(losing(mob.actor,now))return false;
    if(mob.max>0&&mob.hp>=mob.max)return true;
    const auto it=watched_.find(mob.actor);
    return it!=watched_.end()&&now-it->second.since>=kSettledMs;
}
std::optional<BossTrip::Mob> BossTrip::pick(const World& world,int monster,std::uint64_t now)const{
    std::optional<Mob> best;const auto here=place(world.character.role);
    for(const auto& [id,w]:watched_)
        if(const auto x=see(world,monster,id);x&&quiet(*x,now)&&(!best||apart(x->at,here)<apart(best->at,here)))best=x;
    return best?best:see(world,monster);
}
void BossTrip::note_cast(const ktmcore::session::WorldEvent& ev,const World& world,std::int64_t me,std::uint64_t now){
    const auto old=[&](const Cast& c){return now-c.at>=kSettledMs;};
    std::erase_if(trip_.casts,old);
    std::erase_if(trip_.mates,[&](auto& x){std::erase_if(x.second,old);return x.second.empty();});
    if(!ev.combat.skill)return;
    const auto n=[&](int tag){
        for(const auto& [key,v]:*ev.combat.skill)if(key==tag)if(const auto* x=std::get_if<std::int64_t>(&v.data))return *x;
        return std::int64_t{0};};
    const auto who=n(1);
    if(who==me||(who!=trip_.leader&&!world.team.members().contains(who))||(trip_.ended_at&&now-trip_.ended_at<kLateCastMs))return;
    const auto* skill=data_->skill(int(n(3)));
    if(skill&&!skill->damage)return;   // chiêu hỗ trợ
    const Cast cast{{int(n(4)),int(n(5))},int(n(2)),skill&&skill->range>0?std::min(kJoin,float(skill->range)+kReachSlack):kJoin,now};
    trip_.mates[who].push_back(cast);
    if(who==trip_.leader)trip_.casts.push_back(cast);
}
bool BossTrip::faces(const Cast& cast,Point mob){
    const float far=apart(cast.from,mob);
    if(far>cast.reach)return false;
    if(far<=kReachSlack/2||cast.facing<0||cast.facing>7)return true;
    // Hướng của server: 0 là nam, đếm theo chiều kim đồng hồ, trục y hướng lên bắc (KTMath.GetDirectionByAngle360).
    const double angle=std::atan2(double(mob.y-cast.from.y),double(mob.x-cast.from.x))*180/std::acos(-1.0);
    return std::abs(std::remainder(angle-(6-cast.facing)*45,360.0))<=kFacing;
}
std::vector<std::pair<int,BossTrip::Mob>> BossTrip::struck(const World& world,const std::vector<Cast>& casts,std::uint64_t now)const{
    std::vector<std::pair<int,Mob>> out;
    if(casts.empty())return out;
    for(const auto& [id,mob]:world.population.monsters){
        if(!mob||mob->number(9)<=0)continue;
        const Mob x{id,mob->number(9),mob->number(10),{int(mob->number(6)),int(mob->number(7))}};
        const auto w=watched_.find(id);
        if(losing(id,now)&&w->second.fell_at>=casts.front().at&&apart(x.at,casts.back().from)<=kJoin)out.push_back({int(mob->number(11)),x});
    }
    return out;
}
std::ptrdiff_t BossTrip::aimed(std::vector<std::pair<int,Mob>>& mobs,const std::vector<Cast>& casts){
    const auto count=[&](const auto& x){return std::count_if(casts.begin(),casts.end(),[&](const Cast& c){return faces(c,x.second.at);});};
    std::ptrdiff_t best=0;for(const auto& x:mobs)best=std::max(best,count(x));
    std::erase_if(mobs,[&](const auto& x){return count(x)<best;});
    return best;
}
// Không con nào nằm trước mặt, hoặc trùm cũng có thể là con đó: không rõ, tính như không bận.
bool BossTrip::elsewhere(const World& world,std::int64_t mate,std::int64_t boss,std::uint64_t now)const{
    const auto it=trip_.mates.find(mate);
    if(it==trip_.mates.end())return false;
    auto casts=it->second;std::erase_if(casts,[&](const Cast& c){return now-c.at>=kSettledMs;});
    auto mobs=struck(world,casts,now);
    return aimed(mobs,casts)>0&&std::none_of(mobs.begin(),mobs.end(),[&](const auto& x){return x.second.actor==boss;});
}
// Con đang mất máu từ lúc đội trưởng ra chiêu và đội trưởng đứng cạnh. Đòn lan làm con bên cạnh cũng mất máu, nên lấy con mà đội trưởng quay mặt
// vào nhiều nhất; con đội vừa hạ xong trong lượt này xếp sau, vì đội trưởng đã đủ nhiệm vụ của nó.
std::vector<std::pair<int,BossTrip::Mob>> BossTrip::leader_mobs(const World& world,std::uint64_t now){
    const auto& casts=trip_.casts;
    auto out=struck(world,casts,now);
    if(out.empty())return out;
    const auto& hunts=hunts_on(int(world.character.role.number(12)));
    std::erase_if(out,[&](const auto& x){return trip_.spent.contains(x.second.actor)||
        std::none_of(hunts.begin(),hunts.end(),[&](const auto* q){return q->target_id==x.first;});});
    const auto felled=[&](const auto& x){return trip_.felled.contains(x.first);};
    if(!std::all_of(out.begin(),out.end(),felled))std::erase_if(out,felled);
    else if(casts.size()<3)return {};   // chỉ thấy con vừa hạ mất máu: chờ xem đội trưởng đánh lại nó thật không
    (void)aimed(out,casts);
    return out;
}
// Ba chiêu liền của đội trưởng đều không nhắm con mình đang đánh, và đội trưởng đang đánh một con khác.
bool BossTrip::leader_moved_on(const World& world,const Fight& f,std::uint64_t now){
    const auto& casts=trip_.casts;
    if(casts.size()<3||std::any_of(casts.end()-3,casts.end(),[&](const Cast& c){return faces(c,f.at);}))return false;
    const auto mobs=leader_mobs(world,now);
    return !mobs.empty()&&std::none_of(mobs.begin(),mobs.end(),[&](const auto& x){return x.second.actor==f.actor;})&&
        std::any_of(mobs.begin(),mobs.end(),[&](const auto& x){return faces(casts.back(),x.second.at);});
}
double BossTrip::pace_of(const Fight& f,std::uint64_t now)const{
    if(const auto rate=ports_.hunter.team_rate();rate!=0)return rate;
    const auto spent=(f.dead_at?f.dead_at:now)-f.started;   // Hunter chưa đo được, thường vì mình chết sớm
    return spent>=kSettledMs?double(f.boss.fight.hp-(f.dead_at?0:f.hp))*1000/double(spent):0;
}
BossTrip::Leader BossTrip::leader_of(const GameIo& io,const SquadView& squad)const{
    const auto& world=*io.view.server_state;Leader out;
    if(squad.leader)out.id=io.view.session.role_id;
    else{
        if(world.team.leader()!=io.view.session.role_id)out.id=std::max<std::int64_t>(0,world.team.leader());
        for(const auto& m:squad.members){   // bảng đội chưa có đội trưởng: xem thẻ đội trưởng của người đang thấy
            const auto it=world.character.peers.find(m.role);
            if(!out.id&&it!=world.character.peers.end()&&it->second&&it->second->number(35)==m.role)out.id=m.role;
        }
    }
    for(const auto& m:squad.members)if(m.role==out.id){out.map=m.map;if(m.at.x>=0&&m.at.y>=0)out.at=m.at;}
    for(const auto& p:world.team.members().rows)if(p.id==out.id)out.name=p.name;
    if(const auto it=world.character.peers.find(out.id);it!=world.character.peers.end()&&it->second){
        const auto& peer=*it->second;
        if(peer.number(12)>0)out.map=int(peer.number(12));
        out.at=place(peer);if(out.name.empty())out.name=peer.text(2);
    }
    return out;
}
const std::vector<const contracts::QuestDef*>& BossTrip::hunts_on(int map){
    const auto it=hunts_.find(map);
    if(it!=hunts_.end())return it->second;
    auto& out=hunts_[map];
    for(int id:data_->main_line())
        if(const auto* q=data_->quest(id);q&&q->target_id>0&&(q->target_map<=0||q->target_map==map)&&
           (q->target==contracts::QuestTarget::kill_monster||q->target==contracts::QuestTarget::monster_drop))out.push_back(q);
    return out;
}
std::vector<const SquadMember*> BossTrip::near(const SquadView& squad,int map,Point at)const{
    std::vector<const SquadMember*> out;
    for(const auto& m:squad.members)if(m.map==map&&m.hp>0&&apart(m.at,at)<=kTeamReach)out.push_back(&m);
    return out;
}
void BossTrip::release(){
    if(!*host_.hunting)return;
    ports_.hunter.stop();*host_.hunting=ports_.hunter.status().busy;   // còn đòn chờ server thì làm nốt
}
TickResult BossTrip::walk(GameIo& io,const MoveGoal& goal,bool& ok){
    ok=ports_.mover.go(goal);
    if(!ok)return TickResult::idle;
    *host_.moving=true;return host_.drive_mover(io);
}

// ----- Gom, lập, tan đội -----
void BossTrip::start(const GameIo& io){
    const auto now=io.now_ms;
    const auto m=boss_meeting(now,ms("pirate_party_every_ms"),ms("pirate_party_wait_ms"));
    trip_={};trip_.gathering=true;trip_.until=m?m->until:now;
    const auto* fight=wall_.shelved();
    trip_.helper=!fight;
}
void BossTrip::form(const GameIo& io,const SquadView& squad){
    trip_.gathering=false;trip_.formed=true;trip_.formed_at=io.now_ms;trip_.leader=leader_of(io,squad).id;
    std::cout<<"main-party=SQUAD size="<<squad.members.size()<<" leader="<<trip_.leader<<" levels=";
    for(std::size_t i=0;i<squad.members.size();++i)std::cout<<(i?",":"")<<squad.members[i].level;
    std::cout<<" role="<<(trip_.helper?"help":"stuck")<<"\n"<<std::flush;
}
void BossTrip::disband(const char* why,std::uint64_t now){
    std::cout<<"main-party=DISBAND reason="<<why<<"\n"<<std::flush;
    if(trip_.formed&&trip_.helper)helps_.push_back({trip_.formed_at,now});
    std::erase_if(helps_,[&](const HelpSpan& s){return s.end+24*3600*1000ull<now;});
    ports_.squad->leave();leaving_=true;
    fight_.reset();release();trip_={};watched_.clear();skip_slot_=slot(now);reason_.clear();
}
// Vì sao phải rời đội; nullptr: chưa phải.
const char* BossTrip::over(const GameIo& io,const SquadView& squad,bool on)const{
    const auto now=io.now_ms;const int size=int(squad.members.size());
    if(!enabled()||!on)return "config";
    if(!trip_.formed)return now>=trip_.until&&!(squad.in_team&&squad.complete)?"alone":nullptr;
    if(!squad.in_team||size<=1)return "alone";
    if(now-trip_.formed_at>=ms("pirate_party_outing_ms"))return "outing";
    if(trip_.helper&&!may_help_now(now))return "help-limit";
    return party_round(trip_.handovers,size)==Round::over?"over":nullptr;
}
TickResult BossTrip::gather(GameIo& io,const SquadView& squad){
    const auto now=io.now_ms;const auto& role=io.view.server_state->character.role;
    const auto* fight=wall_.shelved();
    const int have=squad.in_team?int(squad.members.size()):1,want=fight?need({*fight,0,{}},{}):0;
    if(have!=std::exchange(trip_.have,have))   // dashboard đọc dòng này: đang tìm đội cho trùm nào, có mấy người, cần mấy
        std::cout<<"main-party=SEEK task="<<(fight?wall_.task():0)<<" monster="<<(fight?fight->monster:0)<<" need="<<want<<" have="<<have
                 <<" until="<<trip_.until<<" name="<<(fight?wall_.name():std::string())<<"\n"<<std::flush;
    const auto count=std::to_string(have);
    reason_=(fight?"Tìm đội hạ "+who({*fight,0,wall_.name()})+": có "+count+" người, cần "+std::to_string(want):
             "Tìm đội để đi giúp: có "+count+" người")+". Gom thêm "+std::to_string(minutes(trip_.until>now?trip_.until-now:0))+" phút.";
    const auto to=spot(io);
    if(!to){disband("alone",now);return TickResult::idle;}
    // Nhận việc gom từ lúc còn đang đi: đội trưởng thấy mình trước khi mình tới nơi và chỉ mời lại sau social_retry_ms. Bỏ lời mời đó thì tới nơi mình
    // lại tự lập đội khác.
    SquadGoal goal{to->map,to->at,1,INT_MAX,2,trip_.until,"main"};
    goal.title="Hạ trùm chính tuyến";goal.leave_server_ms=clock_.at(trip_.until);
    if(!ports_.squad->gather(goal)){disband("config",now);return TickResult::idle;}
    if(role.number(12)!=to->map||apart(place(role),to->at)>float(config_->integer("arrival_tolerance"))){
        bool ok=false;const auto r=walk(io,{to->map,to->at,0,"main-party meet"},ok);
        if(!ok)disband("alone",now);   // không tới được chỗ hẹn
        return r;
    }
    (void)ports_.squad->tick(io);
    if(const auto note=ports_.squad->status().reason;!note.empty())reason_+=" Tổ đội: "+note+".";
    return TickResult::working;
}

std::optional<TickResult> BossTrip::step(GameIo& io,const MyQuest& quest,bool on){
    now_=io.now_ms;
    if(!ports_.squad||!config_||(!active()&&!leaving_&&!enabled()))return {};
    // Nhật ký mỗi lúc nhận một ý định: gói đội đi trước mọi việc mới.
    if(ports_.squad->status().busy){(void)ports_.squad->tick(io);return TickResult::working;}
    const auto squad=ports_.squad->view(io);
    if(leaving_){
        if(!squad.in_team)leaving_=false;
        else{   // map trước không cho rời: xin lại
            (void)ports_.squad->tick(io);
            if(ports_.squad->status().busy)return TickResult::working;
            return {};
        }
    }
    if(active()&&squad.gave_seat){disband("gave-seat",io.now_ms);return TickResult::idle;}
    if(!active()){
        if(!on||!enabled()||(!squad.in_team&&!may_start(io)))return {};
        start(io);
    }
    if(trip_.formed)watch(*io.view.server_state,io.now_ms);
    if(fight_&&trip_.formed&&squad.in_team)return fight_on(io,squad,quest);   // luôn đánh nốt trận đang dở
    if(const auto* why=over(io,squad,on)){disband(why,io.now_ms);return TickResult::idle;}
    if(trip_.gathering&&squad.in_team&&squad.complete)form(io,squad);
    release();
    if(*host_.hunting)return TickResult::working;
    if(!trip_.formed)return gather(io,squad);
    turn(leader_of(io,squad).id);
    if(const auto* why=over(io,squad,on)){disband(why,io.now_ms);return TickResult::idle;}
    return squad.leader?lead(io,squad,quest):follow(io,squad,quest);
}

// ----- Đội trưởng -----
TickResult BossTrip::pass(GameIo& io,const SquadView& squad,const char* why){
    const auto now=io.now_ms;
    if(trip_.passing.empty())trip_.passing=why;
    reason_="Nhường đội trưởng cho người kế.";
    if(now<trip_.pass_at)return TickResult::idle;
    const auto* map=data_->map(int(io.view.server_state->character.role.number(12)));
    if(!map||!map->team.change_leader||trip_.passes>=2){disband("over",now);return TickResult::idle;}   // server tự đưa người khác lên
    std::vector<std::int64_t> ids;for(const auto& m:squad.members)ids.push_back(m.role);
    const auto to=next_leader(ids,io.view.session.role_id);
    ++trip_.passes;trip_.pass_at=now+ms("social_retry_ms");
    if(!to||!ports_.squad->promote(to))return TickResult::idle;
    std::cout<<"main-party=PASS to="<<to<<" reason="<<trip_.passing<<"\n"<<std::flush;
    return TickResult::working;
}
std::optional<TickResult> BossTrip::lead(GameIo& io,const SquadView& squad,const MyQuest& quest){
    if(!trip_.passing.empty())return pass(io,squad,"");
    if(!*host_.moving&&ports_.mover.status().busy)return TickResult::working;   // vừa lên đội trưởng: Follower đang dừng Mover
    const int size=int(squad.members.size());
    if(!quest.hunt.monster){
        // Vừa hạ xong: trả và nhận nhiệm vụ kế như thường, cả đội theo sau.
        if(!trip_.won||!quest.task||quest.paused||(quest.active&&!quest.complete))return pass(io,squad,"no-boss");
        reason_="Dẫn đội "+std::to_string(size)+" người đi trả và nhận nhiệm vụ "+std::to_string(quest.task)+".";
        return {};
    }
    if(!trip_.boss||trip_.boss->task!=quest.task){
        trip_.boss.reset();
        if(const auto* fight=wall_.shelved();fight&&wall_.task()==quest.task)trip_.boss=Boss{*fight,quest.task,wall_.name()};
        else if(trip_.won){
            // Nhiệm vụ kế: tính trước thấy quá mốc là đủ, không cần đánh thử một mình.
            auto goal=quest.hunt;goal.trial=false;goal.party=1;
            if(ports_.hunter.hunt(goal))ports_.hunter.stop();
            else if(const auto fight=ports_.hunter.too_strong())trip_.boss=Boss{*fight,quest.task,plain_name(*data_,*fight)};
        }
    }
    if(!trip_.boss)return pass(io,squad,"no-boss");
    // Trùm có thể đã bị đánh dở: tính theo máu lúc này của con sẽ đánh.
    if(const auto mob=pick(*io.view.server_state,trip_.boss->fight.monster,io.now_ms))trip_.boss->fight.hp=mob->hp;
    const auto& boss=*trip_.boss;
    TeamNow team{size,0,trip_.pace};for(const auto& m:squad.members)team.levels+=m.level;
    BossCase x{boss.fight.hp,boss.fight.limit_ms,own_rate(boss.fight),power_.mark,{}};
    if(const auto it=losses_.find(boss.fight.monster);it!=losses_.end())x.lost=it->second;
    const auto round=party_round(trip_.handovers,size);
    if(!may_lead(x,team,round)){
        const bool same=x.lost&&size<=x.lost->size&&team.levels<=x.lost->levels&&x.mark==x.lost->mark;
        return pass(io,squad,same?"lost-same":"need-more");
    }
    if(trip_.led!=std::pair{boss.fight.monster,round}){
        trip_.led={boss.fight.monster,round};
        std::cout<<"main-party=LEAD task="<<boss.task<<" monster="<<boss.fight.monster<<" need="<<need(boss,trip_.pace)<<" size="<<size
                 <<" round="<<(round==Round::first?"first":"second")<<" name="<<boss.name<<"\n"<<std::flush;
    }
    return rally(io,squad,quest,round);
}
// Tới cạnh trùm, chờ nhau, rồi ra đòn trước.
TickResult BossTrip::rally(GameIo& io,const SquadView& squad,const MyQuest& quest,Round round){
    const auto now=io.now_ms;const auto& world=*io.view.server_state;const auto& role=world.character.role;
    ports_.squad->under_way();
    const auto boss=*trip_.boss;const int size=int(squad.members.size()),map=int(role.number(12));
    reason_="Dẫn đội "+std::to_string(size)+" người đi hạ "+who(boss)+".";
    const auto mob=pick(world,boss.fight.monster,now);
    // Chỗ trùm: con đang thấy, không thì bãi gần nhất, ưu tiên map đang đứng.
    int target=0;Point at;
    for(const auto& s:data_->spawns(boss.fight.monster)){
        if(s.areas.empty()||(quest.hunt.map>0&&s.map!=quest.hunt.map))continue;
        for(const auto& a:s.areas)
            if(!target||(s.map==map&&(target!=map||apart(a.at,place(role))<apart(at,place(role))))){target=s.map;at=a.at;}
    }
    if(mob){target=map;at=mob->at;}
    if(!target)return pass(io,squad,"rally");
    if(map!=target||apart(place(role),at)>kBeside){
        trip_.rally_since=trip_.wait_at=0;
        bool ok=false;const auto r=walk(io,{target,at,int(kBeside)/2,"task="+std::to_string(boss.task)+" main-party boss="+std::to_string(boss.fight.monster)},ok);
        return ok?r:pass(io,squad,"rally");   // không có đường tới trùm
    }
    if(!trip_.rally_since)trip_.rally_since=now;
    auto here=near(squad,map,at);
    std::erase_if(here,[&](const auto* m){return elsewhere(world,m->role,mob?mob->actor:0,now);});   // còn đánh con khác: chưa có mặt
    const int present=int(here.size());
    if(present!=trip_.present){
        trip_.present=present;std::cout<<"main-party=RALLY present="<<present<<" size="<<size<<"\n"<<std::flush;
    }
    int levels=0;for(const auto* m:here)levels+=m->level;
    if(present<size){
        reason_+=" Đã tới "+std::to_string(present)+"/"+std::to_string(size)+" người.";
        if(now-trip_.rally_since<ms("pirate_rally_ms"))return TickResult::idle;
        BossCase x{boss.fight.hp,boss.fight.limit_ms,own_rate(boss.fight),power_.mark,{}};
        if(const auto it=losses_.find(boss.fight.monster);it!=losses_.end())x.lost=it->second;
        if(!may_lead(x,{present,levels,trip_.pace},round))return pass(io,squad,"rally");
    }
    // Trùm chưa sống lại, người ngoài đang đánh, hoặc máu chưa đầy mà chưa nhìn đủ lâu để biết có ai đánh không.
    if(!mob||!quiet(*mob,now)){
        if(held_up(now))return pass(io,squad,"rally");
        reason_+=!mob?" Chờ nó sống lại.":losing(mob->actor,now)?" Người khác đang đánh nó, chờ con sau.":" Xem có ai đang đánh nó không.";
        return TickResult::idle;
    }
    Fight f;f.boss=boss;f.map=map;f.party=std::max(2,present);f.levels=levels;f.lead=f.mine=true;f.progress=quest.progress;
    f.actor=mob->actor;f.at=mob->at;f.goal=quest.hunt;
    return engage(io,std::move(f));
}
bool BossTrip::held_up(std::uint64_t now){
    if(trip_.wait_at)trip_.waited+=std::min<std::uint64_t>(now-trip_.wait_at,ms("reply_ms"));   // quãng Sống sót xen vào không tính
    trip_.wait_at=now;
    return trip_.waited>=ms("pirate_rally_ms");
}

// ----- Đánh -----
TickResult BossTrip::engage(GameIo& io,Fight f){
    f.goal.trial=true;f.goal.party=f.party;f.goal.actor=f.actor;f.hp=f.boss.fight.hp;
    if(!ports_.hunter.hunt(f.goal)){
        if(f.lead&&held_up(io.now_ms))trip_.passing="rally";
        return wait("Chưa đánh được "+who(f.boss)+": "+ports_.hunter.status().reason);
    }
    f.started=io.now_ms;f.leader=trip_.leader;trip_.wait_at=0;
    trip_.handovers=0;   // trận nào cũng do đội trưởng mở: thành viên chỉ vào khi đội trưởng đứng cạnh con đang mất máu
    *host_.hunting=true;
    std::cout<<"main-party=START task="<<f.boss.task<<" monster="<<f.boss.fight.monster<<" party="<<f.party<<" name="<<f.boss.name<<"\n"<<std::flush;
    reason_="Đội "+std::to_string(f.party)+" người đang đánh "+who(f.boss)+".";
    fight_=std::move(f);
    return host_.drive_hunter(io);
}
TickResult BossTrip::fight_on(GameIo& io,const SquadView& squad,const MyQuest& quest){
    auto& f=*fight_;const auto now=io.now_ms;
    if(const auto strong=ports_.hunter.too_strong();strong&&strong->party>1&&*host_.hunting){
        const char* why=strong->why==PowerWhy::healing?"healing":strong->why==PowerWhy::limit?"limit":"slow";
        const auto measured=pace_of(f,now);
        lose(why,measured>0?measured:strong->rate,strong->need_ms,now);
        return TickResult::idle;
    }
    if(f.lead!=squad.leader||(!f.lead&&leader_of(io,squad).id!=f.leader)){   // đổi đội trưởng giữa trận: trận của lượt cũ hết
        // Đội trưởng cũ còn trong đội mà thôi khi trùm còn sống là đội đã thua. Mình cũng nhớ, để tới lượt mình không đánh lại y như cũ.
        const bool stays=std::any_of(squad.members.begin(),squad.members.end(),[&](const auto& m){return m.role==f.leader;});
        if(stays&&!f.dead_at&&see(*io.view.server_state,f.boss.fight.monster,f.actor)){
            // Trừ khi số đo cho thấy đội hạ kịp: đội trưởng đi vì đã đủ nhiệm vụ (con cùng tên đứng cạnh chết vì đòn lan), không phải vì thua.
            // Các lượt ngắn sau đó, chưa đo được gì, cũng không nói ngược lại số đo này.
            const auto rate=pace_of(f,now);auto& ahead=trip_.ahead;const int monster=f.boss.fight.monster;
            if(rate>0&&double(f.boss.fight.hp)*1000/rate<=double(f.boss.fight.limit_ms))ahead.insert(monster);
            else if(rate>0||!ahead.contains(monster)){lose("leader",rate,0,now);return TickResult::working;}
        }
        trip_.spent.insert(f.actor);fight_.reset();release();return TickResult::working;
    }
    if(!f.lead&&!f.dead_at&&!f.down&&leader_moved_on(*io.view.server_state,f,now)){   // cả đội chỉ đánh con của đội trưởng
        const auto actor=f.actor;auto casts=trip_.casts;
        miss("MISSED",now);trip_.spent.erase(actor);trip_.casts=std::move(casts);
        return TickResult::working;
    }
    const int map=int(io.view.server_state->character.role.number(12));
    if(f.down){
        const auto me=io.view.session.role_id;
        if(!f.lead){release();return *host_.hunting?TickResult::working:follow(io,squad,quest).value_or(TickResult::idle);}
        // Đội trưởng chết rồi hồi sinh: chỉ quay lại khi còn đồng đội ở đó, không một mình đánh trận của đội.
        if(map!=f.map&&std::none_of(squad.members.begin(),squad.members.end(),[&](const auto& m){return m.role!=me&&m.map==f.map;})){
            release();return wait("Chờ biết trận của đội với "+who(f.boss)+" ra sao.");
        }
    }
    if(!ports_.hunter.hunt(f.goal))return wait("Chưa đánh được "+who(f.boss)+": "+ports_.hunter.status().reason);
    *host_.hunting=true;
    return host_.drive_hunter(io);
}
void BossTrip::lose(const char* why,double rate,std::uint64_t need_ms,std::uint64_t now){
    const auto f=*std::exchange(fight_,std::nullopt);const auto& b=f.boss.fight;
    if(!need_ms&&rate>0)need_ms=std::uint64_t(std::ceil(double(b.hp)*1000/rate));
    std::cout<<"main-party=LOSE task="<<f.boss.task<<" monster="<<b.monster<<" party="<<f.party<<" why="<<why<<" rate="<<std::llround(rate)
             <<" need-ms="<<need_ms<<" name="<<f.boss.name<<"\n"<<std::flush;
    const bool told=std::string_view(why)=="leader"&&rate<=0;   // trận quá ngắn, chưa đo được gì
    if(!told&&(f.hit||rate!=0))trip_.pace=TeamPace{f.party,rate};
    losses_[b.monster]={f.party,f.levels,power_.mark};
    const auto team="Đội "+std::to_string(f.party)+" người ";
    lost_words_[b.monster]=reason_=(std::string_view(why)=="wipe"?team+"đã chết hết khi đánh "+who(f.boss):
        told?team+"chưa hạ được "+who(f.boss):
        rate<=0?team+"đánh không lại phần máu hồi của "+who(f.boss):
        team+"cần "+how_long(need_ms)+" để hạ "+who(f.boss)+", tối đa "+how_long(b.limit_ms))+". Chờ đội đông hoặc mạnh hơn.";
    trip_.spent.insert(f.actor);trip_.rally_since=0;ended(now);
    release();
}
void BossTrip::win(std::uint64_t now){
    const auto f=*std::exchange(fight_,std::nullopt);const auto rate=pace_of(f,now);
    std::cout<<"main-party=WIN task="<<f.boss.task<<" monster="<<f.boss.fight.monster<<" party="<<f.party<<" took-ms="<<now-f.started
             <<" rate="<<std::llround(rate)<<" name="<<f.boss.name<<"\n"<<std::flush;
    // Quái thường một mình cũng hạ được thì không nói gì về sức của đội.
    if(f.hit&&rate>0&&need(f.boss,{})>1)trip_.pace=TeamPace{f.party,rate};
    losses_.erase(f.boss.fight.monster);lost_words_.erase(f.boss.fight.monster);
    if(f.mine)trip_.won=true;
    const auto& hunts=hunts_on(f.map);   // nhiệm vụ nhặt đồ rơi hay cần nhiều con: đội trưởng có thể đánh lại nó
    if(std::all_of(hunts.begin(),hunts.end(),[&](const auto* q){
        return q->target_id!=f.boss.fight.monster||(q->target==contracts::QuestTarget::kill_monster&&q->target_count<=1);}))
        trip_.felled.insert(f.boss.fight.monster);
    ended(now);
    trip_.waited=trip_.rally_since=0;trip_.spent.erase(f.actor);
    release();
}
// STOLEN, MISSED: không phải thua, đánh con sau.
void BossTrip::miss(const char* what,std::uint64_t now){
    const auto f=*std::exchange(fight_,std::nullopt);
    std::cout<<"main-party="<<what<<" task="<<f.boss.task<<" monster="<<f.boss.fight.monster<<"\n"<<std::flush;
    trip_.waited+=now-f.started;trip_.rally_since=0;ended(now);
    if(!f.dead_at)trip_.spent.insert(f.actor);
    release();
}
void BossTrip::observe(const ktmcore::session::WorldEvent& ev,const GameIo& io,const MyQuest& quest){
    if(!io.view.server_state)return;
    const auto& world=*io.view.server_state;const auto now=now_=io.now_ms;
    if(leaving_&&world.team.id()<0&&!ports_.squad->status().busy)leaving_=false;
    if(trip_.formed){turn(world.team.leader());watch(world,now);note_cast(ev,world,io.view.session.role_id,now);}   // đội trưởng có thể đổi mấy lần giữa hai nhịp
    if(!fight_)return;
    auto& f=*fight_;const auto& role=world.character.role;const auto me=io.view.session.role_id;
    const bool alive=role.number(16)>0,here=role.number(12)==f.map;
    if(!alive&&!f.dead){
        f.dead=f.down=true;f.down_at=now;
        std::cout<<"main-party=DOWN task="<<f.boss.task<<" monster="<<f.boss.fight.monster<<"\n"<<std::flush;
    }else if(alive)f.dead=false;
    if(f.mine&&quest.task==f.boss.task&&(quest.progress>f.progress||quest.complete)){win(now);return;}
    // Trùm: chỉ đúng con của trận này.
    const auto close=[&](float reach){return here&&apart(place(role),f.at)<=reach;};
    const auto died=[&]{if(!f.dead_at){f.dead_at=now;f.counted=alive&&!f.down&&close(kShare);}};
    for(const auto& row:ev.combat.hits){
        if(row.hit.target!=f.actor)continue;
        if(row.hit.source==me)f.hit=true;
        if(row.hit.hp<=0)died();
    }
    const auto seen=here?see(world,f.boss.fight.monster,f.actor):std::nullopt;
    if(const auto it=world.population.monsters.find(f.actor);here&&it!=world.population.monsters.end()&&it->second&&it->second->number(9)<=0)died();
    if(seen){f.at=seen->at;f.hp=seen->hp;f.gone_at=0;}
    if(!f.dead_at){
        if(f.down&&alive&&close(kTeamReach)){   // đã quay lại
            if(seen&&seen->hp<(seen->max>0?seen->max:f.boss.fight.hp))f.down=false;
            else if(seen){miss("MISSED",now);return;}   // đã hồi đầy, hoặc là con mới sống lại với mã cũ
        }
        if(!seen&&close(kInSight)){
            if(!f.gone_at){f.gone_at=now;f.counted=alive&&!f.down;}
            else if(now-f.gone_at>=kSettledMs)f.dead_at=f.gone_at;
        }else if(!seen)f.gone_at=0;
    }
    if(f.dead_at){
        if(!f.mine){win(now);return;}
        if(now-f.dead_at<ms("reply_ms"))return;   // chờ server báo tiến độ
        if(!f.counted)miss("MISSED",now);
        else if(quest.drops)win(now);              // đồ rơi: mỗi người thử vận may riêng
        else miss("STOLEN",now);
        return;
    }
    // Cả đội chết: không ai còn sống quanh trùm suốt kSettledMs mà trùm vẫn sống.
    const auto squad=ports_.squad->view(io);
    bool stands=false;
    for(const auto& m:squad.members)
        if(m.map==f.map&&(m.hp<0||(m.hp>0&&apart(m.at,f.at)<=kShare)))stands=true;
    if(stands)f.wipe_since=0;
    else if(!f.wipe_since){f.wipe_since=now;f.witnessed=seen.has_value();}
    else if(f.witnessed&&now-f.wipe_since>=kSettledMs){lose("wipe",f.hit?pace_of(f,now):0,0,now);return;}
    // Không quay lại được, hoặc không ai kết luận được: thôi trận này.
    const auto limit=f.boss.fight.limit_ms;
    if(f.down&&now-f.down_at>=2*limit)miss("MISSED",now);
    else if(!f.down&&now-f.started>=3*limit)lose("limit",f.hit?pace_of(f,now):0,0,now);
}

// ----- Thành viên -----
std::optional<TickResult> BossTrip::follow(GameIo& io,const SquadView& squad,const MyQuest& quest){
    const auto now=io.now_ms;const auto& world=*io.view.server_state;const auto& role=world.character.role;
    const auto leader=leader_of(io,squad);const int map=int(role.number(12));
    trip_.passing.clear();trip_.passes=0;trip_.pass_at=0;
    reason_="Đi cùng đội của "+(leader.name.empty()?std::to_string(leader.id):leader.name)+" ("+std::to_string(squad.members.size())+" người).";
    if(trip_.helper){
        std::uint64_t used=now-trip_.formed_at;for(const auto& s:helps_)used+=s.end-s.begin;
        reason_+=" Đã giúp "+spell(used)+" hôm nay, tối đa "+spell(ms("boss_party_help_ms"))+".";
    }
    const bool together=leader.at&&leader.map==map;
    if(together){
        std::vector<Sight> seen;std::map<int,Mob> mobs;
        const auto& hunts=hunts_on(map);
        // Chỉ vào trận của đội trưởng. Đang dở trận đó thì khỏi cần đội trưởng, có thể anh ta vừa chết.
        auto targets=leader_mobs(world,now);
        if(fight_&&losing(fight_->actor,now)&&std::none_of(targets.begin(),targets.end(),[&](const auto& x){return x.second.actor==fight_->actor;}))
            if(const auto mob=see(world,fight_->boss.fight.monster,fight_->actor))targets.push_back({fight_->boss.fight.monster,*mob});
        const auto front=trip_.casts.empty()?*leader.at:trip_.casts.back().from;   // chỗ ra chiêu mới hơn vị trí trong tầm nhìn và bảng đội
        for(const auto& [code,x]:targets){
            seen.push_back({code,x.at,x.hp,x.max});
            if(x.hp<x.max&&(!mobs.contains(code)||apart(x.at,front)<apart(mobs[code].at,front)))mobs[code]=x;
        }
        if(const auto code=leader_target(seen,front)){
            if(ports_.mover.status().busy)return TickResult::working;   // thôi gọi escort để Follower dừng Mover
            const auto& mob=mobs.at(*code);const auto fighters=near(squad,map,mob.at);
            if(fight_&&fight_->actor==mob.actor){fight_->down=false;fight_->at=mob.at;return fight_on(io,squad,quest);}
            if(fight_)miss("MISSED",now);   // đội đã sang con khác
            Fight f;f.map=map;f.party=std::max(2,int(fighters.size()));f.actor=mob.actor;f.at=mob.at;
            for(const auto* m:fighters)f.levels+=m->level;
            f.boss.fight.map=map;f.boss.fight.monster=*code;f.boss.fight.hp=mob.hp;f.boss.fight.limit_ms=ms("hunt_max_kill_ms");
            f.boss.fight.rate=power_.rate;f.boss.name=plain_name(*data_,f.boss.fight);
            f.mine=quest.hunt.monster==*code;f.progress=quest.progress;
            const auto held=std::find_if(hunts.begin(),hunts.end(),[&](const auto* q){return q->target_id==*code;});
            f.boss.task=f.mine?quest.task:(*held)->id;
            f.goal={map,*code,0,0,0,std::to_string(f.boss.task)};
            return engage(io,std::move(f));
        }
        // Trả nhiệm vụ vừa xong khi NPC ngay gần đội trưởng.
        if(!fight_&&trip_.won&&quest.complete&&!quest.paused&&apart(place(role),*leader.at)<=kTeamReach){
            const auto spots=data_->npcs(quest.finish_npc);
            if(std::any_of(spots.begin(),spots.end(),[&](const auto& s){return s.map==map&&apart(s.at,*leader.at)<=kTeamReach;}))
                return ports_.mover.status().busy&&!*host_.moving?std::optional(TickResult::working):std::nullopt;
        }
    }
    const auto r=ports_.escort(io);
    return r==TickResult::failed?r:TickResult::working;
}
void BossTrip::interrupted(){
    if(trip_.formed&&trip_.helper)helps_.push_back({trip_.formed_at,now_});
    trip_={};watched_.clear();fight_.reset();leaving_=false;reason_.clear();
}
} // namespace ktmbot::gameplay::quest
