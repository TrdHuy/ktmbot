// make_buyer: mua ở NPC bán hàng theo luật cửa hàng đã duyệt. Chép nhánh mua của src/worker/main_quest.hpp
// (Kind::shop_open, Kind::shop_select, Kind::buy_item, chờ túi được ghi lại sau đăng nhập) và phần đọc
// quest-shop.txt / food-shop.txt của QuestResources::load. Đi tới NPC qua Mover; vị trí NPC lấy từ GameData.
#include "contract/economy.hpp"
#include "policy_values.hpp"
#include "quest_purchase.hpp"
#include <ktmcore/gameplay/motion.hpp>
#include <ktmcore/session/batch.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>

namespace ktmbot::gameplay::economy {
namespace {
namespace geo=ktmcore::gameplay;
using purchase_detail::number;

// Hội thoại NPC đang mở (chép phần gói 50005/50030/50033 của quest::Observed).
struct Menu {
    std::int64_t conversation=-1,actor=-1;
    int npc=-1;
    bool select_reward=false;
    std::map<std::int64_t,std::string> labels;
    std::uint64_t serial=0;
    contracts::SessionIdentity session;
};

std::vector<QuestShopRule> parse_rules(const std::string& data,bool food,std::string& error){
    std::vector<QuestShopRule> out;
    std::istringstream rules(data);QuestShopRule rule;
    auto read=[&]{
        if(food)return bool(rules>>rule.map>>rule.npc>>rule.item>>rule.offer>>rule.tab>>rule.choice>>rule.price>>rule.max_spend>>rule.currency>>rule.config_sha>>std::quoted(rule.choice_label));
        return bool(rules>>rule.map>>rule.npc>>rule.item>>rule.offer>>rule.tab>>rule.choice>>rule.price>>rule.max_spend>>rule.config_sha>>std::quoted(rule.choice_label));
    };
    while(read()){
        if(!rule.valid()||out.size()>=1024){error=food?"invalid food shop rule":"invalid quest shop rule";return {};}
        for(const auto& o:out)if(o.map==rule.map&&o.npc==rule.npc&&o.item==rule.item&&o.currency==rule.currency){
            error=food?"duplicate food shop rule":"invalid quest shop rule";return {};}
        out.push_back(rule);rule=QuestShopRule{};
    }
    if(!rules.eof()||out.empty()){error=food?"invalid food shop index":"invalid quest shop index";return {};}
    return out;
}

class ShopBuyer final : public Buyer {
    enum class Kind {open,select,buy};
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind=Kind::open;
        std::int64_t actor=-1;
        std::uint64_t serial=0;
        int map=0;
        bool tab_received=false;
        std::optional<QuestPurchase> buy;
    };
    Mover& mover_;
    std::shared_ptr<const contracts::GameData> data_;
    policy::Bounded limits_;
    std::vector<QuestShopRule> rules_;
    std::optional<PurchaseGoal> goal_;
    std::optional<QuestShopRule> rule_;
    std::optional<Pending> pending_;
    std::optional<Menu> menu_;
    std::uint64_t serial_=0,sequence_=0,next_=0;
    std::optional<std::pair<int,std::uint64_t>> verified_;   // tab, thế hệ kết nối
    std::map<int,std::int64_t> bag_;
    // GameServer ghi lại cả túi (237) 10 giây sau đăng nhập và khóa click 500 ms ngay sau đó.
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000,bag_rewrite_click_lock_ms=500;
    std::uint64_t bag_bound_at_=0,bag_rewritten_at_=0;
    bool bag_rewritten_=false;
    contracts::SessionIdentity bound_;
    bool moving_=false,failed_=false;
    std::string reason_,last_block_;

    bool click_lock_over(std::uint64_t now)const{
        return !bag_rewritten_||(now>=bag_rewritten_at_&&now-bag_rewritten_at_>=bag_rewrite_click_lock_ms);
    }
    bool bag_settled(std::uint64_t now)const{
        return bag_rewritten_||!bag_bound_at_||now<bag_bound_at_||now-bag_bound_at_<bag_rewrite_guard_ms||
            now-bag_bound_at_>=bag_rewrite_overdue_ms;
    }
    bool supply()const{return goal_&&goal_->why.find("supply")!=std::string::npos;}
    std::string task()const{
        if(!goal_)return "0";
        const auto& why=goal_->why;const auto at=why.find("task=");
        if(at==std::string::npos)return "0";
        return why.substr(at+5,why.find(' ',at)==std::string::npos?std::string::npos:why.find(' ',at)-at-5);
    }
    static const char* label(Kind k){return k==Kind::open?"shop-open":k==Kind::select?"shop-select":"buy-item";}
    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    bool unresolved(const contracts::FinishIntent& finish,std::string reason="mainline lost receipt; no replay"){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},pending_->request.session,reason,false);
    }
    std::string intent(const GameIo& io,const char* op){
        return std::string("main-")+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;
    }
    void rebind(const GameIo& io){
        if(!io.view.fresh_for(io.view.session)||contracts::same_authority(bound_,io.view.session))return;
        bound_=io.view.session;menu_.reset();verified_.reset();
        bag_bound_at_=io.now_ms?io.now_ms:1;bag_rewritten_=false;bag_rewritten_at_=0;
        for(const auto& r:rules_)io.receiver.world.items.insert(r.item);
    }
    void refresh_bag(const ktmcore::session::World& world){
        bag_.clear();
        for(const auto& row:world.goods.storage.rows(0))if(number(row,7)==0)bag_[int(number(row,2))]+=number(row,9);
    }
    const QuestShopRule* find_rule(const contracts::ShopOffer& offer,int currency)const{
        for(const auto& r:rules_)if((offer.map<=0||r.map==offer.map)&&r.npc==offer.npc&&r.item==offer.item&&r.currency==currency&&
                                    (offer.offer<=0||r.offer==offer.offer))return &r;
        return nullptr;
    }
    std::optional<geo::Position> landmark(int map,geo::Position here)const{
        std::optional<geo::Position> best;float distance=std::numeric_limits<float>::max();
        for(const auto& n:data_->npcs(rule_->npc))if(n.map==map&&n.npc==rule_->npc){
            const geo::Position p{float(n.at.x),float(n.at.y)};
            if(auto d=(p-here).length();d<distance){best=p;distance=d;}
        }
        return best;
    }
    TickResult drive_mover(GameIo& io){
        const auto r=mover_.tick(io);
        if(r==TickResult::reload)return r;
        if(r==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
        if(mover_.status().busy)return TickResult::working;
        moving_=false;
        if(!mover_.arrived()&&!mover_.status().reason.empty())block(mover_.status().reason);
        return TickResult::working;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& world=*view.server_state;const auto& role=world.character.role;const int map=int(role.number(12));
        if(view.session.connection_generation!=p.request.session.connection_generation){
            fail("unexpected generation change; no replay");return TickResult::failed;
        }
        bool proof=false;
        const bool new_menu=menu_&&menu_->serial>p.serial&&menu_->actor==p.actor&&menu_->npc==rule_->npc&&!menu_->select_reward;
        switch(p.kind){
        case Kind::open:
            if(new_menu){auto it=menu_->labels.find(rule_->choice);proof=it!=menu_->labels.end()&&it->second==rule_->choice_label;}
            break;
        case Kind::select:
            proof=p.tab_received&&reviewed_offer(*rule_,world.shop);
            if(proof)verified_=std::pair{rule_->tab,view.session.connection_generation};
            break;
        case Kind::buy:
            if(map!=p.map||!p.buy){(void)unresolved(io.finish);fail("purchase authority changed");return TickResult::failed;}
            proof=purchased(*p.buy,view,now);
            if(proof&&supply())std::cout<<"main-supply=BOUGHT item="<<p.buy->rule.item<<" count="<<p.buy->count
                <<(p.buy->rule.currency?" silver=":" bound-silver=")<<p.buy->before_balance-p.buy->count*p.buy->rule.price<<"\n"<<std::flush;
            if(proof){io.receiver.world.shop.close();verified_.reset();}
            break;
        }
        if(!proof){
            if(now>=p.request.deadline_monotonic_ms){(void)unresolved(io.finish);fail("server postcondition timed out; no replay");return TickResult::failed;}
            return TickResult::working;
        }
        auto evidence=std::string("server ")+label(p.kind)+" task="+task()+";map="+std::to_string(map)+
            ";xp="+std::to_string(role.number(9))+";level="+std::to_string(role.number(5));
        if(p.buy)evidence+=";offer="+std::to_string(p.buy->rule.offer)+";item="+std::to_string(p.buy->rule.item)+
            ";quantity="+std::to_string(p.buy->count)+";cost="+std::to_string(p.buy->count*p.buy->rule.price)+
            ";currency="+std::to_string(p.buy->rule.currency)+";supply="+std::to_string(supply())+";server-purchase-ack=0";
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<task()<<" kind="<<label(p.kind)<<" generation="
                 <<view.session.connection_generation<<"\n"<<std::flush;
        const bool bought=p.kind==Kind::buy;
        pending_.reset();next_=now+limits_.decision_ms;last_block_.clear();
        if(bought){goal_.reset();rule_.reset();return TickResult::done;}
        return TickResult::working;
    }
public:
    ShopBuyer(const PolicyValues& values,std::shared_ptr<const contracts::GameData> data,Mover& mover)
        :mover_(mover),data_(std::move(data)){
        std::string error;
        auto v=policy::bounded_quest_policy(values,error);
        if(!v){fail(error);return;}
        limits_=*v;
        for(auto [key,food]:{std::pair{"quest-shop",false},std::pair{"food-shop",true}})
            if(const auto* text=policy::text(values,key)){
                auto rules=parse_rules(*text,food,error);
                if(rules.empty()){fail(error);return;}
                for(auto& r:rules)rules_.push_back(std::move(r));
            }
        if(!data_)fail("main quest requires loaded game data");
    }
    bool buy(const PurchaseGoal& goal)override{
        if(failed_)return false;
        const int currency=goal.offer.currency=="silver"?1:0;
        const auto* rule=find_rule(goal.offer,currency);
        if(!rule&&goal.allow_silver&&currency==0)rule=find_rule(goal.offer,1);
        if(!rule||goal.count<=0)return false;
        if(goal_&&rule_&&rule_->offer==rule->offer&&rule_->currency==rule->currency&&goal_->count==goal.count){goal_->why=goal.why;return true;}
        if(pending_)return false;
        goal_=goal;rule_=*rule;
        // Luật đã duyệt giữ giới hạn chi; mua tiếp tế được nâng tới đúng chi phí của lần mua (như supply_need).
        if(goal.max_spend>0)rule_->max_spend=std::max<std::int64_t>(rule_->max_spend,goal.max_spend);
        last_block_.clear();return true;
    }
    [[nodiscard]] int count_in_bag(int item)const override{
        auto it=bag_.find(item);return it==bag_.end()?0:int(std::min<std::int64_t>(it->second,INT32_MAX));
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        rebind(io);
        if(io.view.fresh_for(io.view.session))refresh_bag(*io.view.server_state);
        if(pending_)return tick_pending(io);
        if(moving_)return drive_mover(io);
        if(!goal_||!rule_)return TickResult::idle;
        const auto& view=io.view;const auto now=io.now_ms;
        if(now<next_)return TickResult::working;
        next_=now+limits_.decision_ms;
        if(!io.budget.can_dispatch(view)||!io.start||!io.finish){block("authority/policy unavailable");return TickResult::working;}
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        if(count_in_bag(rule_->item)>=goal_->count){goal_.reset();rule_.reset();return TickResult::done;}
        auto spot=landmark(rule_->map,here);
        if(!spot){block("no reviewed shop rule or observed shop NPC");return TickResult::working;}
        if(map!=rule_->map||(here-*spot).length()>limits_.arrival_tolerance){
            if(!mover_.go({rule_->map,{int(spot->x),int(spot->y)},0,"task="+task()+" npc="+std::to_string(rule_->npc)})){
                block("target NPC not reachable through verified level-eligible gates");return TickResult::working;
            }
            moving_=true;return drive_mover(io);
        }
        std::int64_t actor=-1;float best=std::numeric_limits<float>::max();
        for(const auto& [id,npc]:world.population.residents)
            if(npc&&npc->number(2)==rule_->npc){
                geo::Position p{float(npc->number(5)),float(npc->number(6))};
                auto d=(here-p).length();if(d<best&&(*spot-p).length()<=limits_.arrival_tolerance){best=d;actor=id;}
            }
        if(actor<0){block("no reviewed shop rule or observed shop NPC");return TickResult::working;}
        if(!bag_settled(now)||!click_lock_over(now)){block("waiting for post-login bag rewrite before click");return TickResult::working;}
        Pending p;p.actor=actor;p.map=map;p.serial=serial_;
        std::optional<ktmcore::serialization::Frame> packet;
        const bool tab=verified_&&*verified_==std::pair{rule_->tab,view.session.connection_generation}&&reviewed_offer(*rule_,world.shop);
        if(tab){
            p.kind=Kind::buy;
            p.request={view.session,supply()?"main.supply.buy-food":"main.quest.buy-item",intent(io,"buy-item"),now+limits_.reply_ms,true};
            p.buy=plan_quest_purchase(*rule_,view,p.request,goal_->count,now);
            if(!p.buy){block("shop quote or inventory/budget precondition not verified");return TickResult::working;}
            packet=ktmcore::serialization::Frame{p.buy->packet.opcode,p.buy->packet.body};
        }else{
            auto choice=menu_?menu_->labels.find(rule_->choice):std::map<std::int64_t,std::string>::const_iterator{};
            if(menu_&&contracts::same_authority(menu_->session,view.session)&&menu_->actor==actor&&menu_->npc==rule_->npc&&
               !menu_->select_reward&&choice!=menu_->labels.end()&&choice->second==rule_->choice_label){
                packet=world.dialog_reply(io.schema,{menu_->conversation,actor,{}},rule_->choice,-1);
                if(!packet){block("core rejected shop selection");return TickResult::working;}
                io.receiver.world.shop.close();verified_.reset();p.kind=Kind::select;
            }else{io.receiver.world.shop.close();verified_.reset();p.kind=Kind::open;}
            p.request={view.session,std::string("main.quest.")+label(p.kind),intent(io,label(p.kind)),now+limits_.reply_ms,true};
        }
        auto before="task="+task()+";map="+std::to_string(map)+";actor="+std::to_string(actor)+
            ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(spot->x))+";target-y="+std::to_string(int(spot->y));
        if(p.buy)before+=";shop="+std::to_string(p.buy->rule.tab)+";offer="+std::to_string(p.buy->rule.offer)+";item="+std::to_string(p.buy->rule.item)+
            ";before-count="+std::to_string(p.buy->before_count)+";before-bound-silver="+std::to_string(p.buy->before_balance)+
            ";quantity="+std::to_string(p.buy->count)+";cost="+std::to_string(p.buy->count*p.buy->rule.price);
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        const auto kind=p.kind;
        pending_=std::move(p);
        bool ok=false;
        if(packet)ok=io.send(packet->command,packet->body);
        else ok=ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,actor},io.send)==ktmcore::session::ActionResult::sent;
        if(!ok){(void)unresolved(io.finish);fail("send failed; no replay");return TickResult::failed;}
        std::cout<<"main-step=QUEUED task="<<task()<<" kind="<<label(kind)<<" npc="<<rule_->npc<<"\n"<<std::flush;
        return TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const int cmd=frame.command;
        if(cmd==237&&ev.goods.reload){bag_rewritten_=true;bag_rewritten_at_=io.now_ms;}
        if(cmd==50033||cmd==50030){menu_.reset();++serial_;}
        if(cmd==50005&&ev.dialog_row&&io.view.server_state){
            ++serial_;menu_.reset();
            const auto& row=*ev.dialog_row;
            auto actor=number(row,2,0),id=number(row,1);
            const auto& residents=io.view.server_state->population.residents;
            auto it=residents.find(actor);
            if(actor>=0&&id>=0&&it!=residents.end()&&it->second){
                const auto code=it->second->number(2);
                if(code>0&&code<=INT32_MAX){
                    Menu m;m.serial=serial_;m.session=io.view.session;m.conversation=id;m.actor=actor;m.npc=int(code);
                    for(const auto& [key,value]:row)if(key==4)if(const auto* options=std::get_if<purchase_detail::Object>(&value.data))
                        for(const auto& [k,v]:*options)if(auto label=std::get_if<std::string>(&v.data))m.labels.emplace(k,*label);
                    std::size_t rewards=0;
                    if(const auto* list=purchase_detail::list(row,5))rewards=list->size();
                    for(const auto& [key,value]:row)if(key==6)if(const auto* b=std::get_if<bool>(&value.data))m.select_reward=*b&&rewards>0;
                    menu_=std::move(m);
                }
            }
        }
        if(pending_&&contracts::same_authority(pending_->request.session,io.view.session)&&io.view.server_state){
            if(pending_->kind==Kind::select&&cmd==50032&&!io.view.server_state->shop.tab().empty())pending_->tab_received=true;
            if(pending_->kind==Kind::buy&&pending_->buy&&ev.shop_purchase&&ev.shop_purchase->offer==pending_->buy->rule.offer)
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

std::unique_ptr<Buyer> make_buyer(const PolicyValues& policy,std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<ShopBuyer>(policy,std::move(data),ports.mover);
}
} // namespace ktmbot::gameplay::economy
