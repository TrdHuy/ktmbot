// File lắp ráp của gameplay (architecture §8 quy tắc 8): dựng các module con qua contract của chúng,
// nối bằng giao diện trong ports.hpp, và cài make_brain. Bộ não: sống sót trước, rồi nhặt đồ,
// rồi tổ đội, gia tộc (B6), rồi đi theo đội trưởng (B6) thay cho Outfitter và hoạt động khi đang theo, không thì
// Outfitter (B4) khi có việc và hoạt động không bận, rồi hoạt động đứng đầu danh sách đang bật và sẵn sàng (chọn
// lại sau mỗi activity_check_ms của config hành vi).
#include "brain_impl.hpp"
#include "activities/contract/activities.hpp"
#include "build/contract/build.hpp"
#include "combat/contract/combat.hpp"
#include "economy/contract/economy.hpp"
#include "loot/contract/loot.hpp"
#include "movement/contract/movement.hpp"
#include "quest/contract/quest.hpp"
#include "social/contract/social.hpp"
#include "survival/contract/survival.hpp"
#include "../../libs/gametypes/src/contract/activity.hpp"
#include <algorithm>
#include <iostream>

namespace ktmbot::gameplay {
namespace brain_detail {

// Danh sách hoạt động đang bật, xếp theo activity_order rồi tới hoạt động không được nhắc (theo danh mục trong
// activity.hpp). Một hoạt động bật khi code chơi được (Activity::implemented) và khóa công tắc activity_<id> của schema
// là true; hoạt động chưa có công tắc trong schema thì chưa bật được.
std::vector<std::string> ranked_activities(const contracts::BehaviorConfig& config){
    std::vector<std::string> order=config.list("activity_order");
    for(const auto& a:contracts::activities)
        if(std::find(order.begin(),order.end(),a.id)==order.end())order.emplace_back(a.id);
    std::vector<std::string> out;
    for(auto& id:order){
        const auto known=std::find_if(contracts::activities.begin(),contracts::activities.end(),
            [&](const auto& a){return a.id==id;});
        if(known==contracts::activities.end()||!known->implemented)continue;
        const auto* toggle=config.schema().find("activity_"+id);
        if(toggle&&toggle->type==contracts::BehaviorType::boolean&&config.flag(toggle->key))out.push_back(std::move(id));
    }
    return out;
}

namespace {
// Nhịp click vật phẩm dùng chung của quest và survival (MainQuest::item_click_ready/note_item_click của đường cũ):
// khoảng cách = khóa item_click_ms của config hành vi, và chờ 500 ms sau khi server ghi lại cả túi (237; đồng bộ gói
// tin, ở lại code theo config/README.md mục "Ranh giới"). Chưa có config thì không click.
class SharedClicks final : public ClickClock {
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::uint64_t at_=0,not_before_=0,rewritten_at_=0;
    bool rewritten_=false;
    static constexpr std::uint64_t bag_rewrite_click_lock_ms=500;
    [[nodiscard]] std::uint64_t gap()const{return std::uint64_t(config_->integer("item_click_ms"));}
public:
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config){config_=std::move(config);}
    [[nodiscard]] bool ready(std::uint64_t now)const override{
        if(!config_)return false;
        if(rewritten_&&(now<rewritten_at_||now-rewritten_at_<bag_rewrite_click_lock_ms))return false;
        return now&&now>=at_&&now>=not_before_&&now<=UINT64_MAX-gap();
    }
    void note(std::uint64_t now)override{
        if(!config_)return;
        const auto g=gap();
        if(!now||now<at_||now>UINT64_MAX-g)return;
        at_=now;not_before_=std::max(not_before_,now+g);
    }
    void bag_rewritten(std::uint64_t now){rewritten_=true;rewritten_at_=now;}
    void session_bound(){rewritten_=false;rewritten_at_=0;}
};

class FailedBrain final : public contracts::Brain {
    std::string reason_;
public:
    explicit FailedBrain(std::string reason):reason_(std::move(reason)){std::cout<<"main-quest=FAIL reason="<<reason_<<"\n"<<std::flush;}
    TickResult tick(GameIo&)override{return TickResult::failed;}
    void observe(const ktmcore::serialization::Frame&,const ktmcore::session::WorldEvent&,const GameIo&)override{}
    void interrupted(const contracts::FinishIntent&)override{}
    [[nodiscard]] CapabilityStatus status()const override{return {false,reason_};}
    [[nodiscard]] std::string activity()const override{return {};}
    [[nodiscard]] bool scene_pulse_allowed()const override{return false;}
    [[nodiscard]] bool role_loaded(const GameIo&)override{return false;}
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{return {};}
    [[nodiscard]] bool region_entered(const GameIo&)override{return false;}
    void socket_closed(const contracts::SessionIdentity&,std::uint64_t,const contracts::FinishIntent&)override{}
};

class GameBrain final : public contracts::Brain {
    SharedClicks clicks_;
    std::unique_ptr<Mover> mover_;
    std::unique_ptr<Buyer> buyer_;
    std::unique_ptr<Hunter> hunter_;
    std::unique_ptr<Builder> builder_;
    std::unique_ptr<Survival> survival_;
    std::unique_ptr<Looter> looter_;
    std::unique_ptr<Outfitter> outfitter_;
    std::unique_ptr<Crafter> crafter_;
    std::unique_ptr<Activity> main_quest_;
    std::unique_ptr<Capability> party_;
    std::unique_ptr<social::Follower> follower_;
    std::unique_ptr<Capability> clan_;
    std::shared_ptr<const contracts::GameData> data_;
    bool follow_logged_=false;
    std::shared_ptr<const contracts::BehaviorConfig> config_;   // bản hợp lệ mới nhất worker đưa vào
    std::vector<std::string> ranked_;
    std::string activity_;
    bool activity_known_=false;
    std::uint64_t next_activity_=0;
    std::string reason_;
    bool failed_=false;
    std::vector<Capability*> all()const{
        return {mover_.get(),buyer_.get(),hunter_.get(),builder_.get(),survival_.get(),looter_.get(),outfitter_.get(),
                crafter_.get(),main_quest_.get(),party_.get(),follower_.get(),clan_.get()};
    }
    bool busy_except(const Capability* skip)const{
        for(const auto* c:all())if(c!=skip&&c->status().busy)return true;
        return false;
    }
    TickResult failed(const Capability& child){
        failed_=true;reason_=child.status().reason;return TickResult::failed;
    }
public:
    // Module con chỉ nhận GameData và cổng; mọi khóa hành vi tới qua set_behavior_config trước nhịp đầu.
    GameBrain(const BrainConfig&,std::shared_ptr<const contracts::GameData> data,const Children& children){
        mover_=movement::make_mover(data);
        buyer_=economy::make_buyer(data,{*mover_});
        hunter_=combat::make_hunter(data,{*mover_});
        // pick để trống: Builder dùng nguồn ngẫu nhiên của hệ thống.
        builder_=build::make_builder(data,{*mover_,&clicks_,{}});
        survival_=survival::make_survival(data,{*mover_,*buyer_,clicks_});
        looter_=loot::make_looter({*mover_,data});
        outfitter_=children.outfitter(data,*mover_,*buyer_,&clicks_);
        crafter_=children.crafter(data,*buyer_);
        if(!outfitter_||!crafter_)throw std::runtime_error("outfitter or crafter unavailable");
        main_quest_=quest::make_main_quest(data,{*mover_,*hunter_,*buyer_,*builder_,clicks_,crafter_.get()});
        data_=data;
        party_=children.party?children.party(data,{""}):social::make_party(data,{""});
        social::FollowPorts follow{*mover_,[this](int from,contracts::Point here,int to,int level){
            return map_entry(from,here,to,level);}};
        follower_=children.follower?children.follower(data,std::move(follow)):social::make_follower(data,std::move(follow));
        clan_=children.clan?children.clan(data):social::make_clan(data);
        if(!party_||!follower_||!clan_)throw std::runtime_error("social unavailable");
    }
    // Điểm vào map to_map theo đúng luật đường đi của Mover (plan_route, route_* của config hiện tại): nơi đến của
    // chặng cuối. Không có GameData, config hoặc đường thì nullopt.
    [[nodiscard]] std::optional<contracts::Point> map_entry(int from,contracts::Point here,int to,int level)const{
        if(!data_||!config_)return {};
        const int goals[]={to};
        const movement::RouteRules rules{level,int(config_->integer("route_danger_margin")),config_->flag("route_travel"),
            config_->integer("route_travel_max_price"),{}};
        const auto plan=movement::plan_route(*data_,from,here,goals,rules);
        if(plan.legs.empty())return {};
        return plan.legs.back().arrive;
    }
    // Một con tổ đội/gia tộc: chỉ khi nó bận hoặc không con nào khác bận. idle thì nhịp đi tiếp.
    std::optional<TickResult> social_turn(Capability& child,GameIo& io){
        if(!child.status().busy&&busy_except(&child))return {};
        const auto r=child.tick(io);
        if(r==TickResult::failed)return failed(child);
        if(r==TickResult::reload)return r;
        if(r!=TickResult::idle)return TickResult::working;
        return {};
    }
    // Bản mới chuyển cho mọi con và nhịp click; danh sách hoạt động dựng lại và chọn lại ở nhịp kế tiếp.
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        if(!config)return;
        config_=config;
        clicks_.set_behavior_config(config);
        for(auto* c:all())c->set_behavior_config(config);
        ranked_=ranked_activities(*config);
        next_activity_=0;
    }
    [[nodiscard]] std::string activity()const override{return activity_;}
    [[nodiscard]] bool scene_pulse_allowed()const override{
        // Như client gửi 112 mỗi 800 ms cả lúc đang đi (GScene.cs:37-42): đi bộ thì vẫn gửi, với vị trí dự tính.
        // Không gửi khi đang qua cổng/NPC, chờ đối chiếu sau khi đăng nhập lại, hoặc đang hồi phục.
        return (!mover_->status().busy||mover_->walking())&&!survival_->status().busy;
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        // Không có giá trị dự phòng: chưa có config hành vi thì chưa ra quyết định nào.
        if(!config_)return TickResult::idle;
        // Builder tick đầu nhịp (vào phái, cộng điểm khi rảnh). Đang rảnh thì nhường sống sót và nhặt đồ đang dở,
        // để hai bên không cùng điều khiển Mover.
        if(builder_->status().busy||(!survival_->status().busy&&!looter_->status().busy)){
            const auto r=builder_->tick(io);
            if(r==TickResult::failed)return failed(*builder_);
            if(r==TickResult::reload)return r;
            // Nhật ký chỉ nhận một ý định dở mỗi lúc: builder đang chờ server xác nhận (cộng điểm, hội thoại
            // vào phái) thì các con khác đợi, nếu không ý định của chúng bị từ chối và bot dừng hẳn.
            // Khi builder đang đi đường (Mover bận) thì để sống sót vẫn chạy.
            if(builder_->status().busy&&!mover_->status().busy)return TickResult::working;
        }
        survival_->set_focus(main_quest_->focus());
        // Sống sót luôn trước, nhưng không cắt ngang một hành động đang chờ server của con khác.
        if(survival_->status().busy||!busy_except(survival_.get())){
            const auto r=survival_->tick(io);
            if(r==TickResult::failed)return failed(*survival_);
            if(r==TickResult::reload)return r;
            if(r!=TickResult::idle)return TickResult::working;
        }
        if(looter_->status().busy||!busy_except(looter_.get())){
            const auto r=looter_->tick(io);
            if(r==TickResult::failed)return failed(*looter_);
            if(r==TickResult::reload)return r;
            if(r!=TickResult::idle)return TickResult::working;
        }
        for(auto* child:{party_.get(),clan_.get()})
            if(auto r=social_turn(*child,io))return *r;
        // Theo đội trưởng: hoạt động chỉ làm xong việc dở, không Outfitter, không chọn hoạt động. Follower còn bận
        // (vừa thôi theo, đang dừng Mover) thì tick cho nó dừng hẳn.
        if(follower_->following(io)){
            if(!follow_logged_){
                std::cout<<"activity=follow_leader\n"<<std::flush;
                follow_logged_=true;activity_="follow_leader";
            }
            main_quest_->set_active(false);
            Capability& turn=main_quest_->status().busy?static_cast<Capability&>(*main_quest_):*follower_;
            const auto r=turn.tick(io);
            if(r==TickResult::failed)return failed(turn);
            if(r==TickResult::reload)return r;
            return TickResult::working;
        }
        if(follow_logged_){
            // Thôi theo: chọn lại hoạt động ngay ở nhịp này.
            follow_logged_=false;activity_known_=false;next_activity_=0;
        }
        if(follower_->status().busy){
            const auto r=follower_->tick(io);
            if(r==TickResult::failed)return failed(*follower_);
            if(r==TickResult::reload)return r;
            if(r!=TickResult::idle)return TickResult::working;
        }
        // Đồ đạc (bán, mặc, cường hóa): chỉ khi có việc và không con nào khác đang chờ server (kể cả hoạt động).
        if(outfitter_->status().busy||(!busy_except(outfitter_.get())&&outfitter_->wants_turn(io))){
            const auto r=outfitter_->tick(io);
            if(r==TickResult::failed)return failed(*outfitter_);
            if(r==TickResult::reload)return r;
            if(r!=TickResult::idle)return TickResult::working;
        }
        if(io.now_ms>=next_activity_){
            next_activity_=io.now_ms+std::uint64_t(config_->integer("activity_check_ms"));
            const auto chosen=activities::choose_activity(ranked_,activity_,!main_quest_->status().busy,
                [&](const std::string& id){return id==main_quest_->id()&&main_quest_->ready(io);});
            if(chosen!=activity_||!activity_known_){
                std::cout<<"activity="<<(chosen.empty()?"none":chosen)<<"\n"<<std::flush;
                activity_=chosen;activity_known_=true;
            }
            main_quest_->set_active(activity_==main_quest_->id());
        }
        const auto r=main_quest_->tick(io);
        if(r==TickResult::failed)return failed(*main_quest_);
        return r;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& event,const GameIo& io)override{
        if(frame.command==237&&event.goods.reload)clicks_.bag_rewritten(io.now_ms);
        for(auto* c:all())c->observe(frame,event,io);
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        for(auto* c:all())c->interrupted(finish);
    }
    // Phiên mới đã tải role (104). Đối chiếu di chuyển dở chạy ở nhịp đầu của Mover với view mới (Mover port
    // không có móc riêng); ở đây chỉ dừng vào thế giới khi bộ não hoặc một con đã hỏng.
    [[nodiscard]] bool role_loaded(const GameIo&)override{
        clicks_.session_bound();
        return !failed_;
    }
    // Như MainQuest::region_entry của đường cũ: hồi sinh về thành trước, rồi cổng của Mover.
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{
        if(failed_)return {};
        if(auto entry=survival_->region_entry())return entry;
        return mover_->region_entry();
    }
    [[nodiscard]] bool region_entered(const GameIo& io)override{
        if(failed_)return false;
        if(survival_->region_entry())return survival_->region_entered(io);
        if(mover_->region_entry())return mover_->region_entered(io);
        return false;
    }
    // Socket cũ đã hủy: mọi con đóng ý định đang chờ thành indeterminate. Port không mang now_ms nên Mover
    // tính hạn thử lại của hành trình theo nhịp gần nhất nó đã thấy.
    void socket_closed(const contracts::SessionIdentity&,std::uint64_t,const contracts::FinishIntent& finish)override{
        interrupted(finish);
    }
    [[nodiscard]] CapabilityStatus status()const override{
        if(failed_)return {false,reason_};
        return {busy_except(nullptr),main_quest_->status().reason};
    }
};
} // namespace

std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data,
                                             const Children& children){
    try{
        return std::make_unique<GameBrain>(config,std::move(data),children);
    }catch(const std::exception& error){
        return std::make_unique<FailedBrain>(error.what());
    }
}
} // namespace brain_detail

std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data){
    brain_detail::Children children;
    children.outfitter=[](std::shared_ptr<const contracts::GameData> d,Mover& m,Buyer& b,ClickClock* c){
        return economy::make_outfitter(std::move(d),{m,b,c});};
    children.crafter=[](std::shared_ptr<const contracts::GameData> d,Buyer& b){
        return economy::make_crafter(std::move(d),{b});};
    return brain_detail::make_brain(config,std::move(data),children);
}
} // namespace ktmbot::gameplay
