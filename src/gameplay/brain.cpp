// File lắp ráp của gameplay (architecture §8 quy tắc 8): dựng các module con qua contract của chúng,
// nối bằng giao diện trong ports.hpp, và cài make_brain. Bộ não: sống sót trước, rồi nhặt đồ,
// rồi Outfitter (B4) khi có việc và hoạt động không bận, rồi hoạt động đứng đầu danh sách đang bật và sẵn sàng (chọn
// lại mỗi giây như async_bot.hpp).
#include "brain_impl.hpp"
#include "activities/contract/activities.hpp"
#include "build/contract/build.hpp"
#include "combat/contract/combat.hpp"
#include "economy/contract/economy.hpp"
#include "loot/contract/loot.hpp"
#include "movement/contract/movement.hpp"
#include "quest/contract/quest.hpp"
#include "survival/contract/survival.hpp"
#include "../../libs/gametypes/src/contract/activity.hpp"
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace ktmbot::gameplay {
namespace brain_detail {
namespace {
namespace fs=std::filesystem;

std::string read(const fs::path& p,std::size_t max){
    if(fs::file_size(p)>max)throw std::runtime_error("quest resource exceeds budget");
    std::ifstream file(p,std::ios::binary);
    if(!file)throw std::runtime_error("quest resource missing");
    return {std::istreambuf_iterator<char>(file),{}};
}

} // namespace
// Khóa "resources_dir" (thư mục KTM_BOT_MAIN_QUEST_DIR của đường cũ): policy.txt thành các khóa giới hạn, cộng ba file
// nhỏ không phải luật lối chơi. B4: không còn nạp file luật ghim SHA (quest-shop, food-shop, item-use, combat-potions,
// hunt-food, hunt-recovery, ground-loot) và không kiểm SHA từng file: mọi thứ đó tra GameData lúc chạy. File cũ còn trong
// thư mục thì bỏ qua. Khóa đã có trong PolicyValues thì giữ nguyên.
PolicyValues expand(PolicyValues policy){
    if(auto it=policy.find("resources_dir");it!=policy.end()){
        const fs::path dir=it->second;
        if(fs::exists(dir/"policy.txt")){
            std::istringstream cfg(read(dir/"policy.txt",4096));
            static constexpr const char* keys[]={"decision_ms","move_wait_ms","reply_ms","search_limit",
                "max_waypoints","origin_tolerance","arrival_tolerance","max_completed"};
            std::string value;
            for(const char* key:keys){
                if(!(cfg>>value)){
                    if(std::string(key)=="max_completed")break;
                    throw std::runtime_error("invalid bounded quest policy");
                }
                policy.try_emplace(key,value);
            }
            if(cfg>>value)throw std::runtime_error("invalid bounded quest policy");
        }
        struct File {const char* key;std::size_t max;};
        static constexpr File files[]={{"npc-probe",64},{"hunt-policy",64},{"movement-recovery",256}};
        for(const auto& f:files){
            const auto path=dir/(std::string(f.key)+".txt");
            if(policy.contains(f.key)||!fs::exists(path))continue;
            policy.emplace(f.key,read(path,f.max));
        }
    }
    return policy;
}
namespace {
// Nhịp click vật phẩm dùng chung của quest và survival (MainQuest::item_click_ready/note_item_click của đường cũ):
// khoảng cách = khóa item_click_ms (mặc định 500 như KTGlobal.ItemClickDelay), và chờ 500 ms sau khi server ghi
// lại cả túi (237).
class SharedClicks final : public ClickClock {
    std::uint64_t gap_=500,at_=0,not_before_=0,rewritten_at_=0;
    bool rewritten_=false;
    static constexpr std::uint64_t bag_rewrite_click_lock_ms=500;
public:
    explicit SharedClicks(const PolicyValues& policy){
        auto it=policy.find("item_click_ms");if(it==policy.end())return;
        std::uint64_t v=0;const auto& t=it->second;
        auto [end,ec]=std::from_chars(t.data(),t.data()+t.size(),v);
        if(ec!=std::errc{}||end!=t.data()+t.size()||v<1||v>60000)throw std::runtime_error("invalid policy value item_click_ms");
        gap_=v;
    }
    [[nodiscard]] bool ready(std::uint64_t now)const override{
        if(rewritten_&&(now<rewritten_at_||now-rewritten_at_<bag_rewrite_click_lock_ms))return false;
        return !gap_||(now&&now>=at_&&now>=not_before_&&now<=UINT64_MAX-gap_);
    }
    void note(std::uint64_t now)override{
        if(!gap_||!now||now<at_||now>UINT64_MAX-gap_)return;
        at_=now;not_before_=std::max(not_before_,now+gap_);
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
    void set_behavior(const contracts::Behavior&)override{}
    void set_activities(const std::vector<std::string>&)override{}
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
    std::vector<std::string> ranked_;
    std::string activity_;
    bool activity_known_=false;
    std::uint64_t next_activity_=0;
    std::string reason_;
    bool failed_=false;
    std::vector<Capability*> all()const{
        return {mover_.get(),buyer_.get(),hunter_.get(),builder_.get(),survival_.get(),looter_.get(),outfitter_.get(),
                crafter_.get(),main_quest_.get()};
    }
    bool busy_except(const Capability* skip)const{
        for(const auto* c:all())if(c!=skip&&c->status().busy)return true;
        return false;
    }
    TickResult failed(const Capability& child){
        failed_=true;reason_=child.status().reason;return TickResult::failed;
    }
public:
    GameBrain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data,const PolicyValues& policy,
              const Children& children):clicks_(policy){
        mover_=movement::make_mover(policy,data);
        buyer_=economy::make_buyer(policy,data,{*mover_});
        hunter_=combat::make_hunter(policy,data,{*mover_});
        // pick để trống: Builder dùng nguồn ngẫu nhiên của hệ thống.
        builder_=build::make_builder(policy,data,{*mover_,&clicks_,{}});
        survival_=survival::make_survival(policy,data,{*mover_,*buyer_,clicks_});
        looter_=loot::make_looter(policy,{*mover_,data});
        outfitter_=children.outfitter(policy,data,*mover_,*buyer_,&clicks_);
        crafter_=children.crafter(policy,data,*buyer_);
        if(!outfitter_||!crafter_)throw std::runtime_error("outfitter or crafter unavailable");
        main_quest_=quest::make_main_quest(policy,data,{*mover_,*hunter_,*buyer_,*builder_,clicks_,crafter_.get()});
        std::map<std::string,std::string> values;
        for(const auto& [key,value]:config.effective)values.emplace(key,value.value);
        set_behavior(contracts::Behavior::from(values));
        // Không cấu hình hoạt động nào thì chỉ chạy chính tuyến (như Settings::activities trống của đường cũ).
        const bool configured=std::any_of(contracts::activities.begin(),contracts::activities.end(),
            [&](const auto& a){return values.contains(std::string(a.id));});
        set_activities(configured?contracts::enabled_activities(values):std::vector<std::string>{"main_quest"});
    }
    void set_behavior(const contracts::Behavior& behavior)override{survival_->set_behavior(behavior);outfitter_->set_behavior(behavior);}
    void set_activities(const std::vector<std::string>& ranked)override{ranked_=ranked;}
    [[nodiscard]] std::string activity()const override{return activity_;}
    [[nodiscard]] bool scene_pulse_allowed()const override{
        // Không gửi xung vị trí khi đang chờ server xác nhận di chuyển/cổng hoặc đang hồi phục.
        return !mover_->status().busy&&!survival_->status().busy;
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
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
        // Đồ đạc (bán, mặc, cường hóa): chỉ khi có việc và không con nào khác đang chờ server (kể cả hoạt động).
        if(outfitter_->status().busy||(!busy_except(outfitter_.get())&&outfitter_->wants_turn(io))){
            const auto r=outfitter_->tick(io);
            if(r==TickResult::failed)return failed(*outfitter_);
            if(r==TickResult::reload)return r;
            if(r!=TickResult::idle)return TickResult::working;
        }
        if(io.now_ms>=next_activity_){
            next_activity_=io.now_ms+1000;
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
        const auto policy=expand(config.policy);
        return std::make_unique<GameBrain>(config,std::move(data),policy,children);
    }catch(const std::exception& error){
        return std::make_unique<FailedBrain>(error.what());
    }
}
} // namespace brain_detail

std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data){
    brain_detail::Children children;
    children.outfitter=[](const PolicyValues& p,std::shared_ptr<const contracts::GameData> d,Mover& m,Buyer& b,ClickClock* c){
        return economy::make_outfitter(p,std::move(d),{m,b,c});};
    children.crafter=[](const PolicyValues& p,std::shared_ptr<const contracts::GameData> d,Buyer& b){
        return economy::make_crafter(p,std::move(d),{b});};
    return brain_detail::make_brain(config,std::move(data),children);
}
} // namespace ktmbot::gameplay
