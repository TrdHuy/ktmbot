#pragma once
#include "faction_session.hpp"
#include "../gameplay/skills/core_plan.hpp"
#include <ktmcore/serialization/message.hpp>
#include <iostream>

namespace ktmbot::worker {
// Dữ liệu cấu hình để lập kế hoạch kỹ năng. Tất cả nạp từ cấu hình GameServer, không viết cứng.
struct SkillConfig {
    gameplay::build::Catalog catalog;       // Faction.xml + SHA
    ktmcore::gameplay::Spells book;         // chỉ các kỹ năng IsCanAddPoint trong SkillData.xml
    int basic_attack=1;                     // tham số lọc hàng kỹ năng cơ bản của ktmcore SkillTree
    [[nodiscard]] ktmcore::gameplay::Faction core_faction(int id) const {
        ktmcore::gameplay::Faction out;
        const auto* f=catalog.find(id);
        if(!f)return out;
        out.element=f->element;
        for(const auto& b:f->branches)out.branches.push_back({b.id,"",b.skill_ids});
        return out;
    }
};
// SkillData.xml của GameServer (SkillDataEx.cs): chỉ lấy ID, FactionID, SubID, RequireLevel,
// MaxSkillLevel và IsCanAddPoint. Kỹ năng không cộng điểm được hoặc MaxSkillLevel<=0 bị bỏ,
// vì server đóng kết nối khi nhận yêu cầu cộng điểm cho chúng (KT_TCPHandler_Skill.cs:173).
[[nodiscard]] inline std::optional<ktmcore::gameplay::Spells> load_skill_book(std::string_view xml,std::string& error){
    error.clear();
    ktmcore::gameplay::Spells out;
    bool bad=false;
    const bool ok=gameplay::build::detail::scan_tags(xml,[&](std::string_view name,const auto& a,bool closing){
        if(bad||closing||name!="Skill")return;
        auto id=gameplay::build::detail::to_int(a,"ID");
        auto require=gameplay::build::detail::to_int(a,"RequireLevel");
        auto maximum=gameplay::build::detail::to_int(a,"MaxSkillLevel");
        auto faction=gameplay::build::detail::to_int(a,"FactionID"),route=gameplay::build::detail::to_int(a,"SubID");
        auto can=a.find("IsCanAddPoint");
        if(!id||*id<=0||!require||!maximum||!faction||!route||can==a.end()||out.skills.contains(*id)){bad=true;return;}
        if(can->second!="true"||*maximum<=0)return;
        ktmcore::gameplay::Skill skill;
        skill.id=*id;skill.faction=*faction;skill.route=*route;skill.requirement=*require;skill.maximum=*maximum;
        auto label=a.find("Name");skill.name=label==a.end()?"":label->second;
        out.skills.emplace(*id,std::move(skill));
    });
    if(!ok||bad||out.skills.empty()){error="invalid_skill_xml";return {};}
    return out;
}

// Chọn nhánh và cộng điểm kỹ năng bằng đúng một gói 45001 (C2G_DistributeSkillPoint).
// Nhánh được server gán ở lần cộng điểm hợp lệ đầu tiên khi route==0
// (KT_TCPHandler_Skill.cs:184-237), nên không có lệnh chọn nhánh riêng.
// Vòng đời theo mẫu AttributeSession; server từ chối bằng cách ĐÓNG KẾT NỐI (RESULT_FAILED,
// TCPManager.cs:334) chứ không gửi gói từ chối, nên mất kết nối được coi là chưa rõ và chỉ
// được giải quyết bằng role nạp lại.
class SkillSession {
    enum class Stage { await_skills,await_confirm,reload,await_reload_skills,passed,failed };
    Stage stage_=Stage::await_skills;
    std::optional<contracts::ProtocolRequest> pending_;
    std::optional<contracts::SessionIdentity> event_id_;
    ap::Journal journal_;
    std::uint64_t deadline_=0,wait_until_=0,reload_until_=0,skill_event_ms_=0;
    int attempts_used_=0,points_before_=0,points_after_=0,branch_=0;
    std::vector<std::pair<int,int>> levels_before_,added_;
    bool indeterminate_=false,no_op_=false;
    static bool newer_role(const contracts::SessionIdentity& old,const contracts::SessionIdentity& current){
        return old.bot_id==current.bot_id&&old.world_id==current.world_id&&old.role_id==current.role_id&&
               old.lease_epoch==current.lease_epoch&&current.connection_generation>old.connection_generation;
    }
    void fail(const char* why){stage_=Stage::failed;std::cout<<"b3-skills=FAIL reason="<<why<<"\n"<<std::flush;}
    bool mark_uncertain(const QaFinishIntent& finish){
        if(!pending_)return true;
        if(indeterminate_)return true;
        indeterminate_=finish&&finish({*pending_,contracts::RequestPhase::indeterminate,false,false},
                                  pending_->session,"B3 skill allocation pending fresh skill list; no replay",false);
        if(indeterminate_)journal_.on_disconnect();
        return indeterminate_;
    }
    std::uint64_t event_for(const contracts::SessionIdentity& id)const{
        return event_id_&&contracts::same_authority(*event_id_,id)?skill_event_ms_:0;
    }
    std::string receipt()const{
        return "branch="+std::to_string(branch_)+";points="+std::to_string(points_before_)+"->"+
               std::to_string(points_after_)+";fresh skill list persisted";
    }
    bool unchanged(const ap::Snapshot& s)const{
        if(!s.skill_points||*s.skill_points!=points_before_)return false;
        for(const auto& [id,level]:levels_before_){const auto* k=s.skill(id);if(!k||k->invested!=level)return false;}
        return true;
    }
public:
    [[nodiscard]] bool done()const{return stage_==Stage::passed;}
    [[nodiscard]] bool failed()const{return stage_==Stage::failed;}
    [[nodiscard]] bool already_satisfied()const{return no_op_;}
    [[nodiscard]] int attempts_used()const{return attempts_used_;}
    void bind(){skill_event_ms_=0;event_id_.reset();}
    // Host phải chuyển tiếp mọi gói 45000 của chính mình. Gói thuộc phiên/người khác không được tính.
    void observe(int cmd,const ktmcore::session::WorldEvent&,const contracts::SessionIdentity& id,std::uint64_t now){
        if(cmd!=45000)return;
        event_id_=id;skill_event_ms_=now;
    }
    void interrupted(const QaFinishIntent& finish,std::uint64_t now,std::uint64_t wait_ms){
        if(stage_==Stage::passed||stage_==Stage::failed||stage_==Stage::reload||stage_==Stage::await_reload_skills)return;
        if(pending_){
            if(mark_uncertain(finish)){stage_=Stage::reload;reload_until_=now+wait_ms;}
            else fail("cannot journal ambiguous skill allocation");
        }else{stage_=Stage::await_skills;wait_until_=0;}
    }
    // True nghĩa là cần đăng nhập lại bình thường. Không bao giờ gửi lại 45001 khi kết quả chưa rõ.
    bool tick(const gameplay::build::ProgressionPolicy& policy,const SkillConfig& config,
              const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
              const ktmcore::serialization::Schema& schema,std::uint64_t now,std::uint64_t reply_ms,
              const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send){
        if(done()||failed())return false;
        if((stage_==Stage::reload||stage_==Stage::await_reload_skills)&&reload_until_&&now>=reload_until_){
            fail(stage_==Stage::reload?"reconnect timed out":"reloaded skill list not observed in time");return false;
        }
        if(!budget.can_dispatch(view)||!start||!finish)return false;
        if(stage_==Stage::reload){
            if(!pending_||!newer_role(pending_->session,view.session))return false;
            stage_=Stage::await_reload_skills;reload_until_=now+policy.wait_ms;
        }
        if(stage_==Stage::await_reload_skills){
            auto observation=ap::from_core(view,0,event_for(view.session),{},true);
            if(!observation.fresh_for(view.session)||!observation.skills_loaded||observation.skill_event_at_ms==0)return false;
            switch(journal_.reconcile(observation)){
            case ap::Reconciliation::applied_after_reconnect:
                if(!finish({*pending_,contracts::RequestPhase::confirmed,true,true},view.session,receipt(),true)){
                    fail("skill persistence receipt refused");return false;
                }
                std::cout<<"b3-skills=PASS role="<<view.session.role_id<<" level="<<observation.level
                         <<" branch="<<branch_<<" points_before="<<points_before_<<" points_after="<<points_after_
                         <<" attempts="<<attempts_used_<<" generation="<<view.session.connection_generation
                         <<" evidence=server-skill-list-reload\n"<<std::flush;
                pending_.reset();stage_=Stage::passed;return false;
            case ap::Reconciliation::awaiting_full_snapshot:return false;
            case ap::Reconciliation::role_mismatch:fail("reloaded role belongs to another identity");return false;
            default:break;
            }
            if(!unchanged(observation)){fail("reloaded skills match neither the old nor the requested state");return false;}
            if(!finish({*pending_,contracts::RequestPhase::rejected,true,true},view.session,
                       "server did not apply skill allocation",true)){fail("skill rejection journal failed");return false;}
            journal_.abandon_after_operator_reconciliation();
            pending_.reset();indeterminate_=false;
            if(attempts_used_>=policy.attempts){fail("server did not apply skill allocation");return false;}
            std::cout<<"b3-skills=RETRY attempts="<<attempts_used_<<"/"<<policy.attempts<<"\n"<<std::flush;
            stage_=Stage::await_skills;wait_until_=0;return false;
        }
        if(stage_==Stage::await_confirm){
            auto observation=ap::from_core(view,0,event_for(view.session));
            auto outcome=journal_.observe(observation);
            if(outcome.succeeded_for(view.session)||now>=deadline_){
                if(!mark_uncertain(finish)){fail("skill reconciliation journal failed");return false;}
                stage_=Stage::reload;reload_until_=now+policy.wait_ms;return true;
            }
            return false;
        }
        // await_skills
        if(wait_until_==0)wait_until_=now+policy.wait_ms;
        auto observation=ap::from_core(view,0,event_for(view.session));
        if(!observation.fresh_for(view.session)||!observation.skills_loaded||observation.skill_event_at_ms==0){
            if(now>=wait_until_)fail("skill list (45000) not observed in time");
            return false;
        }
        auto decision=gameplay::build::decide(observation,config.catalog,policy.preference,{});
        if(decision.step==gameplay::build::Next::blocked){fail(decision.reason.c_str());return false;}
        bool satisfied=true;
        for(const auto& want:policy.preference.skills){
            const auto* have=observation.skill(want.id);
            if(!have||have->invested<want.target_invested_level){satisfied=false;break;}
        }
        if(satisfied){
            no_op_=true;stage_=Stage::passed;
            std::cout<<"b3-skills=PASS role="<<view.session.role_id<<" evidence=already-satisfied attempts=0\n"<<std::flush;
            return false;
        }
        auto plan=gameplay::skills::plan_with_core(observation,config.catalog,policy.preference,
                                                    config.core_faction(policy.preference.faction),config.book,config.basic_attack);
        if(!plan){fail("no verified skill allocation");return false;}
        ap::Target target;target.kind=ap::ChangeKind::skills;target.route=plan->branch;
        target.skill_points_after=plan->points_after;
        std::vector<std::pair<int,int>> before;
        for(const auto& [id,delta]:plan->additions){
            const auto* have=observation.skill(id);
            if(!have){fail("planned skill absent from server list");return false;}
            target.invested_levels.emplace_back(id,have->invested+delta);
            before.emplace_back(id,have->invested);
        }
        auto action=gameplay::skills::to_core_action(*plan);
        auto body=ktmcore::serialization::encode_message(schema,"c2_g_distribute_skill_point",
                                                         {{1,{action.id}},{2,{action.changes}}});
        if(!body||body->empty()){fail("cannot encode skill allocation");return false;}
        contracts::ProtocolRequest request{view.session,"b3.skills.distribute","skills-"+
            std::to_string(view.session.lease_epoch)+"-"+std::to_string(view.session.connection_generation)+"-"+
            std::to_string(attempts_used_+1),now+reply_ms,true};
        if(!journal_.reserve(request,target,budget,observation,now)||
           !start(request,"branch="+std::to_string(plan->branch)+";points="+std::to_string(*observation.skill_points)+
                          "->"+std::to_string(plan->points_after))){
            fail("skill allocation admission refused");return false;
        }
        pending_=request;branch_=plan->branch;points_before_=*observation.skill_points;points_after_=plan->points_after;
        levels_before_=std::move(before);added_=plan->additions;deadline_=request.deadline_monotonic_ms;
        ++attempts_used_;stage_=Stage::await_confirm;
        if(!journal_.sent(view.session,now)||!send(45001,*body)){
            if(mark_uncertain(finish)){stage_=Stage::reload;reload_until_=now+policy.wait_ms;return true;}
            fail("skill allocation send ambiguous");return false;
        }
        std::cout<<"b3-skills=QUEUED role="<<view.session.role_id<<" level="<<observation.level<<" branch="<<plan->branch
                 <<" points="<<points_before_<<"->"<<points_after_<<" attempt="<<attempts_used_
                 <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        return false;
    }
};
} // namespace ktmbot::worker
