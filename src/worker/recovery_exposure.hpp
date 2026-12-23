#pragma once
#include "../../libs/gametypes/src/contract/protocol.hpp"
#include "../../libs/gametypes/src/contract/budget.hpp"
#include "../gameplay/quest/observed.hpp"
#include <ktmcore/serialization/message.hpp>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <string>

namespace ktmbot::worker {
// Explicit QA-only admission control. This neither changes authoritative HP
// nor sends a gameplay packet. Absence of the optional file leaves it disabled.
struct RecoveryExposurePolicy {
    std::uint64_t timeout_ms=0;
    bool valid()const{return timeout_ms>=1000&&timeout_ms<=1800000;}
    static std::optional<RecoveryExposurePolicy> parse(std::string_view text){
        std::istringstream input{std::string(text)};RecoveryExposurePolicy policy;std::string extra;
        if(!(input>>policy.timeout_ms)||(input>>extra)||!policy.valid())return {};
        return policy;
    }
};

class RecoveryExposure {
    enum class State { unused,holding,death,failed };
    State state_=State::unused;
    contracts::ProtocolRequest cast_;
    int task_=0,map_=0,target_count_=0;
    std::int64_t task_db_=0;
    std::uint64_t armed_at_=0,deadline_=0,timeout_=0;
    const ktmcore::serialization::Schema* schema_=nullptr; // immutable host schema
    std::string reason_;
    static std::optional<std::int64_t> number(const ktmcore::serialization::Object& row,int tag){
        std::optional<std::int64_t> value;
        for(const auto& [key,field]:row)if(key==tag){
            const auto* n=std::get_if<std::int64_t>(&field.data);
            if(!n||value)return {};value=*n;
        }
        return value;
    }
    void fields(std::uint64_t now)const{
        std::cout<<" task="<<task_<<" role="<<cast_.session.role_id<<" map="<<map_
                 <<" lease="<<cast_.session.lease_epoch<<" generation="<<cast_.session.connection_generation
                 <<" intent="<<cast_.intent_id<<" deadline_ms="<<deadline_;
        if(now)std::cout<<" monotonic_ms="<<now;
    }
    void fail(const char* reason,std::uint64_t now){
        if(state_!=State::holding)return;
        state_=State::failed;reason_=reason;
        std::cout<<"main-qa-recovery-exposure=FAIL reason="<<reason_;fields(now);std::cout<<"\n"<<std::flush;
    }
    bool context(const contracts::CoreStateView& view,const gameplay::quest::Observed& observed,
                 std::uint64_t now){
        if(!view.fresh_for(cast_.session)||!observed.valid_for(cast_.session)){
            fail("authority_changed",now);return false;
        }
        const auto& row=view.server_state->character.role.fields;
        const auto role=number(row,1),map=number(row,12),hp=number(row,16),max_hp=number(row,17);
        if(!role||*role!=cast_.session.role_id||!map||*map!=map_){
            fail("role_or_map_changed",now);return false;
        }
        if(!hp||!max_hp||*hp<0||*max_hp<=0||*hp>*max_hp){
            fail("own_health_unavailable",now);return false;
        }
        const auto* active=observed.active(task_);
        if(!active||active->task_id!=task_||active->db_id!=task_db_||
           active->progress<0||active->progress>=target_count_){
            fail("unfinished_hunt_changed",now);return false;
        }
        if(now<armed_at_){fail("clock_reversed",now);return false;}
        if(now>=deadline_){fail("no_authoritative_death_before_deadline",now);return false;}
        return true;
    }
public:
    bool holding()const{return state_==State::holding;}
    bool used()const{return state_!=State::unused;}
    bool failed()const{return state_==State::failed;}
    const std::string& reason()const{return reason_;}

    // The parent calls only after durable confirmation succeeds and clears its
    // pending cast. A miss, lethal hit or completed hunt cannot arm this hold.
    bool arm(const RecoveryExposurePolicy& policy,const contracts::ProtocolRequest& confirmed_cast,
             const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
             const gameplay::quest::Task& task,const gameplay::quest::Active& active,
             const ktmcore::protocol::Hit& hit,const ktmcore::serialization::Schema& schema,
             std::uint64_t now,bool pending_empty){
        if(used()||!policy.valid()||!pending_empty||!confirmed_cast.valid()||
           confirmed_cast.capability_id!="b1.combat.cast"||!confirmed_cast.has_side_effect||
           !budget.can_dispatch(view)||!view.fresh_for(confirmed_cast.session)||
           task.category!=0||(task.target_type!=1&&task.target_type!=2)||task.id<=0||
           active.task_id!=task.id||active.db_id<=0||active.progress<0||active.progress>=task.target_num||
           hit.source!=view.session.role_id||hit.target<=0||hit.target==view.session.role_id||
           (hit.kind!=4&&hit.kind!=5)||hit.amount<=0||hit.hp<=0||now==0||
           now>=confirmed_cast.deadline_monotonic_ms||now>UINT64_MAX-policy.timeout_ms)return false;
        const auto& row=view.server_state->character.role.fields;
        const auto role=number(row,1),map=number(row,12),hp=number(row,16),max_hp=number(row,17);
        if(!role||*role!=view.session.role_id||!map||*map<=0||*map>INT32_MAX||
           !hp||!max_hp||*hp<=0||*max_hp<=0||*hp>*max_hp)return false;
        cast_=confirmed_cast;task_=task.id;task_db_=active.db_id;map_=int(*map);target_count_=task.target_num;
        armed_at_=now;timeout_=policy.timeout_ms;deadline_=now+timeout_;schema_=&schema;state_=State::holding;
        std::cout<<"main-qa-recovery-exposure=ARMED";fields(now);
        std::cout<<" timeout_ms="<<timeout_<<" actor="<<hit.target<<" damage="<<hit.amount
                 <<" target_hp="<<hit.hp<<" own_hp="<<*hp<<"\n"<<std::flush;
        return true;
    }
    // Remains one-use for this MainQuest lifetime, including successful revival
    // and later binds. A reconnect while held invalidates the QA exposure.
    void rebound(){fail("rebind_during_hold",0);}
    void interrupted(){fail("connection_interrupted",0);}
    bool gate(const std::optional<RecoveryExposurePolicy>& policy,bool recovery_enabled,
              const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
              const gameplay::quest::Observed& observed,std::uint64_t now,bool pending_empty){
        if(!holding())return failed();
        if(!policy||!recovery_enabled||policy->timeout_ms!=timeout_)fail("qa_policy_changed",now);
        else if(!pending_empty)fail("pending_action_during_hold",now);
        else if(!contracts::same_authority(budget.session,cast_.session)||!budget.worker_owns_lease||
                !budget.online||!budget.policy_allows)fail("worker_authority_lost",now);
        else (void)context(view,observed,now);
        return true; // observations/pulses continue; no new gameplay admission
    }
    void observe(int command,const ktmcore::session::World& world,
                 const contracts::SessionIdentity& authority,const gameplay::quest::Observed& observed,
                 std::uint64_t now,std::span<const std::uint8_t> payload){
        if(!holding())return;
        const contracts::CoreStateView view{authority,&world,now,false};
        if(!context(view,observed,now))return;
        if(number(world.character.role.fields,16)!=std::optional<std::int64_t>{0})return;
        bool own=false;
        if(command==183){
            // Pinned server SendObjectDiedToClients sends just ASCII RoleID.
            const std::string text(payload.begin(),payload.end());
            own=text==std::to_string(cast_.session.role_id);
        }else if(command==166&&schema_){
            auto row=ktmcore::serialization::decode_message(*schema_,"sprite_life_change_data",payload,{1});
            if(row){
                const auto role=number(*row,1),hp=number(*row,2),max_hp=number(*row,5);
                // Zero HP may be omitted physically by protobuf; use the same
                // Codec defaults and require the real positive maximum field.
                own=role&&*role==cast_.session.role_id&&hp&&*hp==0&&max_hp&&*max_hp>0&&
                    max_hp==number(world.character.role.fields,17);
            }
        }
        if(!own)return;
        state_=State::death;
        std::cout<<"main-qa-recovery-exposure=DEATH";fields(now);
        std::cout<<" command="<<command<<" hp=0\n"<<std::flush;
    }
};
} // namespace ktmbot::worker
