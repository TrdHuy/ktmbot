// File lắp ráp của gameplay (architecture §8 quy tắc 8): dựng các module con qua contract của chúng,
// nối bằng giao diện trong ports.hpp, và cài make_brain. Bộ não: sống sót trước, rồi nhặt đồ,
// rồi hoạt động đứng đầu danh sách đang bật và sẵn sàng (chọn lại mỗi giây như async_bot.hpp).
#include "contract/gameplay.hpp"
#include "activities/contract/activities.hpp"
#include "build/contract/build.hpp"
#include "combat/contract/combat.hpp"
#include "economy/contract/economy.hpp"
#include "loot/contract/loot.hpp"
#include "movement/contract/movement.hpp"
#include "quest/contract/quest.hpp"
#include "survival/contract/survival.hpp"
#include "../../libs/gametypes/src/contract/activity.hpp"
#include <openssl/sha.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace ktmbot::gameplay {
namespace {
namespace fs=std::filesystem;

std::string sha256(std::string_view s){
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),digest);
    std::ostringstream out;out<<std::hex<<std::setfill('0');
    for(auto b:digest)out<<std::setw(2)<<unsigned(b);
    return out.str();
}
std::string read(const fs::path& p,std::size_t max){
    if(fs::file_size(p)>max)throw std::runtime_error("quest resource exceeds budget");
    std::ifstream file(p,std::ios::binary);
    if(!file)throw std::runtime_error("quest resource missing");
    return {std::istreambuf_iterator<char>(file),{}};
}

// Khóa "resources_dir" (thư mục KTM_BOT_MAIN_QUEST_DIR của đường cũ) được mở ra thành các khóa nội dung
// mà module con đọc; khóa "tasks_xml" (đường dẫn SystemTasks.xml) thành nội dung "SystemTasks.xml".
// Kiểm SHA-256 như QuestResources::load. Khóa đã có trong PolicyValues thì giữ nguyên.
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
        struct File {const char* key;std::size_t max;bool sha;};
        static constexpr File files[]={
            {"item-use",1024*1024,true},{"quest-shop",1024*1024,true},{"food-shop",1024*1024,true},
            {"hunt-food",1024*1024,true},{"combat-potions",1024*1024,true},{"hunt-recovery",1024*1024,true},
            {"ground-loot",1024*1024,true},{"npc-probe",64,false},{"hunt-policy",64,false},{"movement-recovery",256,false}};
        for(const auto& f:files){
            const auto path=dir/(std::string(f.key)+".txt");
            if(policy.contains(f.key)||!fs::exists(path))continue;
            auto data=read(path,f.max);
            if(f.sha){
                std::ifstream hash_file(dir/(std::string(f.key)+".sha256"));std::string digest,extra;
                if(!(hash_file>>digest)||(hash_file>>extra)||sha256(data)!=digest)
                    throw std::runtime_error(std::string(f.key)+" policy SHA mismatch");
            }
            policy.emplace(f.key,std::move(data));
        }
    }
    if(auto it=policy.find("tasks_xml");it!=policy.end()&&!policy.contains("SystemTasks.xml"))
        policy.emplace("SystemTasks.xml",read(it->second,16*1024*1024));
    return policy;
}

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
};

class GameBrain final : public contracts::Brain {
    std::unique_ptr<Mover> mover_;
    std::unique_ptr<Buyer> buyer_;
    std::unique_ptr<Hunter> hunter_;
    std::unique_ptr<Builder> builder_;
    std::unique_ptr<Survival> survival_;
    std::unique_ptr<Looter> looter_;
    std::unique_ptr<Activity> main_quest_;
    std::vector<std::string> ranked_;
    std::string activity_;
    bool activity_known_=false;
    std::uint64_t next_activity_=0;
    std::string reason_;
    bool failed_=false;
    std::vector<Capability*> all()const{
        return {mover_.get(),buyer_.get(),hunter_.get(),builder_.get(),survival_.get(),looter_.get(),main_quest_.get()};
    }
    bool busy_except(const Capability* skip)const{
        for(const auto* c:all())if(c!=skip&&c!=builder_.get()&&c->status().busy)return true;
        return false;
    }
    TickResult failed(const Capability& child){
        failed_=true;reason_=child.status().reason;return TickResult::failed;
    }
public:
    GameBrain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data,const PolicyValues& policy){
        mover_=movement::make_mover(policy,data);
        buyer_=economy::make_buyer(policy,data,{*mover_});
        hunter_=combat::make_hunter(policy,data,{*mover_});
        builder_=build::make_builder(policy,data,{*mover_});
        survival_=survival::make_survival(policy,data,{*mover_,*buyer_});
        looter_=loot::make_looter(policy,{*mover_});
        main_quest_=quest::make_main_quest(policy,data,{*mover_,*hunter_,*buyer_,*builder_});
        std::map<std::string,std::string> values;
        for(const auto& [key,value]:config.effective)values.emplace(key,value.value);
        set_behavior(contracts::Behavior::from(values));
        // Không cấu hình hoạt động nào thì chỉ chạy chính tuyến (như Settings::activities trống của đường cũ).
        const bool configured=std::any_of(contracts::activities.begin(),contracts::activities.end(),
            [&](const auto& a){return values.contains(std::string(a.id));});
        set_activities(configured?contracts::enabled_activities(values):std::vector<std::string>{"main_quest"});
    }
    void set_behavior(const contracts::Behavior& behavior)override{survival_->set_behavior(behavior);}
    void set_activities(const std::vector<std::string>& ranked)override{ranked_=ranked;}
    [[nodiscard]] std::string activity()const override{return activity_;}
    [[nodiscard]] bool scene_pulse_allowed()const override{
        // Không gửi xung vị trí khi đang chờ server xác nhận di chuyển/cổng hoặc đang hồi phục.
        return !mover_->status().busy&&!survival_->status().busy;
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        (void)builder_->tick(io);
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
        for(auto* c:all())c->observe(frame,event,io);
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        for(auto* c:all())c->interrupted(finish);
    }
    [[nodiscard]] CapabilityStatus status()const override{
        if(failed_)return {false,reason_};
        return {busy_except(nullptr),main_quest_->status().reason};
    }
};
} // namespace

std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data){
    try{
        const auto policy=expand(config.policy);
        return std::make_unique<GameBrain>(config,std::move(data),policy);
    }catch(const std::exception& error){
        return std::make_unique<FailedBrain>(error.what());
    }
}
} // namespace ktmbot::gameplay
