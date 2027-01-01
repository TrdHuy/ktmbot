#pragma once
// Chuyến đi hạ trùm chính tuyến cùng đội (KiemTheMobile#318, AGENTS.md mục "Tự tổ đội hạ trùm chính tuyến"): hẹn, gom, dẫn, chờ nhau, đánh,
// nhường đội trưởng, đi giúp, tan đội. Không phải contract: chỉ main_quest.cpp dùng. Trả và nhận nhiệm vụ vẫn do chính tuyến làm.
#include "contract/boss_party.hpp"
#include "contract/quest.hpp"
#include "meeting_spot.hpp"
#include "too_strong.hpp"
#include <ktmcore/gameplay/motion.hpp>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ktmbot::gameplay::quest {
// Nhiệm vụ chính tuyến của bot lúc này.
struct MyQuest {
    int task=0;                 // 0: không có nhiệm vụ nào làm được
    bool active=false,complete=false,paused=false;
    int progress=0,finish_npc=0;
    bool drops=false;           // loại nhặt đồ rơi
    HuntGoal hunt;              // monster 0: không phải nhiệm vụ săn đang dở
};

class BossTrip {
public:
    // Cờ và cách lái Mover, Hunter của chính tuyến: hai bên dùng chung một lượt đi, một lượt săn.
    struct Host {bool* moving;bool* hunting;std::function<TickResult(GameIo&)> drive_mover,drive_hunter;};
    BossTrip(const Ports& ports,std::shared_ptr<const contracts::GameData> data,const PowerWall& wall,Host host);
    void configure(std::shared_ptr<const contracts::BehaviorConfig> config){config_=std::move(config);skip_slot_=never;}
    void set_power(const PowerState& power){power_=power;}
    // Trí nhớ qua lần khởi động lại.
    void save(Saver& out)const{out<<losses_.size();for(const auto& [id,l]:losses_){out<<id<<l.size<<l.levels;quest::save(out,l.mark);}}
    [[nodiscard]] static bool load(Loader& in,std::map<int,TeamLoss>& out){
        for(auto n=in.count();n--&&in.ok();){int id=0;TeamLoss l;in>>id>>l.size>>l.levels;quest::load(in,l.mark);out[id]=std::move(l);}
        return in.ok();
    }
    void restore(std::map<int,TeamLoss> losses){losses_=std::move(losses);}
    [[nodiscard]] bool helping()const{return active()?trip_.helper:!wall_.shelved();}   // Activity::helping, khi meeting đúng
    [[nodiscard]] bool active()const{return trip_.gathering||trip_.formed;}
    [[nodiscard]] bool leaving()const{return leaving_;}
    [[nodiscard]] bool fighting()const{return fight_.has_value();}
    // Activity::meeting.
    [[nodiscard]] bool meeting(const GameIo& io)const;
    // Chờ server trả lời gói đội, còn phải rời đội, hoặc bị tắt giữa chuyến: bộ não vẫn phải cho chính tuyến chạy.
    [[nodiscard]] bool busy()const;
    // Một nhịp khi không có việc nào chờ server. on: chính tuyến đang được chọn. nullopt: làm chính tuyến như thường.
    std::optional<TickResult> step(GameIo& io,const MyQuest& quest,bool on);
    // Mọi kết luận về trận nằm ở đây, vì lúc chết hoạt động không được tick.
    void observe(const ktmcore::session::WorldEvent& ev,const GameIo& io,const MyQuest& quest);
    void heart(const ktmcore::serialization::Frame& frame,std::uint64_t now){clock_.observe(frame,now);}   // mọi gói, kể cả ngoài chuyến
    void interrupted();
    [[nodiscard]] const std::string& reason()const{return reason_;}
    // Phần thêm vào câu "Để lại ..." khi đang chờ giờ hẹn; rỗng khi không gọi đội.
    [[nodiscard]] std::string waiting()const;
private:
    using Position=ktmcore::gameplay::Position;
    using World=ktmcore::session::World;
    static constexpr std::uint64_t never=UINT64_MAX;
    struct Boss {TooStrong fight;int task=0;std::string name;};
    struct Fight {
        Boss boss;int map=0,party=2,levels=0,progress=0;
        HuntGoal goal;
        bool lead=false,mine=false;             // mine: mình đang giữ nhiệm vụ của con này
        std::int64_t actor=0,leader=0;contracts::Point at;   // leader: đội trưởng lúc vào trận
        std::int64_t hp=0;                      // máu lần cuối thấy; lúc bắt đầu là boss.fight.hp
        std::uint64_t started=0,dead_at=0,gone_at=0,wipe_since=0,down_at=0;
        bool dead=false,down=false;             // đang chết; đã chết trong trận và chưa quay lại trùm
        bool counted=false,witnessed=false,hit=false;   // lúc trùm chết mình có được tính; thấy cả đội chết; mình đã đánh trúng
    };
    struct Mob {std::int64_t actor=0,hp=0,max=0;contracts::Point at;};
    // Máu một con theo thời gian. Trùm bị đánh dở không hồi máu, nên máu chưa đầy không có nghĩa là đang có người đánh.
    struct Watch {std::int64_t hp=0;std::uint64_t since=0,fell_at=0;};   // since: thấy liên tục từ lúc nào; fell_at 0: chưa thấy giảm
    // Một lần đội trưởng ra chiêu (45010): đứng đâu, quay hướng nào, chiêu với tới đâu. Server không gửi kết quả đòn của người khác và gói này không
    // ghi đánh ai, nên đội trưởng đang đánh con nào phải suy từ đây.
    struct Cast {contracts::Point from;int facing=-1;float reach=0;std::uint64_t at=0;};
    struct Leader {std::int64_t id=0;int map=0;std::optional<contracts::Point> at;std::string name;};
    struct Trip {
        bool gathering=false,formed=false,helper=false,won=false;
        std::uint64_t until=0,formed_at=0;
        int have=0;                             // số người đã ghi ở dòng SEEK gần nhất
        std::int64_t leader=0;int handovers=0;
        std::optional<TeamPace> pace;
        // Lượt đội trưởng của mình
        std::optional<Boss> boss;
        std::string passing;int passes=0;std::uint64_t pass_at=0;
        std::uint64_t rally_since=0,waited=0,wait_at=0;
        int present=-1;std::pair<int,Round> led{0,Round::over};
        std::set<int> ahead;                    // trùm mà đội trưởng nhường giữa trận dù đội đang hạ kịp: không phải thua
        std::set<std::int64_t> spent;           // các con đã đánh dở: thành viên không vào lại khi máu nó còn đang giảm
        std::vector<Cast> casts;                // chiêu của đội trưởng trong kSettledMs gần nhất, tính từ sau trận trước của mình
        std::map<std::int64_t,std::vector<Cast>> mates;   // như casts, của từng đồng đội: đội trưởng xem ai còn đánh con khác
        std::uint64_t ended_at=0;               // lúc trận trước của mình xong
        std::set<int> felled;                   // trùm đội đã hạ trong lượt đội trưởng này mà nhiệm vụ chỉ cần một con
    };

    [[nodiscard]] std::uint64_t ms(const char* key)const{return std::uint64_t(config_->integer(key));}
    [[nodiscard]] bool enabled()const;
    [[nodiscard]] bool may_start(const GameIo& io)const;
    [[nodiscard]] std::uint64_t slot(std::uint64_t now)const;
    [[nodiscard]] bool may_help_now(std::uint64_t now)const;
    [[nodiscard]] std::optional<Mob> see(const World& world,int monster,std::int64_t actor=0)const;
    void turn(std::int64_t leader);             // đổi đội trưởng: đếm một lượt
    void watch(const World& world,std::uint64_t now);
    [[nodiscard]] bool losing(std::int64_t actor,std::uint64_t now)const;   // đang có người đánh
    [[nodiscard]] bool quiet(const Mob& mob,std::uint64_t now)const;        // chắc là không ai đánh
    [[nodiscard]] std::optional<Mob> pick(const World& world,int monster,std::uint64_t now)const;   // con đội trưởng nhắm
    void note_cast(const ktmcore::session::WorldEvent& ev,const World& world,std::int64_t me,std::uint64_t now);
    [[nodiscard]] static bool faces(const Cast& cast,contracts::Point mob);
    // Các con đang mất máu từ lúc loạt chiêu này ra, ở cạnh người ra chiêu.
    [[nodiscard]] std::vector<std::pair<int,Mob>> struck(const World& world,const std::vector<Cast>& casts,std::uint64_t now)const;
    // Chỉ giữ con nằm trước mặt nhiều chiêu nhất; trả số chiêu đó.
    static std::ptrdiff_t aimed(std::vector<std::pair<int,Mob>>& mobs,const std::vector<Cast>& casts);
    [[nodiscard]] bool elsewhere(const World& world,std::int64_t mate,std::int64_t boss,std::uint64_t now)const;   // đang đánh con khác
    [[nodiscard]] std::vector<std::pair<int,Mob>> leader_mobs(const World& world,std::uint64_t now);   // mã quái, con: đội trưởng đang đánh
    [[nodiscard]] bool leader_moved_on(const World& world,const Fight& f,std::uint64_t now);
    void ended(std::uint64_t now){trip_.casts.clear();trip_.mates.clear();trip_.ended_at=now;}
    [[nodiscard]] double pace_of(const Fight& f,std::uint64_t now)const;    // tốc độ mất máu của trận; 0: chưa đo được
    [[nodiscard]] Leader leader_of(const GameIo& io,const SquadView& squad)const;
    [[nodiscard]] double own_rate(const TooStrong& fight)const;
    [[nodiscard]] int need(const Boss& boss,const std::optional<TeamPace>& pace)const;
    [[nodiscard]] std::optional<contracts::NpcSpot> spot(const GameIo& io)const;
    [[nodiscard]] const std::vector<const contracts::QuestDef*>& hunts_on(int map);
    [[nodiscard]] std::vector<const SquadMember*> near(const SquadView& squad,int map,contracts::Point at)const;

    void start(const GameIo& io);
    void form(const GameIo& io,const SquadView& squad);
    void disband(const char* why,std::uint64_t now);
    [[nodiscard]] const char* over(const GameIo& io,const SquadView& squad,bool on)const;
    TickResult gather(GameIo& io,const SquadView& squad);
    std::optional<TickResult> lead(GameIo& io,const SquadView& squad,const MyQuest& quest);
    TickResult rally(GameIo& io,const SquadView& squad,const MyQuest& quest,Round round);
    TickResult pass(GameIo& io,const SquadView& squad,const char* why);
    std::optional<TickResult> follow(GameIo& io,const SquadView& squad,const MyQuest& quest);
    TickResult fight_on(GameIo& io,const SquadView& squad,const MyQuest& quest);
    TickResult engage(GameIo& io,Fight fight);
    TickResult walk(GameIo& io,const MoveGoal& goal,bool& ok);
    bool held_up(std::uint64_t now);            // cộng thời gian chờ trùm; true: quá pirate_rally_ms
    void release();                             // thôi săn
    void lose(const char* why,double rate,std::uint64_t need_ms,std::uint64_t now);
    void win(std::uint64_t now);
    void miss(const char* what,std::uint64_t now);
    TickResult wait(std::string reason){reason_=std::move(reason);return TickResult::idle;}
    static std::string who(const Boss& boss);

    Ports ports_;
    std::shared_ptr<const contracts::GameData> data_;
    const PowerWall& wall_;
    Host host_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    PowerState power_;
    std::vector<int> pirate_npcs_;
    std::map<int,std::vector<const contracts::QuestDef*>> hunts_;   // nhiệm vụ săn chính tuyến theo map
    Trip trip_;
    std::map<std::int64_t,Watch> watched_;
    std::optional<Fight> fight_;
    bool leaving_=false;
    std::uint64_t skip_slot_=never;
    std::string reason_;
    ServerClock clock_;
    mutable std::uint64_t now_=0;
    std::map<int,TeamLoss> losses_;   // nhớ qua lần khởi động lại (KiemTheMobile#363)
    // Nhớ trong phiên.
    std::map<int,std::string> lost_words_;
    std::vector<HelpSpan> helps_;
};
} // namespace ktmbot::gameplay::quest
