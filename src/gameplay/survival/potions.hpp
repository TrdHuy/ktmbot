#pragma once
// Ordinary, source-reviewed single-resource potions. Core selects an observed
// instance and encodes cmd160; the host journals before sending. Cmd166 has no
// causal item ID: this proves consumption plus observed recovery, not exact heal.
#include "../../../libs/gametypes/src/contract/budget.hpp"
#include "../../../libs/gametypes/src/contract/protocol.hpp"
#include <ktmcore/gameplay/consumables.hpp>
#include <ktmcore/gameplay/combat_state.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/world.hpp>
#include <array>
#include <map>
#include <set>
#include <sstream>
#include <limits>

// Chép từ src/gameplay/combat/potions.hpp (đường cũ của worker vẫn dùng bản gốc); survival giữ bản riêng
// vì không được include module anh em (architecture §8 quy tắc 1, 2).
namespace ktmbot::gameplay::survival {
struct PotionRule {
    int item=0,resource=-1,buff=0,min_level=0,per_tick=0;
    std::uint64_t duration_ms=0,item_click_ms=0;
    std::string source_sha;
    bool valid()const {
        return item>0&&(resource==0||resource==1)&&buff>0&&min_level>=0&&per_tick>0&&
            duration_ms>0&&duration_ms<=INT32_MAX&&item_click_ms>0&&item_click_ms<=INT32_MAX&&
            source_sha.size()==64&&source_sha.find_first_not_of("0123456789abcdef")==std::string::npos;
    }
};
struct PotionPolicy {
    std::array<int,2> ids{},thresholds{}; // zero item disables that resource
    std::uint32_t max_uses=0;
    std::uint64_t reply_ms=0;
    std::map<int,PotionRule> items;
    // All source-reviewed medicine/food recovery buffs, including unselected items.
    std::set<int> excluded_buffs;
    // Runtime only (not in the reviewed file): food buff -> largest HP gain per
    // tick. With such a buff active an HP potion still proves itself by one own
    // 166 whose rise exceeds what the food alone can give in one tick.
    // buff -> (food minimum role level, HP per tick). Every source food shares buff
    // level 1, so the margin is the best food this role is able to have eaten.
    std::map<int,std::vector<std::pair<int,int>>> food_growth;
    // Như trên cho nội lực (managrow_v, manapotion_v); mức 0 là buff không hồi nội lực. Buff không có ở bảng nào thì bình
    // của tài nguyên đó không chứng minh được, không uống.
    std::map<int,std::vector<std::pair<int,int>>> mana_growth;
    std::set<std::pair<int,int>> permissions;
    bool valid()const {
        if(items.empty()||excluded_buffs.empty()||permissions.empty()||!max_uses||!reply_ms||reply_ms>INT64_MAX)return false;
        unsigned selected=0;
        for(unsigned resource=0;resource<2;++resource){
            if(!ids[resource]){if(thresholds[resource])return false;continue;}
            auto it=items.find(ids[resource]);
            if(it==items.end()||it->second.resource!=int(resource)||thresholds[resource]<1||thresholds[resource]>99)return false;
            ++selected;
        }
        if(!selected||selected!=items.size())return false;
        for(int buff:excluded_buffs)if(buff<=0)return false;
        for(const auto& [map,item]:permissions)if(map<=0||!items.contains(item))return false;
        for(const auto& [id,rule]:items){
            if(id!=rule.item||!rule.valid()||!excluded_buffs.contains(rule.buff))return false;
            bool permitted=false;for(const auto& [map,item]:permissions)permitted|=id==item;
            if(!permitted)return false;
        }
        return true;
    }
    static std::optional<PotionPolicy> parse(std::string_view text){
        PotionPolicy out;bool configured=false;std::istringstream in{std::string(text)};std::string line;
        while(std::getline(in,line)){
            std::istringstream row(line);std::string kind,extra;if(!(row>>kind))continue;
            if(kind=="config"){
                std::int64_t maximum=0,reply=0;
                if(configured||!(row>>out.ids[0]>>out.thresholds[0]>>out.ids[1]>>out.thresholds[1]>>maximum>>reply)||
                   (row>>extra)||maximum<=0||maximum>UINT32_MAX||reply<=0)return {};
                configured=true;out.max_uses=std::uint32_t(maximum);out.reply_ms=std::uint64_t(reply);
            }else if(kind=="buff"){
                int id;if(!(row>>id)||(row>>extra)||!out.excluded_buffs.insert(id).second)return {};
            }else if(kind=="map"){
                int map,item;if(!(row>>map>>item)||(row>>extra)||!out.permissions.emplace(map,item).second)return {};
            }else if(kind=="item"){
                PotionRule r;std::int64_t duration=0,click=0;
                if(!(row>>r.item>>r.resource>>r.buff>>r.min_level>>r.per_tick>>duration>>click>>r.source_sha)||
                   (row>>extra)||duration<=0||click<=0)return {};
                r.duration_ms=std::uint64_t(duration);r.item_click_ms=std::uint64_t(click);
                if(!out.items.emplace(r.item,std::move(r)).second)return {};
            }else return {};
        }
        return configured&&out.valid()?std::optional{std::move(out)}:std::nullopt;
    }
};
namespace potion_detail {
using Object=ktmcore::serialization::Object;
using List=ktmcore::serialization::List;
inline std::optional<std::int64_t> number(const Object& row,int tag){
    std::optional<std::int64_t> result;
    for(const auto& [key,value]:row)if(key==tag){
        const auto* n=std::get_if<std::int64_t>(&value.data);if(!n||result)return {};result=*n;
    }
    return result;
}
struct Snapshot {
    std::int64_t role=0,level=0,map=0;
    std::array<std::int64_t,2> values{},limits{};
    bool operator==(const Snapshot&)const=default;
};
inline std::optional<Snapshot> snapshot(const ktmcore::session::World& world){
    constexpr int tags[]{1,5,12,16,18,17,19};std::int64_t n[7]{};
    for(unsigned i=0;i<7;++i){auto value=number(world.character.role.fields,tags[i]);
        if(!value||*value<0||*value>INT32_MAX)return {};n[i]=*value;}
    Snapshot out{n[0],n[1],n[2],{n[3],n[4]},{n[5],n[6]}};
    if(out.role<=0||out.level<=0||out.map<=0||out.limits[0]<=0||out.limits[1]<=0||
       out.values[0]>out.limits[0]||out.values[1]>out.limits[1])return {};
    return out;
}
inline bool same_context(const Snapshot& a,const Snapshot& b){
    return a.role==b.role&&a.level==b.level&&a.map==b.map&&a.limits==b.limits&&b.values[0]>0;
}
inline std::optional<ktmcore::protocol::Item> item(const Object& row){
    constexpr int tags[]{1,2,3,4,7,9,10,11};std::int64_t n[8]{};
    for(unsigned i=0;i<8;++i){auto v=number(row,tags[i]);if(!v||*v<INT32_MIN||*v>INT32_MAX)return {};n[i]=*v;}
    if(n[0]<=0||n[1]<=0||n[2]!=-1||n[3]<0||n[4]!=0||n[5]<0||n[6]<0||n[6]>1||n[7]<0)return {};
    return ktmcore::protocol::Item{n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7]};
}
// Nói rõ biên nhận túi lệch món đang nhớ ở đâu.
inline std::string difference(const ktmcore::protocol::Item& before,const std::optional<ktmcore::protocol::Item>& after,int command,bool repeated){
    if(!after)return "unreadable row";
    std::string out="cmd="+std::to_string(command)+(repeated?" repeated":"");
    const auto note=[&](const char* name,std::int64_t a,std::int64_t b){if(a!=b)out+=std::string(" ")+name+"="+std::to_string(a)+">"+std::to_string(b);};
    note("item",before.id,after->id);note("slot",before.slot,after->slot);note("forge",before.forge,after->forge);note("site",before.site,after->site);
    note("count",before.count,after->count);note("binding",before.binding,after->binding);note("index",before.index,after->index);
    return out;
}
inline bool same_instance(const ktmcore::protocol::Item& a,const ktmcore::protocol::Item& b){
    return a.db==b.db&&a.id==b.id&&a.slot==b.slot&&a.forge==b.forge&&a.site==b.site&&a.binding==b.binding&&a.index==b.index;
}
inline bool bag_is(const ktmcore::session::World& world,const ktmcore::protocol::Item& before,std::int64_t count){
    unsigned found=0;
    for(const auto& row:world.goods.storage.rows(0))if(number(row,1)==before.db){
        auto actual=item(row);if(!actual||!same_instance(before,*actual)||actual->count!=count)return false;++found;
    }
    return found==(count==0?0u:1u);
}
inline std::optional<std::map<int,int>> active_recovery(const ktmcore::state::Entity& role,const std::set<int>& excluded);
inline std::optional<bool> recovery_buff(const ktmcore::state::Entity& role,const std::set<int>& excluded){
    auto active=active_recovery(role,excluded);if(!active)return {};return !active->empty();
}
inline std::optional<std::map<int,int>> active_recovery(const ktmcore::state::Entity& role,const std::set<int>& excluded){
    bool supplied=false;std::map<int,int> present;std::set<std::int64_t> ids; // present: buff -> level
    for(const auto& [tag,value]:role.fields)if(tag==36){
        if(supplied)return {};supplied=true;
        // A decoded omitted repeated field is a known empty list, not a fabricated number.
        if(std::holds_alternative<std::monostate>(value.data))continue;
        const auto* rows=std::get_if<List>(&value.data);if(!rows)return {};
        for(const auto& entry:*rows){
            const auto* row=std::get_if<Object>(&entry.data);if(!row)return {};
            auto id=number(*row,1);if(!id||*id<=0||*id>INT32_MAX||!ids.insert(*id).second)return {};
            if(excluded.contains(int(*id))){
                auto start=number(*row,2),duration=number(*row,3),level=number(*row,4);
                if(!start||*start<0||!duration||*duration<=0||!level||*level<=0)return {};
                present[int(*id)]=int(*level);
            }
        }
    }
    return supplied?std::optional{present}:std::nullopt;
}
inline std::string authority_fields(const contracts::SessionIdentity& id){
    auto hex=[](std::string_view text){std::string out;constexpr char digits[]="0123456789abcdef";
        for(unsigned char c:text){out+=digits[c>>4];out+=digits[c&15];}return out;};
    return ";bot-hex="+hex(id.bot_id)+";world-hex="+hex(id.world_id)+";role="+std::to_string(id.role_id)+
        ";lease="+std::to_string(id.lease_epoch)+";generation="+std::to_string(id.connection_generation);
}
}

class PotionUse {
    potion_detail::Snapshot before_,last_health_;
    std::set<int> excluded_;
    std::map<int,int> food_;  // food buffs (and levels) active at admission: may expire, never appear
    int margin_=0;            // largest gain per tick of the active buffs; 0 = none, any rise proves
    std::int64_t last_=0;     // máu (nội lực) ở biên nhận 166 trước
    int threshold_=0;
    bool admitted_=false,invalid_=false,bag_seen_=false,health_seen_=false,rise_=false,resync_=false;
    std::string resync_reason_;
    std::uint64_t admitted_at_=0,last_receipt_at_=0;
    std::string reason_;
    void fail(std::string reason){invalid_=true;if(reason_.empty())reason_=std::move(reason);}
    // Nội lực còn bị đòn đánh tiêu nên không so với mức lúc uống: so từng nhịp 166 (server gửi mỗi 500 ms).
    bool by_tick()const{return margin_||rule.resource==1;}
    bool accepts(const contracts::SessionIdentity& identity,std::uint64_t now){
        if(!admitted_||invalid_||!contracts::same_authority(request.session,identity))return false;
        if(now<admitted_at_||now>=request.deadline_monotonic_ms){fail("potion receipt outside admitted deadline");return false;}
        return true;
    }
public:
    contracts::ProtocolRequest request;
    ktmcore::serialization::Frame packet;
    PotionRule rule;
    ktmcore::protocol::Item before;
    PotionUse(PotionRule r,ktmcore::protocol::Item item,potion_detail::Snapshot state,std::set<int> excluded,
              int threshold,contracts::ProtocolRequest req,ktmcore::serialization::Frame frame,
              std::map<int,int> food={},int margin=0)
        :before_(state),excluded_(std::move(excluded)),food_(std::move(food)),margin_(margin),last_(state.values[r.resource]),
         threshold_(threshold),request(std::move(req)),packet(std::move(frame)),rule(std::move(r)),before(item){}
    // Only the food buffs known at admission may be present; none may appear.
    bool buffs_allowed(const ktmcore::state::Entity& role)const{
        auto active=potion_detail::active_recovery(role,excluded_);if(!active)return false;
        for(const auto& [id,level]:*active){auto it=food_.find(id);if(it==food_.end()||it->second!=level)return false;}
        return true;
    }
    bool admit(const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,std::uint64_t now){
        if(admitted_||invalid_){fail("duplicate potion admission; no replay");return false;}
        if(!rule.valid()||!request.valid()||!request.has_side_effect||!budget.can_dispatch(view)||
           !contracts::same_authority(request.session,view.session)||!now||now>=request.deadline_monotonic_ms||
           view.observed_at_monotonic_ms>now){fail("potion admission authority or deadline unavailable");return false;}
        auto state=potion_detail::snapshot(*view.server_state);
        auto active=potion_detail::active_recovery(view.server_state->character.role,excluded_);
        if(!state||*state!=before_||state->values[0]<=0||!active||*active!=food_||
           view.server_state->transition.waiting()||!potion_detail::bag_is(*view.server_state,before,before.count)){
            fail("potion baseline changed before admission");return false;}
        admitted_=true;admitted_at_=now;return true;
    }
    void observe(int command,const ktmcore::session::WorldEvent& event,const ktmcore::session::World& world,
                 const contracts::SessionIdentity& identity,std::uint64_t now,std::span<const std::uint8_t> payload){
        if(!accepts(identity,now))return;
        if(resync_)return;
        auto current=potion_detail::snapshot(world);
        // Lên cấp, cộng tiềm năng (đổi máu tối đa), đổi map, chết hay server tải lại túi là chuyện thường khi chơi.
        // Không đoán từ biên nhận dở dang nữa: chờ túi đồ của server cho biết bình đã mất hay chưa (verdict()).
        if(!current||!potion_detail::same_context(before_,*current)||world.transition.waiting()){
            resync_reason_="potion role, level, maxima, map or life changed";resync_=true;return;}
        if(event.goods.reload){resync_reason_="inventory reload during pending potion";resync_=true;return;}
        if(command==45015&&event.buff&&potion_detail::number(event.buff->event,1)==request.session.role_id){
            auto buff=potion_detail::number(event.buff->event,2),active=potion_detail::number(event.buff->event,7);
            if(buff&&excluded_.contains(int(*buff))&&active==1){fail("another recovery buff appeared during potion");return;}
            if(buff&&food_.contains(int(*buff))&&active!=1)food_.erase(int(*buff));
        }
        if(event.goods.event&&potion_detail::number(event.goods.event->row,1)==before.db){
            auto after=potion_detail::item(event.goods.event->row);
            if(command!=131||bag_seen_||!after||!potion_detail::same_instance(before,*after)||after->count!=before.count-1){
                // Server đã đổi ô hay số lượng khác điều đang nhớ (KiemTheMobile#462): kết quả lấy từ túi.
                resync("conflicting potion inventory receipt ("+potion_detail::difference(before,after,command,bag_seen_)+")");return;}
            bag_seen_=true;last_receipt_at_=now;
        }
        if(command!=166)return;
        auto raw=ktmcore::serialization::decode_fields(payload);
        if(!raw){fail("malformed potion health receipt");return;}
        auto role=potion_detail::number(*raw,1);if(!role||*role!=request.session.role_id)return;
        // Only raw positive own health, with both explicit positive maxima, is
        // proof. An omitted protobuf MP is the legitimate source default zero.
        auto hp=potion_detail::number(*raw,2),mp=potion_detail::number(*raw,3),
             max_hp=potion_detail::number(*raw,5),max_mp=potion_detail::number(*raw,6);
        for(const auto& [tag,value]:*raw)if(tag==3&&!std::holds_alternative<std::int64_t>(value.data)){
            fail("malformed potion mana receipt");return;}
        unsigned mp_fields=0;for(const auto& [tag,value]:*raw)mp_fields+=tag==3;
        if(mp_fields>1||!hp||*hp<=0||!max_hp||!max_mp||*max_hp!=before_.limits[0]||*max_mp!=before_.limits[1]||
           *hp!=current->values[0]||mp.value_or(0)!=current->values[1]||!event.close_revival){
            fail("potion own vital receipt disagrees with authoritative state");return;}
        const auto value=current->values[rule.resource];
        if(by_tick()){
            // One own tick above the food's per-tick gain needs the potion. Near full
            // no tick can rise that far; the resource at its maximum then ends the use.
            rise_|=value-last_>margin_;
            health_seen_=rise_||value==before_.limits[rule.resource];
        }else health_seen_=value>before_.values[rule.resource];
        // Buff bình đã hết mà nội lực bị tiêu nên không nhịp nào vượt: không còn gì để chờ, túi đã cho biết bình mất.
        if(rule.resource==1&&bag_seen_&&!health_seen_&&now-admitted_at_>=rule.duration_ms){
            resync_reason_="mana spent faster than the potion restored it";resync_=true;}
        last_=value;last_health_=*current;
        last_receipt_at_=now;
    }
    bool confirmed(const contracts::CoreStateView& view,std::uint64_t now){
        if(!accepts(view.session,now)||!bag_seen_||!health_seen_||!view.fresh_for(request.session)||
           view.observed_at_monotonic_ms<last_receipt_at_||view.observed_at_monotonic_ms>now)return false;
        auto current=potion_detail::snapshot(*view.server_state);
        if(!current||!potion_detail::same_context(before_,*current)||!buffs_allowed(view.server_state->character.role)||
           view.server_state->transition.waiting())return false;
        return current->values==last_health_.values&&(by_tick()||current->values[rule.resource]>before_.values[rule.resource])&&
            potion_detail::bag_is(*view.server_state,before,before.count-1);
    }
    bool ambiguous()const{return invalid_;}
    const std::string& reason()const{return reason_;}
    // Trạng thái đổi giữa chừng: kết quả lấy từ túi đồ server (đối chiếu theo nhật ký), không từ biên nhận.
    bool resyncing()const{return resync_&&!invalid_;}
    const std::string& resync_reason()const{return resync_reason_;}
    // Biên nhận không còn đọc được (vd. thức ăn của lệnh muộn vừa có tác dụng): kết quả lấy từ túi.
    void resync(std::string why){if(!invalid_&&!resync_){resync_reason_=std::move(why);resync_=true;}}
    // Túi server: bình đã mất một (true), còn nguyên (false), hay chưa rõ (túi chưa về, số lệch). Tìm theo mã riêng, không theo vị trí:
    // sắp xếp túi (237) đổi vị trí (KiemTheMobile#283).
    std::optional<bool> consumed(const ktmcore::session::World& world)const{
        if(world.transition.waiting())return {};
        auto moved=before;
        for(const auto& row:world.goods.storage.rows(0))if(potion_detail::number(row,1)==before.db)
            moved.index=potion_detail::number(row,11).value_or(before.index);
        if(potion_detail::bag_is(world,moved,before.count-1))return true;
        if(potion_detail::bag_is(world,moved,before.count))return false;
        return {};
    }
    // Túi server gửi sau khi đã đi qua lệnh uống: đúng bình đó còn đúng số lượng, tức server đã bỏ lệnh.
    bool intact(const ktmcore::session::World& world)const{
        for(const auto& row:world.goods.storage.rows(0))
            if(potion_detail::number(row,1)==before.db)return potion_detail::number(row,9)==before.count;
        return false;
    }
    void interrupted(){fail("potion interrupted; original consumption unresolved, no replay");}
    std::string before_fields()const {
        return "item="+std::to_string(rule.item)+";db="+std::to_string(before.db)+";count-before="+std::to_string(before.count)+
            ";slot="+std::to_string(before.slot)+";forge="+std::to_string(before.forge)+";site="+std::to_string(before.site)+
            ";binding="+std::to_string(before.binding)+";index="+std::to_string(before.index)+";resource="+std::to_string(rule.resource)+
            ";map="+std::to_string(before_.map)+";level="+std::to_string(before_.level)+";hp-before="+std::to_string(before_.values[0])+
            ";mp-before="+std::to_string(before_.values[1])+";max-hp="+std::to_string(before_.limits[0])+
            ";max-mp="+std::to_string(before_.limits[1])+";threshold="+std::to_string(threshold_)+
            ";buff="+std::to_string(rule.buff)+";duration="+std::to_string(rule.duration_ms)+
            ";source-per-tick="+std::to_string(rule.per_tick)+";potion-source="+rule.source_sha;
    }
    std::string receipt_fields()const {
        return ";"+before_fields()+";count-after="+std::to_string(before.count-1)+";consumed=1;own-vital-rise=1;hp-after="+
            std::to_string(last_health_.values[0])+";mp-after="+std::to_string(last_health_.values[1])+
            ";causal-item-id=0;proof="+(by_tick()?(rise_?"consumption-and-tick-above-food;food-margin=":"consumption-and-full-under-food;food-margin=")+std::to_string(margin_):
                std::string("consumption-and-own-vital-rise"))+potion_detail::authority_fields(request.session);
    }
};
struct PotionDecision {bool blocked=false;std::optional<PotionUse> use;std::string reason;};
class PotionPlanner {
    ktmcore::gameplay::Consumables supplies_;
    contracts::SessionIdentity authority_;
public:
    PotionDecision plan(const PotionPolicy& policy,const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
                        const ktmcore::serialization::Schema& schema,std::uint64_t now,std::string intent,
                        std::array<bool,2> due={true,true}){   // due: loại bình đã hết buff của lần uống trước
        namespace core=ktmcore::gameplay;
        auto block=[](std::string reason){return PotionDecision{true,{},std::move(reason)};};
        if(!policy.valid()||!budget.can_dispatch(view)||!now||now>std::uint64_t(INT64_MAX-core::interval_ms::medicine)||
           now>UINT64_MAX-policy.reply_ms||view.observed_at_monotonic_ms>now||intent.empty())
            return block("potion policy, authority or clock unavailable");
        auto state=potion_detail::snapshot(*view.server_state);
        if(!state||state->role!=view.session.role_id||state->values[0]<=0||view.server_state->transition.waiting())
            return block("potion needs complete living role vitals in current map");
        auto active=potion_detail::active_recovery(view.server_state->character.role,policy.excluded_buffs);
        if(!active)return block("potion buff snapshot malformed or unavailable");
        std::array<int,2> margin{};
        for(const auto& [id,level]:*active)for(unsigned resource=0;resource<2;++resource){
            const auto& table=resource?policy.mana_growth:policy.food_growth;
            auto food=table.find(id);int growth=-1;
            if(food!=table.end())for(const auto& [min_level,gain]:food->second)if(state->level>=min_level)growth=std::max(growth,gain);
            // Buff không rõ mức hồi thì không chứng minh được bình loại này; loại kia vẫn xét. Nhiều buff thì server cộng dồn.
            if(growth<0)due[resource]=false;else margin[resource]+=growth;
        }
        core::Products products;core::SupplyConfig config;config.medicine=true;
        for(unsigned resource=0;resource<2;++resource){
            auto id=policy.ids[resource];if(!id||!due[resource])continue;const auto& rule=policy.items.at(id);
            if(margin[resource]&&rule.per_tick<=margin[resource])continue;   // gồm cả buff của chính loại bình này còn chạy
            if(policy.permissions.contains({int(state->map),id})&&state->level>=rule.min_level){
                products[id].medicine=true;config.ids[resource]=id;config.thresholds[resource]=policy.thresholds[resource];
            }
        }
        if(products.empty())return block("no potion usable on this map, at this level or provable under the active recovery buffs");
        std::vector<ktmcore::protocol::Item> goods;std::set<std::int64_t> db_ids;
        for(const auto& row:view.server_state->goods.storage.rows(0)){
            auto db=potion_detail::number(row,1),id=potion_detail::number(row,2);
            if(!db||*db<=0||!db_ids.insert(*db).second||!id)return block("ambiguous potion inventory");
            if(!products.contains(*id))continue;auto item=potion_detail::item(row);
            if(!item||item->count<=0)return block("observed potion instance malformed");goods.push_back(*item);
        }
        if(!contracts::same_authority(authority_,view.session)){supplies_={};authority_=view.session;}
        core::Vitals vitals{state->values,state->limits};
        auto choice=supplies_.tick(std::int64_t(now),&config,core::Goods{goods},products,false,&vitals);
        if(!choice||choice->uses.empty())return {false,{},"no owned potion due from core selection"};
        // Core may select HP and MP together. Serialize the first instance as one
        // durable action; the next core decision may select the other resource.
        if(choice->uses.size()!=1||choice->uses.front().empty()||choice->uses.front().size()>2)
            return block("unsupported core potion selection");
        auto selected=choice->uses.front().front();
        for(const auto& item:goods)if(item.db==selected){
            const auto& rule=policy.items.at(int(item.id));
            auto packet=ktmcore::session::Outgoing{schema,view.session.role_id,true}.use({selected});
            if(!packet)return block("missing core potion use schema");
            contracts::ProtocolRequest request{view.session,"b1.potion.use",std::move(intent),now+policy.reply_ms,true};
            return {false,PotionUse{rule,item,*state,policy.excluded_buffs,policy.thresholds[rule.resource],
                std::move(request),std::move(*packet),*active,margin[rule.resource]},margin[rule.resource]?"potion prepared under food buff":"ordinary potion prepared"};
        }
        return block("core selected an unobserved potion instance");
    }
};
} // namespace ktmbot::gameplay::survival
