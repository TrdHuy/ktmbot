// make_survival: hồi sinh về thành, ngồi hồi, uống bình, ăn thức ăn giữ hiệu ứng hồi máu, mua lại thức ăn.
// Chép từ src/worker/main_quest.hpp: recovery_.tick, nhánh potion_/food_planner_ trong vòng săn,
// Kind::hunt_food, supply_need; và phần đọc hunt-recovery.txt, combat-potions.txt, hunt-food.txt, food-shop.txt.
// Mua thức ăn qua Buyer (Buyer tự đi tới Tửu Lầu qua Mover).
#include "contract/survival.hpp"
#include "food.hpp"
#include "policy_values.hpp"
#include "potion_session.hpp"
#include "recovery_session.hpp"
#include <chrono>
#include <iomanip>
#include <iostream>

namespace ktmbot::gameplay::survival {
namespace {
std::int64_t server_ms(){
    const auto epoch=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return (epoch*10000+621355968000000000LL)/10000;
}
std::int64_t cell(const ktmcore::serialization::Object& row,int tag){
    for(const auto& [key,value]:row)if(key==tag){if(auto v=std::get_if<std::int64_t>(&value.data))return *v;return 0;}
    return 0;
}
// Một dòng food-shop.txt: chỉ phần survival cần để chọn món và tiền (map npc item offer tab choice price max_spend currency).
struct FoodOffer {int map=0,npc=0,item=0,offer=0,tab=0;std::int64_t choice=0,price=0,max_spend=0;int currency=0;};
std::optional<std::vector<FoodOffer>> parse_food_shops(const std::string& data){
    std::vector<FoodOffer> out;std::istringstream rules(data);FoodOffer r;std::string sha,label;
    while(rules>>r.map>>r.npc>>r.item>>r.offer>>r.tab>>r.choice>>r.price>>r.max_spend>>r.currency>>sha>>std::quoted(label)){
        if(r.map<=0||r.npc<=0||r.item<=0||r.price<=0||(r.currency!=0&&r.currency!=1)||out.size()>=64)return {};
        out.push_back(r);
    }
    if(!rules.eof()||out.empty())return {};
    return out;
}

class Reflexes final : public Survival {
    struct PendingFood {contracts::ProtocolRequest request;FoodUse food;};
    [[maybe_unused]] Mover& mover_;   // đi lại của sống sót hiện chỉ qua Buyer (Buyer tự dùng Mover)
    Buyer& buyer_;
    ClickClock& clicks_;      // nhịp click vật phẩm dùng chung với chính tuyến (bộ não giữ)
    std::optional<ActivityFocus> focus_;
    policy::Bounded limits_;
    contracts::Behavior behavior_;
    std::optional<RecoveryPolicy> recovery_policy_;
    std::optional<PotionPolicy> potion_policy_;
    std::optional<FoodPolicy> food_policy_;
    std::vector<FoodOffer> food_shops_;
    RecoverySession recovery_;
    PotionSession potion_;
    FoodPlanner food_planner_;
    std::optional<PendingFood> food_;
    bool buying_=false,control_=false,failed_=false;
    std::uint64_t sequence_=0,next_=0;
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000;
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
        auto evidence="server hunt-food task="+task()+";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+
            ";level="+std::to_string(role.number(5))+p.food.receipt_fields();
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<task()<<" kind=hunt-food generation="<<view.session.connection_generation<<"\n"<<std::flush;
        food_.reset();next_=now+limits_.decision_ms;last_block_.clear();
        return TickResult::working;
    }
    // supply_need của đường cũ: thiếu thức ăn dùng được thì mua một mẻ ở Tửu Lầu đã duyệt.
    std::optional<PurchaseGoal> supply_need(const ktmcore::session::World& world){
        auto quiet=[&](std::string why)->std::optional<PurchaseGoal>{
            if(why!=supply_note_){supply_note_=why;if(!why.empty())std::cout<<"main-supply=SKIP reason="<<why<<"\n"<<std::flush;}
            return std::nullopt;
        };
        if(!behavior_.food_buy||!food_policy_||food_shops_.empty())return quiet("");
        const auto& role=world.character.role;const auto level=role.number(5);
        std::int64_t usable=0;
        for(const auto& row:world.goods.storage.rows(0)){
            const auto id=cell(row,2),count=cell(row,9),site=cell(row,7);
            auto food=food_policy_->items.find(int(id));
            if(site==0&&count>0&&food!=food_policy_->items.end()&&level>=food->second.min_level)usable+=count;
        }
        if(usable>=behavior_.food_min)return quiet("");
        int best_level=-1;
        for(const auto& rule:food_shops_){
            auto food=food_policy_->items.find(rule.item);
            if(food!=food_policy_->items.end()&&level>=food->second.min_level)best_level=std::max(best_level,food->second.min_level);
        }
        if(best_level<0)return quiet("no reviewed tavern offer for a usable food");
        const std::int64_t batch=behavior_.food_batch;
        const FoodOffer* best=nullptr;
        for(int currency:{0,1}){
            if(currency==1&&!behavior_.food_silver)break;
            const auto balance=role.number(currency==0?41:7);
            for(const auto& rule:food_shops_){
                auto food=food_policy_->items.find(rule.item);
                if(rule.currency==currency&&food!=food_policy_->items.end()&&food->second.min_level==best_level&&balance>=batch*rule.price){best=&rule;break;}
            }
            if(best)break;
        }
        if(!best)return quiet(std::string("not enough ")+(behavior_.food_silver?"bound silver or silver":"bound silver")+" for "+std::to_string(batch)+" food");
        std::int64_t held=0;
        for(const auto& row:world.goods.storage.rows(0))if(cell(row,2)==best->item&&cell(row,7)==0)held+=cell(row,9);
        quiet("");
        contracts::ShopOffer offer{best->map,best->npc,0,best->tab,best->offer,best->item,int(best->price),best->currency?"silver":"bound_silver"};
        return PurchaseGoal{offer,int(held+batch),int(std::max<std::int64_t>(best->max_spend,batch*best->price)),behavior_.food_silver,"supply task="+task()};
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
            if(food_policy_)for(const auto& [key,rule]:food_policy_->items)io.receiver.world.items.insert(rule.item);
            if(potion_policy_)for(const auto& [key,rule]:potion_policy_->items)io.receiver.world.items.insert(rule.item);
        }
        if(potion_.active()){
            if(!potion_policy_){potion_.interrupted(io.finish);fail("pending potion context, policy or clock changed; no replay");return TickResult::failed;}
            auto policy=*potion_policy_;
            if(behavior_.potion_hp>0&&policy.ids[0])policy.thresholds[0]=behavior_.potion_hp;
            const auto action=potion_.tick(policy,view,io.budget,io.schema,now,sequence_,io.start,potion_finish(io.finish,now,task()),io.send);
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
        if(recovery_policy_){
            auto r=recovery_.tick(*recovery_policy_,view,io.budget,io.schema,server_ms(),now,limits_.reply_ms,sequence_,io.start,io.finish,io.send);
            if(recovery_.failed()){fail("recovery failed");return TickResult::failed;}
            if(r.handled)return r.reload?TickResult::reload:TickResult::working;
        }
        if(!io.budget.can_dispatch(view)||!io.start||!io.finish)return TickResult::idle;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        if(role.number(16)<=0)return TickResult::idle;
        const int map=int(role.number(12));
        if(potion_policy_&&behavior_.potion&&item_click_ready(now)&&bag_settled(now)){
            auto policy=*potion_policy_;
            if(behavior_.potion_hp>0&&policy.ids[0])policy.thresholds[0]=behavior_.potion_hp;
            if(food_policy_)for(const auto& [id,food]:food_policy_->items)
                if(policy.excluded_buffs.contains(food.buff))policy.food_growth[food.buff].emplace_back(food.min_level,food.life_growth);
            const auto action=potion_.tick(policy,view,io.budget,io.schema,now,sequence_,io.start,potion_finish(io.finish,now,task()),
                [&](int command,std::span<const std::uint8_t> body){return send_item(now,command,body,io.send);});
            if(potion_.failed()){fail(potion_.reason());return TickResult::failed;}
            // Không có bình, đang có hiệu ứng hồi, chưa tới giờ: hoãn bình, không chặn việc khác.
            if(action.admitted||potion_.active())return TickResult::working;
        }
        if(!hunting()||!food_policy_)return TickResult::idle;
        if(auto need=supply_need(world)){
            if(!buyer_.buy(*need)){block("no reviewed shop rule or observed shop NPC");return TickResult::working;}
            buying_=true;return drive_buyer(io);
        }
        if(behavior_.food_eat){
            if(!item_click_ready(now)){block("waiting for shared source item-click gap before food");return TickResult::working;}
            if(!bag_settled(now)){block("waiting for post-login bag rewrite before food");return TickResult::working;}
            auto food=food_planner_.plan(*food_policy_,view,io.budget,io.schema,now);
            if(!food.hunt_allowed&&!food.missing){
                if(!food.use){block(food.reason);return TickResult::working;}
                contracts::ProtocolRequest request{view.session,"b4.food.use",
                    "main-"+std::to_string(view.session.lease_epoch)+"-"+std::to_string(view.session.connection_generation)+"-"+
                    std::to_string(++sequence_)+"-hunt-food",now+limits_.reply_ms,true};
                const auto before="task="+task()+";map="+std::to_string(map)+";"+food.use->before_fields();
                auto packet=food.use->packet;
                if(!io.start(request,before)){fail("food journal admission rejected");return TickResult::failed;}
                food_=PendingFood{request,std::move(*food.use)};
                if(!send_item(now,packet.command,packet.body,io.send)){
                    (void)food_unresolved(io.finish,"mainline lost receipt; no replay");fail("food send failed; no replay");return TickResult::failed;
                }
                std::cout<<"main-step=QUEUED task="<<task()<<" kind=hunt-food item="<<food_->food.rule.item<<" db="<<food_->food.before.db<<"\n"<<std::flush;
                return TickResult::working;
            }
        }
        return TickResult::idle;
    }
public:
    Reflexes(const PolicyValues& values,Mover& mover,Buyer& buyer,ClickClock& clicks):mover_(mover),buyer_(buyer),clicks_(clicks){
        std::string error;
        auto v=policy::bounded_quest_policy(values,error);
        if(!v){fail(error);return;}
        limits_=*v;
        if(const auto* text=policy::text(values,"hunt-recovery")){
            recovery_policy_=RecoveryPolicy::parse(*text);
            if(!recovery_policy_){fail("invalid reviewed ordinary recovery policy");return;}
        }
        if(const auto* text=policy::text(values,"combat-potions")){
            potion_policy_=PotionPolicy::parse(*text);
            if(!potion_policy_){fail("invalid reviewed potion policy");return;}
        }
        if(const auto* text=policy::text(values,"hunt-food")){
            food_policy_=FoodPolicy::parse(*text);
            if(!food_policy_){fail("invalid reviewed food item/buff/map policy");return;}
        }
        if(const auto* text=policy::text(values,"food-shop")){
            auto shops=parse_food_shops(*text);
            if(!shops){fail("invalid food shop index");return;}
            food_shops_=std::move(*shops);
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

std::unique_ptr<Survival> make_survival(const PolicyValues& policy,std::shared_ptr<const ktmbot::contracts::GameData>,Ports ports){
    return std::make_unique<Reflexes>(policy,ports.mover,ports.buyer,ports.clicks);
}
} // namespace ktmbot::gameplay::survival
