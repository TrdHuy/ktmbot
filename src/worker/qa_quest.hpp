#pragma once
#include "../gameplay/quest/observed.hpp"
#include "../../libs/gametypes/src/contract/protocol.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <cmath>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace ktmbot::worker {
// Explicit QA-only proof of the ordinary starter talk-quest flow. It is not
// the autonomous goal engine and must not advertise B2 as supported.
struct QaQuestConfig {
    int task=0,npc=0,next_task=0;
    std::int64_t experience=0;
    std::uint64_t click_gap=0,deadline=0;
    std::string task_sha;
    bool drop_turn_in_receipt=false;
};
using QaStartIntent=std::function<bool(const contracts::ProtocolRequest&,const std::string&)>;
using QaFinishIntent=std::function<bool(const contracts::ProtocolOutcome&,const contracts::SessionIdentity&,const std::string&,bool)>;
class QaQuest {
    enum class Stage { open,offer,accept,talk,turnin,complete,reload,passed,failed,reconcile_turn_in };
    Stage stage_=Stage::open;
    gameplay::quest::Observed observed_;
    std::optional<contracts::ProtocolRequest> pending_;
    std::uint64_t generation_=0,sent_serial_=0,next_=0;
    std::int64_t before_level_=0,before_xp_=0,after_level_=0,after_xp_=0,actor_=-1,base_gain_=0;
    gameplay::quest::TurnInBaseline turn_in_;
    bool started_=false,next_round_=false,drop_requested_=false,drop_injected_=false;
    bool indeterminate(const QaFinishIntent& finish){
        if(!pending_||!finish||!finish({*pending_,contracts::RequestPhase::indeterminate,false,false},
            pending_->session,"quest receipt lost; reconcile, do not replay",false))return false;
        if(stage_==Stage::complete)
            std::cout<<"b2-turn-in-intent=INDETERMINATE generation="<<pending_->session.connection_generation
                     <<"\n"<<std::flush;
        return true;
    }
    int task_id(const QaQuestConfig& cfg)const{return next_round_?cfg.next_task:cfg.task;}
    static std::string label(Stage s){
        switch(s){case Stage::open:return "open";case Stage::offer:return "offer";case Stage::accept:return "accept";
        case Stage::talk:return "talk";case Stage::turnin:return "turnin";case Stage::complete:return "complete";
        default:return "terminal";}
    }
    bool menu_is(const QaQuestConfig& cfg,const std::string& param,bool absent=false)const{
        const auto& menu=observed_.menu();
        if(!menu||menu->dialog.actor_id!=actor_||menu->dialog.template_id!=cfg.npc||
           !menu->dialog.choices.contains(task_id(cfg))||menu->dialog.select_reward)return false;
        const auto it=menu->params.find(task_id(cfg));
        return absent?it==menu->params.end():it!=menu->params.end()&&it->second==param;
    }
    void fail(const std::string& why){stage_=Stage::failed;std::cout<<"b2-quest=FAIL reason="<<why<<"\n"<<std::flush;}
public:
    bool failed()const{return stage_==Stage::failed;}
    bool passed()const{return stage_==Stage::passed;}
    bool reload()const{return stage_==Stage::reload;}
    void bind(const ktmcore::session::World& world,const contracts::SessionIdentity& authority){
        observed_.bind(world,authority);
    }
    bool take_drop_request(){return std::exchange(drop_requested_,false);}
    void observe(const QaQuestConfig& cfg,int cmd,const ktmcore::session::WorldEvent& ev,const ktmcore::session::World& world,
                 const contracts::SessionIdentity& identity,std::uint64_t now){
        // QA-only fault at the receipt boundary: an actual server completion
        // is received, but the capability does not see that receipt before
        // its socket closes. A fresh role load must provide all proof.
        if(cfg.drop_turn_in_receipt&&!drop_injected_&&stage_==Stage::complete&&pending_&&
           contracts::same_authority(pending_->session,identity)&&cmd==139&&ev.task){
            const auto* row=std::get_if<std::vector<std::int32_t>>(&*ev.task);
            const auto* task=observed_.active(cfg.task);
            if(row&&row->size()==5&&task&&(*row)[0]==task->db_id&&(*row)[1]==cfg.task&&(*row)[2]==-2){
                drop_requested_=drop_injected_=true;
                std::cout<<"b2-turn-in-receipt=WITHHELD task="<<cfg.task<<" generation="
                         <<identity.connection_generation<<"\n"<<std::flush;
                return;
            }
        }
        observed_.observe(cmd,ev,world,identity,now);
    }
    void interrupted(const QaFinishIntent& finish){
        if(!started_||stage_==Stage::reload||stage_==Stage::reconcile_turn_in||passed()||failed())return;
        const bool saved=indeterminate(finish);
        if(saved&&stage_==Stage::complete){stage_=Stage::reconcile_turn_in;return;}
        fail("unexpected disconnect; no replay");
    }
    // A true return requests a fresh role load for persistence or reconciliation.
    bool tick(const QaQuestConfig& cfg,const contracts::CoreStateView& view,ktmcore::session::Receiver& receiver,
              const ktmcore::serialization::Schema& schema,std::uint64_t now,bool lease_valid,
              const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send){
        if(failed()||passed())return false;
        if(!lease_valid||!view.fresh_for(view.session)||!observed_.valid_for(view.session)||!start||!finish){fail("authority or journal unavailable");return false;}
        const auto& world=*view.server_state;const auto& role=world.character.role;
        if(stage_==Stage::reconcile_turn_in){
            if(!pending_||!gameplay::quest::reconciled_fixed_xp_turn_in(turn_in_,*pending_,view,observed_)){
                fail("fresh server state cannot reconcile turn-in; no replay");return false;
            }
            const std::string receipt="reloaded completed task and exact XP gain="+std::to_string(turn_in_.gain);
            if(!finish({*pending_,contracts::RequestPhase::confirmed,true,true},view.session,receipt,true)){
                fail("journal reconciliation rejected; no replay");return false;
            }
            pending_.reset();
            after_level_=role.number(5);after_xp_=role.number(9);
            // The recovery reconnect already verified persistence. Leave
            // generation_ at the original request's generation.
            stage_=Stage::reload;
            std::cout<<"b2-step=CONFIRMED task="<<cfg.task<<" stage=complete evidence="<<receipt<<"\n"
                     <<"b2-turn-in-reconcile=PASS task="<<cfg.task
                     <<" generation="<<view.session.connection_generation<<" replay=0\n"<<std::flush;
            return false;
        }
        if(stage_==Stage::reload){
            if(view.session.connection_generation<=generation_)return false;
            if(!observed_.completed(cfg.task)||observed_.active(cfg.task)||
               role.number(5)!=after_level_||role.number(9)!=after_xp_){fail("persisted role quest/XP postcondition mismatch");return false;}
            if(!next_round_){
                std::cout<<"b2-starter-reload=PASS task="<<cfg.task<<" role="<<view.session.role_id
                         <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
                // The ordinary server automatically grants the initial task at
                // first login. Verify a separate client-driven acceptance of its
                // source-config successor, which has the same quest giver.
                next_round_=true;stage_=Stage::open;started_=false;actor_=-1;next_=now+cfg.click_gap;
                return false;
            }
            const auto* successor=observed_.active(cfg.next_task);
            if(!successor||successor->db_id<=0||observed_.completed(cfg.next_task)){fail("successor acceptance not persisted");return false;}
            stage_=Stage::passed;
            std::cout<<"b2-quest=PASS task="<<cfg.task<<" role="<<view.session.role_id<<" before_level="<<before_level_
                     <<" before_exp="<<before_xp_<<" after_level="<<after_level_<<" after_exp="<<after_xp_
                     <<" reward_exp="<<cfg.experience<<" generation="<<view.session.connection_generation
                     <<" evidence=live-task-and-role-reload task_sha="<<cfg.task_sha
                     <<" next_task="<<cfg.next_task<<" next_db="<<successor->db_id<<"\n"<<std::flush;
            return false;
        }
        if(!started_){
            if(!next_round_&&(observed_.completed(cfg.task)||role.number(5)!=1)){fail("starter task must begin from real fresh role");return false;}
            if(next_round_&&(!observed_.completed(cfg.task)||observed_.active(cfg.next_task)||observed_.completed(cfg.next_task))){fail("successor must be unaccepted after starter reload");return false;}
            for(const auto& [id,npc]:world.population.residents)
                if(npc&&npc->number(2)==cfg.npc&&std::hypot(double(npc->number(5)-role.number(13)),double(npc->number(6)-role.number(14)))<=100){actor_=id;break;}
            if(actor_<0)return false; // harness owns bounded timeout if NPC never becomes visible
            started_=true;generation_=view.session.connection_generation;
            if(!next_round_){
                before_level_=role.number(5);before_xp_=role.number(9);
                if(const auto* task=observed_.active(cfg.task)){
                    if(task->db_id<=0||task->progress!=0){fail("unexpected starter grant progress");return false;}
                    stage_=Stage::talk;
                    std::cout<<"b2-starter-grant=SERVER task="<<cfg.task<<" db="<<task->db_id
                             <<" progress="<<task->progress<<" source=initial-role-snapshot\n"<<std::flush;
                }else std::cout<<"b2-starter-grant=MANUAL task="<<cfg.task<<"\n"<<std::flush;
            }
        }
        if(view.session.connection_generation!=generation_){fail("generation changed before proof");return false;}
        if(pending_){
            bool proof=false;std::string receipt;
            const auto* task=observed_.active(task_id(cfg));
            const bool new_menu=observed_.menu()&&observed_.menu()->serial>sent_serial_;
            switch(stage_){
            case Stage::open:proof=new_menu&&menu_is(cfg,"ACCPECT|STEP1");receipt="observed quest offer";break;
            case Stage::offer:proof=new_menu&&menu_is(cfg,"ACCPECT|STEP2");receipt="observed accept confirmation menu";break;
            case Stage::accept:proof=task&&task->db_id>0;receipt="server task accepted db="+std::to_string(task?task->db_id:0);break;
            case Stage::talk:proof=task&&task->progress>=1&&new_menu&&menu_is(cfg,"END|STEP1");receipt="server talk progress and turn-in offer";break;
            case Stage::turnin:proof=new_menu&&menu_is(cfg,"",true);receipt="server turn-in confirmation menu";break;
            case Stage::complete:proof=observed_.completed(cfg.task)&&!task&&
                observed_.gained()-base_gain_==cfg.experience;receipt="server task completed and exact XP gain="+std::to_string(cfg.experience);break;
            default:break;
            }
            if(proof){
                if(!finish({*pending_,contracts::RequestPhase::confirmed,true,true},view.session,receipt,false)){fail("journal resolution rejected");return false;}
                std::cout<<"b2-step=CONFIRMED task="<<task_id(cfg)<<" stage="<<label(stage_)<<" evidence="<<receipt<<"\n"<<std::flush;
                pending_.reset();
                if(stage_==Stage::complete){after_level_=role.number(5);after_xp_=role.number(9);stage_=Stage::reload;return true;}
                if(next_round_&&stage_==Stage::accept){stage_=Stage::reload;return true;}
                stage_=static_cast<Stage>(int(stage_)+1);next_=now+cfg.click_gap;
            }else if(now>=pending_->deadline_monotonic_ms){
                const bool saved=indeterminate(finish);
                if(saved&&stage_==Stage::complete){stage_=Stage::reconcile_turn_in;return true;}
                fail("postcondition timeout stage="+label(stage_));
            }
            return false;
        }
        if(now<next_)return false;
        auto npc=world.population.residents.find(actor_);
        if(npc==world.population.residents.end()||!npc->second||npc->second->number(2)!=cfg.npc||
           std::hypot(double(npc->second->number(5)-role.number(13)),double(npc->second->number(6)-role.number(14)))>100){fail("NPC not visible in verified reach");return false;}
        const bool talk=stage_==Stage::open||stage_==Stage::talk;
        std::optional<ktmcore::serialization::Frame> packet;
        if(!talk){
            const auto& menu=observed_.menu();
            if(!menu){fail("server menu missing");return false;}
            const auto choice=gameplay::npc::select(menu->dialog,view.session,cfg.npc,actor_,task_id(cfg));
            if(choice.kind!=gameplay::npc::Selection::Kind::choice){fail("selection not offered");return false;}
            packet=world.dialog_reply(schema,{menu->dialog.conversation_id,actor_,{}},choice.option,-1);
            if(!packet){fail("core refused dialog reply");return false;}
        }
        contracts::ProtocolRequest request{view.session,"qa.quest."+label(stage_),"qa-q-"+std::to_string(task_id(cfg))+"-"+label(stage_),now+cfg.deadline,true};
        std::string before="task="+std::to_string(task_id(cfg))+";actor="+std::to_string(actor_)+
            ";stage="+label(stage_)+";exp="+std::to_string(role.number(9));
        if(stage_==Stage::complete){
            const auto* active=observed_.active(cfg.task);
            if(!active||active->db_id<=0||active->progress<1||observed_.completed(cfg.task)){
                fail("turn-in has no eligible observed task");return false;
            }
            turn_in_={cfg.task,role.number(5),role.number(9),cfg.experience};
            before+=";task-db="+std::to_string(active->db_id)+";level="+std::to_string(turn_in_.level)+
                ";expected-exp="+std::to_string(turn_in_.gain);
            base_gain_=observed_.gained();
        }
        if(!start(request,before)){fail("journal admission rejected");return false;}
        pending_=request;sent_serial_=observed_.serial();
        bool ok=false;
        if(talk)ok=ktmcore::session::perform(receiver,schema,{ktmcore::session::PlayAction::Kind::talk,actor_},send)==ktmcore::session::ActionResult::sent;
        else ok=send(packet->command,packet->body);
        if(!ok){(void)indeterminate(finish);fail("send failed; no replay");return false;}
        std::cout<<"b2-step=QUEUED task="<<task_id(cfg)<<" stage="<<label(stage_)<<" actor="<<actor_<<"\n"<<std::flush;
        return false;
    }
};
}
