#pragma once
// Nhờ giúp cho nhiệm vụ hái Thương Hội quá sức (KiemTheMobile#468, AGENTS.md "Nhờ giúp khi quá sức"): chỗ đứng chờ, câu nhờ, gom đội, rồi mỗi nhịp nói nên
// đánh hay hái. Không phải contract: chỉ firm.cpp dùng. Đi, đánh, hái vẫn do Firm làm.
#include "contract/firm.hpp"
#include "contract/quest.hpp"
#include "meeting_spot.hpp"
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::quest {
class FirmRally {
public:
    // go: đi tới Next::at. stay: đứng đó. fight: đánh con actor. collect: hái. Còn lại là hết chuyến: nobody không ai tới, lost thua, refused không nhờ được.
    enum class Do {go,stay,fight,collect,nobody,lost,refused};
    struct Next {Do what=Do::stay;contracts::Point at;std::int64_t actor=0;int code=0,party=1;};
    FirmRally(std::shared_ptr<const contracts::GameData> data,Squad* squad,HelpDesk* desk):data_(std::move(data)),squad_(squad),desk_(desk){}
    void configure(std::shared_ptr<const contracts::BehaviorConfig> config){config_=std::move(config);}
    // Nhờ được việc này không; nullopt là không đáng hoặc không có đường nhờ.
    [[nodiscard]] std::optional<FirmHelp> worth(const contracts::QuestDef& q,double rate,std::int64_t collect_ms)const;
    [[nodiscard]] bool active()const{return stage_!=Stage::off;}
    [[nodiscard]] bool asked()const{return stage_==Stage::wait||stage_==Stage::work;}   // từ lúc nhờ tới lúc rời đội
    [[nodiscard]] bool working()const{return stage_==Stage::work;}
    void begin(const contracts::QuestDef& q,const FirmHelp& help,double rate,std::int64_t collect_ms);
    // foe: con canh đang với tới mình hoặc điểm hái; first 0 là không có.
    [[nodiscard]] Next step(GameIo& io,const contracts::QuestDef& q,std::pair<std::int64_t,int> foe);
    void no_way(){++post_;}                             // Mover không tới được chỗ đứng đang chọn
    [[nodiscard]] bool may_collect(const GameIo& io,std::pair<std::int64_t,int> foe);
    void cut(){if(stage_==Stage::work)++cuts_;}         // đang hái thì bị đánh
    void gained(){cuts_=0;}
    void heart(const ktmcore::serialization::Frame& frame,std::uint64_t now){clock_.observe(frame,now);}
    void watch(const GameIo& io);                       // mọi gói: mình có đang mất máu không
    void end(const GameIo* io,bool thanks);             // thôi nhờ, rời đội
    [[nodiscard]] std::uint64_t deadline()const{return deadline_;}
    [[nodiscard]] const std::string& reason()const{return reason_;}
private:
    enum class Stage {off,travel,wait,work};
    [[nodiscard]] std::vector<contracts::Point> posts(const contracts::QuestDef& q)const;
    [[nodiscard]] std::optional<contracts::MonsterSpawn> strongest(const contracts::QuestDef& q)const;
    [[nodiscard]] bool hit(std::uint64_t now)const{return hit_at_&&now<hit_at_+2000;}
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    Squad* squad_=nullptr;HelpDesk* desk_=nullptr;
    ServerClock clock_;
    Stage stage_=Stage::off;
    FirmHelp help_;
    double rate_=0;std::int64_t collect_ms_=0;
    std::vector<contracts::Point> posts_;std::size_t post_=0;
    std::uint64_t until_=0,deadline_=0,open_at_=0,hit_at_=0;
    std::int64_t hp_=0;
    int cuts_=0;
    std::string reason_;
};
// Con canh sinh ở chỗ với tới một điểm hái của nhiệm vụ.
[[nodiscard]] std::vector<contracts::MonsterSpawn> firm_guard_spawns(const contracts::GameData& data,const contracts::QuestDef& q);
} // namespace ktmbot::gameplay::quest
