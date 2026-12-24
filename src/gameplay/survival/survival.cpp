// make_survival: hồi sinh về thành, ngồi hồi, uống bình, ăn thức ăn giữ hiệu ứng hồi máu, mua lại thức ăn và bình.
// B4: không còn đọc file luật ghim SHA. Nơi hồi sinh, map được ngồi hồi, thuốc, thức ăn, quyền dùng ở map và nơi bán
// đều tra GameData lúc chạy qua quy tắc thuần ở contract/survival.hpp; ngưỡng số lấy từ PolicyValues (AGENTS.md).
// Mua qua Buyer (Buyer tự đi tới NPC qua Mover).
#include "contract/survival.hpp"
#include "food.hpp"
#include "policy_values.hpp"
#include "potion_session.hpp"
#include "recovery_session.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <string_view>
#include <tuple>

namespace ktmbot::gameplay::survival {
namespace {
std::int64_t server_ms(){
    const auto epoch=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return (epoch*10000+621355968000000000LL)/10000;
}
std::int64_t cell(const ktmcore::serialization::Object& row,int tag,std::int64_t fallback=0){
    for(const auto& [key,value]:row)if(key==tag){if(auto v=std::get_if<std::int64_t>(&value.data))return *v;return fallback;}
    return fallback;
}
// Số món item nằm trong túi (không phải đồ đang mặc, không ở kho).
std::int64_t in_bag(const ktmcore::session::World& world,int item){
    std::int64_t n=0;
    for(const auto& row:world.goods.storage.rows(0))
        if(cell(row,2)==item&&cell(row,7)==0&&cell(row,3,-1)<0)n+=std::max<std::int64_t>(cell(row,9),0);
    return n;
}
// Ngưỡng số của survival (B4). Thiếu khóa thì dùng mặc định ghi ở AGENTS.md.
struct Tuning {
    int sit_hp_percent=40;
    std::uint64_t sit_timeout_ms=180000,sit_entry_settle_ms=1000;
    std::uint32_t revive_max=16;
    int potion_hp_percent=50,potion_mp_percent=0;
    std::uint32_t potion_max_uses=100;
    std::uint64_t potion_reply_ms=0,item_click_ms=500;
    int potion_stock=5;
};
std::optional<Tuning> tuning(const PolicyValues& p,std::uint64_t reply_ms,std::string& error){
    Tuning t;
    auto get=[&](const char* key,std::uint64_t fallback,std::uint64_t lo,std::uint64_t hi){
        return policy::optional_value(p,key,fallback,lo,hi,error);
    };
    const auto sit=get("sit_hp_percent",40,1,99),timeout=get("sit_timeout_ms",180000,1000,300000),
        settle=get("sit_entry_settle_ms",1000,0,10000),revive=get("revive_max",16,1,16),
        hp=get("potion_hp_percent",50,0,99),mp=get("potion_mp_percent",0,0,99),uses=get("potion_max_uses",100,1,100000),
        reply=get("potion_reply_ms",reply_ms,1000,60000),click=get("item_click_ms",500,1,60000),stock=get("potion_stock",5,0,50);
    if(!sit||!timeout||!settle||!revive||!hp||!mp||!uses||!reply||!click||!stock)return {};
    t.sit_hp_percent=int(*sit);t.sit_timeout_ms=*timeout;t.sit_entry_settle_ms=*settle;t.revive_max=std::uint32_t(*revive);
    t.potion_hp_percent=int(*hp);t.potion_mp_percent=int(*mp);t.potion_max_uses=std::uint32_t(*uses);
    t.potion_reply_ms=*reply;t.item_click_ms=*click;t.potion_stock=int(*stock);
    return t;
}
// Map an toàn để ngồi hồi (thành, thôn, map phái). Map đánh quái không ngồi: thuốc lo phần đó.
bool safe_map(const contracts::MapInfo& m){return m.type=="village"||m.type=="city"||m.type=="faction";}

class Reflexes final : public Survival {
    struct PendingFood {contracts::ProtocolRequest request;FoodUse food;};
    [[maybe_unused]] Mover& mover_;   // đi lại của sống sót hiện chỉ qua Buyer (Buyer tự dùng Mover)
    Buyer& buyer_;
    ClickClock& clicks_;      // nhịp click vật phẩm dùng chung với chính tuyến (bộ não giữ)
    std::shared_ptr<const contracts::GameData> data_;
    std::vector<Consumable> consumables_;
    std::set<int> recovery_buffs_;
    std::optional<ActivityFocus> focus_;
    policy::Bounded limits_;
    Tuning tuning_;
    contracts::Behavior behavior_;
    std::optional<PotionPolicy> potion_policy_;   // chính sách của lần uống đang chờ xác nhận
    RecoverySession recovery_;
    PotionSession potion_;
    FoodPlanner food_planner_;
    std::optional<PendingFood> food_;
    bool buying_=false,control_=false,failed_=false;
    std::uint64_t sequence_=0,next_=0,supply_retry_at_=0;
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000,supply_backoff_ms=60000;
    std::uint64_t bag_bound_at_=0,bag_rewritten_at_=0;
    bool bag_rewritten_=false;
    contracts::SessionIdentity bound_;
    std::string reason_,last_block_,supply_note_;

    bool bag_settled(std::uint64_t now)const{
        return bag_rewritten_||!bag_bound_at_||now<bag_bound_at_||now-bag_bound_at_<bag_rewrite_guard_ms||
            now-bag_bound_at_>=bag_rewrite_overdue_ms;
    }
    bool item_click_ready(std::uint64_t now)const{return clicks_.ready(now);}
    bool note_item_click(std::uint64_t now){if(!now)return false;clicks_.note(now);return true;}
    std::string task()const{return std::to_string(focus_?focus_->task:0);}
    // Đường cũ chỉ ăn và mua lại thức ăn khi đang săn quái nhiệm vụ (TaskType 1/2) chưa đủ tiến độ.
    bool hunting()const{
        return focus_&&focus_->task>0&&!focus_->ready&&
            (focus_->target==contracts::QuestTarget::kill_monster||focus_->target==contracts::QuestTarget::monster_drop);
    }
    bool send_item(std::uint64_t now,int command,std::span<const std::uint8_t> body,const contracts::Send& send){
        return command==160&&send&&item_click_ready(now)&&note_item_click(now)&&send(command,body);
    }
    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    bool food_unresolved(const contracts::FinishIntent& finish,const std::string& reason){
        if(!food_||!finish)return false;
        return finish({food_->request,contracts::RequestPhase::indeterminate,false,false},food_->request.session,reason,false);
    }
    static contracts::FinishIntent potion_finish(const contracts::FinishIntent& finish,std::uint64_t now,std::string task){
        return [finish,now,task](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& authority,
                           const std::string& receipt,bool reconciled){
            if(!finish)return false;
            if(outcome.phase==contracts::RequestPhase::confirmed){
                constexpr std::string_view prefix="server;";
                if(!receipt.starts_with(prefix))return false;
                return finish(outcome,authority,"server potion task="+task+";confirmed-ms="+std::to_string(now)+";"+
                    receipt.substr(prefix.size()),reconciled);
            }
            return finish(outcome,authority,receipt,reconciled);
        };
    }

    // ----- Chính sách dựng từ GameData cho đúng map và cấp hiện tại (thay các file luật duyệt tay cũ) -----
    RecoveryPolicy recovery_policy(int map,bool dead)const{
        RecoveryPolicy p;
        p.max_revives=tuning_.revive_max;p.sit_timeout_ms=tuning_.sit_timeout_ms;p.sit_entry_settle_ms=tuning_.sit_entry_settle_ms;
        if(dead){
            TownReviveRule rule{map,{},data_->source_sha()};
            for(const auto& r:revive_destinations(*data_,map))rule.destinations.push_back({r.map,r.at.x,r.at.y});
            if(!rule.destinations.empty())p.towns.emplace(map,std::move(rule));
        }
        if(const auto* m=data_->map(map);m&&safe_map(*m))
            p.sits.emplace(map,SitRule{map,tuning_.sit_hp_percent,tuning_.sit_hp_percent,data_->source_sha()});
        return p;
    }
    // Thuốc thức ăn dùng được ở map với cấp: đúng loại, đủ cấp, MapSetting không cấm.
    std::vector<const Consumable*> usable(int map,int level,bool food,int resource=-1)const{
        std::vector<const Consumable*> out;
        for(const auto& c:consumables_)
            if(c.food==food&&(resource<0||c.resource==resource)&&c.min_level<=level&&c.buff>0&&usable_here(*data_,map,c.item))
                out.push_back(&c);
        return out;
    }
    const contracts::ItemDef* def(int item)const{return data_->item(item);}
    // Bình: mỗi loại tài nguyên một món có trong túi, hồi mỗi lần nhiều nhất.
    std::optional<PotionPolicy> potion_policy(const ktmcore::session::World& world)const{
        const auto& role=world.character.role;const int map=int(role.number(12)),level=int(role.number(5));
        PotionPolicy p;
        p.max_uses=tuning_.potion_max_uses;p.reply_ms=tuning_.potion_reply_ms;
        p.excluded_buffs=recovery_buffs_;
        const std::array<int,2> threshold{behavior_.potion_hp>0?behavior_.potion_hp:tuning_.potion_hp_percent,tuning_.potion_mp_percent};
        for(int resource=0;resource<2;++resource){
            if(!threshold[resource])continue;
            const Consumable* best=nullptr;
            for(const auto* c:usable(map,level,false,resource))
                if(in_bag(world,c->item)>0&&(!best||c->per_tick>best->per_tick))best=c;
            if(!best)continue;
            p.ids[resource]=best->item;p.thresholds[resource]=threshold[resource];
            p.items[best->item]=PotionRule{best->item,resource,best->buff,best->min_level,best->per_tick,
                std::uint64_t(best->duration_ms),tuning_.item_click_ms,data_->source_sha()};
            p.permissions.emplace(map,best->item);
        }
        // Thức ăn đang có hiệu ứng: bình máu chỉ chứng minh được khi một nhịp hồi vượt mức thức ăn (PotionUse).
        for(const auto& c:consumables_)if(c.food&&c.resource==0&&p.excluded_buffs.contains(c.buff))
            p.food_growth[c.buff].emplace_back(c.min_level,c.per_tick);
        if(!p.valid())return {};
        return p;
    }
    // Thức ăn: món dùng được có trong túi, hồi mỗi lần nhiều nhất; không có thì trả mọi món dùng được để báo thiếu.
    std::optional<FoodPolicy> food_policy(const ktmcore::session::World& world)const{
        const auto& role=world.character.role;const int map=int(role.number(12)),level=int(role.number(5));
        FoodPolicy p;
        for(const auto& c:consumables_)if(c.food&&c.buff>0)p.buffs.insert(c.buff);
        auto foods=usable(map,level,true);
        const Consumable* best=nullptr;
        for(const auto* c:foods)if(in_bag(world,c->item)>0&&(!best||c->per_tick>best->per_tick))best=c;
        if(best)foods={best};
        for(const auto* c:foods){
            const auto* item=def(c->item);if(!item||item->effects.empty())continue;
            FoodRule rule;rule.item=c->item;rule.buff=c->buff;rule.buff_level=1;rule.min_level=c->min_level;
            for(const auto& e:item->effects){
                if(e.magic=="lifegrow_v")rule.life_growth=e.value;
                if(e.magic=="managrow_v")rule.mana_growth=e.value;
            }
            // ItemManager.cs:2927: buff tồn tại MedicineProp[0].Time * 1000 / 18; cấp buff luôn 1 (AddedLevel = 1).
            rule.duration_ms=item->effects.front().duration_ms;rule.source_sha=data_->source_sha();
            if(!rule.valid())continue;
            p.items.emplace(rule.item,rule);p.permissions.emplace(map,rule.item);
        }
        if(!p.valid())return {};
        return p;
    }
    // Món rẻ nhất bán item: bỏ món hạn chế và đổi vật phẩm; bạc khóa, thêm bạc thường khi được phép
    // (đơn giá sau giảm chia nguyên như ShopManager.cs:310-311).
    std::optional<contracts::ShopOffer> cheapest(int item,bool silver)const{
        std::optional<contracts::ShopOffer> best;std::int64_t best_unit=0;
        for(const auto& o:data_->offers(item)){
            if(o.restricted||o.barter_item!=0||o.price<=0)continue;
            const bool bound=o.currency=="bound_silver";
            if(!bound&&!(silver&&o.currency=="silver"))continue;
            const std::int64_t unit=o.price-std::int64_t(o.price)*o.discount/100;
            auto key=[](const contracts::ShopOffer& x){return std::tuple{x.map,x.npc,x.shop,x.offer};};
            if(!best||unit<best_unit||(unit==best_unit&&bound&&best->currency!="bound_silver")||
               (unit==best_unit&&(best->currency=="bound_silver")==bound&&key(o)<key(*best))){best=o;best_unit=unit;}
        }
        return best;
    }
    // Món cần mua nhất trong danh sách: có bán, đủ tiền cho batch món; chọn đơn giá thấp nhất.
    std::optional<PurchaseGoal> restock(const ktmcore::session::World& world,const std::vector<const Consumable*>& wanted,
                                        int batch,const char* what){
        const auto& role=world.character.role;
        std::optional<contracts::ShopOffer> pick;std::int64_t unit=0;
        for(const auto* c:wanted){
            auto o=cheapest(c->item,behavior_.food_silver);if(!o)continue;
            const std::int64_t u=o->price-std::int64_t(o->price)*o->discount/100;
            const auto balance=role.number(o->currency=="bound_silver"?41:7);
            if(balance<u*batch)continue;
            if(!pick||u<unit){pick=o;unit=u;}
        }
        if(!pick){
            const std::string why=std::string("no affordable shop offer for ")+what;
            if(why!=supply_note_){supply_note_=why;std::cout<<"main-supply=SKIP reason="<<why<<"\n"<<std::flush;}
            return {};
        }
        supply_note_.clear();
        return PurchaseGoal{*pick,int(in_bag(world,pick->item)+batch),int(std::min<std::int64_t>(unit*batch,INT32_MAX)),
                            behavior_.food_silver,"supply task="+task()};
    }
    // supply_need của đường cũ: thiếu thức ăn (hoặc hết bình máu) dùng được thì mua một mẻ ở NPC bán.
    std::optional<PurchaseGoal> supply_need(const ktmcore::session::World& world){
        const auto& role=world.character.role;const int map=int(role.number(12)),level=int(role.number(5));
        if(behavior_.food_buy){
            auto foods=usable(map,level,true);
            std::int64_t held=0;for(const auto* c:foods)held+=in_bag(world,c->item);
            if(!foods.empty()&&held<behavior_.food_min)
                if(auto goal=restock(world,foods,behavior_.food_batch,"food"))return goal;
        }
        if(behavior_.potion&&tuning_.potion_stock>0&&tuning_.potion_hp_percent>0){
            auto potions=usable(map,level,false,0);
            std::int64_t held=0;for(const auto* c:potions)held+=in_bag(world,c->item);
            if(!potions.empty()&&held==0)
                if(auto goal=restock(world,potions,tuning_.potion_stock,"potion"))return goal;
        }
        return {};
    }
    TickResult tick_food(GameIo& io){
        auto& p=*food_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;const int map=int(role.number(12));
        if(!contracts::same_authority(p.request.session,view.session)||map!=p.food.map){
            (void)food_unresolved(io.finish,"food authority changed; no replay");fail("food authority changed; no replay");return TickResult::failed;
        }
        if(p.food.ambiguous()||(p.food.receipts_complete()&&!p.food.confirmed(view))){
            const auto reason=p.food.ambiguous()?p.food.reason():"food postconditions no longer match observed state";
            (void)food_unresolved(io.finish,reason+"; no replay");fail(reason+"; no replay");return TickResult::failed;
        }
        if(!p.food.confirmed(view)){
            if(now>=p.request.deadline_monotonic_ms){(void)food_unresolved(io.finish,"mainline lost receipt; no replay");fail("server postcondition timed out; no replay");return TickResult::failed;}
            return TickResult::working;
        }
        if(!note_item_click(now)){
            (void)food_unresolved(io.finish,"item-click confirmation clock unavailable");fail("item-click confirmation clock unavailable");return TickResult::failed;
        }
        auto evidence="server food task="+task()+";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+
            ";level="+std::to_string(role.number(5))+p.food.receipt_fields();
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<task()<<" kind=food generation="<<view.session.connection_generation<<"\n"<<std::flush;
        food_.reset();next_=now+limits_.decision_ms;last_block_.clear();
        return TickResult::working;
    }
    TickResult drive_buyer(GameIo& io){
        const auto r=buyer_.tick(io);
        if(r==TickResult::reload)return r;
        if(r==TickResult::failed){fail("purchase: "+buyer_.status().reason);return TickResult::failed;}
        if(r==TickResult::done||r==TickResult::idle){buying_=false;return TickResult::working;}
        return TickResult::working;
    }
    TickResult decide(GameIo& io){
        if(failed_||recovery_.failed()||potion_.failed())return TickResult::failed;
        const auto& view=io.view;const auto now=io.now_ms;
        if(view.fresh_for(view.session)&&!contracts::same_authority(bound_,view.session)){
            bound_=view.session;recovery_.rebound();food_planner_.reset();
            bag_bound_at_=now?now:1;bag_rewritten_=false;bag_rewritten_at_=0;
            for(const auto& c:consumables_)io.receiver.world.items.insert(c.item);
        }
        if(potion_.active()){
            if(!potion_policy_){potion_.interrupted(io.finish);fail("pending potion context, policy or clock changed; no replay");return TickResult::failed;}
            const auto action=potion_.tick(*potion_policy_,view,io.budget,io.schema,now,sequence_,io.start,potion_finish(io.finish,now,task()),io.send);
            if(potion_.failed()){fail(potion_.reason());return TickResult::failed;}
            if(action.confirmed){
                if(!note_item_click(now)){fail("confirmed potion item-click clock unavailable");return TickResult::failed;}
                next_=now+limits_.decision_ms;last_block_.clear();
            }
            return TickResult::working;
        }
        if(food_)return tick_food(io);
        if(buying_)return drive_buyer(io);
        if(!recovery_.active()){
            if(now<next_)return TickResult::idle;
            next_=now+limits_.decision_ms;
        }
        if(!data_||!view.server_state)return TickResult::idle;
        {
            const auto& role=view.server_state->character.role;
            const int map=int(role.number(12));const bool dead=role.number(16)<=0;
            if(dead&&!recovery_.active()&&revive_destinations(*data_,map).empty()){
                // Phụ bản, chiến trường, sự kiện: server tự đưa về chỗ hồi sinh riêng; bot chờ, không dừng hẳn.
                const auto* m=data_->map(map);
                block("revive handled by server for map type "+(m?m->type:std::string("unknown"))+" map="+std::to_string(map));
                return TickResult::working;
            }
            // Chỉ gọi hồi phục khi có việc: đang dở, đã chết, hoặc máu dưới ngưỡng ở map được ngồi.
            const auto policy=recovery_policy(map,dead);
            const auto hp=role.number(16),max_hp=role.number(17);
            const bool sit=policy.sits.contains(map)&&max_hp>0&&hp*100<max_hp*tuning_.sit_hp_percent;
            if(recovery_.active()||dead||sit){
                auto r=recovery_.tick(policy,view,io.budget,io.schema,server_ms(),now,limits_.reply_ms,sequence_,
                                      io.start,io.finish,io.send);
                if(recovery_.failed()){fail("recovery failed");return TickResult::failed;}
                if(r.handled)return r.reload?TickResult::reload:TickResult::working;
            }else recovery_.rebound();
        }
        if(!io.budget.can_dispatch(view)||!io.start||!io.finish)return TickResult::idle;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        if(role.number(16)<=0)return TickResult::idle;
        const int map=int(role.number(12));
        if(behavior_.potion&&item_click_ready(now)&&bag_settled(now)){
            if(auto policy=potion_policy(world)){
                potion_policy_=std::move(policy);
                const auto action=potion_.tick(*potion_policy_,view,io.budget,io.schema,now,sequence_,io.start,potion_finish(io.finish,now,task()),
                    [&](int command,std::span<const std::uint8_t> body){return send_item(now,command,body,io.send);});
                if(potion_.failed()){fail(potion_.reason());return TickResult::failed;}
                // Không có bình, đang có hiệu ứng hồi, chưa tới giờ: hoãn bình, không chặn việc khác.
                if(action.admitted||potion_.active())return TickResult::working;
            }
        }
        if(!hunting())return TickResult::idle;
        if(now>=supply_retry_at_)if(auto need=supply_need(world)){
            if(!buyer_.buy(*need)){
                // Buyer từ chối (đang bận, không tới được NPC): thử lại sau, không giữ quyền điều khiển.
                block("purchase refused: "+buyer_.status().reason);supply_retry_at_=now+supply_backoff_ms;return TickResult::idle;
            }
            std::cout<<"main-supply=QUEUED task="<<task()<<" item="<<need->offer.item<<" npc="<<need->offer.npc
                     <<" count="<<need->count<<"\n"<<std::flush;
            buying_=true;return drive_buyer(io);
        }
        if(behavior_.food_eat){
            auto policy=food_policy(world);
            if(!policy)return TickResult::idle;
            if(!item_click_ready(now)){block("waiting for shared source item-click gap before food");return TickResult::working;}
            if(!bag_settled(now)){block("waiting for post-login bag rewrite before food");return TickResult::working;}
            auto food=food_planner_.plan(*policy,view,io.budget,io.schema,now);
            if(!food.hunt_allowed&&!food.missing){
                if(!food.use){block(food.reason);return TickResult::working;}
                contracts::ProtocolRequest request{view.session,"b4.food.use",
                    "main-"+std::to_string(view.session.lease_epoch)+"-"+std::to_string(view.session.connection_generation)+"-"+
                    std::to_string(++sequence_)+"-food",now+limits_.reply_ms,true};
                const auto before="task="+task()+";map="+std::to_string(map)+";"+food.use->before_fields();
                auto packet=food.use->packet;
                if(!io.start(request,before)){fail("food journal admission rejected");return TickResult::failed;}
                food_=PendingFood{request,std::move(*food.use)};
                if(!send_item(now,packet.command,packet.body,io.send)){
                    (void)food_unresolved(io.finish,"mainline lost receipt; no replay");fail("food send failed; no replay");return TickResult::failed;
                }
                std::cout<<"main-step=QUEUED task="<<task()<<" kind=food item="<<food_->food.rule.item<<" db="<<food_->food.before.db<<"\n"<<std::flush;
                return TickResult::working;
            }
        }
        return TickResult::idle;
    }
public:
    Reflexes(const PolicyValues& values,std::shared_ptr<const contracts::GameData> data,Mover& mover,Buyer& buyer,ClickClock& clicks)
        :mover_(mover),buyer_(buyer),clicks_(clicks),data_(std::move(data)){
        std::string error;
        auto v=policy::bounded_quest_policy(values,error);
        if(!v){fail(error);return;}
        limits_=*v;
        auto t=tuning(values,limits_.reply_ms,error);
        if(!t){fail(error);return;}
        tuning_=*t;
        if(data_){
            consumables_=consumables(*data_);
            for(int buff:recovery_buffs(*data_))recovery_buffs_.insert(buff);
        }
        set_behavior(behavior_);
    }
    [[nodiscard]] bool needs_control()const override{return control_||potion_.active()||food_||buying_||recovery_.active();}
    void set_behavior(const contracts::Behavior& b)override{behavior_=b;recovery_.limit_revives(b.revive,b.revive_per_hour);}
    void set_focus(const std::optional<ActivityFocus>& focus)override{
        focus_=focus;
        // Đổi nhiệm vụ giữa lúc hồi phục dở sẽ bị kiểm hồi phục bắt (context trước/sau khác nhau).
        recovery_.set_focus(focus?focus->task:0,focus?focus->progress:0,focus?focus->db_id:0);
    }
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{
        auto entry=recovery_.region_entry();
        if(!entry)return {};
        return contracts::RegionEntry{entry->first,entry->second};
    }
    bool region_entered(const GameIo& io)override{
        return recovery_.region_entered(io.view,io.finish,io.now_ms);
    }
    TickResult tick(GameIo& io)override{
        const auto r=decide(io);
        control_=r!=TickResult::idle;
        return r;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        if(frame.command==237&&ev.goods.reload){bag_rewritten_=true;bag_rewritten_at_=io.now_ms;}
        if(!io.view.server_state)return;
        const auto& world=*io.view.server_state;
        recovery_.observe(frame.command,ev,world,io.view.session,io.now_ms,frame.body);
        potion_.observe(frame.command,ev,world,io.view.session,io.now_ms,frame.body);
        if(food_)food_->food.observe(frame.command,ev,io.view.session);
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        bound_={};
        recovery_.interrupted(finish);
        if(!failed_)potion_.interrupted(finish);
        if(food_){(void)food_unresolved(finish,"mainline lost receipt; no replay");fail("connection lost with pending action; manual reconciliation required");}
    }
    [[nodiscard]] CapabilityStatus status()const override{
        return {recovery_.active()||potion_.active()||bool(food_)||buying_,reason_};
    }
};
} // namespace

std::unique_ptr<Survival> make_survival(const PolicyValues& policy,std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<Reflexes>(policy,std::move(data),ports.mover,ports.buyer,ports.clicks);
}
} // namespace ktmbot::gameplay::survival
