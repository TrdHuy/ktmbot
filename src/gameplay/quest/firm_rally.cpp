#include "firm_rally.hpp"
#include "daily_quest.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>

namespace ktmbot::gameplay::quest {
namespace {
constexpr int kRadius=1000;                     // người đứng xa hơn chừng này không phải tới giúp mình
constexpr int kTeamChannel=4;                   // ChatChannel.Team
constexpr int kCuts=5;
constexpr std::uint64_t kOpenMs=20000;          // giữ chân: chờ đồng đội ra tay chừng này rồi mình đánh trước
constexpr double kMargin=100;                   // đứng ngoài tầm tự đánh thêm chừng này
constexpr const char* kThanks="Cảm ơn mọi người, mình xong rồi.";

double apart(contracts::Point a,contracts::Point b){return std::hypot(double(a.x)-b.x,double(a.y)-b.y);}
double reach_of(const contracts::GameData& data,int monster,const contracts::SpawnArea& area){return data.seek_range(monster).value_or(0)+area.radius;}
std::string plain(const std::string& name){     // bỏ thẻ màu trong tên quái
    std::string out;bool tag=false;
    for(const char c:name){if(c=='<')tag=true;if(!tag&&c!='\n'&&c!='\r')out+=c;if(c=='>')tag=false;}
    return out;
}
// Các ô đi bộ tới được từ một chỗ. Ô đi được mà bị vật cản quây kín thì không có ở đây (map 92: 75.402 trên 195.423 ô nối với lối vào).
std::vector<bool> connected(const contracts::MapInfo& map,contracts::Point from){
    std::vector<bool> out(map.walkable.size());
    std::vector<std::pair<int,int>> next;
    const auto visit=[&](int x,int y){
        if(x<0||y<0||x>=map.cols||y>=map.rows)return;
        const auto i=std::size_t(x)*std::size_t(map.rows)+std::size_t(y);
        if(i<out.size()&&!out[i]&&map.walkable[i]==1){out[i]=true;next.push_back({x,y});}
    };
    if(map.cell>0)visit(from.x/map.cell,from.y/map.cell);
    while(!next.empty()){
        const auto [x,y]=next.back();next.pop_back();
        visit(x+1,y);visit(x-1,y);visit(x,y+1);visit(x,y-1);
    }
    return out;
}
bool joined(const contracts::MapInfo& map,const std::vector<bool>& area,contracts::Point at){
    const auto i=std::size_t(at.x/map.cell)*std::size_t(map.rows)+std::size_t(at.y/map.cell);
    return i<area.size()&&area[i];
}
} // namespace

std::optional<FirmHelp> firm_help(const std::vector<FirmGuard>& guards,std::int64_t collect_ms,double rate,std::uint64_t max_kill_ms,std::uint64_t limit_ms){
    if(rate<=0||firm_gather(guards,collect_ms,rate,max_kill_ms)==FirmGather::go)return {};
    for(int people=2;people<=6;++people)if(firm_gather(guards,collect_ms,rate*people,limit_ms)==FirmGather::go)return FirmHelp{people,true};
    return FirmHelp{6,false};
}
std::vector<contracts::MonsterSpawn> firm_guard_spawns(const contracts::GameData& data,const contracts::QuestDef& q){
    std::vector<contracts::MonsterSpawn> out;
    const auto points=data.grow_points(q.target_id);
    for(const auto& s:data.map_spawns(q.target_map))if(!s.ordinary&&std::any_of(s.areas.begin(),s.areas.end(),[&](const auto& a){
        return std::any_of(points.begin(),points.end(),[&](const auto& p){return p.map==q.target_map&&apart(p.at,a.at)<=reach_of(data,s.monster,a);});}))out.push_back(s);
    return out;
}

std::optional<contracts::MonsterSpawn> FirmRally::strongest(const contracts::QuestDef& q)const{
    std::optional<contracts::MonsterSpawn> out;
    for(auto& s:firm_guard_spawns(*data_,q))if(!plain(s.name).empty()&&(!out||s.max_hp>out->max_hp))out=std::move(s);
    return out;
}
std::optional<FirmHelp> FirmRally::worth(const contracts::QuestDef& q,double rate,std::int64_t collect_ms)const{
    if(!squad_||!desk_||!config_||!config_->flag("help_ask")||config_->choice("party_mode")!="off")return {};
    const auto* map=data_->map(q.target_map);
    if(!map||!map->team.create||!map->team.invite||!map->team.join||!strongest(q))return {};
    return firm_help(firm_guards(*data_,q),collect_ms,rate,std::uint64_t(config_->integer("hunt_max_kill_ms")),std::uint64_t(config_->integer("help_max_ms"))/2);
}
// Chỗ đi bộ tới được từ điểm hái, ngoài tầm tự đánh của mọi con canh, gần điểm hái có canh nhất trước. Tránh luôn bãi quái thường tự đánh khi còn chỗ khác.
std::vector<contracts::Point> FirmRally::posts(const contracts::QuestDef& q)const{
    const auto* map=data_->map(q.target_map);
    const auto guards=firm_guard_spawns(*data_,q);
    std::vector<std::pair<double,contracts::SpawnArea>> danger,rough;
    for(const auto& s:data_->map_spawns(q.target_map))for(const auto& a:s.areas){
        if(!s.ordinary)danger.push_back({reach_of(*data_,s.monster,a)+kMargin,a});
        else if(data_->seek_range(s.monster).value_or(0)>0)rough.push_back({reach_of(*data_,s.monster,a),a});
    }
    std::vector<std::pair<double,contracts::Point>> found;
    for(const auto& p:data_->grow_points(q.target_id)){
        if(p.map!=q.target_map)continue;
        const bool guarded=std::any_of(guards.begin(),guards.end(),[&](const auto& s){return std::any_of(s.areas.begin(),s.areas.end(),[&](const auto& a){return apart(p.at,a.at)<=reach_of(*data_,s.monster,a);});});
        if(!guarded)continue;
        const auto area=connected(*map,p.at);
        for(int r=100;r<=3000;r+=100)for(int k=0;k<16;++k){
            const double angle=k*std::numbers::pi/8;
            const contracts::Point at{int(p.at.x+r*std::cos(angle)),int(p.at.y+r*std::sin(angle))};
            const auto inside=[&](const auto& x){return apart(at,x.second.at)<=x.first;};
            if(!walkable(map,{float(at.x),float(at.y)})||!joined(*map,area,at)||std::any_of(danger.begin(),danger.end(),inside))continue;
            found.push_back({r+(std::any_of(rough.begin(),rough.end(),inside)?3000.0:0.0),at});
        }
    }
    std::stable_sort(found.begin(),found.end(),[](const auto& a,const auto& b){return a.first<b.first;});
    std::vector<contracts::Point> out;
    for(const auto& [d,at]:found)if(out.size()<8&&std::none_of(out.begin(),out.end(),[&](const auto& x){return apart(x,at)<200;}))out.push_back(at);
    return out;
}
void FirmRally::begin(const contracts::QuestDef& q,const FirmHelp& help,double rate,std::int64_t collect_ms){
    stage_=Stage::travel;help_=help;rate_=rate;collect_ms_=collect_ms;posts_=posts(q);post_=0;cuts_=0;until_=deadline_=open_at_=hit_at_=0;
    reason_="đi tới chỗ nhờ giúp";
}
void FirmRally::watch(const GameIo& io){
    if(!io.view.server_state)return;
    const auto hp=io.view.server_state->character.role.number(16);
    if(hp<hp_)hit_at_=std::max<std::uint64_t>(io.now_ms,1);
    hp_=hp;
}
bool FirmRally::may_collect(const GameIo& io,std::pair<std::int64_t,int> foe){
    if(!foe.first)return true;
    if(help_.kill||hit(io.now_ms))return false;
    const auto& mobs=io.view.server_state->population.monsters;const auto it=mobs.find(foe.first);
    return it!=mobs.end()&&it->second&&it->second->number(10)>it->second->number(9);   // thẻ 9, 10: máu, máu đầy. Có người đang giữ chân nó.
}
FirmRally::Next FirmRally::step(GameIo& io,const contracts::QuestDef& q,std::pair<std::int64_t,int> foe){
    const auto now=io.now_ms;const auto& role=io.view.server_state->character.role;
    watch(io);
    const auto task=std::to_string(q.id);
    if(stage_==Stage::travel||stage_==Stage::wait){
        if(post_>=posts_.size())return {Do::refused};
        const auto at=posts_[post_];
        const bool there=role.number(12)==q.target_map&&apart({int(role.number(13)),int(role.number(14))},at)<=double(config_->integer("arrival_tolerance"));
        if(stage_==Stage::travel){
            if(!there)return {Do::go,at};
            const auto boss=strongest(q);
            until_=now+std::uint64_t(config_->integer("help_wait_ms"));
            SquadGoal team;team.map=q.target_map;team.at=at;team.min_level=1;team.max_level=1000;team.need=2;team.until_ms=until_;team.why="firm help "+task;team.radius=kRadius;
            if(!boss||!desk_->ask({plain(boss->name),boss->level,boss->max_hp,help_.people-1,{q.target_map,at},until_,clock_.at(until_),team.why})){
                std::cout<<"firm=SKIP reason=không nhờ được: "<<desk_->status().reason<<"\n"<<std::flush;
                return {Do::refused};
            }
            if(!squad_->gather(team)){desk_->stop_asking();return {Do::refused};}
            stage_=Stage::wait;
            std::cout<<"firm=HELP task="<<task<<" people="<<help_.people<<" kill="<<int(help_.kill)<<"\n"<<std::flush;
        }
        const auto view=squad_->view(io);
        const int size=view.in_team?int(view.members.size()):1;
        reason_="chờ người tới giúp, có "+std::to_string(size)+"/"+std::to_string(help_.people)+", "+std::to_string(desk_->coming())+" người đã nhận lời";
        if(size<help_.people&&now<until_){
            if(there)return {Do::stay};
            return {Do::go,at};
        }
        desk_->stop_asking();
        if(size<2)return {Do::nobody};
        stage_=Stage::work;deadline_=now+std::uint64_t(config_->integer("help_max_ms"));open_at_=now+kOpenMs;
        // Ít người hơn lúc tính thì có thể chỉ còn giữ chân được.
        help_.kill=firm_gather(firm_guards(*data_,q),collect_ms_,rate_*size,std::uint64_t(config_->integer("help_max_ms"))/2)==FirmGather::go;
        std::cout<<"firm=HELPED task="<<task<<" came="<<size-1<<" kill="<<int(help_.kill)<<"\n"<<std::flush;
    }
    const auto view=squad_->view(io);
    const int party=view.in_team?int(view.members.size()):1;
    reason_=help_.kill?"cùng đội hạ con canh rồi hái":"đồng đội giữ chân con canh, mình hái";
    if(now>=deadline_||cuts_>=kCuts||(foe.first&&party<2))return {Do::lost};   // mọi người đi hết mà con canh đã chết thì vẫn hái nốt
    if(may_collect(io,foe))return {Do::collect};
    if(!help_.kill&&!hit(now)&&now<open_at_)return {Do::stay};
    return {Do::fight,{},foe.first,foe.second,party};
}
void FirmRally::end(const GameIo* io,bool thanks){
    if(stage_==Stage::off)return;
    if(thanks&&io&&io->view.server_state&&squad_->view(*io).in_team&&io->send&&io->budget.can_dispatch(io->view))
        if(const auto p=ktmcore::session::Outgoing{io->schema,io->view.session.role_id,true}.chat(io->view.server_state->character.role.text(2),"",kThanks,kTeamChannel))(void)io->send(p->command,p->body);
    if(asked()){desk_->stop_asking();squad_->leave();}
    stage_=Stage::off;reason_.clear();
}
} // namespace ktmbot::gameplay::quest
