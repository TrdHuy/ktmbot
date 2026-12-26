#pragma once
#include <deque>
// Chép từ src/worker/recovery_session.hpp (đường cũ đã xóa ở PR ghép). Khác: survival không thấy trạng thái
// nhiệm vụ của quest nên ảnh chụp trước/sau chỉ gồm cấp, kinh nghiệm, bạc, bạc khóa và túi.
#include "ordinary_recovery.hpp"
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include <ktmcore/session/pulse.hpp>
#include <openssl/sha.h>
#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <variant>

namespace ktmbot::gameplay::survival {
using QaStartIntent=contracts::StartIntent;
using QaFinishIntent=contracts::FinishIntent;
namespace recovery_wire {
template<class T> const T* get(const ktmcore::serialization::Object& object,int key){
    for(const auto& [tag,value]:object)if(tag==key)return std::get_if<T>(&value.data);
    return nullptr;
}
}
// One ordinary recovery intent at a time. MainQuest invokes this only when
// its own action slot is empty; AsyncBot remains the socket/region owner.
class RecoverySession {
    bool revive_enabled_=true;int revive_per_hour_=-1;
    std::deque<std::uint64_t> revive_times_;   // lệnh đầu tiên của mỗi lần chết trong một giờ gần nhất
    std::uint64_t revive_tried_at_=0;          // lệnh hồi sinh gần nhất
    bool rest_told_=false;
    static constexpr std::uint64_t hour_ms=3600000;
    using Revive=TownRevive;
    using Sit=SitRecovery;
    using Action=std::variant<Revive,Sit>;
    struct Entry {
        contracts::SessionIdentity authority;
        recovery_detail::Snapshot position;
        std::uint64_t started=0;
    };
    std::optional<Action> pending_;
    std::optional<Entry> entry_;
    std::string before_context_,last_reason_;
    std::uint32_t revive_attempts_=0;          // số lệnh đã gửi cho lần chết này
    unsigned misses_=0;std::uint64_t retry_at_=0;   // số lần ngồi liên tiếp không xong; lúc được ngồi lại
    bool failed_=false;
    static std::string digest(std::string_view text){
        unsigned char value[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char*>(text.data()),text.size(),value);
        std::ostringstream out;out<<std::hex<<std::setfill('0');
        for(auto byte:value)out<<std::setw(2)<<unsigned(byte);
        return out.str();
    }
    // Việc hoạt động đang làm (ActivityFocus), ghi vào nhật ký trước và sau khi hồi phục.
    std::string focus_="task=0;progress=0;db=0";
    std::optional<std::string> context(const contracts::CoreStateView& view)const{
        if(!view.fresh_for(view.session))return {};
        const auto& world=*view.server_state;const auto& role=world.character.role;
        std::array<std::int64_t,4> values{};const std::array<int,4> tags{5,9,7,41};
        for(std::size_t i=0;i<tags.size();++i){
            const auto* number=recovery_wire::get<std::int64_t>(role.fields,tags[i]);
            if(!number||*number<0)return {};values[i]=*number;
        }
        std::map<std::int64_t,std::array<std::int64_t,8>> rows;
        constexpr std::array<int,8> columns{1,2,3,4,7,9,10,11};
        for(const auto& item:world.goods.storage.rows(0)){
            std::array<std::int64_t,8> row{};
            for(std::size_t i=0;i<columns.size();++i){
                const auto* number=recovery_wire::get<std::int64_t>(item,columns[i]);
                if(!number)return {};row[i]=*number;
            }
            if(row[0]<=0||row[1]<=0||row[5]<=0||!rows.emplace(row[0],row).second)return {};
        }
        std::string bag;
        for(const auto& [db,row]:rows){
            for(std::size_t i=0;i<row.size();++i){if(i)bag+=",";bag+=std::to_string(row[i]);}bag+="\n";
        }
        return "level="+std::to_string(values[0])+";xp="+std::to_string(values[1])+";silver="+
            std::to_string(values[2])+";bound="+std::to_string(values[3])+";"+focus_+";bag-sha="+digest(bag);
    }
    // "xp:10>25,bag-sha:<cũ>><mới>": thứ khác nhau giữa hai ảnh chụp cùng khóa; rỗng khi y như cũ.
    static std::string changes(const std::string& before,const std::string& after){
        std::istringstream a(before),b(after);std::string old,now,out;
        while(std::getline(a,old,';')&&std::getline(b,now,';')){
            const auto at=old.find('=');
            if(old!=now)out+=(out.empty()?"":",")+old.substr(0,at)+":"+old.substr(at+1)+">"+now.substr(at+1);
        }
        return out;
    }
    void block(std::string why){
        if(last_reason_!=why){last_reason_=std::move(why);std::cout<<"main-recovery=BLOCKED reason="<<last_reason_<<"\n"<<std::flush;}
    }
    void fail(std::string why,const QaFinishIntent& finish){
        if(failed_)return;
        if(pending_){
            std::visit([&](auto& action){
                action.interrupted();
                if(finish)(void)finish({action.request,contracts::RequestPhase::indeterminate,false,false},
                    action.request.session,why+"; no replay",false);
            },*pending_);
        }
        failed_=true;last_reason_=why;std::cout<<"main-recovery=FAIL reason="<<why<<"\n"<<std::flush;
    }
    bool complete(const contracts::CoreStateView& view,const QaFinishIntent& finish){
        if(!pending_)return false;
        // Hành động đã tự xác nhận bằng máu, map, tư thế server báo. Cấp, kinh nghiệm, bạc, túi, tiến độ vẫn đổi hợp lệ trong lúc chờ
        // (quái chết muộn, bình vừa uống, lệnh đang bay của module khác): chỉ ghi lại, không làm hỏng hồi phục.
        const auto after=context(view);
        const auto changed=after?changes(before_context_,*after):std::string("unreadable");
        bool ok=std::visit([&](auto& action){
            return finish&&finish({action.request,contracts::RequestPhase::confirmed,true,true},view.session,
                "server "+after.value_or("context=unreadable")+action.receipt_fields()+(changed.empty()?"":";changed="+changed),false);
        },*pending_);
        if(!ok){fail("recovery journal receipt rejected",finish);return false;}
        const bool revive=std::holds_alternative<Revive>(*pending_);
        std::cout<<"main-recovery=CONFIRMED kind="<<(revive?"town-revive":"sit")
                 <<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation
                 <<" map="<<view.server_state->character.role.number(12)
                 <<(changed.empty()?"":" changed=")<<changed<<"\n"<<std::flush;
        pending_.reset();before_context_.clear();last_reason_.clear();misses_=0;retry_at_=0;
        if(revive)revive_attempts_=0;
        return true;
    }
    // Hết hạn chờ mà phiên còn sống (KiemTheMobile#283): đóng chưa rõ, bộ não đối chiếu theo máu server báo (judge_live), nhịp sau
    // tính lại từ máu đó: đã sống thì thôi, chưa thì hồi sinh lại (trong hạn mức hồi sinh). Ngồi không động tới tài sản;
    // server bỏ lệnh ngồi khi bị khống chế (KT_TCPHandler_Action.cs:67), nên ngồi lại, mỗi lần nghỉ thêm một reply_ms.
    void expire(const QaFinishIntent& finish,std::uint64_t now,std::uint64_t reply_ms){
        const bool revive=std::holds_alternative<Revive>(*pending_);
        const bool closed=std::visit([&](const auto& action){
            return finish({action.request,contracts::RequestPhase::indeterminate,false,false},action.request.session,
                "recovery postcondition timed out; no replay",false);
        },*pending_);
        if(!closed){fail("recovery journal receipt rejected",finish);return;}
        std::cout<<"main-recovery=TIMEOUT kind="<<(revive?"town-revive":"sit")<<"\n"<<std::flush;
        pending_.reset();before_context_.clear();rebound();
        if(!revive)retry_at_=now+misses_++*reply_ms;
    }
public:
    struct Tick {bool handled=false;};
    bool active()const{return pending_.has_value();}
    bool failed()const{return failed_;}
    const std::string& reason()const{return last_reason_;}
    // MainQuest calls this on every fresh role bind, even if the authority
    // fields repeat. The first valid online tick starts the delay, after the
    // owning socket has queued normal C124. Never erase an admitted action.
    void rebound(){entry_.reset();}
    void set_focus(int task,int progress,int db){
        focus_="task="+std::to_string(task)+";progress="+std::to_string(progress)+";db="+std::to_string(db);
    }
    std::optional<std::pair<contracts::SessionIdentity,int>> region_entry()const{
        if(failed_||!pending_)return {};
        const auto* revive=std::get_if<Revive>(&*pending_);if(!revive)return {};
        auto map=revive->region_entry();if(!map)return {};
        return std::pair{revive->request.session,*map};
    }
    bool region_entered(const contracts::CoreStateView& view,const QaFinishIntent& finish,std::uint64_t now){
        if(!region_entry())return false;
        auto& revive=std::get<Revive>(*pending_);
        if(now>=revive.request.deadline_monotonic_ms)return false;   // tới muộn: nhịp sau đóng theo máu server báo (expire)
        if(!revive.region_entered(view)||!revive.confirmed(view))return false;
        return complete(view,finish);
    }
    void observe(int command,const ktmcore::session::WorldEvent& event,const ktmcore::session::World& world,
                 const contracts::SessionIdentity& authority,std::uint64_t now,std::span<const std::uint8_t> payload={}){
        if(!failed_&&pending_)std::visit([&](auto& action){action.observe(command,event,world,authority,now,payload);},*pending_);
    }
    void interrupted(const QaFinishIntent& finish){
        rebound();
        if(pending_)fail("connection lost with pending recovery",finish);
    }
    // Bản mới trong cùng phiên: hạn mức hồi sinh đã dùng vẫn tính.
    void keep_limits(const RecoverySession& old){
        revive_attempts_=old.revive_attempts_;revive_times_=old.revive_times_;revive_tried_at_=old.revive_tried_at_;
        revive_per_hour_=old.revive_per_hour_;rest_told_=old.rest_told_;
    }
    // Nhường nhân vật cho người (KiemTheMobile#294): bỏ lượt ngồi đang chờ, đóng như lúc hết giờ nhưng không tính là một lần ngồi hụt.
    void end_sit(const QaFinishIntent& finish){
        if(failed_||!pending_||!std::holds_alternative<Sit>(*pending_)||!finish)return;
        const auto request=std::get<Sit>(*pending_).request;
        if(!finish({request,contracts::RequestPhase::indeterminate,false,false},request.session,"recovery cut short; no replay",false))return;
        std::cout<<"main-recovery=CUT kind=sit\n"<<std::flush;
        pending_.reset();before_context_.clear();rebound();
    }
    // Operator behavior: revival on/off and a rolling one-hour budget (negative: policy budget only).
    void limit_revives(bool enabled,int per_hour){revive_enabled_=enabled;revive_per_hour_=per_hour;}
    // Còn phải nghỉ bao lâu vì đã hồi sinh đủ số lần trong một giờ gần nhất (KiemTheMobile#308); 0 là không nghỉ.
    [[nodiscard]] std::uint64_t rest_ms(std::uint64_t now)const{
        const auto limit=std::size_t(std::max(revive_per_hour_,1));
        if(revive_per_hour_<0||revive_times_.size()<limit)return 0;
        const auto until=revive_times_[revive_times_.size()-limit]+hour_ms;
        return now<until?until-now:0;
    }
    // Nhân vật đang sống: lần chết sau đếm lại từ đầu, và báo một lần khi bắt đầu nghỉ.
    void alive(std::uint64_t now){
        revive_attempts_=0;
        const auto rest=rest_ms(now);
        if(rest&&!rest_told_)std::cout<<"main-recovery=REST until-ms="<<rest<<"\n"<<std::flush;
        rest_told_=rest>0;
    }
    Tick tick(const RecoveryPolicy& policy,const contracts::CoreStateView& view,
              const contracts::WorkerBudget& budget,const ktmcore::serialization::Schema& schema,
              std::int64_t server_tick,std::uint64_t now,std::uint64_t reply_ms,std::uint64_t& sequence,
              const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send){
        if(failed_)return {true};
        if(pending_){
            bool changed=std::visit([&](const auto& action){return !contracts::same_authority(action.request.session,view.session);},*pending_);
            if(changed){fail("recovery authority changed",finish);return {true};}
            if(!budget.can_dispatch(view)||!start||!finish)return {true};
            const bool expired=std::visit([&](const auto& action){return now>=action.request.deadline_monotonic_ms;},*pending_);
            if(expired){expire(finish,now,reply_ms);return {true};}
            std::string invalid;bool proof=false;
            std::visit([&](auto& action){
                if(action.ambiguous())invalid=action.reason();
                else proof=action.confirmed(view);
            },*pending_);
            if(!invalid.empty()){fail(invalid,finish);return {true};}
            if(auto* revive=std::get_if<Revive>(&*pending_)){
                auto packet=revive->take_forced_map_request(view,budget,schema,now);
                if(revive->ambiguous()){fail(revive->reason(),finish);return {true};}
                if(packet){
                    // This is a single server-requested follow-up to the
                    // already durable revival, consumed before queueing.
                    if(!send||!send(packet->command,packet->body))fail("revival map reply send failed",finish);
                    else std::cout<<"main-recovery-map=QUEUED role="<<view.session.role_id
                                  <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
                    return {true};
                }
            }
            if(proof){(void)complete(view,finish);return {true};}
            return {true};
        }
        if(!budget.can_dispatch(view)||!start||!finish||!send||!policy.valid()){
            rebound();return {true};
        }
        const auto& world=*view.server_state;
        const auto snap=recovery_detail::snapshot(world);
        if(!snap){rebound();block("recovery role snapshot incomplete");return {true};}
        bool new_entry=false;
        if(policy.sit_entry_settle_ms){
            if(!now||view.observed_at_monotonic_ms>now||snap->role!=view.session.role_id){
                rebound();block("recovery entry clock or role mismatch");return {true};
            }
            if(!entry_||!contracts::same_authority(entry_->authority,view.session)||
               !recovery_detail::same_position(entry_->position,*snap)||now<entry_->started){
                entry_=Entry{view.session,*snap,now};new_entry=true;
            }
        }else rebound();
        auto next_intent=[&](const char* label){return "main-"+std::to_string(view.session.lease_epoch)+"-"+
            std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence)+"-"+label;};
        std::optional<Action> action;
        if(snap->hp==0){
            auto rule=policy.towns.find(snap->map);
            if(rule==policy.towns.end()){block("no revive point for map "+std::to_string(snap->map));return {true};}
            if(!revive_enabled_){block("revival disabled by bot behavior");return {true};}
            if(revive_attempts_>=policy.max_revives){   // server bỏ qua mọi lệnh: một giờ sau thử tiếp
                if(now-revive_tried_at_<hour_ms){block("configured revival budget exhausted");return {true};}
                revive_attempts_=0;
            }
            while(!revive_times_.empty()&&now-revive_times_.front()>=hour_ms)revive_times_.pop_front();
            if(!reply_ms||now>UINT64_MAX-reply_ms){block("invalid revival deadline");return {true};}
            auto plan=plan_town_revive(rule->second,view,budget,schema,now,now+reply_ms,next_intent("town-revive"));
            if(!plan.command){block(plan.result.reason);return {true};}action=std::move(*plan.command);
        }else{
            const auto rule=policy.sits.find(snap->map);
            if(rule==policy.sits.end()||now<retry_at_||snap->hp*100>=snap->max_hp*rule->second.start_hp_percent)return {};
            if(policy.sit_entry_settle_ms&&now-entry_->started<policy.sit_entry_settle_ms){
                // The server's periodic nearby-player cache update can lag
                // entry. This bounded configured delay is only a heuristic:
                // own S50007 and own S166 remain required after the one send.
                // Keep the parent's gameplay slot blocked before admission;
                // active()==false deliberately leaves scene pulses enabled.
                if(new_entry)std::cout<<"main-recovery=WAIT kind=sit-entry-settle settle-ms="<<policy.sit_entry_settle_ms
                    <<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation
                    <<" map="<<snap->map<<"\n"<<std::flush;
                return {true};
            }
            if(now>UINT64_MAX-policy.sit_timeout_ms){block("invalid sitting deadline");return {true};}
            auto plan=plan_sit(rule->second,view,budget,schema,server_tick,now,
                now+policy.sit_timeout_ms,next_intent("sit"));
            if(!plan.command){block(plan.result.reason);return {true};}action=std::move(*plan.command);
        }
        auto before=context(view);
        if(!before){block("recovery quest/inventory snapshot incomplete");return {true};}
        const bool revive=std::holds_alternative<Revive>(*action);
        const bool admitted=std::visit([&](auto& prepared){
            return start(prepared.request,*before+";"+prepared.before_fields());
        },*action);
        if(!admitted){fail("recovery journal admission rejected",finish);return {true};}
        pending_=std::move(action);before_context_=std::move(*before);
        if(revive){if(!revive_attempts_++)revive_times_.push_back(now);revive_tried_at_=now;}
        const bool sent=std::visit([&](auto& prepared){return prepared.admit(view,budget,now)&&send(prepared.packet.command,prepared.packet.body);},*pending_);
        if(!sent){fail("recovery send failed",finish);return {true};}
        std::cout<<"main-recovery=QUEUED kind="<<(revive?"town-revive":"sit")
                 <<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        return {true};
    }
};
} // namespace ktmbot::gameplay::survival
