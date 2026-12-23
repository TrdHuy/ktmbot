// make_hunter: đánh quái của một mục tiêu bằng đòn đánh thường. Chép nhánh săn của src/worker/main_quest.hpp
// (Kind::hunt_cast, chọn mục tiêu, tiếp cận, đi tới vùng quái, đi map khác) và QuestResources::hunts_from.
// Đi lại qua Mover; thuốc và thức ăn thuộc Survival nên không nằm ở đây.
#include "contract/combat.hpp"
#include "policy_values.hpp"
#include "quest_hunt.hpp"
#include "terrain.hpp"
#include <algorithm>
#include <iostream>
#include <charconv>
#include <map>
#include <sstream>

namespace ktmbot::gameplay::combat {
namespace {
// Vết chi tiết (hit, cast, hunt) như observability::trace của đường cũ; GameIo::trace null thì bỏ qua.
template<class... A> void trace(const GameIo& io,std::string_view kind,const A&... parts){
    if(!io.trace||!io.trace->enabled())return;
    std::ostringstream out;(out<<...<<parts);io.trace->add(kind,out.str());
}
namespace geo=ktmcore::gameplay;

struct HuntResource {BasicAttackRule rule;std::vector<geo::Position> spawns;};

class BasicHunter final : public Hunter {
    struct Pending {
        contracts::ProtocolRequest request;
        int map=0;
        std::int64_t actor=-1;
        CastCommand attack;
        HuntReceipt hit;
    };
    Mover& mover_;
    std::shared_ptr<const contracts::GameData> data_;
    policy::Bounded limits_;
    unsigned reject_limit_=0;
    std::optional<HuntGoal> goal_;
    std::map<std::pair<int,int>,std::optional<HuntResource>> resources_;
    std::map<int,std::shared_ptr<const Terrain>> terrain_;
    HuntCooldown cooldown_;
    HuntTarget target_;
    std::optional<Pending> pending_;
    std::uint64_t next_=0,wait_until_=0,sequence_=0;
    unsigned attempts_=0,rejections_=0;
    int kills_=0;
    bool moving_=false,failed_=false;
    std::string reason_,last_block_;
    contracts::SessionIdentity bound_;

    // HuntGoal.why là mã nhiệm vụ (giữ dòng log cũ "task=<id>").
    std::string task()const{return goal_&&!goal_->why.empty()?goal_->why:"0";}
    int task_id()const{
        int id=0;const auto t=task();
        auto [end,ec]=std::from_chars(t.data(),t.data()+t.size(),id);
        return ec==std::errc{}&&id>0?id:1;
    }
    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    bool unresolved(const contracts::FinishIntent& finish,std::string reason="mainline lost receipt; no replay"){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},pending_->request.session,reason,false);
    }
    std::shared_ptr<const Terrain> terrain(int map){
        auto& t=terrain_[map];
        if(!t){const auto* m=data_?data_->map(map):nullptr;if(m&&Terrain::usable(*m))t=std::make_shared<const Terrain>(*m);}
        return t;
    }
    // QuestResources::hunts_from cho một quái: map cho đánh, quái thường, điểm xuất hiện đi được.
    const HuntResource* resource(int map,int monster){
        auto key=std::pair{map,monster};
        if(auto it=resources_.find(key);it!=resources_.end())return it->second?&*it->second:nullptr;
        auto& slot=resources_[key];
        const auto* attack=data_?data_->basic_attack():nullptr;
        const auto* info=data_?data_->map(map):nullptr;
        if(!attack||!info||!Terrain::usable(*info)||!info->allow_attack)return nullptr;
        for(const auto& s:data_->spawns(monster)){
            if(s.map!=map||!s.ordinary||s.monster!=monster)continue;
            HuntResource h{{s.map,attack->id,monster,attack->range,attack->min_level},{}};
            if(!h.rule.valid())continue;
            auto grid=terrain(map);
            for(const auto& a:s.areas){
                const geo::Position p{float(a.at.x),float(a.at.y)};
                if(grid&&grid->walkable(p)&&std::find(h.spawns.begin(),h.spawns.end(),p)==h.spawns.end())h.spawns.push_back(p);
            }
            if(!h.spawns.empty()){slot=std::move(h);return &*slot;}
        }
        return nullptr;
    }
    std::string intent(const GameIo& io,const char* action){
        return std::string("main-")+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+action;
    }
    TickResult drive_mover(GameIo& io){
        const auto r=mover_.tick(io);
        if(r==TickResult::reload)return r;
        if(r==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
        if(mover_.status().busy)return TickResult::working;
        moving_=false;
        if(!mover_.arrived()&&!mover_.status().reason.empty())block(mover_.status().reason);
        return TickResult::working;
    }
    bool go(int map,geo::Position at,const std::string& extra){
        return mover_.go({map,{int(at.x),int(at.y)},0,"task="+task()+" "+extra});
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        if(!contracts::same_authority(p.request.session,view.session)){
            (void)unresolved(io.finish);fail("hunt cast authority changed; no replay");return TickResult::failed;
        }
        if(!io.budget.can_dispatch(view))return TickResult::working;
        const auto& role=view.server_state->character.role;const int map=int(role.number(12));
        if(now>=p.request.deadline_monotonic_ms){
            (void)unresolved(io.finish,"hunt cast deadline elapsed; no replay");
            fail("hunt cast deadline elapsed; no replay");return TickResult::failed;
        }
        if(map!=p.map){(void)unresolved(io.finish);fail("hunt cast authority changed; no replay");return TickResult::failed;}
        if(p.hit.ambiguous()){
            std::cout<<"main-hunt=AMBIGUOUS task="<<task()<<" actor="<<p.actor
                     <<" ack="<<p.hit.ack().value_or(-1)<<" reason="<<p.hit.reason()<<"\n"<<std::flush;
            (void)unresolved(io.finish,std::string("hunt ambiguous ack=")+std::to_string(p.hit.ack().value_or(-1))+";"+p.hit.reason()+";no replay");
            fail("conflicting or unreviewed cast evidence; no replay");return TickResult::failed;
        }
        if(auto denied=p.hit.denial(now)){
            const auto evidence="server hunt-rejected task="+task()+";map="+std::to_string(map)+
                ";actor="+std::to_string(p.actor)+";ack="+std::to_string(*denied);
            if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
                fail("cast rejection journal refused");return TickResult::failed;
            }
            std::cout<<"main-step=REJECTED task="<<task()<<" kind=hunt-cast ack="<<*denied
                     <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
            pending_.reset();
            if(!HuntReceipt::transient_denial(*denied)||++rejections_>reject_limit_){
                fail("cast denial outside recovery policy");return TickResult::failed;
            }
            cooldown_.defer(now,basic_attack_action_gap_ms());
            next_=now+limits_.decision_ms;last_block_.clear();return TickResult::reload;
        }
        if(p.hit.target_lost(now)){
            const auto evidence="server hunt-rejected task="+task()+";map="+std::to_string(map)+
                ";actor="+std::to_string(p.actor)+";ack=19;target-dead=1";
            if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
                fail("lost target journal refused");return TickResult::failed;
            }
            std::cout<<"main-step=REJECTED task="<<task()<<" kind=hunt-cast ack=19 target-dead=1 generation="
                     <<view.session.connection_generation<<"\n"<<std::flush;
            cooldown_.sent(now,basic_attack_action_gap_ms());
            target_.confirmed_dead(p.attack.target,view.session);
            pending_.reset();next_=now+limits_.decision_ms;last_block_.clear();return TickResult::working;
        }
        if(!p.hit.confirmed(now))return TickResult::working;
        const auto& h=*p.hit.hit();
        const auto evidence="server hunt-cast task="+task()+";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+
            ";level="+std::to_string(role.number(5))+";monster="+std::to_string(goal_?goal_->monster:0)+
            ";actor="+std::to_string(p.attack.target)+";hp-before="+std::to_string(p.attack.target_hp_before)+
            ";hp-after="+std::to_string(h.hp)+";damage="+std::to_string(h.amount)+";hit-kind="+std::to_string(h.kind);
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<task()<<" kind=hunt-cast generation="
                 <<view.session.connection_generation<<"\n"<<std::flush;
        cooldown_.sent(now,basic_attack_action_gap_ms());
        rejections_=0;
        if(h.hp==0){target_.confirmed_dead(p.attack.target,view.session);++kills_;}
        std::cout<<"main-hunt=HIT task="<<task()<<" target="<<p.attack.target<<" amount="<<h.amount<<" hp="<<h.hp
                 <<" kills="<<kills_<<"\n"<<std::flush;
        pending_.reset();next_=now+limits_.decision_ms;last_block_.clear();
        return goal_&&goal_->kills>0&&goal_->drop_count==0&&kills_>=goal_->kills?TickResult::done:TickResult::working;
    }
public:
    BasicHunter(const PolicyValues& values,std::shared_ptr<const contracts::GameData> data,Mover& mover)
        :mover_(mover),data_(std::move(data)){
        std::string error;
        auto v=policy::bounded_quest_policy(values,error);
        if(!v){fail(error);return;}
        limits_=*v;
        // hunt-policy.txt của đường cũ: số lần server từ chối tạm thời được chịu; thiếu thì 0 (đóng an toàn).
        if(const auto* text=policy::text(values,"hunt-policy")){
            std::istringstream in(*text);std::string extra;
            if(!(in>>reject_limit_)||(in>>extra)||reject_limit_>64){fail("invalid hunt rejection policy");return;}
        }
        if(!data_)fail("main quest requires loaded game data");
    }
    bool hunt(const HuntGoal& goal)override{
        if(failed_||goal.monster<=0)return false;
        if(goal_&&goal_->monster==goal.monster&&goal_->map==goal.map&&goal_->why==goal.why){goal_=goal;return true;}
        if(pending_)return false;
        goal_=goal;attempts_=rejections_=0;wait_until_=0;kills_=0;target_.reset();last_block_.clear();
        return true;
    }
    void stop()override{
        if(pending_)return;   // đòn đang chờ xác nhận vẫn phải được đóng
        goal_.reset();target_.reset();wait_until_=0;
        if(moving_&&!mover_.status().busy){mover_.cancel();moving_=false;}
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        const auto& view=io.view;const auto now=io.now_ms;
        if(view.fresh_for(view.session)&&!contracts::same_authority(bound_,view.session)){
            bound_=view.session;cooldown_.reset();target_.reset();
        }
        if(pending_)return tick_pending(io);
        if(moving_)return drive_mover(io);
        if(!goal_)return TickResult::idle;
        if(now<next_)return TickResult::working;
        next_=now+limits_.decision_ms;
        if(!io.budget.can_dispatch(view)||!io.start||!io.finish){block("authority/policy unavailable");return TickResult::working;}
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const auto* res=(goal_->map<=0||goal_->map==map)?resource(map,goal_->monster):nullptr;
        if(!res){
            // Nhiệm vụ đã nhận vẫn còn sau khi đi map hoặc hồi sinh: tới map có quái qua Mover (cổng đủ cấp).
            target_.reset();wait_until_=0;
            std::vector<std::pair<int,geo::Position>> maps;
            for(const auto& s:data_->spawns(goal_->monster)){
                if(s.map==map||(goal_->map>0&&s.map!=goal_->map))continue;
                if(const auto* r=resource(s.map,goal_->monster);r&&int(role.number(5))>=r->rule.min_level)maps.emplace_back(s.map,r->spawns.front());
            }
            for(const auto& [to,at]:maps)if(go(to,at,"monster="+std::to_string(goal_->monster)+" return-hunt=1 from="+std::to_string(map)+" to="+std::to_string(to))){
                moving_=true;return drive_mover(io);
            }
            block(goal_->map>0&&goal_->map==map?"hunt requires reviewed current-map monster/skill metadata":
                  "hunt map not reachable through reviewed level-eligible gates");
            return TickResult::working;
        }
        if(moving_==false&&!mover_.status().busy)mover_.cancel();
        if(attempts_>=1024){block("bounded hunt action budget exhausted");return TickResult::working;}
        auto seen=observed_hunt(res->rule,view);
        if(!seen){block("unarmed learned skill or alive role precondition not verified");return TickResult::working;}
        auto grid=terrain(map);
        if(!grid){block("hunt requires reviewed current-map monster/skill metadata");return TickResult::working;}
        geo::Population scene{seen->monsters,{},here,int(role.number(51)),0,false,{}};
        const auto id=target_.select(scene,view.session,task_id(),map,goal_->monster,6000);
        const auto* mob=scene.monster(id);
        const auto& rule=res->rule;
        trace(io,"hunt","task=",task_id()," progress=",kills_," visible=",seen->monsters.size()," target=",id,
              " distance=",mob?(here-mob->point).length():-1.f," range=",rule.range);
        std::vector<geo::Position> destinations;
        if(mob&&(here-mob->point).length()<=rule.range&&grid->clear(here,mob->point)){
            auto& learned=seen->learned.front();
            if(!cooldown_.ready(learned.id,learned.start,learned.cooldown,now)){block("waiting for observed skill or action cooldown");return TickResult::working;}
            learned.start=0;learned.cooldown=0;
            geo::CombatSkills skills{seen->book,{},seen->learned,true,{role.number(16),role.number(18),role.number(20)},std::int64_t(now)};
            scene.monsters=std::span<const geo::Monster>(mob,1);
            auto cast=plan_cast(view,io.budget,scene,skills,rule.skill,rule.range,true,io.schema,now,now+limits_.reply_ms,intent(io,"hunt-cast"));
            if(!cast.command){block(cast.result.reason);return TickResult::working;}
            Pending p;p.map=map;p.actor=id;p.request=cast.command->request;p.attack=std::move(*cast.command);p.hit.begin(p.attack);
            auto before="task="+task()+";map="+std::to_string(map)+";monster="+std::to_string(goal_->monster)+
                ";actor="+std::to_string(id)+";hp="+std::to_string(p.attack.target_hp_before);
            if(!io.start(p.request,before)){fail("hunt journal admission rejected");return TickResult::failed;}
            target_.admitted(id);++attempts_;
            const auto packet=p.attack.packet;
            pending_=std::move(p);
            if(!io.send(packet.command,packet.body)){(void)unresolved(io.finish);fail("hunt send failed; no replay");return TickResult::failed;}
            std::cout<<"main-step=QUEUED task="<<task()<<" kind=hunt-cast monster="<<goal_->monster<<" actor="<<id<<"\n"<<std::flush;
            return TickResult::working;
        }
        if(mob){
            // Tới một điểm trong tầm đánh, cách xa hơn sai số tới nơi; không đánh vào điểm xuất hiện tĩnh.
            const auto delta=here-mob->point;const auto length=delta.length();
            if(length>0){auto point=mob->point+delta*(float(rule.range)*0.45f/length);
                if(grid->walkable(point)&&grid->clear(point,mob->point))destinations.push_back(point);}
            if(destinations.empty()&&grid->walkable(mob->point))destinations.push_back(mob->point);
        }else{
            if(!wait_until_)wait_until_=now+limits_.reply_ms;
            if(now<wait_until_){block("waiting for visible quest monsters");return TickResult::working;}
            for(const auto& spawn:res->spawns){const auto distance=(here-spawn).length();
                if(std::isfinite(distance)&&distance>limits_.arrival_tolerance)destinations.push_back(spawn);}
            std::stable_sort(destinations.begin(),destinations.end(),[&](auto a,auto b){
                return (here-a).length()<(here-b).length();});
        }
        for(const auto& destination:destinations){
            if((here-destination).length()<=limits_.arrival_tolerance)continue;
            if(!go(map,destination,"monster="+std::to_string(goal_->monster)+" actor="+std::to_string(id)))continue;
            moving_=true;
            const auto r=drive_mover(io);
            if(moving_||r!=TickResult::working){target_.admitted(id);++attempts_;wait_until_=0;return r;}
        }
        block(destinations.empty()?"no reachable hunt approach":reason_);
        return TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const auto& id=io.view.session;
        for(const auto& value:ev.combat.hits){const auto& h=value.hit;
            if(h.source==id.role_id||h.target==id.role_id||(pending_&&h.target==pending_->actor))
                trace(io,"hit","source=",h.source," target=",h.target," kind=",h.kind," amount=",h.amount," hp=",h.hp);}
        if(!pending_||!contracts::same_authority(pending_->request.session,io.view.session))return;
        const int cmd=frame.command;
        pending_->hit.observe(cmd,ev,io.view.session,io.now_ms);
        if(cmd==183&&io.view.server_state){
            const auto& monsters=io.view.server_state->population.monsters;
            const auto mob=monsters.find(pending_->actor);
            if(mob!=monsters.end()&&mob->second&&mob->second->number(9)==0){
                pending_->hit.target_fell(io.view.session,io.now_ms);
                trace(io,"cast","target=",pending_->actor," died");
            }
        }
        if(cmd==45009||!ev.combat.hits.empty())trace(io,"cast","target=",pending_->actor," cmd=",cmd,
            " ack=",pending_->hit.ack().value_or(-1)," hit=",pending_->hit.hit().has_value()," ambiguous=",pending_->hit.ambiguous());
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        if(pending_){(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
    }
    [[nodiscard]] CapabilityStatus status()const override{return {bool(pending_)||moving_,reason_};}
};
} // namespace

std::unique_ptr<Hunter> make_hunter(const PolicyValues& policy,std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<BasicHunter>(policy,std::move(data),ports.mover);
}
} // namespace ktmbot::gameplay::combat
