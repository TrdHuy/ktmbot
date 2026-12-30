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
    bool revive_enabled_=true;int revive_per_hour_=-1;std::deque<std::uint64_t> revive_times_;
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
    std::uint32_t revive_attempts_=0;   // số lệnh hồi sinh đã gửi cho lần chết này
    std::uint64_t revive_last_=0;       // lúc gửi lệnh gần nhất
    static constexpr std::uint64_t hour_ms=3600000;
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
                 <<" x="<<view.server_state->character.role.number(13)<<" y="<<view.server_state->character.role.number(14)
                 <<(changed.empty()?"":" changed=")<<changed<<"\n"<<std::flush;
        pending_.reset();before_context_.clear();last_reason_.clear();misses_=0;retry_at_=0;if(revive)alive();return true;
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
    void own_speed(const contracts::SessionIdentity& authority,std::uint64_t now){
        if(failed_||!pending_)return;
        if(auto* revive=std::get_if<Revive>(&*pending_))revive->own_speed(authority,now);
    }
    void interrupted(const QaFinishIntent& finish){
        rebound();
        if(pending_)fail("connection lost with pending recovery",finish);
    }
    // Bản mới trong cùng phiên: hạn mức hồi sinh đã dùng vẫn tính.
    void keep_limits(const RecoverySession& old){revive_attempts_=old.revive_attempts_;revive_last_=old.revive_last_;revive_times_=old.revive_times_;}
    // Đang sống: lần chết sau đếm lệnh hồi sinh lại từ đầu.
    void alive(){revive_attempts_=0;}
    // Số lần chết phải hồi sinh trong một giờ gần nhất.
    std::size_t deaths(std::uint64_t now)const{
        return std::size_t(std::count_if(revive_times_.begin(),revive_times_.end(),[&](auto at){return now-at<hour_ms;}));
    }
    // Còn phải nghỉ bao lâu vì đã chết đủ hạn mức một giờ (0 lần: nghỉ một giờ sau mỗi lần chết); 0 là không phải nghỉ.
    std::uint64_t rest_ms(std::uint64_t now)const{
        const auto most=std::size_t(std::max(revive_per_hour_,1));
        if(revive_per_hour_<0||deaths(now)<most)return 0;
        return revive_times_[revive_times_.size()-most]+hour_ms-now;
    }
    // Nhường nhân vật cho người (KiemTheMobile#294): bỏ lượt ngồi đang chờ, đóng như lúc hết giờ nhưng không tính là một lần ngồi hụt.
    void end_sit(const QaFinishIntent& finish){
        if(failed_||!pending_||!std::holds_alternative<Sit>(*pending_)||!finish)return;
        const auto request=std::get<Sit>(*pending_).request;
        if(!finish({request,contracts::RequestPhase::indeterminate,false,false},request.session,"recovery cut short; no replay",false))return;
        std::cout<<"main-recovery=CUT kind=sit\n"<<std::flush;
        pending_.reset();before_context_.clear();rebound();
    }
    // Bật tắt hồi sinh; số lần chết trong một giờ thì phải nghỉ (rest_ms), âm là không có hạn mức.
    void limit_revives(bool enabled,int per_hour){revive_enabled_=enabled;revive_per_hour_=per_hour;}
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
            // Server bỏ qua ngần ấy lệnh cho cùng một lần chết: một giờ sau gửi lại từ đầu (#308).
            if(revive_attempts_>=policy.max_revives){
                if(now-revive_last_<hour_ms){block("server ignored every revive request; next try in one hour");return {true};}
                revive_attempts_=0;
            }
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
        if(revive){
            if(!revive_attempts_++){   // một lần chết chỉ tính một lần
                std::erase_if(revive_times_,[&](auto at){return now-at>=hour_ms;});revive_times_.push_back(now);
            }
            revive_last_=now;
        }
        const bool sent=std::visit([&](auto& prepared){return prepared.admit(view,budget,now)&&send(prepared.packet.command,prepared.packet.body);},*pending_);
        if(!sent){fail("recovery send failed",finish);return {true};}
        std::cout<<"main-recovery=QUEUED kind="<<(revive?"town-revive":"sit")
                 <<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        return {true};
    }
};
} // namespace ktmbot::gameplay::survival
