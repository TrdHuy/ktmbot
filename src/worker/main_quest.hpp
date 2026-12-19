#pragma once
#include "../gameplay/quest/mainline.hpp"
#include "../gameplay/movement/grid.hpp"
#include "qa_quest.hpp" // shared journal callback types; no QA quest logic is invoked
#include "attribute_session.hpp"
#include <openssl/sha.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <limits>
#include <algorithm>
#include <utility>

namespace ktmbot::worker {
namespace mq=gameplay::quest;
namespace gm=gameplay::movement;
namespace geo=ktmcore::gameplay;
struct QuestResources {
    mq::Catalog tasks;
    struct Npc {int map,code;geo::Position point;};
    std::vector<Npc> npcs;
    std::map<int,std::shared_ptr<const gm::Grid>> grids;
    gm::MoveLimits limits;
    std::string config_sha,resource_sha;
    int search_limit=0;
    unsigned max_completed=0;
    std::optional<AttributePolicy> attribute_policy;
    std::uint64_t decision_ms=0,move_wait_ms=0,reply_ms=0;
    static std::string read(const std::filesystem::path& p,std::size_t max){
        if(std::filesystem::file_size(p)>max)throw std::runtime_error("quest resource exceeds budget");
        std::ifstream file(p,std::ios::binary);
        if(!file)throw std::runtime_error("quest resource missing");
        return {std::istreambuf_iterator<char>(file),{}};
    }
    static std::string hash(std::string_view s){
        unsigned char digest[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),digest);
        std::ostringstream out;out<<std::hex<<std::setfill('0');
        for(auto b:digest)out<<std::setw(2)<<unsigned(b);
        return out.str();
    }
    static std::shared_ptr<const QuestResources> load(const std::filesystem::path& dir){
        auto r=std::make_shared<QuestResources>();
        std::ifstream cfg(dir/"policy.txt");
        std::string extra,npc_sha;
        if(!(cfg>>r->config_sha>>r->resource_sha>>npc_sha>>r->decision_ms>>r->move_wait_ms>>r->reply_ms
            >>r->search_limit>>r->limits.max_waypoints>>r->limits.origin_tolerance>>r->limits.arrival_tolerance
            >>r->max_completed)||(cfg>>extra)||r->decision_ms<500||r->decision_ms>60000||
            r->move_wait_ms<1000||r->move_wait_ms>120000||r->reply_ms<1000||r->reply_ms>60000||
            r->search_limit<=0||r->search_limit>200000||!r->limits.valid()||r->limits.max_waypoints>128||
            !r->max_completed||r->max_completed>1000||r->resource_sha.size()!=64)
            throw std::runtime_error("invalid bounded quest policy");
        const auto xml=read(dir/"SystemTasks.xml",16*1024*1024);
        if(hash(xml)!=r->config_sha)throw std::runtime_error("quest XML SHA mismatch");
        std::string err;auto tasks=mq::Catalog::load(xml,r->config_sha,err);
        if(!tasks)throw std::runtime_error("invalid quest XML: "+err);
        r->tasks=std::move(*tasks);
        const auto index=read(dir/"maps.txt",1024*1024);
        const auto npcs=read(dir/"npcs.txt",1024*1024);
        if(hash(index+npcs)!=npc_sha)throw std::runtime_error("quest resource index SHA mismatch");
        std::istringstream maps(index);int map,width,height;std::string mask_sha;
        while(maps>>map>>width>>height>>mask_sha){
            if(map<=0||r->grids.contains(map)||r->grids.size()>=16)throw std::runtime_error("invalid or duplicate map");
            auto file=dir/("obs-"+std::to_string(map)+".bin");
            if(hash(read(file,16*1024*1024))!=mask_sha)throw std::runtime_error("collision SHA mismatch");
            r->grids.emplace(map,gm::Grid::load(width,height,file));
        }
        if(!maps.eof()||r->grids.empty())throw std::runtime_error("invalid map index");
        std::istringstream points(npcs);int code,x,y;
        while(points>>map>>code>>x>>y){
            if(code<=0||!r->grids.contains(map)||r->npcs.size()>=100000)throw std::runtime_error("invalid NPC index");
            if(r->grids.at(map)->walkable({float(x),float(y)}))r->npcs.push_back({map,code,{float(x),float(y)}});
        }
        if(!points.eof()||r->npcs.empty())throw std::runtime_error("invalid NPC index");
        if(std::filesystem::exists(dir/"attribute-policy.txt"))r->attribute_policy=AttributePolicy::load(dir/"attribute-policy.txt");
        return r;
    }
    std::optional<geo::Position> landmark(int map,int code,geo::Position here)const{
        std::optional<geo::Position> best;
        float distance=std::numeric_limits<float>::max();
        for(const auto& n:npcs)if(n.map==map&&n.code==code){
            auto d=(n.point-here).length();if(d<distance){best=n.point;distance=d;}
        }
        return best;
    }
};

// General mainline driver: chooses tasks and NPCs from read-only source plus
// observed active/history/menu data, never QA task IDs or synthetic progress.
// Current dispatch scope is same-map talk/quiz with fixed rewards; other
// targets deliberately block. Reconnect for movement is a conservative
// position-proof fallback, not the final high-throughput movement design.
class MainQuest {
    enum class Kind { move,open,offer,accept,turnin,complete,answer };
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind;
        int task=0,map=0,npc=0,progress=0;
        std::int64_t actor=0,db=0;
        std::uint64_t serial=0;
        geo::Position target{};
        std::int64_t gain=0,silver=0,bound=0;
        std::map<int,std::int64_t> items;
        bool reloading=false;
    };
    mq::Observed observed_;
    AttributeSession attributes_;
    std::optional<Pending> pending_;
    std::uint64_t next_=0,sequence_=0;
    unsigned completed_=0;
    bool failed_=false,done_=false,final_reload_=false;
    int final_task_=0;
    std::int64_t final_level_=0,final_xp_=0;
    std::uint64_t final_generation_=0;
    std::string last_reason_;
    void block(std::string why){
        if(why!=last_reason_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_reason_=std::move(why);}
    }
    void fail(const std::string& why){failed_=true;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    static const char* label(Kind k){
        switch(k){case Kind::move:return "move";case Kind::open:return "open";case Kind::offer:return "offer";
            case Kind::accept:return "accept";case Kind::turnin:return "turnin";case Kind::complete:return "complete";case Kind::answer:return "answer";}
        return "invalid";
    }
    static bool same_role(const contracts::SessionIdentity& a,const contracts::SessionIdentity& b){
        return a.bot_id==b.bot_id&&a.world_id==b.world_id&&a.role_id==b.role_id&&a.lease_epoch==b.lease_epoch;
    }
    bool unresolved(const QaFinishIntent& finish){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},
                      pending_->request.session,"mainline lost receipt; no replay",false);
    }
public:
    bool failed()const{return failed_;}
    bool done()const{return done_;}
    bool scene_pulse_allowed()const{return !pending_||pending_->kind!=Kind::move;}
    void bind(const ktmcore::session::World& w,const contracts::SessionIdentity& id){observed_.bind(w,id);attributes_.bind();}
    void observe(int cmd,const ktmcore::session::WorldEvent& ev,const ktmcore::session::World& w,
                 const contracts::SessionIdentity& id,std::uint64_t now){observed_.observe(cmd,ev,w,id,now);attributes_.observe(cmd,ev,id,now);}
    void interrupted(const QaFinishIntent& finish){
        if(final_reload_)attributes_.interrupted(finish);
        if(pending_&&!pending_->reloading){(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
    }
    // true requests a normal fresh role load; no command is resent.
    bool tick(const QuestResources& cfg,const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
              ktmcore::session::Receiver& receiver,const ktmcore::serialization::Schema& schema,std::uint64_t now,
              const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send){
        if(failed_||done_)return false;
        if(!budget.can_dispatch(view)||!observed_.valid_for(view.session)||!start||!finish){block("authority/policy unavailable");return false;}
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        if(final_reload_){
            if(view.session.connection_generation<=final_generation_)return false;
            if(!observed_.loaded_completion(final_task_,final_level_,final_xp_)){
                fail("final quest state did not persist");return false;
            }
            if(cfg.attribute_policy&&!attributes_.done()){
                bool reload=attributes_.tick(*cfg.attribute_policy,view,budget,schema,now,cfg.reply_ms,start,finish,send);
                if(attributes_.failed())fail("B3 attribute slice failed");
                if(!attributes_.done())return reload;
            }
            done_=true;
            std::cout<<"main-quest=PASS count="<<completed_<<" last="<<final_task_<<" level="<<final_level_
                     <<" xp="<<final_xp_<<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation
                     <<" config_sha="<<cfg.config_sha<<"\n"<<std::flush;
            return false;
        }
        if(pending_){
            auto& p=*pending_;const auto* task=cfg.tasks.find(p.task);
            if(!task||!same_role(p.request.session,view.session)){fail("pending task authority changed");return false;}
            const bool newer=view.session.connection_generation>p.request.session.connection_generation;
            const auto* active=observed_.active(p.task);
            const auto& menu=observed_.menu();
            const bool new_menu=menu&&menu->serial>p.serial&&menu->dialog.actor_id==p.actor&&
                menu->dialog.template_id==p.npc&&!menu->dialog.select_reward;
            auto param=[&]()->std::string{
                if(!new_menu)return {};
                auto it=menu->params.find(p.task);return it==menu->params.end()?std::string{}:it->second;
            };
            bool proof=false,turned=false;
            if(p.kind==Kind::move){
                if(p.reloading&&newer){
                    proof=map==p.map&&(here-p.target).length()<=cfg.limits.arrival_tolerance;
                    if(!proof){fail("fresh role position did not reach goal; no replay");return false;}
                }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                    if(!unresolved(finish)){fail("movement journal update rejected");return false;}
                    p.reloading=true;return true;
                }
            }else if(newer){fail("unexpected generation change; no replay");return false;}
            else {
                switch(p.kind){
                case Kind::open:
                    if(active&&task->target_type==0)
                        proof=new_menu&&mq::ready(*task,*active)&&param()=="END|STEP1";
                    else if(active&&task->target_type==8)
                        proof=new_menu&&(param()=="END|STEP1"||(menu->dialog.choices.contains(100)&&mq::quiz_answer(task->question).has_value()));
                    else proof=new_menu&&menu->dialog.choices.contains(p.task)&&param()=="ACCPECT|STEP1";
                    break;
                case Kind::offer:
                    if(task->target_type==8)
                        proof=active&&active->db_id>0&&new_menu&&menu->dialog.choices.contains(100);
                    else proof=new_menu&&param()=="ACCPECT|STEP2"&&menu->dialog.choices.contains(p.task);
                    break;
                case Kind::accept:proof=active&&active->db_id>0;break;
                case Kind::turnin:proof=new_menu&&menu->dialog.choices.size()==1&&menu->dialog.choices.contains(p.task)&&param().empty();break;
                case Kind::complete:case Kind::answer:
                    proof=observed_.completed(p.task)&&!active&&mq::rewards_observed(*task,p.items,world,
                         observed_.gained()-p.gain,p.silver,p.bound);turned=proof;break;
                default:break;
                }
            }
            if(proof){
                const std::string receipt=std::string("server ")+label(p.kind)+" task="+std::to_string(p.task)+
                    ";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+
                    ";level="+std::to_string(role.number(5))+(p.kind==Kind::move?
                    ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14)):"");
                if(!finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,receipt,newer)){
                    fail("journal receipt rejected");return false;
                }
                std::cout<<"main-step=CONFIRMED task="<<p.task<<" kind="<<label(p.kind)<<" generation="
                         <<view.session.connection_generation<<"\n"<<std::flush;
                const auto task_id=p.task;pending_.reset();next_=now+cfg.decision_ms;last_reason_.clear();
                if(turned){
                    ++completed_;
                    std::cout<<"main-task=COMPLETE task="<<task_id<<" count="<<completed_<<" level="<<role.number(5)
                             <<" xp="<<role.number(9)<<"\n"<<std::flush;
                    if(completed_>=cfg.max_completed){
                        final_task_=task_id;final_level_=role.number(5);final_xp_=role.number(9);
                        final_generation_=view.session.connection_generation;final_reload_=true;return true;
                    }
                }
            }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                (void)unresolved(finish);fail("server postcondition timed out; no replay");
            }
            return false;
        }
        if(now<next_)return false;
        next_=now+cfg.decision_ms;
        if(role.number(16)<=0){block("role dead; revive capability unavailable");return false;}
        auto goal=mq::main_goal(cfg.tasks,observed_,int(role.number(5)),int(role.number(3)),int(role.number(4)));
        if(!goal.task){block(goal.reason);return false;}
        const auto& t=*goal.task;
        if(t.target_type!=0&&t.target_type!=8){block("target type "+std::to_string(t.target_type)+" not yet dispatched");return false;}
        auto active=observed_.active(t.id);
        const int code=active?(mq::ready(t,*active)?t.destination_npc:t.target_npc):t.source_npc;
        // For talk quests TargetMapCode is sometimes a stale hint even when
        // the NPC is in the current starter map. Require source NPC presence
        // in this map rather than infer a forced transfer from that hint.
        const auto target=cfg.landmark(map,code,here);
        if(!target||!cfg.grids.contains(map)){block("target NPC not in verified current-map metadata");return false;}
        std::int64_t actor=0;float best=std::numeric_limits<float>::max();
        for(const auto& [id,npc]:world.population.residents)
            if(npc&&npc->number(2)==code){
                geo::Position p{float(npc->number(5)),float(npc->number(6))};
                auto d=(here-p).length();if(d<best&&(*target-p).length()<=cfg.limits.arrival_tolerance){best=d;actor=id;}
            }
        Pending p;
        p.task=t.id;p.map=map;p.npc=code;p.actor=actor;p.target=*target;p.serial=observed_.serial();
        p.progress=active?active->progress:0;p.db=active?active->db_id:0;
        auto intent=[&](const char* op){return std::string("main-")+std::to_string(view.session.lease_epoch)+"-"+
            std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;};
        std::optional<ktmcore::serialization::Frame> packet;
        if((here-*target).length()>cfg.limits.arrival_tolerance){
            auto plan=gm::plan_move(view,budget,gm::terrain(cfg.grids.at(map),cfg.search_limit),*target,cfg.limits,
                                   schema,now,now+cfg.move_wait_ms,intent("move"));
            if(!plan.command){block(plan.result.reason);return false;}
            p.kind=Kind::move;p.request=plan.command->request;packet=std::move(plan.command->packet);
        }else{
            if(!actor){block("waiting for observed NPC actor");return false;}
            const auto& menu=observed_.menu();
            auto decision=mq::talk_decision(t,active,menu?&*menu:nullptr,view.session,actor,code);
            switch(decision.action){
            case mq::TalkAction::open:p.kind=Kind::open;break;
            case mq::TalkAction::offer:p.kind=Kind::offer;break;
            case mq::TalkAction::accept:p.kind=Kind::accept;break;
            case mq::TalkAction::turnin:p.kind=Kind::turnin;break;
            case mq::TalkAction::complete:p.kind=Kind::complete;break;
            case mq::TalkAction::answer:p.kind=Kind::answer;break;
            default:block(decision.reason);return false;
            }
            if(p.kind==Kind::complete||p.kind==Kind::answer){
                if(!active||!mq::reward_capacity(t,world)||t.bound_coins!=0){
                    block("reward capacity/shape not verified");return false;
                }
                p.items=*mq::item_totals(world);p.gain=observed_.gained();p.silver=role.number(7);p.bound=role.number(41);
            }
            if(p.kind!=Kind::open){
                if(!menu){fail("dialog unexpectedly absent");return false;}
                auto choice=gameplay::npc::select(menu->dialog,view.session,code,actor,decision.choice);
                if(choice.kind!=gameplay::npc::Selection::Kind::choice){block(choice.reason);return false;}
                packet=world.dialog_reply(schema,{menu->dialog.conversation_id,actor,{}},choice.option,-1);
                if(!packet){block("core rejected dialog reply");return false;}
            }
            p.request={view.session,std::string("main.quest.")+label(p.kind),intent(label(p.kind)),now+cfg.reply_ms,true};
        }
        auto before="task="+std::to_string(t.id)+";map="+std::to_string(map)+";db="+std::to_string(p.db)+
            ";actor="+std::to_string(actor)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(target->x))+";target-y="+std::to_string(int(target->y));
        if(!start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return false;}
        pending_=std::move(p);
        bool ok=false;
        if(packet)ok=send(packet->command,packet->body);
        else ok=ktmcore::session::perform(receiver,schema,{ktmcore::session::PlayAction::Kind::talk,actor},send)==ktmcore::session::ActionResult::sent;
        if(!ok){(void)unresolved(finish);fail("send failed; no replay");return false;}
        std::cout<<"main-step=QUEUED task="<<t.id<<" kind="<<label(pending_->kind)<<" npc="<<code<<"\n"<<std::flush;
        return false;
    }
};
}
