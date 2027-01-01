#pragma once
// Source-reviewed ordinary food only. The worker owns durable admission/send;
// core supplies item selection, packet encoding and authoritative projections.
#include "../../../libs/gametypes/src/contract/budget.hpp"
#include <ktmcore/gameplay/consumables.hpp>
#include <ktmcore/gameplay/combat_state.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/world.hpp>
#include <map>
#include <set>
#include <sstream>
#include <limits>

// Chép từ src/gameplay/economy/food.hpp (đường cũ của worker vẫn dùng bản gốc); survival giữ bản riêng
// vì không được include module anh em (architecture §8 quy tắc 1, 2).
namespace ktmbot::gameplay::survival {
struct FoodRule {
    int item=0,buff=0,buff_level=0,min_level=0,life_growth=0,mana_growth=0;
    std::int64_t duration_ms=0;
    std::string source_sha;
    bool valid()const {
        return item>0&&buff>0&&buff_level>0&&min_level>=0&&life_growth>=0&&mana_growth>=0&&
            (life_growth>0||mana_growth>0)&&duration_ms>0&&source_sha.size()==64&&
            source_sha.find_first_not_of("0123456789abcdef")==std::string::npos;
    }
};
struct FoodPolicy {
    std::map<int,FoodRule> items;
    std::set<int> buffs;
    std::set<std::pair<int,int>> permissions; // source-reviewed (map, item)
    bool valid()const {
        if(items.empty()||buffs.empty()||permissions.empty())return false;
        for(int id:buffs)if(id<=0)return false;
        for(const auto& [map,item]:permissions)if(map<=0||!items.contains(item))return false;
        for(const auto& [id,rule]:items){
            if(id!=rule.item||!rule.valid()||!buffs.contains(rule.buff))return false;
            bool allowed=false;for(const auto& [map,item]:permissions)allowed|=item==id;
            if(!allowed)return false;
        }
        return true;
    }
    static std::optional<FoodPolicy> parse(std::string_view data){
        FoodPolicy out;std::istringstream input{std::string(data)};std::string line;
        while(std::getline(input,line)){
            std::istringstream row(line);std::string kind,extra;if(!(row>>kind))continue;
            if(kind=="buff"){
                int id;if(!(row>>id)||(row>>extra)||!out.buffs.insert(id).second)return {};
            }else if(kind=="map"){
                int map,item;if(!(row>>map>>item)||(row>>extra)||!out.permissions.emplace(map,item).second)return {};
            }else if(kind=="item"){
                FoodRule r;if(!(row>>r.item>>r.buff>>r.buff_level>>r.min_level>>r.life_growth>>r.mana_growth>>r.duration_ms>>r.source_sha)||
                    (row>>extra)||!out.items.emplace(r.item,std::move(r)).second)return {};
            }else return {};
        }
        return out.valid()?std::optional{std::move(out)}:std::nullopt;
    }
};
namespace food_detail {
using Object=ktmcore::serialization::Object;
using List=ktmcore::serialization::List;
inline std::optional<std::int64_t> number(const Object& row,int tag){
    for(const auto& [key,value]:row)if(key==tag){
        if(auto n=std::get_if<std::int64_t>(&value.data))return *n;return {};
    }
    return {};
}
inline std::optional<ktmcore::protocol::Item> item(const Object& row){
    for(int tag:{1,2,3,4,7,9,10,11})if(!number(row,tag))return {};
    return ktmcore::protocol::Item{*number(row,1),*number(row,2),*number(row,3),*number(row,4),
        *number(row,7),*number(row,9),*number(row,10),*number(row,11)};
}
inline bool same_instance(const ktmcore::protocol::Item& a,const ktmcore::protocol::Item& b){
    return a.db==b.db&&a.id==b.id&&a.slot==b.slot&&a.forge==b.forge&&a.site==b.site&&
        a.binding==b.binding&&a.index==b.index;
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
inline std::string hex(std::string_view s){
    constexpr char digits[]="0123456789abcdef";std::string out;out.reserve(s.size()*2);
    for(unsigned char byte:s){out+=digits[byte>>4];out+=digits[byte&15];}return out;
}
// A present authoritative food buff remains present until a server removal or
// fresh role snapshot. Do not compare its server timestamp to a local clock.
inline std::optional<bool> food_buff(const FoodPolicy& policy,const ktmcore::state::Entity& role){
    bool found=false;std::set<std::int64_t> ids;
    for(const auto& [tag,value]:role.fields)if(tag==36){
        // Core Codec represents an omitted empty role_data *buffer_data as null.
        if(std::holds_alternative<std::monostate>(value.data))continue;
        const auto* rows=std::get_if<List>(&value.data);if(!rows)return {};
        for(const auto& value:*rows){
            const auto* row=std::get_if<Object>(&value.data);if(!row)return {};
            auto id=number(*row,1);if(!id||*id<=0||*id>INT32_MAX||!ids.insert(*id).second)return {};
            if(policy.buffs.contains(int(*id))){
                auto start=number(*row,2),duration=number(*row,3),level=number(*row,4);
                if(!start||*start<0||!duration||*duration<=0||!level||*level<=0)return {};
                found=true;
            }
        }
    }
    return found;
}
}
class FoodUse {
    bool buff_seen_=false,bag_seen_=false,resync_=false;
    std::int64_t buff_duration_=0;
    bool replaces_=false;   // lúc ăn đang có buff này rồi (đổi món tốt hơn): thấy buff chưa phải là đã ăn
    std::string reason_;
    void resync(std::string why){resync_=true;reason_=std::move(why);}
public:
    FoodRule rule;
    ktmcore::protocol::Item before;
    contracts::SessionIdentity session;
    int map=0;
    ktmcore::serialization::Frame packet;
    FoodUse(FoodRule r,ktmcore::protocol::Item item,contracts::SessionIdentity authority,int current_map,
            ktmcore::serialization::Frame frame,bool replaces=false)
        :replaces_(replaces),rule(std::move(r)),before(item),session(std::move(authority)),map(current_map),packet(std::move(frame)){}
    [[nodiscard]] bool replaces()const{return replaces_;}
    void observe(int command,const ktmcore::session::WorldEvent& event,const contracts::SessionIdentity& authority){
        using food_detail::number;
        if(!contracts::same_authority(session,authority)||resync_)return;
        if(command==45015&&event.buff){
            const auto& row=event.buff->event;
            if(number(row,1)!=session.role_id||number(row,2)!=rule.buff)return;
            auto active=number(row,7),start=number(row,4),duration=number(row,5),level=number(row,6);
            // GS c0f5a92 SendSpriteAddBuff sends the full ItemManager creation duration.
            if(buff_seen_||active!=1||!start||*start<0||!duration||*duration<=0||*duration!=rule.duration_ms||level!=rule.buff_level){
                resync("conflicting food buff receipt");return;
            }
            buff_seen_=true;buff_duration_=*duration;
        }
        // Server tải lại túi (vd. ngay sau đăng nhập) là chuyện thường: không đọc biên nhận dở dang nữa, kết quả lấy
        // từ túi và buff của server (consumed()).
        if(event.goods.reload){resync("inventory reload during pending food use");return;}
        if(event.goods.event&&number(event.goods.event->row,1)==before.db){
            auto after=food_detail::item(event.goods.event->row);
            // Lệch với món đang nhớ (vd. server đã đổi ô, KiemTheMobile#462) thì kết quả lấy từ túi, không dừng bot.
            if(command!=131||bag_seen_||!after||!food_detail::same_instance(before,*after)||after->count!=before.count-1){
                resync("conflicting food inventory receipt ("+food_detail::difference(before,after,command,bag_seen_)+")");return;}
            bag_seen_=true;
        }
    }
    const std::string& reason()const{return reason_;}
    bool receipts_complete()const{return buff_seen_&&bag_seen_;}
    bool resyncing()const{return resync_;}
    // Chỉ theo số món trong túi (hết giờ chờ, đổi map): đã mất một (true), còn nguyên (false), hay chưa rõ. Tìm theo mã riêng, không theo
    // vị trí: sắp xếp túi (237) đổi vị trí (KiemTheMobile#283).
    std::optional<bool> spent(const ktmcore::session::World& world)const{
        if(world.character.role.number(1)!=session.role_id)return {};
        int found=0;std::int64_t count=0;
        for(const auto& row:world.goods.storage.rows(0))if(food_detail::number(row,1)==before.db){
            auto after=food_detail::item(row);if(!after)return {};
            after->index=before.index;if(!food_detail::same_instance(before,*after))return {};
            ++found;count=after->count;
        }
        if(found>1||(count!=before.count&&count!=before.count-1))return {};
        return count==before.count-1;
    }
    // Túi server gửi sau khi đã đi qua lệnh ăn: đúng món đó còn đúng số lượng, tức server đã bỏ lệnh.
    bool intact(const ktmcore::session::World& world)const{
        for(const auto& row:world.goods.storage.rows(0))
            if(food_detail::number(row,1)==before.db)return food_detail::number(row,9)==before.count;
        return false;
    }
    // Sau khi server tải lại túi: món mất một và có buff của món thì đã ăn (true); món còn nguyên và không có buff
    // đó thì chưa ăn (false); lệch nhau thì chưa rõ.
    std::optional<bool> consumed(const ktmcore::session::World& world)const{
        const auto& role=world.character.role;
        if(role.number(1)!=session.role_id||role.number(12)!=map)return {};
        bool buff=false;for(const auto& b:ktmcore::state::effects(role,36))buff|=b.id==rule.buff;
        const auto used=spent(world);
        if(replaces_)return used;
        return used==buff?used:std::nullopt;
    }
    bool confirmed(const contracts::CoreStateView& view)const {
        if(!receipts_complete()||!view.fresh_for(session))return false;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        if(role.number(1)!=session.role_id||role.number(12)!=map)return false;
        int buffs=0;
        for(const auto& buff:ktmcore::state::effects(role,36))if(buff.id==rule.buff){
            if(buff.level!=rule.buff_level||buff.duration!=buff_duration_)return false;++buffs;
        }
        if(buffs!=1)return false;
        int matches=0;
        for(const auto& row:world.goods.storage.rows(0))if(food_detail::number(row,1)==before.db){
            auto after=food_detail::item(row);
            if(!after||!food_detail::same_instance(before,*after)||after->count!=before.count-1)return false;
            ++matches;
        }
        return matches==(before.count==1?0:1);
    }
    std::string before_fields()const {
        return "item="+std::to_string(rule.item)+";db="+std::to_string(before.db)+";count-before="+
            std::to_string(before.count)+";buff="+std::to_string(rule.buff)+";buff-level="+
            std::to_string(rule.buff_level)+";food-source="+rule.source_sha;
    }
    std::string receipt_fields()const {
        return ";item="+std::to_string(rule.item)+";db="+std::to_string(before.db)+";count-before="+
            std::to_string(before.count)+";count-after="+std::to_string(before.count-1)+";consumed=1;buff="+
            std::to_string(rule.buff)+";buff-level="+std::to_string(rule.buff_level)+";buff-duration="+
            std::to_string(buff_duration_)+";own-buff=1;food-source="+rule.source_sha+
            ";bot-hex="+food_detail::hex(session.bot_id)+";world-hex="+food_detail::hex(session.world_id)+
            ";role="+std::to_string(session.role_id)+";lease="+std::to_string(session.lease_epoch)+
            ";generation="+std::to_string(session.connection_generation);
    }
};
struct FoodDecision {
    bool hunt_allowed=false;
    std::optional<FoodUse> use;
    std::string reason;
    bool missing=false; // no usable food in the bag: hunt on, restock is separate
};
class FoodPlanner {
    ktmcore::gameplay::Consumables supplies_;
    contracts::SessionIdentity authority_;
public:
    void reset(){supplies_={};authority_={};}
    // replace: đang có buff của món yếu hơn, ăn đè luôn.
    FoodDecision plan(const FoodPolicy& policy,const contracts::CoreStateView& view,
                      const contracts::WorkerBudget& budget,const ktmcore::serialization::Schema& schema,std::uint64_t now,bool replace=false){
        namespace core=ktmcore::gameplay;
        auto blocked=[](std::string why){return FoodDecision{false,{},std::move(why)};};
        if(!policy.valid())return blocked("no food item, buff or map data");
        if(!budget.can_dispatch(view)||now>std::uint64_t(INT64_MAX-core::interval_ms::food))
            return blocked("food authority or clock unavailable");
        const auto& world=*view.server_state;const auto& role=world.character.role;
        if(role.number(1)!=view.session.role_id||role.number(12)<=0||role.number(16)<=0)
            return blocked("food requires current alive role");
        if(!contracts::same_authority(authority_,view.session)){reset();authority_=view.session;}
        auto active=food_detail::food_buff(policy,role);
        if(!active)return blocked("food buff snapshot malformed");
        if(*active&&!replace)return {true,{},"authoritative food buff present"};
        core::Products products;std::vector<ktmcore::protocol::Item> goods;std::set<std::int64_t> ids;
        for(const auto& [id,rule]:policy.items)if(policy.permissions.contains({int(role.number(12)),id})&&role.number(5)>=rule.min_level){
            core::Consumable item;item.life_growth=rule.life_growth;item.mana_growth=rule.mana_growth;
            products.emplace(id,std::move(item));
        }
        if(products.empty())return blocked("no food usable on this map at this level");
        for(const auto& row:world.goods.storage.rows(0)){
            auto id=food_detail::number(row,2);if(!id||!products.contains(*id))continue;
            auto item=food_detail::item(row);
            if(!item||item->db<=0||item->db>INT32_MAX||item->count<=0||item->count>INT32_MAX||
               item->site!=0||item->slot>=0||!ids.insert(item->db).second)
                return blocked("food inventory instance malformed or unavailable");
            goods.push_back(*item);
        }
        if(goods.empty()){auto d=blocked("no usable food in bag");d.missing=true;return d;}
        core::SupplyConfig config;config.food=true;
        auto choice=supplies_.tick(std::int64_t(now),&config,core::Goods{goods},products,false,nullptr);
        if(!choice||choice->uses.empty())return blocked("waiting for core food decision gate");
        if(choice->uses.size()!=1||choice->uses.front().size()!=1)return blocked("unsupported core food selection");
        const auto db=choice->uses.front().front();
        for(const auto& item:goods)if(item.db==db){
            const auto& rule=policy.items.at(int(item.id));
            auto packet=ktmcore::session::Outgoing{schema,view.session.role_id,true}.use({db});
            if(!packet)return blocked("missing core food item-use schema");
            return {false,FoodUse{rule,item,view.session,int(role.number(12)),std::move(*packet),*active},"food use prepared"};
        }
        return blocked("core selected an unobserved food instance");
    }
};
} // namespace ktmbot::gameplay::survival
