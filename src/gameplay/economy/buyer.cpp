// make_buyer (B4): mua ở NPC bán hàng, chỉ món có trong GameData::offers(item) (ShopTab/ShopItem và dịch vụ shop đọc
// từ Lua của server), không đọc file luật. Đi tới NPC qua Mover, mở hội thoại, chọn lần lượt NpcService::selections,
// chờ 50032 đúng ShopID, gửi 128 do ktmcore dựng, xác nhận bằng biên nhận 128, túi và ví.
#include "session.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <iostream>
#include <tuple>

namespace ktmbot::gameplay::economy {
namespace {
using namespace detail;

class ShopBuyer final : public Buyer {
    enum class Kind {open,select,buy};
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind=Kind::open;
        std::int64_t actor=-1;
        std::uint64_t serial=0;
        std::size_t selection=0;
        bool tab_received=false;
        std::optional<ShopPurchase> buy;
    };
    Mover& mover_;
    std::shared_ptr<const contracts::GameData> data_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::uint64_t ms(std::string_view k)const{return std::uint64_t(config_->integer(k));}
    float arrival()const{return float(config_->integer("arrival_tolerance"));}
    std::optional<PurchaseGoal> goal_;
    std::optional<contracts::ShopOffer> offer_;
    std::int64_t spent_=0;
    std::optional<Pending> pending_;
    Dialogs dialogs_;
    std::optional<std::size_t> next_selection_;   // lựa chọn kế tiếp trong hội thoại đang mở
    std::optional<std::uint64_t> verified_;       // thế hệ kết nối đã thấy đúng ShopTab
    std::map<int,std::int64_t> bag_;
    // Contract do-danh-vong: phái (RoleData 4) và danh vọng (RoleData 59) server báo ở nhịp gần nhất, cho offer_open.
    int faction_=0;
    std::map<int,int> repute_;
    // Lần mua gần nhất đã bỏ vì túi hết ô trống, và từ đó chưa có ô nào trống. Server đòi ô trống kể cả khi món cộng dồn được
    // (ShopManager.BuyItem kiểm IsHaveSpace trước), nên đi tới cửa hàng nữa cũng vô ích.
    bool full_=false;
    void remember(const contracts::CoreStateView& view){
        const auto& w=*view.server_state;
        if(purchase_detail::free_slots(w)>=1)full_=false;
        bag_=counts(bag(w));faction_=view.joined_faction();repute_=repute_levels(w);
    }
    BagGuard guard_;
    std::uint64_t sequence_=0,next_=0;
    std::uint64_t refused_at_=0;                  // lúc bắt đầu không đủ điều kiện mua (thiếu ô, thiếu tiền); 0: không vướng
    contracts::SessionIdentity bound_;
    bool moving_=false,failed_=false;
    unsigned misses_=0;                           // số bước liên tiếp cửa hàng không trả lời
    static constexpr unsigned max_misses=2;       // thử lại một lần cho gói bị bỏ lẻ; im lặng nữa thì trả việc cho bên gọi
    std::string reason_,last_block_;

    std::string task()const{
        if(!goal_)return "0";
        const auto& why=goal_->why;const auto at=why.find("task=");
        if(at==std::string::npos)return "0";
        const auto end=why.find(' ',at);
        return why.substr(at+5,end==std::string::npos?std::string::npos:end-at-5);
    }
    static const char* label(Kind k){return k==Kind::open?"shop-open":k==Kind::select?"shop-select":"buy-item";}
    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-supply=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-supply=FAIL reason="<<why<<"\n"<<std::flush;}
    bool unresolved(const contracts::FinishIntent& finish,std::string reason="purchase lost receipt; no replay"){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},pending_->request.session,reason,false);
    }
    void rebind(const GameIo& io){
        if(!io.view.fresh_for(io.view.session)||contracts::same_authority(bound_,io.view.session))return;
        bound_=io.view.session;dialogs_.reset();verified_.reset();next_selection_.reset();guard_.bind(io.now_ms);
        if(offer_)io.receiver.world.items.insert(offer_->item);
    }
    std::int64_t cap()const{
        std::int64_t c=config_->integer("buy_max_spend");
        if(goal_&&goal_->max_spend>0)c=std::min<std::int64_t>(c,goal_->max_spend);
        return std::max<std::int64_t>(c-spent_,0);
    }
    // Món hợp goal: trong offers(item), bỏ đổi vật phẩm và món restricted (trừ món offer_open đúng với phái, danh vọng
    // server báo: contract do-danh-vong), chỉ bạc khóa/bạc, khớp mọi trường khác 0.
    std::optional<contracts::ShopOffer> choose(const PurchaseGoal& g)const{
        std::set<std::string> currencies;
        if(g.offer.currency.empty()){currencies.insert("bound_silver");if(g.allow_silver)currencies.insert("silver");}
        else{currencies.insert(g.offer.currency);if(g.allow_silver&&g.offer.currency=="bound_silver")currencies.insert("silver");}
        auto key=[](const contracts::ShopOffer& o){
            return std::make_tuple(shop_cost(o.price,o.discount,1),o.currency=="bound_silver"?0:1,o.map,o.npc,o.shop,o.offer);
        };
        std::optional<contracts::ShopOffer> best;
        for(const auto& o:data_->offers(g.offer.item)){
            if((o.restricted&&!offer_open(o,faction_,repute_))||o.barter_item!=0||o.item!=g.offer.item||money_type(o.currency)<0||
               !currencies.contains(o.currency))continue;
            if((g.offer.map>0&&o.map!=g.offer.map)||(g.offer.npc>0&&o.npc!=g.offer.npc)||(g.offer.shop>0&&o.shop!=g.offer.shop)||
               (g.offer.offer>0&&o.offer!=g.offer.offer))continue;
            if(!best||key(o)<key(*best))best=o;
        }
        return best;
    }
    std::int64_t batch()const{
        const auto* def=data_->item(offer_->item);
        return def&&def->stack>0?def->stack:1;
    }
    void finish_goal(GameIo& io){
        io.receiver.world.shop.close();verified_.reset();next_selection_.reset();
        goal_.reset();offer_.reset();spent_=0;misses_=0;refused_at_=0;last_block_.clear();
    }
    TickResult drive_mover(GameIo& io){
        const auto r=mover_.tick(io);
        if(r==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
        if(mover_.status().busy)return TickResult::working;
        moving_=false;
        if(!mover_.arrived()&&!mover_.status().reason.empty())block(mover_.status().reason);
        return TickResult::working;
    }
    // Hết hạn chờ mà phiên còn sống (KiemTheMobile#283): đóng chưa rõ, bộ não đối chiếu (judge_live: mở cửa hàng không có tài sản;
    // mua thì theo túi và tiền). Nhịp sau đếm lại túi rồi mới mở lại cửa hàng, nên hàng tới muộn được tính; muộn hơn nữa thì dư
    // nhiều nhất một lượt mua, trong trần buy_max_spend. Hai lần liên tiếp thì bỏ mục tiêu, trả idle cho bên gọi quyết định.
    TickResult expire(GameIo& io){
        const auto p=*pending_;
        if(!unresolved(io.finish,"server postcondition timed out; no replay")){fail("journal update rejected");return TickResult::failed;}
        if(p.buy&&purchase_detail::bag_count(*io.view.server_state,offer_->item)>=p.buy->before_count+p.buy->count)spent_+=p.buy->cost;
        pending_.reset();dialogs_.reset();verified_.reset();next_selection_.reset();
        next_=io.now_ms+ms("decision_ms");
        std::cout<<"main-supply=TIMEOUT kind="<<label(p.kind)<<" npc="<<offer_->npc<<"\n"<<std::flush;
        if(++misses_<max_misses)return TickResult::working;
        finish_goal(io);block("shop did not answer");return TickResult::idle;
    }
    // Không đủ điều kiện mua thì chờ reply_ms, phòng khi túi hoặc tiền chưa kịp cập nhật, rồi trả việc cho bên gọi. Giữ mục tiêu mãi thì
    // bộ não coi là đang bận, Outfitter không được lượt bán đồ thừa và bot đứng im (175, 27/12/2026: túi đầy khi mua thuốc).
    TickResult refuse(GameIo& io,const std::string& why){
        block("shop purchase precondition: "+why);
        if(!refused_at_)refused_at_=io.now_ms;
        if(io.now_ms-refused_at_<ms("reply_ms"))return TickResult::working;
        const auto item=offer_->item;
        finish_goal(io);reason_="shop purchase precondition: "+why;
        full_=purchase_detail::free_slots(*io.view.server_state)<1;
        std::cout<<"main-supply=GIVE-UP item="<<item<<" reason="<<why<<"\n"<<std::flush;
        return TickResult::idle;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        if(view.session.connection_generation!=p.request.session.connection_generation){
            fail("unexpected generation change; no replay");return TickResult::failed;
        }
        const auto& sel=offer_->selections;
        bool proof=false;
        switch(p.kind){
        case Kind::open:
        case Kind::select: {
            const std::size_t next=p.kind==Kind::open?0:p.selection+1;
            if(next<sel.size()){
                const auto* m=dialogs_.fresh(p.serial,p.actor,view.session);
                proof=m&&m->npc==offer_->npc&&m->labels.contains(lua_choice(sel[next]));
                if(proof)next_selection_=next;
            }else{
                proof=p.tab_received&&live_offer(*offer_,world.shop);
                if(proof){verified_=view.session.connection_generation;next_selection_.reset();}
            }
            break;
        }
        case Kind::buy:
            if(role.number(12)!=offer_->map||!p.buy){(void)unresolved(io.finish);fail("purchase authority changed");return TickResult::failed;}
            proof=purchased(*p.buy,view);
            break;
        }
        if(!proof){
            if(now<p.request.deadline_monotonic_ms)return TickResult::working;
            return expire(io);
        }
        auto evidence=std::string("server ")+label(p.kind)+" task="+task()+";map="+std::to_string(role.number(12))+
            ";npc="+std::to_string(offer_->npc)+";shop="+std::to_string(offer_->shop)+";config="+data_->source_sha();
        if(p.buy)evidence+=";offer="+std::to_string(p.buy->offer.offer)+";item="+std::to_string(p.buy->offer.item)+
            ";quantity="+std::to_string(p.buy->count)+";cost="+std::to_string(p.buy->cost)+";currency="+p.buy->offer.currency;
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        const bool bought=p.kind==Kind::buy;
        if(bought){
            spent_+=p.buy->cost;
            std::cout<<"main-supply=BOUGHT item="<<p.buy->offer.item<<" offer="<<p.buy->offer.offer<<" shop="<<p.buy->offer.shop
                     <<" npc="<<p.buy->offer.npc<<" count="<<p.buy->count<<" spent="<<p.buy->cost<<" currency="<<p.buy->offer.currency
                     <<" task="<<task()<<"\n"<<std::flush;
        }
        pending_.reset();misses_=0;next_=now+ms("decision_ms");last_block_.clear();
        if(bought&&purchase_detail::bag_count(world,offer_->item)>=goal_->count){finish_goal(io);return TickResult::done;}
        return TickResult::working;
    }
public:
    ShopBuyer(std::shared_ptr<const contracts::GameData> data,Mover& mover)
        :mover_(mover),data_(std::move(data)){
        if(!data_)fail("buyer requires loaded game data");
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{config_=std::move(config);}
    bool buy(const PurchaseGoal& goal)override{
        if(failed_||!config_||goal.count<=0||goal.offer.item<=0)return false;
        auto offer=choose(goal);
        if(!offer){block("no shop offer for item "+std::to_string(goal.offer.item));return false;}
        if(goal_&&offer_&&offer_->offer==offer->offer&&offer_->shop==offer->shop&&offer_->npc==offer->npc&&goal_->count==goal.count){
            goal_->why=goal.why;return true;
        }
        if(pending_)return false;
        const auto held=bag_.contains(goal.offer.item)?bag_.at(goal.offer.item):0;
        // Lần đầu vẫn đi: tới thôn, thành thì Outfitter bán được đồ thừa. Đã về mà túi vẫn đầy thì ở lại làm việc khác tới khi có ô trống
        // (175, 29/12/2026: ktt521c663 cứ hai phút lại về tiệm rồi tay không quay ra).
        if(full_&&held<goal.count){block("bag still full, not walking to the shop for item "+std::to_string(goal.offer.item));return false;}
        std::int64_t limit=config_->integer("buy_max_spend");if(goal.max_spend>0)limit=std::min<std::int64_t>(limit,goal.max_spend);
        if(held<goal.count&&shop_cost(offer->price,offer->discount,goal.count-held)>limit){
            block("spending limit for item "+std::to_string(goal.offer.item));return false;
        }
        if(offer_&&(offer_->npc!=offer->npc||offer_->shop!=offer->shop)){verified_.reset();next_selection_.reset();}
        goal_=goal;offer_=*offer;spent_=0;misses_=0;refused_at_=0;last_block_.clear();
        return true;
    }
    [[nodiscard]] int count_in_bag(int item)const override{
        auto it=bag_.find(item);return it==bag_.end()?0:int(std::min<std::int64_t>(it->second,INT32_MAX));
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        rebind(io);
        if(io.view.fresh_for(io.view.session))remember(io.view);
        if(pending_)return tick_pending(io);
        if(moving_)return drive_mover(io);
        if(!goal_||!offer_)return TickResult::idle;
        const auto& view=io.view;const auto now=io.now_ms;
        if(now<next_)return TickResult::working;
        next_=now+ms("decision_ms");
        if(!io.budget.can_dispatch(view)||!io.start||!io.finish){block("authority/policy unavailable");return TickResult::working;}
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const auto me=here(world);
        if(count_in_bag(offer_->item)>=goal_->count){finish_goal(io);return TickResult::done;}
        auto at=spot(*data_,offer_->npc,offer_->map,me);
        if(!at){block("shop NPC "+std::to_string(offer_->npc)+" missing on map "+std::to_string(offer_->map));return TickResult::working;}
        if(map!=offer_->map||(me-*at).length()>arrival()){
            if(!mover_.go({offer_->map,{int(at->x),int(at->y)},0,"task="+task()+" npc="+std::to_string(offer_->npc)})){
                block("target NPC not reachable through verified level-eligible gates");return TickResult::working;
            }
            moving_=true;return drive_mover(io);
        }
        const auto who=actor(world,offer_->npc,*at,arrival());
        if(who<0){block("shop NPC not observed near its config spot");return TickResult::working;}
        if(!guard_.ready(now)){block("waiting for post-login bag rewrite before click");return TickResult::working;}
        Pending p;p.actor=who;p.serial=dialogs_.serial;
        std::optional<ktmcore::serialization::Frame> packet;
        const bool tab=verified_&&*verified_==view.session.connection_generation&&live_offer(*offer_,world.shop);
        std::string why;
        if(tab){
            p.kind=Kind::buy;
            p.request={view.session,"economy.buy",intent(io,"buy",sequence_,"buy-item"),now+ms("reply_ms"),true};
            p.buy=plan_purchase(*offer_,view,p.request,goal_->count,batch(),cap(),&why);
            if(!p.buy)return refuse(io,why);
            refused_at_=0;
            packet=ktmcore::serialization::Frame{p.buy->packet.opcode,p.buy->packet.body};
        }else{
            const auto& sel=offer_->selections;
            const auto* m=dialogs_.menu?&*dialogs_.menu:nullptr;
            if(next_selection_&&*next_selection_<sel.size()&&m&&m->actor==who&&m->npc==offer_->npc&&!m->select_reward&&
               contracts::same_authority(m->session,view.session)&&m->labels.contains(lua_choice(sel[*next_selection_]))){
                packet=world.dialog_reply(io.schema,{m->conversation,who,{}},lua_choice(sel[*next_selection_]),-1);
                if(!packet){block("core rejected shop selection");return TickResult::working;}
                p.kind=Kind::select;p.selection=*next_selection_;
            }else p.kind=Kind::open;
            io.receiver.world.shop.close();verified_.reset();
            p.request={view.session,std::string("economy.")+label(p.kind),intent(io,"buy",sequence_,label(p.kind)),now+ms("reply_ms"),true};
        }
        auto before="task="+task()+";map="+std::to_string(map)+";actor="+std::to_string(who)+";npc="+std::to_string(offer_->npc)+
            ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14));
        if(p.buy)before+=";shop="+std::to_string(p.buy->offer.shop)+";offer="+std::to_string(p.buy->offer.offer)+
            ";item="+std::to_string(p.buy->offer.item)+";before-count="+std::to_string(p.buy->before_count)+
            ";before-balance="+std::to_string(p.buy->before_balance)+";quantity="+std::to_string(p.buy->count)+
            ";cost="+std::to_string(p.buy->cost)+";money-type="+std::to_string(p.buy->money);
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        const auto kind=p.kind;
        pending_=std::move(p);
        bool ok=false;
        if(packet)ok=io.send(packet->command,packet->body);
        else ok=ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,who},io.send)==ktmcore::session::ActionResult::sent;
        if(!ok){(void)unresolved(io.finish);fail("send failed; no replay");return TickResult::failed;}
        std::cout<<"main-supply=QUEUED task="<<task()<<" kind="<<label(kind)<<" npc="<<offer_->npc<<"\n"<<std::flush;
        return TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const int cmd=frame.command;
        // Túi đồ theo server ở mọi gói, không chỉ lúc Buyer đang tick: buy() kiểm trần chi tiêu bằng số món đang có.
        // Chỉ cập nhật trong tick thì sau đăng nhập (túi rỗng trong Buyer) hoặc sau khi ăn bớt, buy() tính thiếu món
        // nhiều hơn thực tế và từ chối "spending limit" mãi tới khi hết sạch thức ăn.
        if(io.view.server_state&&io.view.fresh_for(io.view.session))remember(io.view);
        guard_.observe(cmd,ev,io.now_ms);
        dialogs_.observe(cmd,ev,io);
        if(pending_&&contracts::same_authority(pending_->request.session,io.view.session)&&io.view.server_state){
            if(pending_->kind!=Kind::buy&&cmd==50032&&!io.view.server_state->shop.tab().empty())pending_->tab_received=true;
            if(pending_->kind==Kind::buy&&pending_->buy&&ev.shop_purchase&&ev.shop_purchase->offer==pending_->buy->offer.offer)
                pending_->buy->receipt=ev.shop_purchase;
        }
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        bound_={};
        if(pending_){(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
    }
    [[nodiscard]] CapabilityStatus status()const override{return {bool(pending_)||moving_,reason_};}
};
} // namespace

std::unique_ptr<Buyer> make_buyer(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<ShopBuyer>(std::move(data),ports.mover);
}
} // namespace ktmbot::gameplay::economy
