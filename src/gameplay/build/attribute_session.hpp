#pragma once
#include "core_snapshot.hpp"
#include "journal.hpp"
#include "core_plan.hpp"
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <numeric>

namespace ktmbot::worker {
namespace ap=gameplay::progression;
struct AttributePolicy {
    gameplay::build::Preference preference;
    std::int64_t cap=0;
    static AttributePolicy load(const std::filesystem::path& file){
        AttributePolicy out;std::ifstream in(file);std::string extra;
        auto& w=out.preference.attribute_weights;
        if(!(in>>w[0]>>w[1]>>w[2]>>w[3]>>out.cap)||(in>>extra)||out.cap<=0||out.cap>10000||
           std::any_of(w.begin(),w.end(),[](int n){return n<0||n>10000;})||std::accumulate(w.begin(),w.end(),0)==0)
            throw std::runtime_error("invalid bounded attribute policy");
        return out;
    }
};
// Explicit opt-in B3 slice. Ask for the ordinary own-role profile, reserve
// an intent, use the existing B3 planner and core encoder, then verify a
// matching server ACK + attribute report and a second profile query (50001)
// on the same session, like the client refreshing its attribute panel after
// the result (PlayZone_Network.cs:640-657). Never reconnects for proof.
// No point balance is guessed from level or static metadata.
class AttributeSession {
    enum class Stage { query,await_profile,await_allocation,verify,await_verify_profile,passed,failed };
    Stage stage_=Stage::query;
    std::optional<ap::AttributeEvent> report_;
    std::optional<contracts::ProtocolRequest> pending_;
    ap::Journal journal_;
    std::uint64_t deadline_=0,sent_at_=0;
    std::int64_t remaining_before_=0,remaining_after_=0,spent_=0;
    std::array<std::int64_t,4> minimum_{};
    bool indeterminate_=false;
    void fail(const char* why){stage_=Stage::failed;std::cout<<"b3-attributes=FAIL reason="<<why<<"\n"<<std::flush;}
    bool mark_uncertain(const contracts::FinishIntent& finish){
        if(!pending_)return true;
        if(indeterminate_)return true;
        indeterminate_=finish&&finish({*pending_,contracts::RequestPhase::indeterminate,false,false},
                                  pending_->session,"B3 allocation interrupted; no replay",false);
        if(indeterminate_)journal_.on_disconnect();
        return indeterminate_;
    }
    std::string receipt()const{
        return "server remaining="+std::to_string(remaining_before_)+"->"+std::to_string(remaining_after_)+
               ";spent="+std::to_string(spent_)+";profile re-queried in session";
    }
public:
    bool done()const{return stage_==Stage::passed;}
    bool failed()const{return stage_==Stage::failed;}
    void bind(){report_.reset();}
    void observe(int cmd,const ktmcore::session::WorldEvent& ev,const contracts::SessionIdentity& id,std::uint64_t now){
        if(cmd==50001&&ev.profile.row){
            // RoleAttributes.cs: remaining=1, Str=13, Dex=14, Sta=15, Int=16.
            // Reorder to CSPropAddPoint's Str,Int,Dex,Constitution order.
            const auto* row=ap::detail::field(*ev.profile.row,1);
            if(!row)return;
            auto attrs=std::get_if<ktmcore::serialization::Object>(&row->data);
            if(!attrs)return;
            ap::Attributes a;
            auto points=ap::detail::number(*attrs,1);
            if(!points||*points<0||*points>INT32_MAX)return;
            a.remaining=*points;
            constexpr int fields[]={13,16,14,15};
            for(int i=0;i<4;++i){auto n=ap::detail::number(*attrs,fields[i]);if(!n||*n<0||*n>INT32_MAX)return;a.current[i]=*n;}
            report_=ap::AttributeEvent{id,a,now};
        }else if(cmd==516&&pending_&&ev.profile.allocated.has_value())journal_.attribute_ack(id,*ev.profile.allocated);
    }
    // Phiên kết thúc: đóng ý định dở là indeterminate; bộ não này không có phiên sau.
    void interrupted(const contracts::FinishIntent& finish){
        if(stage_==Stage::passed||stage_==Stage::failed)return;
        if(pending_){
            if(!mark_uncertain(finish))fail("cannot journal ambiguous allocation");
            else stage_=Stage::failed;
        }else stage_=Stage::query;
    }
    // Trả true khi vừa gửi gói (nhịp này đã dùng). No 516 is ever resent.
    bool tick(const AttributePolicy& policy,const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
              const ktmcore::serialization::Schema& schema,std::uint64_t now,std::uint64_t reply_ms,
              const contracts::StartIntent& start,const contracts::FinishIntent& finish,const ktmcore::session::Send& send){
        if(done()||failed())return false;
        if(!budget.can_dispatch(view)||!start||!finish)return false;
        if(stage_==Stage::query||stage_==Stage::verify){
            report_.reset();
            auto packet=ktmcore::session::Outgoing{schema,view.session.role_id,true}.profile("");
            if(!packet||!send(packet->command,packet->body)){
                if(stage_==Stage::verify)(void)mark_uncertain(finish);
                fail("own profile query failed");return false;
            }
            deadline_=now+reply_ms;stage_=stage_==Stage::query?Stage::await_profile:Stage::await_verify_profile;
            return false;
        }
        auto observation=ap::from_core(view,0,0,report_,false);
        if(stage_==Stage::await_profile&&observation.attributes){
            auto plan=gameplay::build::plan_attributes(observation,policy.preference,policy.cap);
            if(!plan){fail("no verified allocatable potential");return false;}
            remaining_before_=observation.attributes->remaining;spent_=plan->total;remaining_after_=remaining_before_-spent_;
            minimum_=observation.attributes->current;
            for(int i=0;i<4;++i){if(minimum_[i]>INT32_MAX-plan->increase[i]){fail("attribute overflow");return false;}minimum_[i]+=plan->increase[i];}
            ap::Target target;target.kind=ap::ChangeKind::attributes;target.attribute_points_after=remaining_after_;target.minimum_attributes=minimum_;
            contracts::ProtocolRequest request{view.session,"b3.attributes.allocate","attributes-"+
                std::to_string(view.session.lease_epoch)+"-"+std::to_string(view.session.connection_generation),now+reply_ms,true};
            auto packet=gameplay::skills::attribute_packet(schema,view.session.role_id,*plan);
            if(!packet||!journal_.reserve(request,target,budget,observation,now)||
               !start(request,"remaining="+std::to_string(remaining_before_)+";spend="+std::to_string(spent_))){fail("allocation admission refused");return false;}
            pending_=request;sent_at_=now;deadline_=request.deadline_monotonic_ms;stage_=Stage::await_allocation;
            if(!journal_.sent(view.session,now)||!send(packet->command,packet->body)){
                (void)mark_uncertain(finish);
                fail("allocation send ambiguous; no replay");return false;
            }
            std::cout<<"b3-attributes=QUEUED role="<<view.session.role_id<<" level="<<observation.level
                     <<" remaining="<<remaining_before_<<" spend="<<spent_<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
            return false;
        }
        if(stage_==Stage::await_allocation){
            auto outcome=journal_.observe(observation);
            if(outcome.phase==contracts::CapabilityPhase::failed){
                if(!finish({*pending_,contracts::RequestPhase::rejected,true,true},view.session,"server rejected allocation",false)){fail("allocation rejection journal failed");return false;}
                pending_.reset();fail("server rejected allocation");return false;
            }
            if(outcome.succeeded_for(view.session)||now>=deadline_){
                // Kết quả trực tiếp (hoặc hết hạn) luôn được đối chiếu bằng lần hỏi profile thứ hai trên cùng phiên,
                // như client làm mới bảng điểm. Hết hạn thì đối chiếu, không bao giờ gửi lại 516.
                stage_=Stage::verify;return false;
            }
        }else if(stage_==Stage::await_verify_profile&&observation.attributes){
            const auto& a=*observation.attributes;
            bool applied=a.remaining==remaining_after_;
            for(int i=0;i<4;++i)applied=applied&&a.current[i]>=minimum_[i];
            if(!pending_){fail("allocation intent missing at verification");return false;}
            if(!applied){
                const bool untouched=a.remaining==remaining_before_;
                if(untouched&&finish({*pending_,contracts::RequestPhase::rejected,true,true},view.session,
                                     "server profile unchanged remaining="+std::to_string(a.remaining),false)){
                    pending_.reset();fail("server did not apply allocation");return false;
                }
                (void)mark_uncertain(finish);
                fail("profile does not prove allocation");return false;
            }
            if(!finish({*pending_,contracts::RequestPhase::confirmed,true,true},view.session,receipt(),false)){
                fail("allocation receipt refused");return false;
            }
            std::cout<<"b3-attributes=PASS role="<<view.session.role_id<<" level="<<observation.level
                     <<" remaining_before="<<remaining_before_<<" remaining_after="<<remaining_after_<<" spent="<<spent_
                     <<" generation="<<view.session.connection_generation<<" evidence=server-profile\n"<<std::flush;
            pending_.reset();stage_=Stage::passed;
        }else if(now>=deadline_){
            if(stage_==Stage::await_verify_profile)(void)mark_uncertain(finish);
            fail("own profile timed out");
        }
        return false;
    }
};
}
