// make_crafter (B4): chế đồ bằng kỹ năng sống tới khi túi có đủ vật phẩm. Công thức tra GameData::recipes() qua
// plan_craft với cấp kỹ năng sống server báo (RoleData 56, cập nhật theo 50057); nguyên liệu thiếu mua qua Buyer.
// Mỗi bước gửi 50058 "<recipe>" (ktmcore PlayAction::craft), chờ 50059 rồi lập lại kế hoạch. Không cần NPC
// (KT_TCPHandler_Crafting.cs:34).
#include "session.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <iostream>

namespace ktmbot::gameplay::economy {
namespace {
using namespace detail;
namespace c=ktmbot::contracts;

class SkillCrafter final : public Crafter {
    struct Pending {
        c::ProtocolRequest request;
        int recipe=0,skill=0;
        std::optional<bool> accepted;   // 50059: "-1" từ chối, còn lại là kết quả
    };
    Buyer& buyer_;
    std::shared_ptr<const c::GameData> data_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const c::BehaviorConfig> config_;
    std::uint64_t ms(std::string_view k)const{return std::uint64_t(config_->integer(k));}
    float arrival()const{return float(config_->integer("arrival_tolerance"));}
    std::optional<CraftGoal> goal_;
    std::optional<Pending> pending_;
    std::map<int,std::int64_t> bag_;
    std::map<int,int> skills_;
    BagGuard guard_;
    std::uint64_t sequence_=0,next_=0;
    c::SessionIdentity bound_;
    bool buying_=false,failed_=false;
    unsigned misses_=0;                           // số bước liên tiếp server im lặng
    std::string reason_,last_block_;

    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-craft=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-craft=FAIL reason="<<why<<"\n"<<std::flush;}
    TickResult give_up(const std::string& why){
        block(why);goal_.reset();return TickResult::failed;
    }
    // Server im lặng (KiemTheMobile#283): giữ mục tiêu, nhịp sau lập lại kế hoạch từ túi server báo. Lần đầu làm lại ngay, vẫn im lặng thì
    // mỗi lần nghỉ thêm một reply_ms.
    TickResult try_later(const GameIo& io,const std::string& why){
        block(why);next_=io.now_ms+ms("decision_ms")+misses_++*ms("reply_ms");
        return TickResult::working;
    }
    bool close(const c::FinishIntent& finish,c::RequestPhase phase,const std::string& why){
        if(!pending_||!finish)return false;
        return finish({pending_->request,phase,phase!=c::RequestPhase::indeterminate,false},pending_->request.session,why,false);
    }
    void refresh(const GameIo& io){
        if(!io.view.fresh_for(io.view.session))return;
        if(!c::same_authority(bound_,io.view.session)){bound_=io.view.session;guard_.bind(io.now_ms);}
        const auto& w=*io.view.server_state;
        bag_=counts(bag(w));skills_=life_skills(w);
    }
    // trade_money: bound chỉ mua nguyên liệu bằng bạc khóa; bound_then_silver cho cả bạc thường.
    bool trade_silver()const{return config_->choice("trade_money")=="bound_then_silver";}
    // Món cần mua trước: món thiếu đầu tiên có trong offers().
    std::optional<PurchaseGoal> purchase(const CraftPlan& plan)const{
        for(const auto& m:plan.missing){
            auto o=cheapest_offer(*data_,m.item,trade_silver());
            if(!o)return std::nullopt;
            const auto have=bag_.contains(m.item)?bag_.at(m.item):0;
            return PurchaseGoal{*o,int(std::min<std::int64_t>(have+m.count,INT32_MAX)),0,trade_silver(),
                                "craft item="+std::to_string(goal_?goal_->item:0)+" material="+std::to_string(m.item)};
        }
        return std::nullopt;
    }
    TickResult drive_buyer(GameIo& io){
        const auto r=buyer_.tick(io);
        if(r==TickResult::failed){fail("purchase: "+buyer_.status().reason);return TickResult::failed;}
        if(r==TickResult::working||buyer_.status().busy)return TickResult::working;
        buying_=false;
        if(r!=TickResult::done)return try_later(io,"material purchase not completed: "+buyer_.status().reason);
        return TickResult::working;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto now=io.now_ms;
        if(io.view.session.connection_generation!=p.request.session.connection_generation){
            (void)close(io.finish,c::RequestPhase::indeterminate,"generation changed");pending_.reset();
            return give_up("connection changed while crafting");
        }
        if(!p.accepted){
            if(now<p.request.deadline_monotonic_ms)return TickResult::working;
            // Bộ não đối chiếu theo sản phẩm trong túi (judge_live). Chế xong mà mất 50059 thì túi đã đủ, không chế lại; muộn
            // hơn cả hạn chờ thì dư nhiều nhất một lượt chế.
            const auto recipe=p.recipe;
            if(!close(io.finish,c::RequestPhase::indeterminate,"craft result timed out; no replay")){fail("journal update rejected");return TickResult::failed;}
            pending_.reset();
            return try_later(io,"server did not finish recipe "+std::to_string(recipe));
        }
        if(!*p.accepted){
            (void)close(io.finish,c::RequestPhase::rejected,"server craft rejected recipe="+std::to_string(p.recipe));
            const auto recipe=p.recipe;pending_.reset();
            return give_up("server rejected recipe "+std::to_string(recipe));
        }
        const auto evidence="server craft recipe="+std::to_string(p.recipe)+";skill="+std::to_string(p.skill)+
            ";config="+data_->source_sha();
        if(!io.finish({p.request,c::RequestPhase::confirmed,true,true},io.view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-craft=CRAFTED recipe="<<p.recipe<<" item="<<(goal_?goal_->item:0)<<"\n"<<std::flush;
        pending_.reset();misses_=0;
        // Vật phẩm tạo ra tới sau 50059 (130): chờ một nhịp quyết định rồi mới lập lại kế hoạch.
        next_=now+ms("decision_ms");
        return TickResult::working;
    }
public:
    SkillCrafter(std::shared_ptr<const c::GameData> data,CrafterPorts ports)
        :buyer_(ports.buyer),data_(std::move(data)){
        if(!data_)fail("crafter requires loaded game data");
    }
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> config)override{config_=std::move(config);}
    bool craft(const CraftGoal& goal)override{
        if(failed_||!config_||goal.item<=0||goal.count<=0)return false;
        if(goal_&&goal_->item==goal.item&&goal_->count==goal.count){goal_->why=goal.why;return true;}
        if(pending_||buying_){block("crafter busy");return false;}
        const auto plan=plan_craft(*data_,goal.item,goal.count,skills_,bag_,config_->flag("craft_allow_cost"));
        if(!plan.feasible&&plan.missing.empty()){block("no recipe for item "+std::to_string(goal.item)+" at current life skill level");return false;}
        for(const auto& m:plan.missing)if(!cheapest_offer(*data_,m.item,trade_silver())){
            block("material "+std::to_string(m.item)+" neither craftable nor sold");return false;
        }
        goal_=goal;misses_=0;last_block_.clear();reason_.clear();
        return true;
    }
    [[nodiscard]] int count_in_bag(int item)const override{
        auto it=bag_.find(item);return it==bag_.end()?0:int(std::min<std::int64_t>(it->second,INT32_MAX));
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        refresh(io);
        if(pending_)return tick_pending(io);
        if(buying_)return drive_buyer(io);
        if(!goal_)return TickResult::idle;
        const auto now=io.now_ms;
        if(now<next_)return TickResult::working;
        next_=now+ms("decision_ms");
        if(count_in_bag(goal_->item)>=goal_->count){
            std::cout<<"main-craft=DONE item="<<goal_->item<<" count="<<count_in_bag(goal_->item)<<"\n"<<std::flush;
            goal_.reset();last_block_.clear();return TickResult::done;
        }
        if(!io.budget.can_dispatch(io.view)||!io.start||!io.finish){block("authority/policy unavailable");return TickResult::working;}
        const auto plan=plan_craft(*data_,goal_->item,goal_->count,skills_,bag_,config_->flag("craft_allow_cost"));
        if(!plan.missing.empty()){
            auto goal=purchase(plan);
            if(!goal)return give_up("material not sold by any shop");
            if(!buyer_.buy(*goal))return give_up("buyer refused material "+std::to_string(goal->offer.item));
            buying_=true;
            std::cout<<"main-craft=BUY item="<<goal->offer.item<<" count="<<goal->count<<"\n"<<std::flush;
            return drive_buyer(io);
        }
        if(!plan.feasible||plan.steps.empty())return give_up("no recipe for item "+std::to_string(goal_->item));
        if(!guard_.ready(now)){block("waiting for post-login bag rewrite before craft");return TickResult::working;}
        const auto& first=plan.steps.front();
        int skill=0;std::int64_t make_ms=0;
        std::string materials;
        for(const auto& r:data_->recipes())if(r.id==first.recipe){
            skill=r.skill;make_ms=r.make_ms;
            for(const auto& m:r.materials)materials+=(materials.empty()?"":"|")+std::to_string(m.item)+"*"+std::to_string(count_in_bag(m.item));
        }
        Pending p;p.recipe=first.recipe;p.skill=skill;
        p.request={io.view.session,"economy.craft",intent(io,sequence_,"craft"),now+std::uint64_t(std::max<std::int64_t>(make_ms,0))+ms("reply_ms"),true};
        const auto before="recipe="+std::to_string(first.recipe)+";item="+std::to_string(goal_->item)+";have="+
            std::to_string(count_in_bag(goal_->item))+";want="+std::to_string(goal_->count)+
            ";materials="+materials;
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        pending_=std::move(p);
        ktmcore::session::PlayAction action{ktmcore::session::PlayAction::Kind::craft,first.recipe};
        if(skill>0)action.profession=skill;
        if(ktmcore::session::perform(io.receiver,io.schema,action,io.send)!=ktmcore::session::ActionResult::sent){
            (void)close(io.finish,c::RequestPhase::indeterminate,"send failed; no replay");fail("send failed; no replay");return TickResult::failed;
        }
        std::cout<<"main-craft=QUEUED recipe="<<first.recipe<<" item="<<goal_->item<<"\n"<<std::flush;
        return TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        // Chính tuyến gọi craft() khi Crafter chưa được tick (ca chạy thật nhiệm vụ 144: phần thưởng 2384 của nhiệm vụ
        // 143 đã vào túi nhưng craft() xét túi cũ nên báo "material 2384 neither craftable nor sold" mãi). Cập nhật
        // túi và kỹ năng sống ở mọi gói để craft() quyết theo snapshot server mới nhất.
        refresh(io);
        guard_.observe(frame.command,ev,io.now_ms);
        if(frame.command!=50059||!pending_||!c::same_authority(pending_->request.session,io.view.session))return;
        const std::string text(frame.body.begin(),frame.body.end());
        pending_->accepted=text.rfind("-1",0)!=0;
    }
    void interrupted(const c::FinishIntent& finish)override{
        bound_={};
        if(pending_){(void)close(finish,c::RequestPhase::indeterminate,"connection lost; no replay");pending_.reset();}
    }
    [[nodiscard]] CapabilityStatus status()const override{return {bool(pending_)||buying_,reason_};}
};
} // namespace

std::unique_ptr<Crafter> make_crafter(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                      CrafterPorts ports){
    return std::make_unique<SkillCrafter>(std::move(data),ports);
}
} // namespace ktmbot::gameplay::economy
