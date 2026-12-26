#pragma once
// Ordinary recovery only. The owning worker journals, admits and sends once;
// ktmcore owns packets/projections, and the server owns revival and regeneration.
#include "../../../libs/gametypes/src/contract/budget.hpp"
#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/world.hpp>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Chép từ src/gameplay/movement/ordinary_recovery.hpp (đường cũ của worker vẫn dùng bản gốc); survival giữ bản riêng
// vì không được include module anh em (architecture §8 quy tắc 1, 2).
namespace ktmbot::gameplay::survival {

// B4: nơi hồi sinh lấy từ revive_destinations (NewbieVillages), không còn danh sách map thành duyệt tay. Server chọn
// ngẫu nhiên một điểm (KT_TCPHandler_Revive.cs:283-289) nên mọi điểm đều là đích hợp lệ; điểm thật được chốt theo
// tọa độ hồi sinh (119) và thông báo đổi map (162) của server.
struct ReviveDestination { std::int64_t map=0,x=0,y=0; };
struct TownReviveRule {
    std::int64_t from_map=0;
    std::vector<ReviveDestination> destinations;
    std::string source_sha;   // GameData::source_sha() của config đã nạp
    bool valid()const;
};
struct SitRule {
    std::int64_t map=0;
    int start_hp_percent=0,target_hp_percent=0;
    std::string source_sha;
    bool valid()const;
};
struct RecoveryPolicy {
    std::uint32_t max_revives=0;
    std::uint64_t sit_timeout_ms=0;
    // Optional entry delay only; elapsed time never proves server posture.
    // Zero preserves policies recorded before entry settling was introduced.
    std::uint64_t sit_entry_settle_ms=0;
    std::map<std::int64_t,TownReviveRule> towns; // map chết -> nơi hồi sinh (dựng từ GameData mỗi lần quyết định)
    std::map<std::int64_t,SitRule> sits;          // map được ngồi hồi (dựng từ MapInfo::type)
    bool valid()const;
};

namespace recovery_detail {
struct Snapshot {
    std::int64_t role=0,level=0,pk_mode=0,map=0,x=0,y=0,direction=0,hp=0,max_hp=0;
};
struct Guard {
    bool admitted=false,invalid=false,complete=false;
    std::uint64_t admitted_at=0;
    std::string reason;
    void fail(std::string why){if(!complete){invalid=true;reason=std::move(why);}}
    bool admit(const contracts::ProtocolRequest&,const contracts::CoreStateView&,
               const contracts::WorkerBudget&,std::uint64_t now);
    bool accepts(const contracts::ProtocolRequest&,const contracts::SessionIdentity&,std::uint64_t now);
};
std::optional<Snapshot> snapshot(const ktmcore::session::World&);
bool source_sha(std::string_view);
bool same_position(const Snapshot&,const Snapshot&);
std::string authority_fields(const contracts::SessionIdentity&);
}

class TownRevive {
    recovery_detail::Snapshot before_,after_;
    recovery_detail::Guard guard_;
    bool revived_=false,transferred_=false,entered_=false;
    std::optional<std::size_t> chosen_;   // điểm hồi sinh server đã chọn (chốt ở 119, chỉnh ở 162)
    const ReviveDestination* dest()const{return chosen_&&*chosen_<rule.destinations.size()?&rule.destinations[*chosen_]:nullptr;}
    bool same_map()const{const auto* d=dest();return d&&d->map==rule.from_map;}
    std::optional<ktmcore::serialization::Object> forced_fields_;
    bool forced_request_taken_=false;
    std::int64_t revived_hp_=0;
public:
    contracts::ProtocolRequest request;
    ktmcore::serialization::Frame packet;
    TownReviveRule rule;
    TownRevive(TownReviveRule,recovery_detail::Snapshot,contracts::ProtocolRequest,
               ktmcore::serialization::Frame);
    // Call only after durable admission succeeds, immediately before the one send.
    bool admit(const contracts::CoreStateView&,const contracts::WorkerBudget&,std::uint64_t now);
    void observe(int command,const ktmcore::session::WorldEvent&,const ktmcore::session::World&,
                 const contracts::SessionIdentity&,std::uint64_t now,
                 std::span<const std::uint8_t> payload={});
    // One response to the original admitted revival's exact own S162 only.
    // Consumes before returning: the host sends once or marks the intent interrupted.
    std::optional<ktmcore::serialization::Frame> take_forced_map_request(
        const contracts::CoreStateView&,const contracts::WorkerBudget&,
        const ktmcore::serialization::Schema&,std::uint64_t now);
    std::optional<int> region_entry()const;
    // Existing host hook: actual106/124 + own45019 has restored same-generation freshness.
    bool region_entered(const contracts::CoreStateView&);
    bool confirmed(const contracts::CoreStateView&);
    bool ambiguous()const{return guard_.invalid;}
    const std::string& reason()const{return guard_.reason;}
    void interrupted(){guard_.fail("revival interrupted; original receipt unresolved, no replay");}
    std::string before_fields()const;
    std::string receipt_fields()const;
};

class SitRecovery {
    recovery_detail::Snapshot before_,after_;
    recovery_detail::Guard guard_;
    bool posture_=false,health_=false;
public:
    contracts::ProtocolRequest request;
    ktmcore::serialization::Frame packet;
    SitRule rule;
    SitRecovery(SitRule,recovery_detail::Snapshot,contracts::ProtocolRequest,
                ktmcore::serialization::Frame);
    bool admit(const contracts::CoreStateView&,const contracts::WorkerBudget&,std::uint64_t now);
    void observe(int command,const ktmcore::session::WorldEvent&,const ktmcore::session::World&,
                 const contracts::SessionIdentity&,std::uint64_t now,
                 std::span<const std::uint8_t> payload={});
    bool confirmed(const contracts::CoreStateView&);
    bool ambiguous()const{return guard_.invalid;}
    const std::string& reason()const{return guard_.reason;}
    void interrupted(){guard_.fail("sitting interrupted; original receipt unresolved, no replay");}
    std::string before_fields()const;
    std::string receipt_fields()const;
};

template<class Action> struct RecoveryPlan {
    contracts::CapabilityResult result;
    std::optional<Action> command;
};
RecoveryPlan<TownRevive> plan_town_revive(const TownReviveRule&,const contracts::CoreStateView&,
    const contracts::WorkerBudget&,const ktmcore::serialization::Schema&,
    std::uint64_t now,std::uint64_t deadline,std::string intent_id);
RecoveryPlan<SitRecovery> plan_sit(const SitRule&,const contracts::CoreStateView&,
    const contracts::WorkerBudget&,const ktmcore::serialization::Schema&,std::int64_t server_tick,
    std::uint64_t now,std::uint64_t deadline,std::string intent_id);

namespace recovery_detail {
inline bool source_sha(std::string_view s){return s.size()==64&&s.find_first_not_of("0123456789abcdef")==s.npos;}
inline std::optional<Snapshot> snapshot(const ktmcore::session::World& world){
    const auto& row=world.character.role.fields;
    auto read=[&](int tag)->std::optional<std::int64_t>{
        std::optional<std::int64_t> result;
        for(const auto& [key,value]:row)if(key==tag){
            const auto* n=std::get_if<std::int64_t>(&value.data);
            if(!n||result||*n<0||*n>INT32_MAX)return {};
            result=*n;
        }
        return result;
    };
    constexpr int tags[]={1,5,10,12,13,14,15,16,17};std::int64_t values[9]{};
    for(unsigned i=0;i<9;++i){auto n=read(tags[i]);if(!n)return {};values[i]=*n;}
    Snapshot result{values[0],values[1],values[2],values[3],values[4],values[5],values[6],values[7],values[8]};
    // Chế độ PK nào cũng hồi phục được: người điều khiển có thể để lại chế độ khác hòa bình (KiemTheMobile#294), server không xét PK khi
    // ngồi (KT_TCPHandler_Action.cs) hay bấm "Về thành" (KT_TCPHandler_Revive.cs, lựa chọn 1; bot không dùng lựa chọn khác).
    // RoleData has no CopyMapID: source policy must exclude copy/event/KuaFu maps.
    if(result.role<=0||result.level<=0||result.map<=0||result.max_hp<=0||result.hp>result.max_hp)return {};
    return result;
}
inline bool same_position(const Snapshot& a,const Snapshot& b){
    return a.role==b.role&&a.map==b.map&&a.x==b.x&&a.y==b.y&&a.direction==b.direction;
}
inline bool baseline(const Snapshot& a,const Snapshot& b){
    return same_position(a,b)&&a.level==b.level&&a.pk_mode==b.pk_mode&&a.hp==b.hp&&a.max_hp==b.max_hp;
}
inline std::string authority_fields(const contracts::SessionIdentity& id){
    auto hex=[](std::string_view s){std::string out;constexpr char digits[]="0123456789abcdef";
        for(unsigned char c:s){out+=digits[c>>4];out+=digits[c&15];}return out;};
    return ";bot-hex="+hex(id.bot_id)+";world-hex="+hex(id.world_id)+";role="+std::to_string(id.role_id)+
        ";lease="+std::to_string(id.lease_epoch)+";generation="+std::to_string(id.connection_generation);
}
inline bool Guard::admit(const contracts::ProtocolRequest& request,const contracts::CoreStateView& view,
                         const contracts::WorkerBudget& budget,std::uint64_t now){
    if(admitted||invalid||complete){fail("duplicate recovery admission; no replay");return false;}
    if(!request.valid()||!request.has_side_effect||!budget.can_dispatch(view)||!view.fresh_for(request.session)||
       now==0||now>=request.deadline_monotonic_ms){fail("recovery admission lost authority or deadline");return false;}
    admitted=true;admitted_at=now;return true;
}
inline bool Guard::accepts(const contracts::ProtocolRequest& request,const contracts::SessionIdentity& authority,std::uint64_t now){
    if(!admitted||invalid||complete||!contracts::same_authority(request.session,authority)||now<admitted_at)return false;
    if(now>=request.deadline_monotonic_ms){fail("recovery receipt deadline elapsed; no replay");return false;}
    return true;
}
inline bool current(Guard& guard,const contracts::ProtocolRequest& request,const contracts::CoreStateView& view){
    if(!view.fresh_for(request.session)||view.server_state->character.role.number(1)!=request.session.role_id||
       view.observed_at_monotonic_ms<guard.admitted_at)return false;
    if(view.observed_at_monotonic_ms>=request.deadline_monotonic_ms){
        guard.fail("recovery confirmation deadline elapsed; no replay");return false;}
    return true;
}
inline std::string vitals(const Snapshot& before){
    return ";pk-mode="+std::to_string(before.pk_mode)+";level-before="+std::to_string(before.level)+";hp-before="+std::to_string(before.hp)+
        ";max-hp-before="+std::to_string(before.max_hp);
}
}

inline bool TownReviveRule::valid()const {
    // Phạt khi chết (GameObject.DeathPunish) tính lúc chết, không phải lúc hồi sinh, nên không giới hạn cấp ở đây.
    if(from_map<=0||from_map>INT32_MAX||destinations.empty()||destinations.size()>64||!recovery_detail::source_sha(source_sha))return false;
    for(const auto& d:destinations)if(d.map<=0||d.map>INT32_MAX||d.x<0||d.x>INT32_MAX||d.y<0||d.y>INT32_MAX)return false;
    return true;
}
inline bool SitRule::valid()const {
    return map>0&&map<=INT32_MAX&&start_hp_percent>0&&start_hp_percent<=target_hp_percent&&target_hp_percent<=100&&
        recovery_detail::source_sha(source_sha);
}
inline bool RecoveryPolicy::valid()const {
    if(max_revives<1||max_revives>16||sit_timeout_ms<1000||sit_timeout_ms>300000||sit_entry_settle_ms>10000)return false;
    for(const auto& [map,rule]:towns)if(map!=rule.from_map||!rule.valid())return false;
    for(const auto& [map,rule]:sits)if(map!=rule.map||!rule.valid())return false;
    return true;
}

inline TownRevive::TownRevive(TownReviveRule r,recovery_detail::Snapshot before,contracts::ProtocolRequest req,
                              ktmcore::serialization::Frame frame)
    :before_(before),request(std::move(req)),packet(std::move(frame)),rule(std::move(r)){}
inline bool TownRevive::admit(const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,std::uint64_t now){
    auto current=view.server_state?recovery_detail::snapshot(*view.server_state):std::nullopt;
    if(!rule.valid()||!current||!recovery_detail::baseline(before_,*current)||current->hp!=0||
       current->map!=rule.from_map){guard_.fail("revival baseline changed before admission");return false;}
    return guard_.admit(request,view,budget,now);
}
inline void TownRevive::observe(int command,const ktmcore::session::WorldEvent& event,const ktmcore::session::World& world,
                                const contracts::SessionIdentity& authority,std::uint64_t now,
                                std::span<const std::uint8_t> payload){
    if(!guard_.accepts(request,authority,now))return;
    if(command==119&&event.scene.revived&&event.scene.revived->id==request.session.role_id){
        const auto& revival=*event.scene.revived;auto own=recovery_detail::snapshot(world);
        // Server hồi sinh tại tọa độ của điểm đã chọn trên map đang đứng, rồi mới báo đổi map (162) nếu khác map.
        std::optional<std::size_t> pick;
        for(std::size_t i=0;i<rule.destinations.size();++i){
            const auto& d=rule.destinations[i];
            if(d.x!=revival.x||d.y!=revival.y)continue;
            if(!pick||d.map==rule.from_map)pick=i;
        }
        if(revived_||revival.monster||!event.close_revival||!own||own->role!=request.session.role_id||
           own->map!=rule.from_map||own->hp<=0||own->level!=before_.level||!pick||
           own->x!=revival.x||own->y!=revival.y){guard_.fail("conflicting own revival receipt");return;}
        revived_=true;revived_hp_=own->hp;after_=*own;chosen_=pick;
    }
    if(command==162){
        if(payload.empty()||payload.size()>128){
            if(event.forced)guard_.fail("revival forced-map notice lacks exact source payload");
            return;
        }
        const std::string text(payload.begin(),payload.end());
        // Reuse the core parser for own six-field identity and source flags.
        // A fresh validator does not change the live World transition state.
        ktmcore::session::Conversion validator;
        const auto destination=validator.target(text,request.session.role_id,true);
        if(!destination){
            if(event.forced||text.starts_with(std::to_string(request.session.role_id)+":"))
                guard_.fail("malformed own revival forced-map notice");
            return;
        }
        auto own=recovery_detail::snapshot(world);
        const auto* at=dest();
        if(!revived_||!at||forced_fields_||forced_request_taken_||!own||
           own->role!=request.session.role_id||own->map!=rule.from_map||own->x!=at->x||own->y!=at->y||
           own->hp<=0||own->level!=before_.level||!world.transition.waiting()||!event.forced){
            guard_.fail("unexpected or duplicate own revival forced-map notice");return;}
        // Đích thật là điểm cùng tọa độ hồi sinh, đúng map server báo, khác map đang đứng.
        std::optional<std::size_t> pick;
        for(std::size_t i=0;i<rule.destinations.size();++i){
            const auto& d=rule.destinations[i];
            if(d.map==destination->map&&d.x==at->x&&d.y==at->y&&d.map!=rule.from_map){pick=i;break;}
        }
        if(!pick){guard_.fail("revival forced-map notice differs from server revive points");return;}
        chosen_=pick;at=dest();
        const auto expected=std::to_string(request.session.role_id)+":"+std::to_string(at->map)+":"+
            std::to_string(at->x)+":"+std::to_string(at->y)+":"+std::to_string(own->direction)+":0";
        if(text!=expected||destination->restore||destination->map!=at->map||destination->x!=at->x||destination->y!=at->y){
            guard_.fail("revival forced-map notice differs from server revive points");return;}
        // Use the request generated by ktmcore, never construct an arbitrary negative gate.
        constexpr int tags[]={1,2,3,4,5,8};
        const std::int64_t values[]={request.session.role_id,-1,at->map,at->x,at->y,0};
        if(event.forced->size()!=std::size(tags)){guard_.fail("unexpected core forced-map request shape");return;}
        for(unsigned i=0;i<std::size(tags);++i){
            bool found=false;
            for(const auto& [tag,value]:*event.forced)if(tag==tags[i]){
                const auto* number=std::get_if<std::int64_t>(&value.data);
                if(found||!number||*number!=values[i]){guard_.fail("conflicting core forced-map request");return;}
                found=true;
            }
            if(!found){guard_.fail("incomplete core forced-map request");return;}
        }
        forced_fields_=*event.forced;
    }
    if(command==123&&event.map_reply){
        const auto& reply=*event.map_reply;
        if(reply.malformed||reply.error||reply.rejection){guard_.fail("revival map transfer rejected or malformed");return;}
        if(reply.transfer){
            auto own=recovery_detail::snapshot(world);const auto* at=dest();
            if(!revived_||!at||!forced_fields_||!forced_request_taken_||transferred_||same_map()||!own||own->role!=request.session.role_id||
               own->map!=at->map||own->x!=at->x||own->y!=at->y||own->hp<=0||own->level!=before_.level){
                guard_.fail("conflicting revival map transfer");return;}
            transferred_=true;after_=*own;
        }
    }
}
inline std::optional<ktmcore::serialization::Frame> TownRevive::take_forced_map_request(
    const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
    const ktmcore::serialization::Schema& schema,std::uint64_t now){
    if(!forced_fields_||forced_request_taken_||guard_.invalid||guard_.complete)return {};
    if(!guard_.accepts(request,view.session,now)||!budget.can_dispatch(view)||!recovery_detail::current(guard_,request,view))return {};
    auto own=recovery_detail::snapshot(*view.server_state);const auto* at=dest();
    if(!own||!revived_||!at||own->map!=rule.from_map||own->x!=at->x||own->y!=at->y||own->hp<=0||
       own->level!=before_.level||!view.server_state->transition.waiting()){
        guard_.fail("revival forced-map state changed before response");return {};}
    auto body=ktmcore::serialization::encode_message(schema,"scmap_change",*forced_fields_);
    if(!body){guard_.fail("missing core forced-map response schema");return {};}
    forced_request_taken_=true;
    return ktmcore::serialization::Frame{123,std::move(*body)};
}
inline std::optional<int> TownRevive::region_entry()const {
    if(!guard_.admitted||guard_.invalid||guard_.complete||!revived_||!forced_fields_||!forced_request_taken_||
       !transferred_||entered_||!dest()||same_map())return {};
    return int(dest()->map);
}
inline bool TownRevive::region_entered(const contracts::CoreStateView& view){
    if(!region_entry()||!recovery_detail::current(guard_,request,view))return false;
    auto own=recovery_detail::snapshot(*view.server_state);const auto* at=dest();
    if(!own||!at||own->map!=at->map||own->x!=at->x||own->y!=at->y||own->hp<=0||own->level!=before_.level){
        guard_.fail("revival region entry diverged from server revive point");return false;}
    entered_=true;return confirmed(view);
}
inline bool TownRevive::confirmed(const contracts::CoreStateView& view){
    const auto* at=dest();
    if(!guard_.admitted||guard_.invalid||!revived_||!at||!recovery_detail::current(guard_,request,view)||
       (!same_map()&&(!forced_fields_||!forced_request_taken_||!transferred_||!entered_)))return false;
    auto own=recovery_detail::snapshot(*view.server_state);
    if(!own||own->map!=at->map||own->x!=at->x||own->y!=at->y||own->hp<=0||own->level!=before_.level)return false;
    after_=*own;guard_.complete=true;return true;
}
inline std::string TownRevive::before_fields()const {
    std::string points;
    for(const auto& d:rule.destinations)points+=(points.empty()?"":"|")+std::to_string(d.map)+"@"+std::to_string(d.x)+","+std::to_string(d.y);
    return "method=1;from-map="+std::to_string(rule.from_map)+";from-x="+std::to_string(before_.x)+";from-y="+std::to_string(before_.y)+
        ";revive-points="+points+recovery_detail::vitals(before_)+";recovery-source="+rule.source_sha;
}
inline std::string TownRevive::receipt_fields()const {
    if(!guard_.complete)return {};
    const auto* at=dest();
    return ";"+before_fields()+";to-map="+std::to_string(at?at->map:0)+";to-x="+std::to_string(at?at->x:0)+
        ";to-y="+std::to_string(at?at->y:0)+";hp-revived="+std::to_string(revived_hp_)+";hp-after="+std::to_string(after_.hp)+
        ";max-hp-after="+std::to_string(after_.max_hp)+";own-revive=1;forced-notice="+std::to_string(forced_fields_.has_value())+
        ";forced-request="+std::to_string(forced_request_taken_)+";map-transfer="+std::to_string(transferred_)+
        ";region-entered="+std::to_string(entered_)+recovery_detail::authority_fields(request.session);
}

inline SitRecovery::SitRecovery(SitRule r,recovery_detail::Snapshot before,contracts::ProtocolRequest req,
                                ktmcore::serialization::Frame frame)
    :before_(before),request(std::move(req)),packet(std::move(frame)),rule(std::move(r)){}
inline bool SitRecovery::admit(const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,std::uint64_t now){
    auto current=view.server_state?recovery_detail::snapshot(*view.server_state):std::nullopt;
    if(!rule.valid()||!current||!recovery_detail::baseline(before_,*current)||current->map!=rule.map||current->hp<=0||
       current->hp*100>=current->max_hp*rule.target_hp_percent||current->hp*100>current->max_hp*rule.start_hp_percent){
        guard_.fail("sitting baseline changed before admission");return false;}
    return guard_.admit(request,view,budget,now);
}
inline void SitRecovery::observe(int command,const ktmcore::session::WorldEvent& event,const ktmcore::session::World& world,
                                 const contracts::SessionIdentity& authority,std::uint64_t now,
                                 std::span<const std::uint8_t>){
    if(!guard_.accepts(request,authority,now))return;
    auto own=recovery_detail::snapshot(world);
    if(!own||!recovery_detail::same_position(before_,*own)||own->hp<=0){guard_.fail("sitting role, map, position or life changed");return;}
    if(command==50007&&event.posture&&event.posture->id==request.session.role_id){
        const auto& posture=*event.posture;
        if(posture.flight||posture.blink||posture.monster||posture.action!=8||posture.x!=before_.x||
           posture.y!=before_.y||posture.direction!=before_.direction){guard_.fail("conflicting own sitting receipt");return;}
        posture_=true; // Identical posture refresh is idempotent, never a new admission.
    }
    // For cmd166 close_revival is set only for a successfully decoded positive own HP update.
    // Both receipts must be post-admission; either arrival order is safe and is not a causal healing claim.
    if(command==166&&event.close_revival){health_=true;after_=*own;}
}
inline bool SitRecovery::confirmed(const contracts::CoreStateView& view){
    if(!guard_.admitted||guard_.invalid||!posture_||!health_||!recovery_detail::current(guard_,request,view))return false;
    auto own=recovery_detail::snapshot(*view.server_state);
    if(!own||!recovery_detail::same_position(before_,*own)||own->hp<=0||
       after_.hp*100<after_.max_hp*rule.target_hp_percent||own->hp*100<own->max_hp*rule.target_hp_percent)return false;
    after_=*own;guard_.complete=true;return true;
}
inline std::string SitRecovery::before_fields()const {
    return "action=8;town-map="+std::to_string(rule.map)+";x="+std::to_string(before_.x)+";y="+std::to_string(before_.y)+
        ";start-hp-percent="+std::to_string(rule.start_hp_percent)+";target-hp-percent="+std::to_string(rule.target_hp_percent)+
        recovery_detail::vitals(before_)+";recovery-source="+rule.source_sha;
}
inline std::string SitRecovery::receipt_fields()const {
    if(!guard_.complete)return {};
    return ";"+before_fields()+";hp-after="+std::to_string(after_.hp)+";max-hp-after="+std::to_string(after_.max_hp)+
        ";own-sit=1;own-health=1"+recovery_detail::authority_fields(request.session);
}

inline RecoveryPlan<TownRevive> plan_town_revive(const TownReviveRule& rule,const contracts::CoreStateView& view,
    const contracts::WorkerBudget& budget,const ktmcore::serialization::Schema& schema,
    std::uint64_t now,std::uint64_t deadline,std::string intent_id){
    RecoveryPlan<TownRevive> plan;
    auto reject=[&](std::string why){plan.result.reason=std::move(why);return std::move(plan);};
    if(!rule.valid()||!budget.can_dispatch(view)||now==0||deadline<=now||intent_id.empty())return reject("revival rule, authority or deadline unavailable");
    auto own=recovery_detail::snapshot(*view.server_state);
    if(!own||own->role!=view.session.role_id||own->map!=rule.from_map||own->hp!=0||view.server_state->transition.waiting())
        return reject("revival requires current observed dead role on its own map");
    auto packet=ktmcore::session::Outgoing{schema,view.session.role_id,true}.revive(1);
    if(!packet)return reject("missing core normal-town revival schema");
    contracts::ProtocolRequest request{view.session,"b1.revive.town",std::move(intent_id),deadline,true};
    plan.command.emplace(rule,*own,std::move(request),std::move(*packet));
    plan.result.phase=contracts::CapabilityPhase::ready;plan.result.reason="normal town revival prepared; no effect yet";return plan;
}
inline RecoveryPlan<SitRecovery> plan_sit(const SitRule& rule,const contracts::CoreStateView& view,
    const contracts::WorkerBudget& budget,const ktmcore::serialization::Schema& schema,std::int64_t server_tick,
    std::uint64_t now,std::uint64_t deadline,std::string intent_id){
    RecoveryPlan<SitRecovery> plan;
    auto reject=[&](std::string why){plan.result.reason=std::move(why);return std::move(plan);};
    if(!rule.valid()||!budget.can_dispatch(view)||now==0||server_tick<0||deadline<=now||intent_id.empty())return reject("sitting rule, authority or clock unavailable");
    auto own=recovery_detail::snapshot(*view.server_state);
    if(!own||own->role!=view.session.role_id||own->map!=rule.map||own->hp<=0||
       own->hp*100>=own->max_hp*rule.target_hp_percent||own->hp*100>own->max_hp*rule.start_hp_percent||view.server_state->transition.waiting())
        return reject("sitting requires current alive role below configured HP threshold on a safe map");
    auto packet=ktmcore::session::Outgoing{schema,view.session.role_id,true}.sit(own->x,own->y,own->direction,server_tick);
    if(!packet)return reject("missing core sitting schema");
    contracts::ProtocolRequest request{view.session,"b1.recover.sit",std::move(intent_id),deadline,true};
    plan.command.emplace(rule,*own,std::move(request),std::move(*packet));
    plan.result.phase=contracts::CapabilityPhase::ready;plan.result.reason="ordinary sitting prepared; waiting for posture and HP";return plan;
}

} // namespace ktmbot::gameplay::survival
