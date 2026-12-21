#pragma once
#include "../gameplay/build/config.hpp"
#include "../gameplay/npc/dialogue.hpp"
#include "../gameplay/progression/core_snapshot.hpp"
#include "../gameplay/progression/journal.hpp"
#include "qa_quest.hpp"
#include <ktmcore/session/world.hpp>
#include <iostream>

namespace ktmbot::worker {
namespace ap=gameplay::progression;
// Gia nhập phái theo đúng đường của GameServer: nói chuyện với NPC Chưởng Môn
// (ScriptID 152, LuaScripts/NPC/Common/ChuongMon.lua, OnSelection lựa chọn 1) rồi chọn
// lựa chọn do policy chỉ định. Server không có lệnh TCP "vào phái" riêng.
// Vòng đời theo mẫu AttributeSession:
//   đọc trạng thái server -> ghi intent -> gửi đúng MỘT gói 50006 -> chờ 50003 của chính
//   mình -> đăng nhập lại -> role nạp lại từ server phải mang phái đã chọn.
// Mất ACK hoặc mất kết nối: đánh dấu chưa rõ, KHÔNG gửi lại. Chỉ khi đăng nhập lại chứng
// minh phái vẫn là 0 mới được thử lại, tối đa policy.attempts lần gửi.
class FactionSession {
    enum class Stage { await_dialog,await_confirm,reload,await_reload_role,passed,failed };
    Stage stage_=Stage::await_dialog;
    std::optional<gameplay::npc::Dialog> dialog_;
    std::optional<contracts::ProtocolRequest> pending_;
    ap::Journal journal_;
    std::uint64_t deadline_=0,wait_until_=0,reload_until_=0,faction_event_ms_=0;
    int attempts_used_=0,faction_=0;
    bool indeterminate_=false,no_op_=false;
    static bool newer_role(const contracts::SessionIdentity& old,const contracts::SessionIdentity& current){
        return old.bot_id==current.bot_id&&old.world_id==current.world_id&&old.role_id==current.role_id&&
               old.lease_epoch==current.lease_epoch&&current.connection_generation>old.connection_generation;
    }
    void fail(const char* why){stage_=Stage::failed;std::cout<<"b3-faction=FAIL reason="<<why<<"\n"<<std::flush;}
    bool mark_uncertain(const QaFinishIntent& finish){
        if(!pending_)return true;
        if(indeterminate_)return true;
        indeterminate_=finish&&finish({*pending_,contracts::RequestPhase::indeterminate,false,false},
                                  pending_->session,"B3 faction join pending fresh role; no replay",false);
        if(indeterminate_)journal_.on_disconnect();
        return indeterminate_;
    }
public:
    [[nodiscard]] bool done()const{return stage_==Stage::passed;}
    [[nodiscard]] bool failed()const{return stage_==Stage::failed;}
    [[nodiscard]] bool already_member()const{return no_op_;}
    [[nodiscard]] int attempts_used()const{return attempts_used_;}
    // Gọi sau mỗi lần đăng nhập lại: xóa mọi quan sát của phiên cũ.
    void bind(){dialog_.reset();faction_event_ms_=0;}
    // Host đưa hội thoại NPC đang mở (lấy từ menu đã quan sát).
    void observe_dialog(const gameplay::npc::Dialog& dialog){dialog_=dialog;}
    // `id` là danh tính phiên đang nhận gói. Gói của phiên khác bị bỏ qua. Dấu thời gian một mình
    // không xác nhận gì: Journal còn đòi role của chính mình đã mang đúng phái đích.
    void observe(int cmd,const ktmcore::session::WorldEvent&,const contracts::SessionIdentity& id,std::uint64_t now){
        if(cmd!=50003||!pending_||!contracts::same_authority(id,pending_->session))return;
        faction_event_ms_=now;
    }
    // Mất kết nối: gói đã gửi thì chuyển sang chờ đăng nhập lại; chưa gửi thì bắt đầu lại từ đầu.
    void interrupted(const QaFinishIntent& finish,std::uint64_t now,std::uint64_t wait_ms){
        if(stage_==Stage::passed||stage_==Stage::failed||stage_==Stage::reload||stage_==Stage::await_reload_role)return;
        if(pending_){
            if(mark_uncertain(finish)){stage_=Stage::reload;reload_until_=now+wait_ms;}
            else fail("cannot journal ambiguous faction join");
        }else{dialog_.reset();stage_=Stage::await_dialog;wait_until_=0;}
    }
    // Trả true khi cần đăng nhập lại bình thường. Không bao giờ gửi lại 50006 khi kết quả chưa rõ.
    bool tick(const gameplay::build::ProgressionPolicy& policy,const gameplay::build::Catalog& catalog,
              const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
              const ktmcore::serialization::Schema& schema,std::uint64_t now,std::uint64_t reply_ms,
              const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send){
        if(done()||failed())return false;
        if((stage_==Stage::reload||stage_==Stage::await_reload_role)&&reload_until_&&now>=reload_until_){
            fail(stage_==Stage::reload?"reconnect timed out":"reloaded role not observed in time");return false;
        }
        if(!budget.can_dispatch(view)||!start||!finish)return false;
        if(stage_==Stage::reload){
            if(!pending_||!newer_role(pending_->session,view.session))return false;
            stage_=Stage::await_reload_role;reload_until_=now+policy.wait_ms;
        }
        if(stage_==Stage::await_reload_role){
            auto observation=ap::from_core(view,0,0,{},true);
            if(!observation.fresh_for(view.session))return false;
            switch(journal_.reconcile(observation)){
            case ap::Reconciliation::applied_after_reconnect:
                if(!finish({*pending_,contracts::RequestPhase::confirmed,true,true},view.session,
                           "faction="+std::to_string(faction_)+";fresh role persisted",true)){
                    fail("faction persistence receipt refused");return false;
                }
                std::cout<<"b3-faction=PASS role="<<view.session.role_id<<" faction="<<observation.faction
                         <<" level="<<observation.level<<" attempts="<<attempts_used_
                         <<" generation="<<view.session.connection_generation<<" evidence=server-role-reload\n"<<std::flush;
                pending_.reset();stage_=Stage::passed;return false;
            case ap::Reconciliation::awaiting_full_snapshot:return false;
            case ap::Reconciliation::role_mismatch:fail("reloaded role belongs to another identity");return false;
            default:break;
            }
            if(observation.faction!=0){fail("reloaded faction differs from requested faction");return false;}
            // Role nạp lại từ server vẫn chưa có phái: lần gửi trước chắc chắn không có hiệu lực,
            // nên đóng intent cũ là bị từ chối rồi mới được xét gửi lại.
            if(!finish({*pending_,contracts::RequestPhase::rejected,true,true},view.session,
                       "server did not apply faction join",true)){fail("faction rejection journal failed");return false;}
            journal_.abandon_after_operator_reconciliation();
            pending_.reset();indeterminate_=false;
            if(attempts_used_>=policy.attempts){fail("server did not apply faction join");return false;}
            std::cout<<"b3-faction=RETRY attempts="<<attempts_used_<<"/"<<policy.attempts<<"\n"<<std::flush;
            stage_=Stage::await_dialog;wait_until_=0;return false;
        }
        if(stage_==Stage::await_confirm){
            auto observation=ap::from_core(view,faction_event_ms_,0);
            auto outcome=journal_.observe(observation);
            if(outcome.succeeded_for(view.session)||now>=deadline_){
                // Ngay cả khi đã thấy 50003, vẫn cần role nạp lại sau đăng nhập để chứng minh đã lưu.
                if(!mark_uncertain(finish)){fail("faction reconciliation journal failed");return false;}
                stage_=Stage::reload;reload_until_=now+policy.wait_ms;return true;
            }
            return false;
        }
        // await_dialog
        if(wait_until_==0)wait_until_=now+policy.wait_ms;
        auto observation=ap::from_core(view,0,0);
        if(!observation.fresh_for(view.session)){
            if(now>=wait_until_)fail("role not observed in time");
            return false;
        }
        if(observation.level<policy.min_level){fail("role level below policy minimum");return false;}
        std::optional<int> gender;
        if(auto sex=ap::detail::number(view.server_state->character.role.fields,3);sex&&*sex>=0&&*sex<=INT32_MAX)gender=int(*sex);
        // Đã đúng phái thì xong, dù nhánh còn 0 (nhánh do SkillSession chọn ở lần cộng điểm đầu tiên).
        auto decision=observation.faction==policy.preference.faction?
            gameplay::build::Decision{gameplay::build::Next::ready,"already in requested faction"}:
            gameplay::build::decide(observation,catalog,policy.preference,gender);
        if(decision.step==gameplay::build::Next::blocked){fail(decision.reason.c_str());return false;}
        if(decision.step!=gameplay::build::Next::join_via_quest){
            no_op_=true;stage_=Stage::passed;
            std::cout<<"b3-faction=PASS role="<<view.session.role_id<<" faction="<<observation.faction
                     <<" evidence=already-member attempts=0\n"<<std::flush;
            return false;
        }
        if(!dialog_||dialog_->observed_at_monotonic_ms>observation.observed_at_ms){
            if(now>=wait_until_)fail("npc dialog not offered in time");
            return false;
        }
        auto choice=gameplay::npc::select(*dialog_,view.session,policy.npc,dialog_->actor_id,policy.choice);
        if(choice.kind!=gameplay::npc::Selection::Kind::choice){
            if(now>=wait_until_)fail("faction choice not offered by server dialog");
            return false;
        }
        auto packet=view.server_state->dialog_reply(schema,{dialog_->conversation_id,dialog_->actor_id,{}},choice.option,-1);
        if(!packet){if(now>=wait_until_)fail("core rejected faction dialog reply");return false;}
        ap::Target target;target.kind=ap::ChangeKind::faction;target.faction=policy.preference.faction;
        target.join_via_npc=ap::QuestEvidence{view.session,policy.npc,policy.preference.faction,dialog_->observed_at_monotonic_ms};
        contracts::ProtocolRequest request{view.session,"b3.faction.join","faction-"+
            std::to_string(view.session.lease_epoch)+"-"+std::to_string(view.session.connection_generation)+"-"+
            std::to_string(attempts_used_+1),now+reply_ms,true};
        if(!journal_.reserve(request,target,budget,observation,now)||
           !start(request,"faction="+std::to_string(policy.preference.faction)+";npc="+std::to_string(policy.npc))){
            fail("faction join admission refused");return false;
        }
        pending_=request;faction_=policy.preference.faction;deadline_=request.deadline_monotonic_ms;
        ++attempts_used_;stage_=Stage::await_confirm;faction_event_ms_=0;
        if(!journal_.sent(view.session,now)||!send(packet->command,packet->body)){
            if(mark_uncertain(finish)){stage_=Stage::reload;reload_until_=now+policy.wait_ms;return true;}
            fail("faction join send ambiguous");return false;
        }
        dialog_.reset(); // hội thoại đã dùng; lần thử sau phải thấy hội thoại mới do server mở
        std::cout<<"b3-faction=QUEUED role="<<view.session.role_id<<" faction="<<policy.preference.faction
                 <<" npc="<<policy.npc<<" choice="<<policy.choice<<" attempt="<<attempts_used_
                 <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        return false;
    }
};
} // namespace ktmbot::worker
