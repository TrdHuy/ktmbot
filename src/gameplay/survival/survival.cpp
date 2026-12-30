// make_survival: hồi sinh về thành, ngồi hồi, uống bình, ăn thức ăn giữ hiệu ứng hồi máu, mua lại thức ăn và bình.
// B4: không còn đọc file luật ghim SHA. Nơi hồi sinh, map được ngồi hồi, thuốc, thức ăn, quyền dùng ở map và nơi bán
// đều tra GameData lúc chạy qua quy tắc thuần ở contract/survival.hpp; ngưỡng và lựa chọn đọc từ config hành vi ở mỗi
// quyết định (config/README.md, AGENTS.md).
// Mua qua Buyer (Buyer tự đi tới NPC qua Mover).
#include "contract/survival.hpp"
#include "food.hpp"
#include "potion_session.hpp"
#include "recovery_session.hpp"
#include "server_passed.hpp"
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
// Túi còn ô trống không (RoleData 25 là số ô; đồ đang mặc không chiếm ô).
bool has_room(const ktmcore::session::World& world){
    std::int64_t used=0;
    for(const auto& row:world.goods.storage.rows(0))if(cell(row,7)==0&&cell(row,3,-1)<0)++used;
    return used<world.character.role.number(25);
}
using contracts::BehaviorConfig;
// Map được ngồi hồi: MapType của map thuộc khóa sit_map_types (thay danh sách thành, thôn, phái viết cứng). Map đánh
// quái mặc định không ngồi: thuốc lo phần đó.
bool sit_allowed(const BehaviorConfig& config,const contracts::MapInfo& m){
    const auto& types=config.list("sit_map_types");
    return std::find(types.begin(),types.end(),m.type)!=types.end();
}

class Reflexes final : public Survival {
    struct PendingFood {contracts::ProtocolRequest request;FoodUse food;};
    [[maybe_unused]] Mover& mover_;   // đi lại của sống sót hiện chỉ qua Buyer (Buyer tự dùng Mover)
    Buyer& buyer_;
    Rider* rider_;            // nullptr: không có thú cưỡi
    ClickClock& clicks_;      // nhịp click vật phẩm dùng chung với chính tuyến (bộ não giữ)
    std::shared_ptr<const contracts::GameData> data_;
    std::vector<Consumable> consumables_;
    std::set<int> recovery_buffs_;
    std::optional<ActivityFocus> focus_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const BehaviorConfig> config_;
    std::optional<PotionPolicy> potion_policy_;   // chính sách của lần uống đang chờ xác nhận
    RecoverySession recovery_;
    PotionSession potion_;
    FoodPlanner food_planner_;
    std::optional<PendingFood> food_;
    // Món bot đã tự ăn mà buff còn đó (#308): biết buff mạnh cỡ nào thì mới dám ăn đè. Rỗng là không biết.
    struct Eaten {int buff=0,per_tick=0;};
    std::optional<Eaten> eaten_;
    std::uint64_t rest_until_=0;   // đang nghỉ ở thành vì chết nhiều (#308), tới lúc này; 0 là không nghỉ
    bool buying_=false,control_=false,failed_=false;
    std::uint64_t sequence_=0,next_=0,supply_retry_at_=0;
    bool supply_full_=false;   // lần mua gần nhất hỏng lúc túi hết sạch ô: có ô ngay ở chỗ bán thì được mua lại một lần (#380)
    unsigned food_misses_=0;std::uint64_t food_retry_at_=0;   // số lần ăn liên tiếp server không làm; lúc được ăn lại
    // Lệnh ăn đã đóng vì hết hạn mà server có thể còn làm muộn: chưa ăn món nào nữa tới khi biết chắc (#283).
    std::optional<FoodUse> late_food_;std::uint64_t late_rest_=0;
    ServerPassed food_server_;
    BagQuery bag_;BagQuery::Need food_need_;   // hỏi lại cả túi khi gói báo trừ món có thể đã mất
    // Đã thấy 45015 thêm hiệu ứng của món đang chờ (cả lệnh muộn).
    bool food_effect_=false;
    // Đã ăn mà không thấy hiệu ứng: coi là đang no tới lúc này. over: ăn đè, nên hiệu ứng cùng mã đang thấy là của món cũ.
    struct Full {int buff=0;std::uint64_t until=0;bool over=false;};
    std::optional<Full> full_;
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000;
    std::uint64_t bag_bound_at_=0,bag_rewritten_at_=0;
    bool bag_rewritten_=false;
    contracts::SessionIdentity bound_;
    // Phiên mà server đã mở bảng hồi sinh (S50010) và chưa đóng. Server chỉ mở bảng khi role chết thật
    // (GameObject_FightProperties.cs:919-922, KPlayer_FightProperties.cs:411); client chỉ hiện nút "Về thành" khi nhận
    // gói này (Client KT_TCPHandler_Revive.cs:25-37, PlayZone_UI_Revive.cs:21-48). Máu 0 trong RoleData lúc mới vào game
    // không phải là chết: role mới cấp 1 vào game báo máu 0 rồi vài trăm ms sau đủ máu, server bỏ qua lệnh hồi sinh
    // (KT_TCPHandler_Revive.cs:88, IsDead() sai) và ý định hồi sinh hết hạn (ca 175 ngày 24/12/2026, ktt45d0a2b).
    std::optional<contracts::SessionIdentity> revive_offer_;
    std::string reason_,last_block_;mutable std::string supply_note_;

    std::int64_t key(std::string_view k)const{return config_->integer(k);}
    std::uint64_t ms(std::string_view k)const{return std::uint64_t(config_->integer(k));}
    // supply_use_choice: bình hồi mỗi nhịp nhiều nhất (strongest) hay ít nhất (weakest) trong túi. Thức ăn luôn ăn món tốt nhất.
    bool better_use(const Consumable& a,const Consumable& b)const{
        return config_->choice("supply_use_choice")=="weakest"?a.per_tick<b.per_tick:a.per_tick>b.per_tick;
    }
    bool bag_settled(std::uint64_t now)const{
        return bag_rewritten_||!bag_bound_at_||now<bag_bound_at_||now-bag_bound_at_<bag_rewrite_guard_ms||
            now-bag_bound_at_>=bag_rewrite_overdue_ms;
    }
    bool item_click_ready(std::uint64_t now)const{return clicks_.ready(now);}
    bool note_item_click(std::uint64_t now){if(!now)return false;clicks_.note(now);return true;}
    std::string task()const{return std::to_string(focus_?focus_->task:0);}
    // Đường cũ chỉ ăn và mua lại thức ăn khi đang săn quái nhiệm vụ (TaskType 1/2) chưa đủ tiến độ. Farm (#331) cũng là săn, mã nhiệm vụ là 0.
    bool hunting()const{
        return focus_&&!focus_->ready&&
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
        p.max_revives=std::uint32_t(key("revive_max"));p.sit_timeout_ms=ms("sit_timeout_ms");
        p.sit_entry_settle_ms=ms("sit_entry_settle_ms");
        if(dead){
            if(!revive_destinations(*data_,map).empty())
                p.towns.emplace(map,TownReviveRule{map,[d=data_](std::int64_t id){return d->map(int(id))!=nullptr;},
                    ms("decision_ms"),data_->source_sha()});
        }
        if(const auto* m=data_->map(map);m&&sit_allowed(*config_,*m)){
            const int hp=int(key("sit_hp_percent"));
            p.sits.emplace(map,SitRule{map,hp,hp,data_->source_sha()});
        }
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
        p.max_uses=std::uint32_t(key("potion_max_uses"));p.reply_ms=ms("potion_reply_ms");
        p.excluded_buffs=recovery_buffs_;
        // 0 là không uống bình của tài nguyên đó theo ngưỡng.
        const std::array<int,2> threshold{int(key("potion_hp_percent")),int(key("potion_mp_percent"))};
        for(int resource=0;resource<2;++resource){
            if(!threshold[resource])continue;
            const Consumable* best=nullptr;
            for(const auto* c:usable(map,level,false,resource))
                if(in_bag(world,c->item)>0&&(!best||better_use(*c,*best)))best=c;
            if(!best)continue;
            p.ids[resource]=best->item;p.thresholds[resource]=threshold[resource];
            p.items[best->item]=PotionRule{best->item,resource,best->buff,best->min_level,best->per_tick,
                std::uint64_t(best->duration_ms),ms("item_click_ms"),data_->source_sha()};
            p.permissions.emplace(map,best->item);
        }
        // Đang có buff hồi phục: bình chỉ chứng minh được khi một nhịp hồi vượt mức các buff đó (PotionUse).
        for(const auto& c:consumables_)if(const auto* item=def(c.item);item&&p.excluded_buffs.contains(c.buff)){
            int life=0,mana=0;
            for(const auto& e:item->effects){
                if(e.magic=="lifegrow_v"||e.magic=="lifepotion_v")life+=e.value;
                if(e.magic=="managrow_v"||e.magic=="manapotion_v")mana+=e.value;
            }
            p.food_growth[c.buff].emplace_back(c.min_level,life);p.mana_growth[c.buff].emplace_back(c.min_level,mana);
        }
        if(!p.valid())return {};
        return p;
    }
    // Thức ăn: món tốt nhất dùng được có trong túi; không có thì trả mọi món dùng được để báo thiếu.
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
    static std::int64_t unit_price(const contracts::ShopOffer& o){return o.price-std::int64_t(o.price)*o.discount/100;}
    static std::int64_t balance(const ktmcore::state::Entity& role,const contracts::ShopOffer& o){return role.number(o.currency=="bound_silver"?41:7);}
    bool pays_silver()const{return config_->choice("food_money")=="bound_then_silver";}
    // Chỗ rẻ nhất bán item mà bot đủ tiền mua ít nhất một: bỏ món hạn chế và đổi vật phẩm; bạc khóa, thêm bạc thường khi được phép
    // (đơn giá sau giảm chia nguyên như ShopManager.cs:310-311).
    // map khác 0: chỉ xét chỗ bán ở map đó.
    std::optional<contracts::ShopOffer> cheapest(const ktmcore::state::Entity& role,int item,int map=0)const{
        const bool silver=pays_silver();
        std::optional<contracts::ShopOffer> best;std::int64_t best_unit=0;
        for(const auto& o:data_->offers(item)){
            if(o.restricted||o.barter_item!=0||o.price<=0||(map&&o.map!=map))continue;
            const bool bound=o.currency=="bound_silver";
            if(!bound&&!(silver&&o.currency=="silver"))continue;
            const std::int64_t unit=unit_price(o);
            if(balance(role,o)<unit)continue;
            auto key=[](const contracts::ShopOffer& x){return std::tuple{x.map,x.npc,x.shop,x.offer};};
            if(!best||unit<best_unit||(unit==best_unit&&bound&&best->currency!="bound_silver")||
               (unit==best_unit&&(best->currency=="bound_silver")==bound&&key(o)<key(*best))){best=o;best_unit=unit;}
        }
        return best;
    }
    // Món nên mua trong danh sách: có bán, đủ tiền cho ít nhất một. strongest: món hồi mỗi nhịp nhiều nhất (bằng nhau thì rẻ hơn), luôn
    // dùng cho thức ăn; không thì đơn giá thấp nhất (bằng nhau thì món hồi nhiều hơn). Tiền theo food_money (cả thức ăn và bình).
    struct Pick {contracts::ShopOffer offer;std::int64_t unit=0;int per_tick=0;};
    std::optional<Pick> choose(const ktmcore::state::Entity& role,const std::vector<const Consumable*>& wanted,bool strongest)const{
        std::optional<Pick> pick;
        for(const auto* c:wanted){
            auto o=cheapest(role,c->item);if(!o)continue;
            const auto u=unit_price(*o);
            if(!pick||(strongest?(c->per_tick>pick->per_tick||(c->per_tick==pick->per_tick&&u<pick->unit)):
                                 (u<pick->unit||(u==pick->unit&&c->per_tick>pick->per_tick))))pick=Pick{*o,u,c->per_tick};
        }
        return pick;
    }
    // Mua batch món, không đủ tiền thì mua số đủ tiền.
    std::optional<PurchaseGoal> restock(const ktmcore::session::World& world,const std::optional<Pick>& pick,int batch,const char* what,bool quiet)const{
        if(!pick){
            const std::string why=std::string("no affordable shop offer for ")+what;
            if(!quiet&&why!=supply_note_){supply_note_=why;std::cout<<"main-supply=SKIP reason="<<why<<"\n"<<std::flush;}
            return {};
        }
        if(!quiet)supply_note_.clear();
        const auto unit=pick->unit;
        if(unit>0)batch=int(std::min<std::int64_t>(batch,balance(world.character.role,pick->offer)/unit));
        return PurchaseGoal{pick->offer,int(in_bag(world,pick->offer.item)+batch),int(std::min<std::int64_t>(unit*batch,INT32_MAX)),
                            pays_silver(),"supply task="+task()};
    }
    // Thức ăn đang thiếu (#308): đếm món tốt nhất đang mua được và món không kém nó; món yếu hơn không tính, nên vừa đủ cấp cho món mới là
    // thiếu. Không mua được món nào (hết tiền, không ai bán, Buyer vừa từ chối vì không tới được chỗ bán: can_buy sai) thì đếm mọi món dùng được.
    struct FoodGap {std::optional<Pick> pick;int batch=0;};
    std::optional<FoodGap> food_gap(const ktmcore::session::World& world,bool can_buy)const{
        if(!config_->flag("food_buy"))return {};
        const auto& role=world.character.role;const auto foods=usable(int(role.number(12)),int(role.number(5)),true);
        if(foods.empty())return {};
        FoodGap out;if(can_buy)out.pick=choose(role,foods,true);
        std::int64_t held=0;for(const auto* c:foods)if(!out.pick||c->per_tick>=out.pick->per_tick)held+=in_bag(world,c->item);
        if(held>=key("food_min")||held>=key("food_batch"))return {};
        out.batch=int(key("food_batch")-held);return out;
    }
    // supply_need của đường cũ: thức ăn tốt nhất ít hơn food_min thì mua cho túi có food_batch phần; mỗi loại bình
    // đang bật ngưỡng dùng được ít hơn potion_min thì mua cho đủ potion_stock bình. quiet: chỉ hỏi, không ghi log.
    std::optional<PurchaseGoal> supply_need(const ktmcore::session::World& world,bool quiet)const{
        const auto& role=world.character.role;const int map=int(role.number(12)),level=int(role.number(5));
        if(const auto gap=food_gap(world,true))if(auto goal=restock(world,gap->pick,gap->batch,"food",quiet))return goal;
        // Contract nội lực: từng loại bình đang bật ngưỡng (máu: potion_hp_percent, nội lực: potion_mp_percent) tính riêng
        // số bình, cùng potion_min và potion_stock.
        auto potion=[&](int resource,bool wanted,const char* what)->std::optional<PurchaseGoal>{
            if(!wanted||!config_->flag("potion")||key("potion_stock")<=0)return {};
            auto potions=usable(map,level,false,resource);
            std::int64_t held=0;for(const auto* c:potions)held+=in_bag(world,c->item);
            if(!potions.empty()&&held<key("potion_min")&&held<key("potion_stock"))
                return restock(world,choose(role,potions,config_->choice("supply_buy_choice")=="strongest"),int(key("potion_stock")-held),what,quiet);
            return {};
        };
        if(auto goal=potion(0,key("potion_hp_percent")>0,"potion"))return goal;
        return potion(1,key("potion_mp_percent")>0,"mana potion");
    }
    // Lần mua được làm lúc này. Vừa hỏng thì chờ supply_retry_ms, trừ khi hỏng vì túi hết ô mà nay có ô và map đang đứng có bán món cần
    // (#380): mua ở ngay map này, dù supply_need chọn chỗ bán ở map khác.
    std::optional<PurchaseGoal> to_buy(const ktmcore::session::World& world,std::uint64_t now,bool quiet=false)const{
        if(now>=supply_retry_at_)return supply_need(world,quiet);
        if(!supply_full_||!has_room(world))return {};
        auto need=supply_need(world,true);
        const auto& role=world.character.role;const int map=int(role.number(12));
        if(!need||need->offer.map==map)return need;
        const auto offer=cheapest(role,need->offer.item,map);
        if(!offer)return {};
        return restock(world,Pick{*offer,unit_price(*offer)},int(need->count-in_bag(world,offer->item)),"supply",true);
    }
    void supply_failed(const ktmcore::session::World* world,std::uint64_t now){
        supply_retry_at_=now+ms("supply_retry_ms");supply_full_=world&&!has_room(*world);
    }
    // Server tải lại túi, đổi map hoặc im lặng tới hết hạn (KiemTheMobile#283: server bỏ lệnh dùng vật phẩm mà không báo khi nhân
    // vật bị khống chế): đóng ý định theo túi và buff của server, rồi survival tính lại ở nhịp sau. Đã ăn: confirmed. Tới hạn mà
    // món còn nguyên: rejected, ăn lại. Tới hạn mà vẫn chưa rõ: đóng chưa rõ, bộ não đối chiếu (judge_live). Không dừng bot vì
    // một món ăn. Chưa thấy món bị trừ thì lệnh chuyển sang late_food_, chỉ ăn lại khi server chắc chắn đã đi qua nó (late_food).
    TickResult reconcile_food(GameIo& io,const std::string& why){
        auto& p=*food_;const auto& view=io.view;const auto now=io.now_ms;
        if(!view.fresh_for(p.request.session))return TickResult::working;
        auto verdict=p.food.consumed(*view.server_state);
        const bool expired=now>=p.request.deadline_monotonic_ms;
        if(expired&&!verdict)verdict=p.food.spent(*view.server_state);
        if(!expired&&(!verdict||!*verdict))return TickResult::working;
        if(!verdict){
            if(!food_unresolved(io.finish,why+"; server bag unresolved at deadline; no replay")){fail("journal receipt rejected");return TickResult::failed;}
            std::cout<<"main-step=UNRESOLVED task="<<task()<<" kind=food reason="<<why<<"\n"<<std::flush;
            retry_food(now);return TickResult::working;
        }
        const auto& role=view.server_state->character.role;
        const auto receipt="server food reconciled=bag;why="+why+";task="+task()+
            ";map="+std::to_string(role.number(12))+";level="+std::to_string(role.number(5))+";"+p.food.before_fields()+
            ";count-after="+std::to_string(*verdict?p.food.before.count-1:p.food.before.count)+";consumed="+(*verdict?"1":"0");
        const auto phase=*verdict?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected;
        if(!io.finish({p.request,phase,true,true},view.session,receipt,false)){fail("journal receipt rejected");return TickResult::failed;}
        if(*verdict&&!note_item_click(now)){fail("item-click confirmation clock unavailable");return TickResult::failed;}
        std::cout<<"main-step=RECONCILED task="<<task()<<" kind=food consumed="<<*verdict
                 <<" reason="<<why<<"\n"<<std::flush;
        if(!*verdict){retry_food(now);return TickResult::working;}
        eaten(food_->food,*view.server_state,now);food_.reset();next_=now+ms("decision_ms");last_block_.clear();
        return TickResult::working;
    }
    // Hỏi cả túi như nút "Sắp xếp túi" của client; thân là mã nhân vật (KT_TCPHandler_NPCAndItem.cs, ProcessSpriteResetBagCmd).
    // Server dùng chung mốc 500 ms với ăn, uống nên theo clicks_. true: đã có túi mới.
    bool bag_known(BagQuery::Need& need,GameIo& io,const char* kind){
        const auto now=io.now_ms;
        if(bag_.known(need,now))return true;
        if(!bag_.due(now)||!clicks_.ready(now)||!io.send)return false;
        const auto role=std::to_string(io.view.session.role_id);
        clicks_.note(now);bag_.asked(now,ms("reply_ms"));
        const bool sent=io.send(237,{reinterpret_cast<const std::uint8_t*>(role.data()),role.size()});
        std::cout<<"main-bag=ASK kind="<<kind<<" times="<<bag_.times()<<" sent="<<sent<<"\n"<<std::flush;
        return false;
    }
    [[nodiscard]] static bool has_buff(const ktmcore::session::World& world,int buff){
        for(const auto& b:ktmcore::state::effects(world.character.role,36))if(b.id==buff)return true;
        return false;
    }
    // Biết chắc món đã được ăn.
    void eaten(const FoodUse& use,const ktmcore::session::World& world,std::uint64_t now){
        note_eaten(use.rule);food_misses_=0;full_.reset();
        if(!food_effect_&&(use.replaces()||!has_buff(world,use.rule.buff)))
            full_=Full{use.rule.buff,now+std::uint64_t(use.rule.duration_ms),use.replaces()};
    }
    // Coi như đang no. Thấy hiệu ứng thật (ở đây hoặc 45015) thì theo hiệu ứng thật.
    bool assumed_full(const ktmcore::session::World& world,std::uint64_t now){
        if(full_&&(now>=full_->until||(!full_->over&&has_buff(world,full_->buff))))full_.reset();
        return full_.has_value();
    }
    // Lần đầu: ăn lại ngay khi biết server đã bỏ lệnh. Vẫn không được thì mỗi lần nghỉ thêm một reply_ms. Trong lúc chờ và nghỉ bot đánh tiếp.
    void retry_food(std::uint64_t now){
        if(food_->food.replaces())eaten_.reset();   // server không cho đè: buff đang có không như bot nghĩ, chờ nó hết
        late_food_=std::move(food_->food);food_need_.reset();late_rest_=food_misses_++*ms("reply_ms");
        food_.reset();next_=now+ms("decision_ms");last_block_.clear();
    }
    // Còn chờ lệnh ăn muộn. Món bị trừ là đã ăn. Server đã đi qua mà túi còn nguyên: hỏi cả túi rồi mới kết luận. Túi mới còn đúng món đó,
    // đúng số lượng là lệnh bị bỏ, được ăn lại; mọi trường hợp khác là đã ăn.
    bool waiting_late_food(GameIo& io){
        if(!late_food_)return false;
        const auto& world=*io.view.server_state;const auto now=io.now_ms;
        if(world.transition.waiting())return true;
        bool used=late_food_->spent(world).value_or(false);
        if(!used){
            if(!food_server_.passed()||!bag_known(food_need_,io,"food"))return true;
            used=!late_food_->intact(world);
        }
        if(used)eaten(*late_food_,world,now);
        else food_retry_at_=now+late_rest_;
        std::cout<<"main-step=LATE task="<<task()<<" kind=food consumed="<<used<<" effect="<<!full_<<"\n"<<std::flush;
        late_food_.reset();return false;
    }
    void note_eaten(const FoodRule& rule){
        for(const auto& c:consumables_)if(c.item==rule.item)eaten_=Eaten{rule.buff,c.per_tick};
    }
    // Đang no bằng món yếu do chính bot ăn trong phiên này, mà trong túi có món tốt hơn: ăn đè luôn.
    bool better_in_bag(const FoodPolicy& policy,const ktmcore::state::Entity& role){
        if(!eaten_)return false;
        const auto buffs=ktmcore::state::effects(role,36);
        if(std::none_of(buffs.begin(),buffs.end(),[&](const auto& b){return b.id==eaten_->buff;})){eaten_.reset();return false;}
        return std::any_of(consumables_.begin(),consumables_.end(),[&](const auto& c){
            return c.buff==eaten_->buff&&c.per_tick>eaten_->per_tick&&policy.items.contains(c.item);});
    }
    TickResult tick_food(GameIo& io){
        auto& p=*food_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;const int map=int(role.number(12));
        if(!contracts::same_authority(p.request.session,view.session)){
            (void)food_unresolved(io.finish,"food authority changed; no replay");fail("food authority changed; no replay");return TickResult::failed;
        }
        if(p.food.resyncing())return reconcile_food(io,"inventory reload during pending food use");
        if(map!=p.food.map)return reconcile_food(io,"map changed during pending food use");
        if(now>=p.request.deadline_monotonic_ms&&!p.food.ambiguous()&&!p.food.confirmed(view))return reconcile_food(io,"no server reply before deadline");
        if(p.food.ambiguous()||(p.food.receipts_complete()&&!p.food.confirmed(view))){
            const auto reason=p.food.ambiguous()?p.food.reason():"food postconditions no longer match observed state";
            (void)food_unresolved(io.finish,reason+"; no replay");fail(reason+"; no replay");return TickResult::failed;
        }
        if(!p.food.confirmed(view))return TickResult::working;
        if(!note_item_click(now)){
            (void)food_unresolved(io.finish,"item-click confirmation clock unavailable");fail("item-click confirmation clock unavailable");return TickResult::failed;
        }
        auto evidence="server food task="+task()+";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+
            ";level="+std::to_string(role.number(5))+p.food.receipt_fields();
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<task()<<" kind=food generation="<<view.session.connection_generation<<"\n"<<std::flush;
        eaten(food_->food,*view.server_state,now);food_.reset();next_=now+ms("decision_ms");last_block_.clear();
        return TickResult::working;
    }
    TickResult drive_buyer(GameIo& io){
        const auto r=buyer_.tick(io);
        if(r==TickResult::failed){fail("purchase: "+buyer_.status().reason);return TickResult::failed;}
        // Buyer bỏ lần mua (idle: cửa hàng im lặng): như bị từ chối, chờ supply_retry_ms rồi mới mua lại.
        if(r==TickResult::idle)supply_failed(io.view.server_state,io.now_ms);
        if(r==TickResult::done||r==TickResult::idle){buying_=false;return TickResult::working;}
        return TickResult::working;
    }
    TickResult decide(GameIo& io){
        if(recovery_.failed()&&!failed_)fail("recovery failed: "+recovery_.reason());   // hỏng ngoài nhịp (gói server, chuyển vùng)
        if(failed_||potion_.failed())return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        recovery_.limit_revives(config_->flag("revive"),int(key("revive_per_hour")));
        const auto& view=io.view;const auto now=io.now_ms;
        if(view.fresh_for(view.session)&&!contracts::same_authority(bound_,view.session)){
            bound_=view.session;recovery_.rebound();food_planner_.reset();eaten_.reset();late_food_.reset();full_.reset();bag_={};
            bag_bound_at_=now?now:1;bag_rewritten_=false;bag_rewritten_at_=0;
            for(const auto& c:consumables_)io.receiver.world.items.insert(c.item);
        }
        if(potion_.active()){
            if(!potion_policy_){potion_.interrupted(io.finish);fail("pending potion context, policy or clock changed; no replay");return TickResult::failed;}
            const auto action=potion_.tick(*potion_policy_,view,io.budget,io.schema,now,sequence_,io.start,potion_finish(io.finish,now,task()),io.send,io.receiver);
            if(potion_.failed()){fail(potion_.reason());return TickResult::failed;}
            if(action.confirmed){
                if(!note_item_click(now)){fail("confirmed potion item-click clock unavailable");return TickResult::failed;}
            }
            if(!potion_.active()){next_=now+ms("decision_ms");last_block_.clear();}
            return TickResult::working;
        }
        if(food_)return tick_food(io);
        if(buying_)return drive_buyer(io);
        if(!recovery_.active()){
            if(now<next_)return TickResult::idle;
            next_=now+ms("decision_ms");
        }
        if(!data_||!view.server_state)return TickResult::idle;
        {
            const auto& role=view.server_state->character.role;
            const int map=int(role.number(12));
            const bool zero_hp=role.number(16)<=0;
            if(!zero_hp)recovery_.alive();
            const bool dead=zero_hp&&revive_offer_&&contracts::same_authority(*revive_offer_,view.session);
            if(zero_hp&&!dead&&!recovery_.active()){
                // Chưa có bảng hồi sinh của server: chờ server báo máu thật, không gửi hồi sinh, không giữ quyền.
                block("role HP 0 but server has not offered revival; waiting for server HP");
                return TickResult::idle;
            }
            if(dead&&!recovery_.active()&&revive_destinations(*data_,map).empty()){
                // Phụ bản, chiến trường, sự kiện: server tự đưa về chỗ hồi sinh riêng; bot chờ, không dừng hẳn.
                const auto* m=data_->map(map);
                block("revive handled by server for map type "+(m?m->type:std::string("unknown"))+" map="+std::to_string(map));
                return TickResult::working;
            }
            // Chỉ gọi hồi phục khi có việc: đang dở, đã chết, hoặc máu dưới ngưỡng ở map được ngồi.
            const auto policy=recovery_policy(map,dead);
            const auto hp=role.number(16),max_hp=role.number(17);
            bool sit=policy.sits.contains(map)&&max_hp>0&&hp*100<max_hp*key("sit_hp_percent");
            // Client không cho ngồi khi đang cưỡi (PlayZone_UI_Control.cs:222): xuống trước. Còn khóa 15 giây thì chưa ngồi.
            if(sit&&!dead&&!recovery_.active()&&rider_&&rider_->footing(io)!=Footing::ground){
                if(rider_->dismount(io)||rider_->footing(io)==Footing::changing)return TickResult::working;
                sit=false;
            }
            if(recovery_.active()||dead||sit){
                auto r=recovery_.tick(policy,view,io.budget,io.schema,server_ms(),now,ms("reply_ms"),sequence_,
                                      io.start,io.finish,io.send);
                if(recovery_.failed()){fail("recovery failed: "+recovery_.reason());return TickResult::failed;}
                if(r.handled)return TickResult::working;
            }else recovery_.rebound();
        }
        if(!io.budget.can_dispatch(view)||!io.start||!io.finish)return TickResult::idle;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        if(role.number(16)<=0)return TickResult::idle;
        const int map=int(role.number(12));
        if(config_->flag("potion")&&item_click_ready(now)&&bag_settled(now)){
            if(auto policy=potion_policy(world)){
                potion_policy_=std::move(policy);
                const auto action=potion_.tick(*potion_policy_,view,io.budget,io.schema,now,sequence_,io.start,potion_finish(io.finish,now,task()),
                    [&](int command,std::span<const std::uint8_t> body){return send_item(now,command,body,io.send);},io.receiver,
                    [&](BagQuery::Need& need){return bag_known(need,io,"potion");});
                if(potion_.failed()){fail(potion_.reason());return TickResult::failed;}
                // Không có bình, đang có hiệu ứng hồi, chưa tới giờ: hoãn bình, không chặn việc khác.
                if(action.admitted||potion_.active())return TickResult::working;
            }
        }
        // supply_only_when_hunting: chỉ mua bổ sung khi đang săn cho nhiệm vụ chưa đủ tiến độ; tắt thì mua khi thiếu.
        if(hunting()||!config_->flag("supply_only_when_hunting"))if(auto need=to_buy(world,now)){
            supply_full_=false;   // mỗi lần hỏng chỉ được mua lại sớm một lần
            if(!buyer_.buy(*need)){
                // Buyer từ chối (đang bận, không tới được NPC): thử lại sau supply_retry_ms, không giữ quyền điều khiển.
                block("purchase refused: "+buyer_.status().reason);supply_failed(&world,now);return TickResult::idle;
            }
            std::cout<<"main-supply=QUEUED task="<<task()<<" item="<<need->offer.item<<" npc="<<need->offer.npc
                     <<" count="<<need->count<<"\n"<<std::flush;
            buying_=true;return drive_buyer(io);
        }
        const bool late=waiting_late_food(io);
        // Ăn giữ hiệu ứng hồi máu chỉ khi đang săn (như đường cũ).
        if(!hunting()||rest_until_)return TickResult::idle;
        if(!late&&!assumed_full(world,now)&&config_->flag("food_eat")&&now>=food_retry_at_){
            auto policy=food_policy(world);
            if(!policy)return TickResult::idle;
            if(!item_click_ready(now)){block("waiting for shared source item-click gap before food");return TickResult::working;}
            if(!bag_settled(now)){block("waiting for post-login bag rewrite before food");return TickResult::working;}
            auto food=food_planner_.plan(*policy,view,io.budget,io.schema,now,better_in_bag(*policy,role));
            if(!food.hunt_allowed&&!food.missing){
                if(!food.use){block(food.reason);return TickResult::working;}
                contracts::ProtocolRequest request{view.session,"b4.food.use",
                    "main-"+std::to_string(view.session.lease_epoch)+"-"+std::to_string(view.session.connection_generation)+"-"+
                    std::to_string(++sequence_)+"-food",now+ms("reply_ms"),true};
                const auto before="task="+task()+";map="+std::to_string(map)+";"+food.use->before_fields();
                auto packet=food.use->packet;
                if(!io.start(request,before)){fail("food journal admission rejected");return TickResult::failed;}
                food_=PendingFood{request,std::move(*food.use)};food_effect_=false;food_server_.arm(io.receiver);
                if(!send_item(now,packet.command,packet.body,io.send)){
                    (void)food_unresolved(io.finish,"mainline lost receipt; no replay");fail("food send failed; no replay");return TickResult::failed;
                }
                std::cout<<"main-step=QUEUED task="<<task()<<" kind=food item="<<food_->food.rule.item<<" db="<<food_->food.before.db<<"\n"<<std::flush;
                return TickResult::working;
            }
        }
        return TickResult::idle;
    }
    // 45015 của chính nhân vật. Từ đây trạng thái hiệu ứng trong World là thật, thôi coi như đang no.
    void own_effect(int buff,bool on){
        if(full_&&full_->buff==buff)full_.reset();
        const auto* use=food_?&food_->food:late_food_?&*late_food_:nullptr;
        if(!use||use->rule.buff!=buff||!on)return;
        food_effect_=true;
        // Lệnh ăn muộn vừa có tác dụng lúc đang chờ một bình: không phải biên nhận mâu thuẫn, bình đó đối chiếu theo túi.
        if(!food_)potion_.resync("late food took effect during pending potion");
    }
    // Chết đủ revive_per_hour lần trong một giờ (#308): nghỉ ở chỗ hồi sinh tới khi số lần xuống dưới mức. true: đang nghỉ.
    bool resting(const GameIo& io){
        const auto& view=io.view;
        if(failed_||!config_||!view.fresh_for(view.session)||view.server_state->character.role.number(16)<=0)return rest_until_!=0;
        recovery_.limit_revives(config_->flag("revive"),int(key("revive_per_hour")));
        const auto left=recovery_.rest_ms(io.now_ms),until=left?io.now_ms+left:0;
        if(until!=rest_until_){
            rest_until_=until;
            if(left)std::cout<<"main-recovery=REST until-ms="<<left<<"\n"<<std::flush;
            else if(reason_.starts_with(rest_words))reason_.clear();
        }
        return left>0;
    }
    static constexpr std::string_view rest_words="Đang nghỉ ở thành";
public:
    Reflexes(std::shared_ptr<const contracts::GameData> data,Mover& mover,Buyer& buyer,ClickClock& clicks,Rider* rider)
        :mover_(mover),buyer_(buyer),rider_(rider),clicks_(clicks),data_(std::move(data)){
        if(data_){
            consumables_=consumables(*data_);
            for(int buff:recovery_buffs(*data_))recovery_buffs_.insert(buff);
        }
    }
    // Thay bản cũ trong cùng phiên (contract make_survival, previous).
    void inherit(const Reflexes& old){
        bound_=old.bound_;revive_offer_=old.revive_offer_;recovery_.keep_limits(old.recovery_);
        bag_bound_at_=old.bag_bound_at_;bag_rewritten_at_=old.bag_rewritten_at_;bag_rewritten_=old.bag_rewritten_;
        // Lệnh ăn, uống còn chờ và hiệu ứng món đã dùng (#283). bag_ thì không: trả lời của lần hỏi cũ không tính, bản này hỏi lại.
        late_food_=old.food_?std::optional{old.food_->food}:old.late_food_;late_rest_=old.late_rest_;
        food_misses_=old.food_misses_;food_retry_at_=old.food_retry_at_;food_server_=old.food_server_;
        food_effect_=old.food_effect_;full_=old.full_;potion_.inherit(old.potion_);
        sequence_=old.sequence_;   // mã ý định không trùng trong một phiên
    }
    void end_rest(const GameIo& io)override{recovery_.end_sit(io.finish);}
    void set_behavior_config(std::shared_ptr<const BehaviorConfig> config)override{config_=std::move(config);}
    [[nodiscard]] bool needs_control()const override{return control_||potion_.active()||food_||buying_||recovery_.active();}
    void set_focus(const std::optional<ActivityFocus>& focus)override{
        focus_=focus;
        recovery_.set_focus(focus?focus->task:0,focus?focus->progress:0,focus?focus->db_id:0);
    }
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{
        auto entry=recovery_.region_entry();
        if(!entry)return {};
        return contracts::RegionEntry{entry->first,entry->second,"revive"};
    }
    bool region_entered(const GameIo& io)override{
        return recovery_.region_entered(io.view,io.finish,io.now_ms);
    }
    // Contract trang-bi-theo-cap: cùng ngưỡng của supply_need (food_buy, food_min, food_batch; potion, potion_min,
    // potion_stock theo từng loại bình đang bật), không xét tiền hay supply_only_when_hunting.
    [[nodiscard]] bool supplies_short(const GameIo& io)const override{
        if(!config_||!data_||!io.view.fresh_for(io.view.session))return false;
        const auto& world=*io.view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12)),level=int(role.number(5));
        auto held=[&](const std::vector<const Consumable*>& v){std::int64_t n=0;for(const auto* c:v)n+=in_bag(world,c->item);return n;};
        if(food_gap(world,io.now_ms>=supply_retry_at_||to_buy(world,io.now_ms,true)))return true;
        auto potion=[&](int resource,bool wanted){
            if(!wanted||!config_->flag("potion")||key("potion_stock")<=0)return false;
            const auto v=usable(map,level,false,resource);
            const auto n=held(v);
            return !v.empty()&&n<key("potion_min")&&n<key("potion_stock");
        };
        return potion(0,key("potion_hp_percent")>0)||potion(1,key("potion_mp_percent")>0);
    }
    // KiemTheMobile#298: cùng luật với lúc mua thật (đủ tiền cho cả lần mua, supply_only_when_hunting, chờ sau khi Buyer từ chối). Nói mua
    // được mà thật ra không đi mua thì bộ não chờ mãi, không bao giờ coi là đã nâng hết cỡ.
    [[nodiscard]] bool can_restock(const GameIo& io)const override{
        return supplies_short(io)&&(hunting()||!config_->flag("supply_only_when_hunting"))&&
               to_buy(*io.view.server_state,io.now_ms,true).has_value();
    }
    TickResult tick(GameIo& io)override{
        food_server_.tick(io.receiver);potion_.server_tick(io.receiver);
        const bool rest=resting(io);
        auto r=decide(io);
        // Đang nghỉ thì giữ mọi nhịp để không hoạt động nào chạy; hồi sinh, ngồi hồi, mua bình và thức ăn ở trên vẫn làm.
        if(rest&&r==TickResult::idle&&io.view.server_state&&io.view.server_state->character.role.number(16)>0){
            r=TickResult::working;
            reason_=std::string(rest_words)+" vì chết "+std::to_string(recovery_.deaths(io.now_ms))+" lần trong một giờ, còn "+
                std::to_string((rest_until_-io.now_ms+59999)/60000)+" phút.";
        }
        control_=r!=TickResult::idle;
        return r;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        if(frame.command==23){food_server_.heart();potion_.server_heart();}
        if(frame.command==237&&ev.goods.reload){
            bag_rewritten_=true;bag_rewritten_at_=io.now_ms;
            if(bag_.answer())std::cout<<"main-bag=ANSWERED times="<<bag_.times()<<"\n"<<std::flush;
        }
        if(frame.command==45015&&ev.buff&&cell(ev.buff->event,1)==io.view.session.role_id)own_effect(int(cell(ev.buff->event,2)),cell(ev.buff->event,7)==1);
        // 50010 = CMD_KT_G2C_SHOWREVIVEFRAME (server chỉ gửi cho chính role đó); close_revival: core thấy máu dương
        // của chính role, hồi sinh (120) hay đổi map (123), như client đóng bảng hồi sinh.
        if(frame.command==50010)revive_offer_=io.view.session;
        if(ev.close_revival)revive_offer_.reset();
        if(io.view.fresh_for(io.view.session)&&io.view.server_state->character.role.number(16)>0)recovery_.alive();   // kể cả lúc người đang điều khiển
        if(!io.view.server_state)return;
        const auto& world=*io.view.server_state;
        recovery_.observe(frame.command,ev,world,io.view.session,io.now_ms,frame.body);
        if(frame.command==45019)
            if(const auto row=ktmcore::serialization::decode_message(io.schema,"g2_c_move_speed_changed",frame.body,{1});
               row&&cell(*row,1)==io.view.session.role_id)recovery_.own_speed(io.view.session,io.now_ms);
        potion_.observe(frame.command,ev,world,io.view.session,io.now_ms,frame.body);
        if(food_)food_->food.observe(frame.command,ev,io.view.session);
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        bound_={};revive_offer_.reset();
        recovery_.interrupted(finish);
        if(!failed_)potion_.interrupted(finish);
        if(food_){(void)food_unresolved(finish,"mainline lost receipt; no replay");fail("connection lost with pending action; manual reconciliation required");}
    }
    [[nodiscard]] CapabilityStatus status()const override{
        return {recovery_.active()||potion_.active()||bool(food_)||buying_,reason_};
    }
};
} // namespace

std::unique_ptr<Survival> make_survival(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports,const Survival* previous){
    auto out=std::make_unique<Reflexes>(std::move(data),ports.mover,ports.buyer,ports.clicks,ports.rider);
    if(const auto* old=dynamic_cast<const Reflexes*>(previous))out->inherit(*old);
    return out;
}
} // namespace ktmbot::gameplay::survival
