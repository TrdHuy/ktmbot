// make_hunter: đánh quái của một mục tiêu. Chép nhánh săn của src/worker/main_quest.hpp (Kind::hunt_cast, chọn mục
// tiêu, tiếp cận, đi tới vùng quái, đi map khác) và QuestResources::hunts_from.
// B4: mỗi đòn chọn kỹ năng qua attack_skills (kỹ năng nhánh đã học, đúng vũ khí đang cầm, mạnh nhất trước), thêm đòn
// thường theo loại vũ khí đã học, cuối cùng là đòn thường GameData; server từ chối kỹ năng thì thử kỹ năng kế.
// Contract nội lực: bỏ kỹ năng thiếu tài nguyên (cast_shortage) trước khi gửi; bị từ chối kỹ năng thì không vào lại game.
// Đi lại qua Mover; thuốc và thức ăn thuộc Survival nên không nằm ở đây.
#include "contract/combat.hpp"
#include "attack_choice.hpp"
#include "boss_meter.hpp"
#include "danger.hpp"
#include "kill_clock.hpp"
#include "quest_hunt.hpp"
#include "search.hpp"
#include "skill_meter.hpp"
#include "terrain.hpp"
#include <ktmcore/gameplay/motion.hpp>
#include <algorithm>
#include <iostream>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <sstream>

namespace ktmbot::gameplay::combat {
namespace {
// Vết chi tiết (hit, cast, hunt) như observability::trace của đường cũ; GameIo::trace null thì bỏ qua.
template<class... A> void trace(const GameIo& io,std::string_view kind,const A&... parts){
    if(!io.trace||!io.trace->enabled())return;
    std::ostringstream out;(out<<...<<parts);io.trace->add(kind,out.str());
}
namespace geo=ktmcore::gameplay;

// spawns: tâm vùng đi được (đích đi tới); areas: mọi vùng xuất hiện của quái ở map đó (để biết bot có đang ở trong bãi).
struct HuntResource {BasicAttackRule rule;std::vector<geo::Position> spawns;std::vector<contracts::SpawnArea> areas;int level=0;};

class BasicHunter final : public Hunter {
    struct Pending {
        contracts::ProtocolRequest request;
        int map=0,skill=0,level=0;
        std::int64_t actor=-1;
        int kind=0;          // MonsterData trường 17 của mục tiêu: 0 thường, 1 Tinh Anh, 2 Thủ Lĩnh
        bool direct=false;   // quái đứng trong ô bị chặn (#249)
        geo::Position from;  // chỗ bot đứng lúc ra đòn
        bool lent=false;     // mục tiêu có HuntGoal::areas: server có thể đưa bot đi giữa đòn (#387)
        bool keep=false;     // đang bị dồn mà còn chiêu khác không bị chắn: trượt thì vẫn đánh tiếp con này
        std::uint64_t sent=0;
        std::int64_t dealt=0;   // máu đòn này đã lấy của mục tiêu
        std::int64_t lines=0;   // mọi sát thương của mình lên mục tiêu trong lúc chờ, kể cả của đòn trước (#336)
        CastCommand attack;
        HuntReceipt hit;
    };
    Mover& mover_;
    Rider* rider_;   // nullptr: không có thú cưỡi
    std::shared_ptr<const contracts::GameData> data_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::optional<HuntGoal> goal_;
    std::map<std::tuple<int,int,bool,int>,std::optional<HuntResource>> resources_;
    // Bãi do người gọi đưa (HuntGoal::areas, #387): không vào resources_, vì cùng map, cùng quái mà lần sau có thể là chỗ khác.
    struct Lent {int map=0;int monster=0,area=-1;std::vector<contracts::SpawnArea> areas;std::optional<HuntResource> res;};
    std::optional<Lent> lent_;
    const std::optional<contracts::DojoDef> dojo_;    // nội lực của chiêu cho mượn, map của chuỗi
    mutable bool trying_=false;                             // đang ở trong chuỗi, theo lần nhìn trạng thái gần nhất
    // Trong chuỗi, server cho ra chiêu ở map của chuỗi dù MapSetting cấm (DojoManager.AllowSkill).
    [[nodiscard]] bool trial_ground(int map)const{
        return trying_&&dojo_&&std::ranges::any_of(dojo_->stages,[&](const auto& s){return std::ranges::any_of(s.steps,[&](const auto& x){return x.map==map;});});
    }
    // Đòn báo trước (#517, AGENTS.md mục cùng tên). dodge_to_: đang bước ra khỏi vệt, tới đây.
    std::vector<Blast> blasts_;
    std::optional<Point> dodge_to_;
    std::int64_t dodged_=-1;   // vệt đã ghi log
    BossMeter boss_;
    std::map<int,std::shared_ptr<const Terrain>> terrain_;
    // Thời gian hồi theo từng kỹ năng, cổng hành động chung (tốc đánh), kỹ năng bị server từ chối tạm bỏ qua.
    std::map<int,HuntCooldown> cooldowns_;
    std::map<int,std::uint64_t> cast_at_,skip_until_;
    std::uint64_t action_until_=0;
    // Nhịp đánh (KiemTheMobile#286): lúc server nhận đòn gần nhất, lúc mọi kết quả của đòn đó đã tới, và lúc sớm nhất đáng
    // xét ra đòn mà không chờ nhịp quyết định decision_ms (0: không có).
    std::uint64_t attacked_at_=0,results_until_=0,strike_at_=0;
    // Chiêu ra một đợt hay nhiều đợt (đạn, kết quả), học từ gói server: chưa có thì chưa biết. Đòn vừa đóng được theo dõi tới
    // đòn kế tiếp để thấy đợt đến muộn.
    struct Tail {std::pair<int,int> skill;std::int64_t actor=0;std::uint64_t from=0;bool bulletless=false,sees=false;};
    std::map<std::pair<int,int>,bool> single_;   // {kỹ năng, cấp kể cả cộng thêm}: số đợt đổi theo cấp
    std::optional<Tail> tail_;
    HuntTarget target_;
    std::optional<Pending> pending_;
    EarlierDamage earlier_;   // độc, đạn bay sau của các đòn trước (#271)
    std::uint64_t next_=0,wait_until_=0,sequence_=0;
    unsigned attempts_=0,rejections_=0;
    // ----- Dùng hết chiêu đã học (#336, AGENTS.md mục cùng tên) -----
    SkillMeter meter_;
    std::vector<int> order_;   // thứ tự chiêu phái đã biết, để chỉ log main-hunt=ORDER khi đổi
    // Chiêu tăng sức vừa gửi, đang giữ một ý định. Giữ tới khi server báo buff, từ chối, hoặc hết cổng tốc đánh mà đòn kế đằng nào cũng
    // phải chờ; sau đó buff chưa thấy thì nằm trong awaited_ và bot đánh tiếp.
    struct Buff {contracts::ProtocolRequest request;int skill=0,level=0;bool aura=false;std::uint64_t sent=0,at=0;std::int64_t denied=-1;};
    std::optional<Buff> buff_;
    struct Awaited {int level=0;std::uint64_t until=0;};
    std::map<int,Awaited> awaited_;
    // Chiêu server không bật được: chỉ thử lại khi power_mark đổi, hồi sinh hoặc phiên mới.
    std::set<int> refused_buffs_;std::optional<PowerMark> refused_mark_;
    std::uint64_t owed_until_=0;   // còn nợ ACK của chiêu bổ trợ: 45009 kế tiếp là của nó, không phải của đòn đánh
    int owed_skill_=0;
    std::set<std::string> bars_sent_;   // nội dung 45002 đã gửi trong phiên này
    std::optional<std::pair<std::string,std::vector<int>>> bar_;   // thanh server báo lúc gửi lần cuối, và thanh đã gửi đè lên nó
    // ----- Bảng kỹ năng (#340, AGENTS.md mục cùng tên) -----
    std::set<int> auras_stopped_;   // vòng sáng bị tắt đã gửi lệnh hủy, chưa thấy server bỏ buff
    // Dòng skills=STATE cho dashboard: phiên và nội dung đã ghi, lúc ghi, lúc xét lại.
    struct Said {contracts::SessionIdentity session;std::string text;std::uint64_t at=0,look=0;};
    std::optional<Said> said_;
    static constexpr std::uint64_t state_gap_ms=10000,state_look_ms=1000;   // AGENTS.md: hai dòng cách nhau ít nhất 10 giây
    int kills_=0;
    // Tối đa bao lâu một con (#298): đo, tính trước, dừng khi quá sức. world_: trạng thái server của nhịp gần nhất, để hunt() biết bot vừa
    // mạnh lên (hunt không nhận GameIo).
    // Trận theo đội (#318) có đồng hồ riêng: không ghi gì vào số đo sức riêng của bot. refusals_: TooStrong::count, chung cho cả hai.
    KillClock solo_,team_;int refusals_=0;
    static bool with_party(const HuntGoal& goal){return goal.party>1;}
    KillClock& clock(){return goal_&&with_party(*goal_)?team_:solo_;}
    const KillClock& clock()const{return goal_&&with_party(*goal_)?team_:solo_;}
    std::optional<TooStrong> too_strong_;
    bool alive_=false;   // máu bot ở lần nhìn gần nhất là dương (#308)
    mutable const ktmcore::session::World* world_=nullptr;
    // Contract trang-bi-theo-cap (Hunter::fight_ms): mục tiêu đang đánh và lúc server nhận đòn đầu vào nó.
    std::int64_t fight_target_=0;std::uint64_t fight_start_=0;
    void end_fight(){fight_target_=0;fight_start_=0;solo_.pause();team_.pause();}
    int low_skill_=0;   // kỹ năng đứng đầu đang thiếu tài nguyên đã log main-hunt=LOW (0: không có)
    bool spent_=false;  // mọi chiêu của phái đều đang thiếu nội lực, chỉ còn đòn thường (#421)
    bool moving_=false,failed_=false;
    std::optional<geo::Position> chase_to_;   // đích đang đi tới quái (để đổi đích giữa đường như client đuổi)
    // Server trả "mục tiêu ngoài tầm" (ack 2) cho quái này lúc bot thấy nó ở resync_at_. Bot đã hỏi lại chỗ đứng của quái (#496);
    // server trả chỗ khác thì đuổi tới đó như thường. Vẫn chỗ cũ thì lệch ở phía role (server dừng role ở nhịp storyboard 200 ms
    // gần nhất, bỏ qua vị trí trong C413): đi một chặng C107 trước để server đi lại từ vị trí bot đang tin, rồi mới đánh.
    int resync_actor_=0;geo::Position resync_at_;
    // #249: quái không có chỗ đứng nào đánh được. Bỏ con đó tới hết hạn (reply_ms) hoặc tới khi nó đổi chỗ, để chọn con
    // khác hoặc sang vùng quái khác; hết hạn thì xét lại, nên không con nào bị bỏ vĩnh viễn và bot không đứng yên.
    struct Unreachable { int map=0;geo::Position at;std::uint64_t until=0; };
    std::map<geo::ActorId,Unreachable> unreachable_;
    // #276: chỗ đánh mãi không trúng vì bị chắn. Quái và bãi trong radius quanh đó của mã quái monster bị bỏ qua tới until.
    struct Shut {int map=0,monster=0;geo::Position at;float radius=0;std::uint64_t until=0;std::string why;};
    std::vector<Shut> shut_;
    // Lần đầu đủ để con chắn về chỗ của nó. Chưa trúng đòn nào mà lại bị chắn tiếp thì mỗi lần gấp đôi, tối đa 4 lần: hai lần thử cách
    // nhau xa so với thời gian đánh trượt (khoảng 20 giây), và con chắn đuổi khắp các bãi thì không chạy vòng mãi.
    static constexpr std::uint64_t shut_ms=120000;
    std::pair<int,unsigned> strikes_{};   // mã quái, số chỗ liền nhau phải bỏ mà chưa trúng đòn nào
    static constexpr float whole_map=1e9f;
    mutable std::uint64_t now_=0;   // giờ của nhịp gần nhất, để hunt() biết chỗ nào hết hạn (hunt không nhận GameIo)
    bool seeking_=false;               // đã đi tới vùng quái mà chưa vào vùng nào và chưa thấy quái (#252)
    // #297: bãi trống thì nhớ chỗ đã nhìn và chọn chỗ đi xem kế tiếp. roaming_: đang đi xem (chưa thấy quái nào), mỗi 0,2 giây
    // nhìn quanh một lần; glancing_: chỉ quay lại nhìn điểm sinh này, thấy rõ là đủ.
    FieldSearch search_;
    bool roaming_=false;
    std::uint64_t roam_at_=0;
    std::optional<std::size_t> glancing_;
    std::uint64_t spawn_retry_=0;      // mọi vùng quái đều không có đường: lần thử kế tiếp (không tìm đường lại mỗi nhịp)
    geo::ActorId direct_logged_=-1;    // quái trong ô bị chặn đã log main-hunt=DIRECT
    // Client đuổi mục tiêu tới tầm − 20 rồi mới xuất chiêu (SkillManager_UseSkill.cs:575, ChaseTarget(target,
    // skillCastRange - 20)): luật của client, không phải ngưỡng hành vi của bot.
    static constexpr int client_chase_margin=20;
    // Vòng tự đánh và vòng đuổi mục tiêu của client chạy mỗi 0,2 giây (KTAutoFightManager_Define.cs:58,
    // KTLeaderMovingManager.cs:55): luật của client, không phải ngưỡng hành vi của bot (#286).
    static constexpr std::uint64_t client_loop_ms=200;
    std::uint64_t chase_at_=0;   // lần kế tiếp xem quái đang đuổi đã vào tầm chưa
    // #276: quái bám sát chắn đòn (AGENTS combat, mục "Quái chắn đòn").
    struct Guard {
        geo::ActorId id=0,foe=0;int map=0;       // con chắn đòn gần nhất; con đã phải tránh (0: không có)
        float reach=0;                           // khoảng cách tới bot lúc chắn: nó còn với tới từng này
        unsigned casts=0;                        // số đòn liên tiếp trúng con khác
        // Chiêu bị chắn (hoặc đo được là yếu hơn): tạm thôi dùng tới until và tới khi đã ra ít nhất một đòn chiêu khác, rồi thử lại.
        // Nhớ riêng từng chiêu: dùng chung thì chiêu chính bị chắn mãi sẽ khóa luôn chiêu còn đánh trúng (#276).
        struct Hold {std::uint64_t until=0;bool others=false;};
        std::map<int,Hold> skills;
        // Đang bị dồn thì đo từng chiêu: máu lấy của đúng mục tiêu và thời gian mỗi đòn chiếm, hunt_blocked_limit đòn gần nhất.
        struct Try {double damage=0,ms=1;bool missed=false;};
        std::map<int,std::vector<Try>> tries;
        int open=0;std::int64_t open_actor=0;    // đòn vừa đo chưa xét (0: không có): đợt đạn sau của nó còn cộng thêm máu
        bool again=false;                        // con vừa hứng đòn là quái nhiệm vụ: nhắm chính nó bằng chiêu đó đã rồi mới đổi chiêu
        geo::ActorId fresh=0;                    // con hứng đòn từ sau lần dời gần nhất: đánh được dù ở gần chỗ đã rời
        geo::ActorId landed=0;                   // chiêu vừa dời bot tới sát con này rồi mới trúng con khác ở chỗ cũ
        geo::ActorId focused=0;                  // quái nhiệm vụ vừa hứng đòn, đang được nhắm
        geo::ActorId front=0;                    // quái nhiệm vụ đứng trước con chắn đang được chọn
        std::set<geo::ActorId> passed;           // đã chọn vì đứng trước mà vẫn bị chắn: không chọn kiểu đó nữa
        std::vector<std::pair<geo::Position,float>> left;   // chỗ đã rời vì bị chắn, tầm đuổi của con chắn ở đó
        bool leaving=false,cornered=false;       // đang đi tới chỗ mới; dời không thoát hoặc hết chỗ dời
        bool aside=false;                        // bị dồn: từ đòn trúng gần nhất đã thử bước hẳn ra khỏi chỗ này một lần
        bool fled=false,far=false;               // đã dời mà chưa trúng đòn nào; lần dời gần nhất đã đủ xa để chắc chắn thoát
        std::uint64_t plain_until=0;             // chiêu chưa bị chắn không dùng được: đánh như thường tới lúc này
        std::uint64_t clear_until=0;             // đã dời: tới lúc này chưa quay lại chỗ cũ
    } guard_;
    // Quái đuổi trong tầm này quanh CHỖ Ở của nó (StartPos), ra tới mép thì bỏ đuổi và về chỗ ở (Monster_AI.cs:164-174).
    // Tầm đó là SeekRange của từng con (GameData::seek_range). Con không còn thấy thì trả 0.
    float leash(const contracts::CoreStateView& view,int map,geo::ActorId id)const{
        const auto& all=view.server_state->population.monsters;const auto it=all.find(id);
        return it!=all.end()&&it->second?seek(map,int(it->second->number(11))):0;
    }
    mutable std::set<int> seek_unknown_;
    // Tầm của con đang thấy. Mã lạ nghĩa là Config của bot khác Config của server: báo một lần.
    float seek(int map,int monster)const{
        const float out=seek_of(*data_,map,monster);
        if(!data_->seek_range(monster)&&seek_unknown_.insert(monster).second)
            std::cout<<"main-hunt=SEEK-UNKNOWN monster="<<monster<<" map="<<map<<" use="<<int(out)<<" task="<<task()<<"\n"<<std::flush;
        return out;
    }
    // Đánh mãi không trúng thì cả chỗ này bỏ, dù con chắn đuổi gần hơn: cỡ một bãi, số của bot.
    static constexpr float shut_place=600;
    // #308: tránh quái tự đánh (danger.hpp, AGENTS mục "Tránh quái tự đánh").
    struct Seen { int map=0;Threat threat;std::uint64_t until=0; };
    std::map<int,std::vector<Threat>> threats_;   // theo map, từ GameData
    std::vector<Seen> met_;                       // con đã áp sát bot, còn nhớ chỗ gặp
    std::uint64_t reckless_until_=0;              // không đi tới được bãi an toàn nào: tới lúc này săn như thường
    std::string avoided_;                         // dòng main-hunt=AVOID đã ghi
    // Nhớ chỗ gặp chừng này: đủ để đánh yên ở bãi khác, và mỗi bãi chỉ bị bỏ một lần trong khoảng này nên không chạy qua chạy lại.
    static constexpr std::uint64_t avoid_ms=300000;
    // Bãi và quái được đánh: clear là phần dư phải giữ (danger.hpp), range là tầm xa nhất của các chiêu.
    struct Field { HuntResource res;std::vector<Threat> threats;float clear=0,range=0; };
    // Quái đánh được từ xa nhất bao nhiêu: cấp 50 trở lên có chiêu tầm 520, dưới đó chỉ đòn 80 (KTMonsterAI_ScriptDefault.cs:44-75,
    // 183-235). Server viết cứng, không có trong GameData.
    static constexpr float monster_reach(int level){return level>=50?520:80;}
    // Không tới được tầm chiêu mạnh hơn của con này: tới hết hạn thì đánh bằng chiêu đang trong tầm.
    geo::ActorId stay_actor_=0;std::uint64_t stay_until_=0;
    // Farm trong một bãi (#331, HuntGoal::area, elite).
    HuntTally tally_;
    static constexpr std::uint64_t corpse_ms=3000;   // ngắn hơn mọi giờ hồi sinh, dài hơn nhịp server gom kết quả (500 ms)
    std::map<std::int64_t,std::uint64_t> felled_;
    int fight_kind_=0;
    bool reached_=false;                             // đủ số con nhờ see_fall: nhịp sau báo xong
    std::set<std::int64_t> held_;                    // con đã tính vào HuntTally::held
    std::map<std::int64_t,std::uint64_t> casters_;   // người chơi khác -> lần ra đòn gần nhất bot thấy
    unsigned lost_=0;                                // số chặng tới bãi liền nhau Mover bỏ giữa chừng
    static constexpr std::uint64_t others_ms=10000;  // AGENTS.md: ra đòn trong 10 giây gần nhất
    static constexpr unsigned lost_limit=3;          // chặng đi hỏng một, hai lần vì bị chặn đường thì còn thử lại
    struct CutOff { int map=0,monster=0; std::string why; std::vector<contracts::SpawnArea> areas; };
    std::optional<CutOff> cut_off_;   // mục tiêu chỉ đích danh vừa thôi vì không tới được
    unsigned cut_tries_=0;            // số lần không tới được nó kể từ lúc nhận mục tiêu, chỉ đếm khi chưa đánh trúng lần nào
    std::string cut_why_;
    bool struck_=false,field_open_=false;   // đã đánh trúng mục tiêu hiện tại; đã đi được tới ít nhất một bãi của nó
    std::string reason_,last_block_;
    contracts::SessionIdentity bound_;

    std::uint64_t decision_ms()const{return std::uint64_t(config_->integer("decision_ms"));}
    std::uint64_t reply_ms()const{return std::uint64_t(config_->integer("reply_ms"));}
    float arrival_tolerance()const{return float(config_->integer("arrival_tolerance"));}
    // HuntGoal.why là mã nhiệm vụ (giữ dòng log cũ "task=<id>").
    std::string task()const{return goal_&&!goal_->why.empty()?goal_->why:"0";}
    int task_id()const{
        int id=0;const auto t=task();
        auto [end,ec]=std::from_chars(t.data(),t.data()+t.size(),id);
        return ec==std::errc{}&&id>0?id:1;
    }
    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    // Quái, chỗ đứng của quái và của bot, để log đủ dữ kiện khi bị chặn (#249).
    std::string spot(int map,geo::ActorId id,geo::Position at,geo::Position here)const{
        std::ostringstream out;
        out<<" actor="<<id<<" monster="<<(goal_?goal_->monster:0)<<" map="<<map<<" x="<<int(at.x)<<" y="<<int(at.y)
           <<" hero-x="<<int(here.x)<<" hero-y="<<int(here.y)<<" distance="<<int((here-at).length());
        return out.str();
    }
    void exclude(const GameIo& io,geo::ActorId id,const std::string& why){
        const auto& world=*io.view.server_state;const auto& role=world.character.role;
        const auto mob=world.population.monsters.find(id);
        target_.denied(id);end_fight();count_cut(why);
        if(mob==world.population.monsters.end()||!mob->second)return;
        const int map=int(role.number(12));
        const geo::Position at{float(mob->second->number(6)),float(mob->second->number(7))};
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const auto grid=terrain(map);
        unreachable_[id]={map,at,io.now_ms+reply_ms()};
        std::cout<<"main-hunt=UNREACHABLE"<<spot(map,id,at,here)<<" blocked-cell="<<(grid&&!grid->walkable(at)?1:0)
                 <<" retry-ms="<<reply_ms()<<" task="<<task()<<" reason="<<why<<"\n"<<std::flush;
    }
    // Bỏ khỏi danh sách quái đang thấy những con còn trong hạn; trả số con đã bỏ.
    std::size_t drop_unreachable(std::vector<geo::Monster>& monsters,int map,geo::Position here,std::uint64_t now){
        std::erase_if(unreachable_,[&](const auto& e){return e.second.map!=map||now>=e.second.until;});
        // #276: bỏ quái ở chỗ đang bị chắn. Bot còn đứng trong đó thì chưa đánh con nào, đi hẳn ra trước đã.
        const bool shut=goal_&&!goal_->special;const auto* in=shut?shut_at(map,goal_->monster,here):nullptr;
        const bool inside=in&&(here-in->at).length()+arrival_tolerance()<in->radius;
        const auto strong=std::erase_if(monsters,[&](const geo::Monster& m){
            return clock().skipped(m.id,now)||(shut&&(inside||shut_at(map,goal_->monster,m.point)));});   // #298, #276
        return strong+std::erase_if(monsters,[&](const geo::Monster& m){
            const auto it=unreachable_.find(m.id);
            if(it==unreachable_.end())return false;
            if((m.point-it->second.at).length()<=arrival_tolerance())return true;
            unreachable_.erase(it);return false;   // quái đã đổi chỗ: xét lại ngay
        });
    }
    static std::optional<geo::Position> seen_at(const contracts::CoreStateView& view,geo::ActorId id){
        const auto& all=view.server_state->population.monsters;const auto mob=all.find(id);
        if(id<=0||mob==all.end()||!mob->second||mob->second->number(9)<=0)return {};
        return geo::Position{float(mob->second->number(6)),float(mob->second->number(7))};
    }
    // Đòn trúng con khác: đếm và log con chắn.
    void count_blocked(const contracts::CoreStateView& view,const Pending& p,std::uint64_t now){
        const auto id=geo::ActorId(p.hit.other());if(id<=0)return;
        if(guard_.map!=p.map)guard_={};
        guard_.id=guard_.fresh=id;guard_.map=p.map;++guard_.casts;
        if(!guard_.cornered)guard_.skills[p.skill]={now+reply_ms(),false};   // bị dồn rồi thì weigh quyết định
        if(guard_.front&&geo::ActorId(p.attack.target)==guard_.front)guard_.passed.insert(guard_.front);
        const auto& role=view.server_state->character.role;const auto at=seen_at(view,id);
        std::cout<<"main-hunt=BLOCKED actor="<<id;
        const float distance=at?(geo::Position{float(role.number(13)),float(role.number(14))}-*at).length():0;
        guard_.reach=at?std::min(distance,(p.from-*at).length()):0;   // chiêu xông dời bot ra xa, không phải con chắn với xa
        // Chiêu xông: server dời nhân vật (45016, 45020) nhưng đạn bay từ chỗ cũ, nên con hứng đòn nằm lại đó còn mục tiêu ở ngay
        // cạnh bot (KTSkillManager_Logic_Blink.cs:165-250, KTSkillManager_Logic_Action.cs:1016-1035). Nhận ra bằng vị trí server báo.
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const auto aimed=seen_at(view,geo::ActorId(p.actor));
        guard_.landed=here!=p.from&&aimed&&at&&(here-*aimed).length()<distance?geo::ActorId(p.actor):0;
        if(at)std::cout<<" monster="<<view.server_state->population.monsters.at(id)->number(11)<<" x="<<int(at->x)<<" y="<<int(at->y)
            <<" distance="<<int(distance);
        std::cout<<" skill="<<p.skill<<" casts="<<guard_.casts<<"/"<<config_->integer("hunt_blocked_limit")
                 <<" task="<<task()<<"\n"<<std::flush;
    }
    // Bị dồn: ghi kết quả đo của đòn vừa đóng. Đòn kết liễu chỉ lấy phần máu còn lại nên không đo.
    void measure(const Pending& p,bool missed,bool killed){
        if(!guard_.cornered)return;
        for(auto& [skill,hold]:guard_.skills)if(skill!=p.skill)hold.others=true;
        if(!missed&&guard_.skills.erase(p.skill))
            std::cout<<"main-hunt=RESUME skill="<<p.skill<<" actor="<<p.actor<<" amount="<<p.dealt<<" task="<<task()<<"\n"<<std::flush;
        if(killed)return;
        const double ms=strike_at_>p.sent?double(strike_at_-p.sent):1;
        guard_.tries[p.skill].push_back({missed?0.0:double(p.dealt),ms,missed});
        guard_.open=p.skill;guard_.open_actor=p.actor;
    }
    // Máu mỗi giây lên đúng mục tiêu. Bị né thì không tính, vì chiêu nào cũng bị né như nhau; toàn bị né thì là 0.
    double rate(int skill)const{
        const auto it=guard_.tries.find(skill);double damage=0,ms=0;
        if(it!=guard_.tries.end())for(const auto& t:it->second)if(t.missed||t.damage>0){damage+=t.damage;ms+=t.ms;}
        return ms>0?damage*1000/ms:0;
    }
    bool held(int skill,std::uint64_t now)const{const auto it=guard_.skills.find(skill);return it!=guard_.skills.end()&&
        (now<it->second.until||(guard_.cornered&&!it->second.others));}
    // Bị dồn: chiêu vừa dùng bị chắn, hoặc đã đo đủ số đòn, mà không hơn một chiêu đứng sau nó thì tạm thôi reply_ms rồi thử lại.
    // Chiêu vẫn trúng mà bị né hết thì chỉ thôi khi có chiêu khác để đổi sang.
    void weigh(const std::vector<Candidate>& usable,int weapon,std::uint64_t now){
        if(!guard_.cornered||!guard_.open||now<results_until_)return;
        const int skill=std::exchange(guard_.open,0);auto& tries=guard_.tries[skill];
        const auto limit=std::size_t(config_->integer("hunt_blocked_limit"));
        if(tries.size()>limit)tries.erase(tries.begin(),tries.end()-std::ptrdiff_t(limit));
        if(tries.back().missed?guard_.again:tries.size()<limit)return;
        const auto mine=rate(skill);double best=0;bool after=false,free=false;
        for(const auto& c:usable){
            if(after&&!held(c.id,now)&&fits(c,weapon)){free=true;best=std::max(best,rate(c.id));}
            after=after||c.id==skill;
        }
        if(mine>best||(!tries.back().missed&&!free))return;
        guard_.skills[skill]={now+reply_ms(),false};tries.clear();
        std::cout<<"main-hunt=HOLD skill="<<skill<<" per-second="<<int(mine)<<" other="<<int(best)<<" retry-ms="<<reply_ms()
                 <<" task="<<task()<<"\n"<<std::flush;
    }
    static bool fits(const Candidate& c,int weapon){return c.weapon==0||(c.weapon==11?weapon<=0||weapon==11:c.weapon==weapon);}
    // Con chắn không còn thấy: vẫn nhớ các chỗ đã rời, vì có thể chỉ do bot đã đi xa. Đã hết chỗ dời mà nó đi xa thì đánh lại
    // như thường.
    void review_guard(const contracts::CoreStateView& view,int map,geo::Position here){
        if(guard_.map!=map){guard_={};return;}
        if(guard_.id&&!seen_at(view,guard_.id)){guard_.id=0;guard_.casts=0;}
        const auto foe=seen_at(view,guard_.foe);
        if(guard_.foe&&!foe&&(guard_.cornered||guard_.left.empty())){guard_={};return;}
        if(guard_.cornered&&foe&&(here-*foe).length()>=leash(view,map,guard_.foe)+guard_.reach){guard_.cornered=false;guard_.casts=0;guard_.left.clear();}
    }
    // Trong vùng đuổi quanh một chỗ đã rời vì bị chắn.
    bool left_behind(geo::Position p)const{
        return std::any_of(guard_.left.begin(),guard_.left.end(),[&](const auto& old){return (p-old.first).length()<old.second+guard_.reach;});
    }
    // Chỗ mới để đứng, cách con chắn ít nhất `away` và ngoài vùng đuổi quanh mọi chỗ đã rời: cạnh quái nhiệm vụ cũng nằm ngoài
    // vùng đó (tới nơi là đánh được ngay) trước, rồi tâm bãi quái; mỗi nhóm gần bot trước.
    std::vector<geo::Position> refuges(const HuntResource& res,const Terrain& grid,const std::vector<geo::Monster>& monsters,
                                       geo::Position blocker,geo::Position here,int range,float away)const{
        const float radius=float(config_->integer("hunt_target_radius"));
        auto good=[&](geo::Position p){
            return grid.walkable(p)&&(p-blocker).length()>=away&&(p-here).length()>arrival_tolerance()&&
                !left_behind(p);
        };
        auto nearest=[&](std::vector<geo::Position>& v){
            std::stable_sort(v.begin(),v.end(),[&](auto a,auto b){return (here-a).length()<(here-b).length();});};
        std::vector<geo::Position> out,fields;
        for(const auto& mob:monsters){
            const auto delta=here-mob.point;const auto length=delta.length();
            if(length<=0||length>radius||left_behind(mob.point))continue;
            const auto point=mob.point+delta*(float(range)*0.45f/length);
            if(good(point)&&grid.strikes(point,mob.point))out.push_back(point);
            else if(good(mob.point))out.push_back(mob.point);
        }
        for(const auto& p:res.spawns)if(good(p))fields.push_back(p);
        nearest(out);nearest(fields);out.insert(out.end(),fields.begin(),fields.end());
        return out;
    }
    // Bị dồn, không bãi nào khác để tới: một chỗ trống bất kỳ quanh con chắn, đủ xa để nó chắc chắn bỏ đuổi, gần bot trước.
    std::vector<geo::Position> open_ground(const Terrain& grid,const Field* safe,geo::Position blocker,geo::Position here,float away)const{
        std::vector<geo::Position> out;
        constexpr int turns=16;
        for(int i=0;i<turns;++i){
            const float a=float(i)*2*3.14159265f/turns;const auto p=blocker+geo::Position{std::cos(a),std::sin(a)}*(away+1);
            if(grid.walkable(p)&&(!safe||margin(safe->threats,p)>=std::min(0.f,safe->clear)))out.push_back(p);
        }
        std::stable_sort(out.begin(),out.end(),[&](auto a,auto b){return (here-a).length()<(here-b).length();});
        return out;
    }
    // Quái nhiệm vụ đứng trước con chắn trên đường đạn, gần bot nhất. Đạn trúng con có hình chiếu lên đường bay gần chỗ bắn hơn,
    // con sát bot ở phía sau thì tính là 0 (KTBulletManager_Core.cs:180-250). Vì vậy gần bot hơn con chắn chưa đủ: phải cùng
    // phía với nó.
    geo::ActorId in_front(const contracts::CoreStateView& view,const std::vector<geo::Monster>& monsters,geo::Position here)const{
        const auto blocker=guard_.casts?seen_at(view,guard_.id):std::nullopt;if(!blocker)return 0;
        const auto to=*blocker-here;geo::ActorId best=0;float least=0;
        for(const auto& m:monsters){
            const auto aim=m.point-here;const auto length=aim.length();
            if(m.id==guard_.id||length<=0||guard_.passed.contains(m.id)||(best&&length>=least))continue;
            if((to.x*aim.x+to.y*aim.y)/length>length){best=m.id;least=length;}
        }
        return best;
    }
    // Phải xử lý con chắn: đủ hunt_blocked_limit đòn liên tiếp, hoặc vừa dời xong vẫn bị chính nó chắn (nó bám theo).
    bool must_leave()const{
        return guard_.id&&!guard_.cornered&&(guard_.casts>=std::uint64_t(config_->integer("hunt_blocked_limit"))||
            (guard_.fled&&guard_.casts>0&&guard_.id==guard_.foe));
    }
    // Bị dồn mà vẫn đủ hunt_blocked_limit đòn không trúng: chiêu nào cũng bị chắn. Bước hẳn ra xa một lần cho con chắn về chỗ của nó.
    bool must_step_out()const{
        return guard_.id&&guard_.cornered&&!guard_.aside&&guard_.casts>=std::uint64_t(config_->integer("hunt_blocked_limit"));
    }
    // true: đã đi tới chỗ mới.
    bool leave_blocker(GameIo& io,const HuntResource& res,const Terrain& grid,const std::vector<geo::Monster>& monsters,
                       int map,geo::Position here,int range,const Field* safe){
        const bool out=guard_.cornered;if(out)guard_.aside=true;
        const auto blocker=*seen_at(io.view,guard_.id);const auto casts=std::exchange(guard_.casts,0u);
        // Không biết chỗ ở của con chắn, chỉ biết nó cách chỗ đó dưới tầm đuổi của nó. Lần đầu dời ra ngoài vùng đuổi tính từ chỗ
        // nó đang đứng: thường đủ, vì nó đã đuổi về phía bot. Vẫn bị chính nó chắn thì cộng thêm một lần tầm đó: chỗ ở của
        // nó ở đâu thì chỗ mới cũng ngoài vùng đuổi. Đã dời đủ xa mà vẫn bị chắn ngay thì thôi dời.
        const bool again=guard_.id==guard_.foe;const float seek=leash(io.view,map,guard_.id),reach=seek+guard_.reach;
        std::vector<geo::Position> spots;
        if(guard_.id!=guard_.foe)guard_.far=false;
        const bool stuck=guard_.fled&&again&&guard_.far;
        guard_.foe=guard_.id;guard_.fresh=0;guard_.left.push_back({here,seek});
        bool far=again;
        if(out){far=true;spots=open_ground(grid,safe,blocker,here,reach+seek);}
        else if(!stuck){
            spots=refuges(res,grid,monsters,blocker,here,range,reach+(far?seek:0));
            if(spots.empty()&&far&&!guard_.fled){far=false;spots=refuges(res,grid,monsters,blocker,here,range,reach);}
        }
        for(const auto& to:spots){
            if(!go(map,to,"monster="+std::to_string(goal_->monster)+" blocked-by="+std::to_string(guard_.id)))continue;
            moving_=true;chase_to_.reset();std::string refusal;
            const auto r=drive_mover(io,&refusal);
            if(!moving_&&r==TickResult::working)continue;   // không có đường: thử chỗ khác
            std::cout<<"main-hunt=RELOCATE from="<<guard_.id<<" casts="<<casts<<" x="<<int(here.x)<<" y="<<int(here.y)
                     <<" to-x="<<int(to.x)<<" to-y="<<int(to.y)<<" away="<<int((to-blocker).length())<<" task="<<task()<<"\n"<<std::flush;
            guard_.leaving=guard_.fled=true;guard_.cornered=false;guard_.far=far;target_.reset();end_fight();++attempts_;wait_until_=0;last_block_.clear();
            return true;
        }
        if(out)return false;
        guard_.cornered=true;guard_.tries.clear();guard_.open=0;for(auto& [skill,hold]:guard_.skills)hold.others=false;
        std::cout<<"main-hunt=CORNERED from="<<guard_.id<<" casts="<<casts<<" x="<<int(here.x)<<" y="<<int(here.y)
                 <<" task="<<task()<<"\n"<<std::flush;
        return false;
    }
    // ----- Tối đa bao lâu một con quái (#298, AGENTS.md mục cùng tên) -----
    // Phần đồ cộng thêm vào cấp chiêu. Server chỉ gửi một tổng chung cho mọi chiêu, gộp cả ngựa đang cưỡi và buff (SkillData.BonusLevel,
    // KT_TCPHandler_Skill.cs:39). Ngựa và buff chỉ cộng, nên phần của đồ là số nhỏ nhất đã thấy khi mặc đúng bộ đồ đó.
    class GearBonus {
        std::map<std::vector<std::array<std::int64_t,4>>,int> least_;   // từng món: ô, mã dòng, mã món, cường hóa
    public:
        int of(std::span<const wire::Object> goods,const std::vector<LearnedRow>& learned){
            if(learned.empty())return 0;
            std::vector<std::array<std::int64_t,4>> worn;
            for(const auto& row:goods)if(const auto slot=wire::number(row,3,-1);slot>=0&&slot!=horse_slot)
                worn.push_back({slot,wire::number(row,1),wire::number(row,2),wire::number(row,4)});
            std::sort(worn.begin(),worn.end());
            const int now=std::min_element(learned.begin(),learned.end(),[](const auto& a,const auto& b){return a.bonus<b.bonus;})->bonus;
            auto& least=least_.try_emplace(std::move(worn),now).first->second;
            return least=std::min(least,now);
        }
    };
    mutable GearBonus gear_bonus_;
    std::optional<PowerMark> mark_of(const ktmcore::session::World& world)const{
        const auto learned=learned_rows(world);
        if(!learned)return {};   // server chưa gửi danh sách kỹ năng: chưa biết
        PowerMark m;m.level=int(world.character.role.number(5));
        for(const auto& row:world.goods.storage.rows(0))
            if(const auto slot=wire::number(row,3,-1);slot>=0&&slot!=horse_slot)m.gear[int(slot)]={int(wire::number(row,2)),int(wire::number(row,4))};
        const int bonus=gear_bonus_.of(world.goods.storage.rows(0),*learned);
        for(const auto& l:*learned)m.skills[l.id]=l.level+bonus;
        return m;
    }
    void sync_power(){
        if(!world_)return;
        if(auto m=mark_of(*world_)){
            meter_.sync(*data_,*m);solo_.power(std::move(*m));
            if(refused_mark_!=solo_.mark()){refused_mark_=solo_.mark();refused_buffs_.clear();}
        }
    }
    // ----- Bãi do người gọi đưa (#387, AGENTS.md mục "Đánh trong phụ bản") -----
    bool handed_=false;   // lúc nhận mục tiêu, Mover còn đang đi theo lệnh của người gọi
    static bool lent(const HuntGoal& goal){return !goal.areas.empty();}
    static bool same_areas(const std::vector<contracts::SpawnArea>& a,const std::vector<contracts::SpawnArea>& b){
        return std::equal(a.begin(),a.end(),b.begin(),b.end(),[](const auto& x,const auto& y){
            return x.at.x==y.at.x&&x.at.y==y.at.y&&x.radius==y.radius&&x.count==y.count;});
    }
    // Quái đứng ở đâu theo mục tiêu này. here: map đang đứng, 0 khi chưa biết; bãi được đưa chỉ có ở đó.
    std::vector<contracts::MonsterSpawn> spawns_of(const HuntGoal& goal,int here)const{
        if(!lent(goal))return data_->spawns(goal.monster);
        if(here<=0||(goal.map>0&&goal.map!=here))return {};
        contracts::MonsterSpawn s;s.map=here;s.monster=goal.monster;s.ordinary=true;s.areas=goal.areas;
        s.level=world_?int(world_->character.role.number(5)):0;   // người gọi không biết cấp quái; chỉ dùng để đoán tầm đánh của nó
        return {std::move(s)};
    }
    int here_map()const{return world_?int(world_->character.role.number(12)):0;}
    // Đòn của mình vào quái không thường: dữ liệu nói vậy, hoặc trong bãi được đưa là trùm (loại 3), là con đang nhắm loại 4, 5 (Tần Lăng, #397).
    void measure_boss(const ktmcore::protocol::Hit& h,const GameIo& io){
        if(!config_||!io.view.server_state||role_dead(io.view))return;   // độc còn trừ máu sau khi bot chết: không phải lúc đang đánh
        const auto& world=*io.view.server_state;
        const auto mob=world.population.monsters.find(h.target);
        if(mob==world.population.monsters.end()||!mob->second){if(h.target!=boss_.actor())return;}
        else{
            const int code=int(mob->second->number(11)),map=int(world.character.role.number(12));
            const auto known=data_->spawns(code);
            const auto kind=mob->second->number(17);
            const bool picked=goal_&&lent(*goal_)&&goal_->monster==code&&(kind==3||((kind==4||kind==5)&&h.target==(pending_?pending_->actor:fight_target_)));
            if(!picked&&
               std::none_of(known.begin(),known.end(),[&](const auto& s){return s.map==map&&!s.ordinary;}))return;
        }
        if(h.target!=boss_.actor())boss_gone(0,io);   // chốt đoạn của con trước rồi mới đo con mới
        boss_.hit(h.target,h.amount,io.now_ms,std::uint64_t(config_->integer("hunt_probe_ms")),KillClock::rest_ms);
    }
    // Dòng sát thương cuối có thể còn máu: server báo chết bằng 183 (máu 0) hoặc xóa quái, không phải lúc nào cũng gửi dòng về 0.
    void boss_gone(int command,const GameIo& io){
        if(boss_.actor()==0||!io.view.server_state)return;
        const auto& monsters=io.view.server_state->population.monsters;const auto mob=monsters.find(boss_.actor());
        if(mob==monsters.end()||!mob->second||(command==183&&mob->second->number(9)==0))boss_.ended();
    }
    std::int64_t config_hp(int map,int monster)const{
        for(const auto& s:data_->spawns(monster))if((map<=0||s.map==map)&&s.max_hp>0)return s.max_hp;
        return 0;
    }
    // Thôi mục tiêu đang săn. Đang đi thì dừng ở chỗ bot đang đứng.
    void drop_goal(){
        goal_.reset();target_.reset();end_fight();wait_until_=0;seeking_=false;search_.reset();
        if(moving_&&mover_.walking())mover_.cancel();
    }
    // Số nhiệm vụ ở cuối HuntGoal::why ("254", "army 7000"), cùng số với các dòng main-power của hoạt động.
    static std::string quest_id(const std::string& why){const auto id=why.substr(why.find_last_of(' ')+1);return id.empty()?"0":id;}
    // Mục tiêu quá sức: ghi lại, thôi săn. hunt cùng mục tiêu trả false tới khi mạnh lên, đổi mốc hoặc đánh thử.
    void give_up(const HuntGoal& goal,int map,TooStrong why,std::int64_t hp_left){
        why.map=map;why.monster=goal.monster;
        why.party=std::max(1,goal.party);why.usual=usual_rate();why.count=++refusals_;
        too_strong_=(with_party(goal)?team_:solo_).refuse(goal.map,why);
        const auto& t=*too_strong_;
        static constexpr const char* names[]={"forecast","slow","healing","limit","defeat"};
        const auto missing=std::max<std::int64_t>(0,std::int64_t(std::ceil(double(t.hp)*1000/double(t.limit_ms)-t.rate)));
        std::cout<<"main-power=REFUSE task="<<quest_id(goal.why)<<" monster="<<t.monster<<" map="<<t.map<<" why="<<names[int(t.why)]<<" hp="<<t.hp<<" rate="<<std::llround(t.rate)
                 <<" need-ms="<<t.need_ms<<" limit-ms="<<t.limit_ms<<" fought-ms="<<t.fought_ms<<" hp-left="<<hp_left<<" short-dps="<<missing;
        if(t.party>1)std::cout<<" party="<<t.party;
        std::cout<<" name="<<monster_name(t.map,t.monster)<<"\n"<<std::flush;
        say_too_strong();drop_goal();
    }
    void say_too_strong(){
        const auto& t=*too_strong_;
        if(t.why==PowerWhy::defeat){reason_="quái "+std::to_string(t.monster)+" đã hạ bot, mạnh lên mới đánh lại";return;}
        reason_="quái "+std::to_string(t.monster)+" quá sức: "+(t.need_ms?"cần "+std::to_string((t.need_ms+999)/1000)+" giây":std::string("máu không giảm"))+
            ", tối đa "+std::to_string(t.limit_ms/1000)+" giây";
    }
    // Một con riêng lẻ nhiều máu hơn quái thường cùng mã (Tinh Anh), hoặc một con xui của loại đã hạ được: chỉ bỏ con đó, chọn con khác.
    bool elite(std::int64_t hp,int map)const{const auto usual=config_hp(map,goal_->monster);return usual>0&&hp>usual;}
    TickResult skip_one(const GameIo& io,std::int64_t actor,std::int64_t hp,std::uint64_t need,std::uint64_t until=KillClock::forever){
        std::cout<<"main-power=SKIP task="<<quest_id(goal_->why)<<" actor="<<actor<<" monster="<<goal_->monster<<" hp="<<hp<<" need-ms="<<need<<" limit-ms="<<clock().rule().limit_ms
                 <<" name="<<monster_name(int(world_->character.role.number(12)),goal_->monster)<<"\n"<<std::flush;
        if(const auto mob=world_->population.monsters.find(actor);mob!=world_->population.monsters.end()&&mob->second&&big_kind(*mob->second))note_held(actor);
        clock().skip(actor,until);target_.denied(geo::ActorId(actor));end_fight();next_=io.now_ms;
        if(moving_&&mover_.walking())mover_.cancel();
        return TickResult::working;
    }
    // ----- Farm trong một bãi (#331, AGENTS.md mục "Farm Tinh Anh, Thủ Lĩnh") -----
    void count_kill(int kind){++(kind==1?tally_.elite:kind==2?tally_.leader:tally_.normal);}
    // Mình đã đưa con này về 0 máu. Nhớ một lúc để dòng tới sau của cùng đòn (see_fall) không đếm lại; mã actor được dùng lại khi hồi sinh.
    void felled(std::int64_t actor,int kind,std::uint64_t now){felled_[actor]=now;++kills_;attempts_=0;count_kill(kind);}
    [[nodiscard]] bool enough()const{return goal_&&goal_->kills>0&&goal_->drop_count==0&&kills_>=goal_->kills;}
    // Quái chết ngoài đòn đang chờ (KiemTheMobile#397): nhịp sau của đòn đã chốt lúc quái còn máu, độc, hoặc chiêu lan trúng con bên cạnh.
    void see_fall(const ktmcore::protocol::Hit& h,const GameIo& io){
        if(h.hp!=0||h.amount<=0||!goal_||(pending_&&pending_->actor==h.target))return;
        const auto& monsters=io.view.server_state->population.monsters;const auto mob=monsters.find(h.target);
        const bool seen=mob!=monsters.end()&&mob->second,mine=h.target==fight_target_;
        if(!mine&&(!seen||int(mob->second->number(11))!=goal_->monster))return;
        std::erase_if(felled_,[&](const auto& f){return io.now_ms-f.second>corpse_ms;});
        if(felled_.contains(h.target))return;
        felled(h.target,seen?int(mob->second->number(17)):fight_kind_,io.now_ms);
        if(mine&&!goal_->special)clock().hit(h.target,int(io.view.server_state->character.role.number(12)),goal_->monster,0,0,io.now_ms,false);
        std::cout<<"main-hunt=FELLED task="<<task()<<" target="<<h.target<<" kills="<<kills_<<"\n"<<std::flush;
        if(mine){target_.confirmed_dead(geo::ActorId(h.target),io.view.session);end_fight();}
        reached_=enough();
    }
    void note_held(std::int64_t actor){if(goal_&&goal_->area>=0&&held_.insert(actor).second)++tally_.held;}
    // Ai đang đánh trong bãi, và con to nào đang đứng đó mà tính trước là quá mốc (kể cả khi chỉ săn con thường).
    void watch_area(std::uint64_t now){
        if(!goal_||goal_->area<0||!world_)return;
        const auto& role=world_->character.role;const int map=int(role.number(12));
        const auto* res=goal_->map==map?resource(map,*goal_):nullptr;
        tally_.others=0;if(!res)return;
        std::erase_if(casters_,[&](const auto& c){return now-c.second>others_ms;});
        const auto fighting=[&](const auto& rows){
            for(const auto& [id,row]:rows)if(row&&casters_.contains(id)&&row->number(12)==map&&
                in_spawn_area(*res,{float(row->number(13)),float(row->number(14))}))++tally_.others;};
        fighting(world_->character.peers);fighting(world_->character.bots);
        for(const auto& [id,mob]:world_->population.monsters){
            if(!mob||mob->number(11)!=goal_->monster||mob->number(9)<=0||!big_kind(*mob)||
               !in_spawn_area(*res,{float(mob->number(6)),float(mob->number(7))}))continue;
            if(!may_start(kill_need_ms(mob->number(9),clock().rate()),clock().rule())&&!clock().fight(id))note_held(id);
        }
    }
    // Đòn của người chơi khác: 45010 (ra chiêu) hoặc kết quả đòn của họ.
    void watch_casters(const ktmcore::session::WorldEvent& ev,const GameIo& io){
        if(!goal_||goal_->area<0||!io.view.server_state)return;
        const auto& people=io.view.server_state->character;
        const auto saw=[&](std::int64_t id){
            if(id!=io.view.session.role_id&&(people.peers.contains(id)||people.bots.contains(id)))casters_[id]=io.now_ms;};
        if(ev.combat.skill)saw(wire::number(*ev.combat.skill,1));
        for(const auto& h:ev.combat.hits)saw(h.hit.source);
    }
    // Chỉ quái trong bãi, tính thêm tầm đánh: đứng trong bãi vẫn đánh tới con vừa ra khỏi mép. Bãi là hình vuông như in_spawn_area.
    void keep_area(const HuntResource& res,SkillScene& seen,const GameIo& io)const{
        if(goal_->area<0)return;
        std::erase_if(seen.monsters,[&,range=reach_of(res,seen.learned,io)](const auto& m){return !near_area(res,m.point,range);});
    }
    // Tầm xa nhất của các chiêu đang dùng được.
    float reach_of(const HuntResource& res,const std::vector<LearnedRow>& learned,const GameIo& io)const{
        float range=float(res.rule.range);
        for(const auto& c:candidates(cast_context(io.view,learned),learned))range=std::max(range,float(c.range));
        return range;
    }
    static bool near_area(const HuntResource& res,geo::Position p,float range){
        const auto& a=res.areas.front();const float reach=float(a.radius)+range;
        return std::abs(p.x-float(a.at.x))<=reach&&std::abs(p.y-float(a.at.y))<=reach;
    }
    // Tinh Anh, Thủ Lĩnh đánh được, gần bot nhất; 0 khi không có.
    geo::ActorId big_target(const std::vector<geo::Monster>& monsters,geo::Position here)const{
        geo::ActorId best=0;float least=0;
        if(goal_->elite)for(const auto& m:monsters){
            const auto mob=world_->population.monsters.find(m.id);const float away=(m.point-here).length();
            if(mob!=world_->population.monsters.end()&&mob->second&&big_kind(*mob->second)&&(!best||away<least)){best=m.id;least=away;}
        }
        return best;
    }
    void count_cut(const std::string& why){
        if(goal_&&goal_->special&&!struck_){++cut_tries_;cut_why_=why;}
    }
    // Dữ liệu không có bãi nào đánh được cho mục tiêu này: đứng chờ bao lâu cũng vậy.
    bool no_field(const HuntGoal& goal){
        const auto spawns=spawns_of(goal,here_map());
        return std::none_of(spawns.begin(),spawns.end(),[&](const auto& s){
            return (goal.map<=0||s.map==goal.map)&&resource(s.map,goal);});
    }
    // #363, AGENTS.md "Không tới được mục tiêu đặc biệt": thôi mục tiêu, hunt trả false tới khi người gọi stop, để nó đổi hướng.
    TickResult cut_off(int map){
        const auto why=cut_why_;
        cut_off_={goal_->map,goal_->monster,"không tới được quái "+std::to_string(goal_->monster)+" ở map "+std::to_string(map)+": "+why,goal_->areas};
        std::cout<<"main-hunt=CUT-OFF monster="<<goal_->monster<<" map="<<map<<" task="<<task()<<" reason="<<why<<"\n"<<std::flush;
        drop_goal();reason_=cut_off_->why;
        return TickResult::idle;
    }
    // Không tới được bãi được giao: thôi mục tiêu, để hoạt động train chọn bãi khác.
    // threat: tới được, nhưng một con tự đánh đang đuổi bot ở đó (#421).
    TickResult area_lost(int map,const Threat* threat=nullptr){
        const auto why=(threat?"quái tự đánh "+std::to_string(threat->monster)+" chiếm bãi ":std::string("không tới được bãi "))+
            std::to_string(goal_->area)+" của quái "+std::to_string(goal_->monster)+" ở map "+std::to_string(goal_->map);
        std::cout<<"main-hunt=AREA-LOST monster="<<goal_->monster<<" map="<<goal_->map<<" area="<<goal_->area<<" from-map="<<map;
        if(threat)std::cout<<" threat="<<threat->monster<<" actor="<<threat->actor;
        std::cout<<" task="<<task()<<"\n"<<std::flush;
        drop_goal();reason_=why;
        return TickResult::idle;
    }
    // Hết quái trong bãi: đứng giữa bãi chờ hồi sinh, không đi tìm ở bãi khác.
    TickResult wait_in_area(GameIo& io,const HuntResource& res,int map,geo::Position here){
        const auto middle=res.spawns.front();
        if((here-middle).length()>arrival_tolerance()&&io.now_ms>=spawn_retry_){
            if(go(map,middle,"monster="+std::to_string(goal_->monster)+" area="+std::to_string(goal_->area))){
                moving_=roaming_=true;chase_to_.reset();roam_at_=io.now_ms+client_loop_ms;
                const auto r=drive_mover(io);
                if(moving_||r!=TickResult::working){target_.admitted(-1);last_block_.clear();return r;}
            }
            if(!in_spawn_area(res,here))return area_lost(map);
            spawn_retry_=io.now_ms+reply_ms();   // đã ở trong bãi, chỉ không vào được đúng giữa
        }
        block("waiting for visible quest monsters");
        return TickResult::working;
    }
    // Trước khi đánh: tính bằng máu thật của con vừa chọn. nullopt: được đánh.
    std::optional<TickResult> forecast(const GameIo& io,int map,const geo::Monster& mob){
        if(goal_->special||goal_->trial||with_party(*goal_)||clock().fight(mob.id))return {};
        const auto rate=clock().rate();const auto need=kill_need_ms(mob.hp,rate);
        if(may_start(need,clock().rule()))return {};
        if(elite(mob.hp,map))return skip_one(io,mob.id,mob.hp,*need);
        TooStrong why;why.hp=mob.hp;why.rate=*rate;why.need_ms=*need;
        give_up(*goal_,map,why,mob.hp);
        return TickResult::idle;
    }
    // Bot vừa chết lúc đang săn là thua (#308, AGENTS.md mục "Bot chết là thua"). Lúc chết Sống sót giữ nhịp nên phải xét ở observe.
    void watch_death(const GameIo& io){
        if(!io.view.fresh_for(io.view.session))return;
        const auto& role=io.view.server_state->character.role;
        const bool fell=alive_&&role_dead(io.view);alive_=role.number(16)>0;
        if(!fell||!goal_||goal_->special||goal_->area>=0||with_party(*goal_)||(goal_->kills>0&&goal_->drop_count==0&&kills_>=goal_->kills))return;
        const int map=int(role.number(12));const auto spawns=spawns_of(*goal_,map);
        if(goal_->map>0?goal_->map!=map:std::none_of(spawns.begin(),spawns.end(),[&](const auto& s){return s.map==map;}))return;
        world_=io.view.server_state;now_=io.now_ms;
        TooStrong why;why.why=PowerWhy::defeat;why.hp=config_hp(map,goal_->monster);why.rate=usual_rate();
        std::int64_t left=why.hp;
        if(const auto* f=clock().fight(clock().current());f&&!f->points.empty()){
            why.hp=f->hp;left=f->points.back().hp;why.fought_ms=f->points.back().fought_ms;
            const auto look=watch_kill(f->points,clock().rule());
            if(why.fought_ms-f->points.front().fought_ms>=clock().rule().probe_ms&&!only_missed(*f,look))why.rate=look.rate;
        }
        why.need_ms=kill_need_ms(why.hp,why.rate).value_or(0);
        give_up(*goal_,map,why,left);
    }
    // Đang đánh: xét lại từ máu quái giảm thật. nullopt: đánh tiếp.
    std::optional<TickResult> review_fight(GameIo& io){
        if(!goal_||goal_->special||!clock().current())return {};
        const auto actor=clock().current();const auto look=clock().outlook();
        if(look.verdict==KillVerdict::go)return {};
        const auto& f=*clock().fight(actor);
        if(only_missed(f,look))return leave_place(io);
        if(!with_party(*goal_)&&elite(f.hp,f.map))return skip_one(io,actor,f.hp,look.total_ms);
        if(!with_party(*goal_)&&clock().proven(f)){   // con xui: đánh tiếp tới mốc, hết mốc mới bỏ riêng nó
            if(spent_&&look.verdict==KillVerdict::healing)return leave_place(io,true);   // #421: không phải xui, đòn thường không hạ nổi nó
            if(f.points.back().fought_ms<clock().rule().limit_ms)return {};
            if(!clock().overrun(f.monster))return skip_one(io,actor,f.hp,look.total_ms,now_+shut_ms);
        }
        TooStrong why;why.why=look.verdict==KillVerdict::slow?PowerWhy::slow:look.verdict==KillVerdict::healing?PowerWhy::healing:PowerWhy::limit;
        why.hp=f.hp;why.rate=look.rate;why.need_ms=look.total_ms;why.fought_ms=f.points.back().fought_ms;
        give_up(*goal_,f.map,why,f.points.back().hp);
        return TickResult::idle;
    }
    // ----- Chỗ bị chắn: trở ngại tạm thời, không phải quái quá sức (#276, AGENTS.md mục "Quái chắn đòn") -----
    const Shut* shut_at(int map,int monster,geo::Position p)const{
        for(const auto& s:shut_)if(s.map==map&&s.monster==monster&&now_<s.until&&(p-s.at).length()<s.radius)return &s;
        return nullptr;
    }
    // Bãi còn săn được của quái đang săn; nullopt khi không bãi nào bị chắn.
    std::optional<HuntResource> open_part(int map,const HuntResource& res)const{
        const auto blocked=[&](geo::Position p){return shut_at(map,goal_->monster,p)!=nullptr;};
        if(goal_->special||std::none_of(res.spawns.begin(),res.spawns.end(),blocked))return {};
        auto part=res;std::erase_if(part.spawns,blocked);
        std::erase_if(part.areas,[&](const auto& a){return blocked({float(a.at.x),float(a.at.y)});});
        return part;
    }
    // Mọi bãi của mục tiêu đều đang bị chắn thì trả lý do cho người đọc; còn bãi nào thì rỗng.
    std::string closed(const HuntGoal& goal){
        std::string why;if(goal.special)return why;
        for(const auto& s:spawns_of(goal,here_map())){
            if(goal.map>0&&s.map!=goal.map)continue;
            const auto* r=resource(s.map,goal);
            if(!r||(world_&&int(world_->character.role.number(5))<r->rule.min_level))continue;
            for(const auto& p:r->spawns){const auto* x=shut_at(s.map,goal.monster,p);if(!x)return {};why=x->why;}
        }
        return why;
    }
    // Không tới được bãi nào còn lại ở map này: coi như cả map đang bị chắn, tới cùng hạn.
    void shut_map(int map){
        const auto it=std::find_if(shut_.rbegin(),shut_.rend(),[&](const Shut& s){return s.monster==goal_->monster&&now_<s.until;});
        if(it==shut_.rend())return;
        auto all=*it;all.map=map;all.radius=whole_map;shut_.push_back(std::move(all));
    }
    // Đánh mãi không trúng ở đây: nhớ chỗ này shut_ms, sang bãi khác của cùng mục tiêu; hết bãi thì rest.
    // spent: hết nội lực mà máu quái không giảm (#421). Cùng cách rời chỗ: đi khỏi đó thì nội lực hồi lại.
    TickResult leave_place(GameIo& io,bool spent=false){
        const auto& role=io.view.server_state->character.role;const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const auto foe=spent?std::nullopt:seen_at(io.view,guard_.id);
        strikes_=strikes_.first==goal_->monster?std::pair{goal_->monster,strikes_.second+1}:std::pair{goal_->monster,1u};
        const auto pause=shut_ms<<std::min(strikes_.second-1,2u);
        Shut s;s.map=map;s.monster=goal_->monster;s.at=foe.value_or(here);s.until=now_+pause;
        s.radius=std::max(shut_place,foe?leash(io.view,map,guard_.id):longest_seek(*data_,map))+(foe?guard_.reach:0);
        const auto named=[&](int code){const auto name=monster_name(map,code);return "quái "+(name.empty()?"":name+" ")+std::to_string(code);};
        s.why=(spent?"hết nội lực, đòn thường không hạ được ":"đánh mãi không trúng ")+named(goal_->monster)+(foe?" vì bị "+named(int(io.view.server_state->population.monsters.at(guard_.id)->number(11)))+
            " chắn":"")+" ở map "+std::to_string(map)+" ("+std::to_string(int(s.at.x))+", "+std::to_string(int(s.at.y))+"), lát nữa thử lại";
        std::cout<<"main-hunt="<<(spent?"SPENT":"STUCK")<<" monster="<<goal_->monster<<" blocked-by="<<(foe?guard_.id:0)<<" map="<<map<<" x="<<int(s.at.x)<<" y="<<int(s.at.y)
                 <<" casts="<<guard_.casts<<" dry-ms="<<clock().dry_ms(goal_->monster)<<" retry-ms="<<pause<<" task="<<task()<<"\n"<<std::flush;
        std::erase_if(shut_,[&](const Shut& x){return now_>=x.until;});
        for(auto& x:shut_)if(x.monster==s.monster)x.until=std::max(x.until,s.until);
        shut_.push_back(std::move(s));
        clock().trial(goal_->map,goal_->monster);   // quay lại thì đo từ đầu: lúc bị chắn không nói lên sức của bot
        guard_={};target_.reset();end_fight();search_.reset();seeking_=false;wait_until_=0;last_block_.clear();next_=io.now_ms;
        const auto why=closed(*goal_);
        return why.empty()?TickResult::working:rest(io,why);
    }
    // Không còn bãi nào: thôi ra đòn, bước ra khỏi tầm con chắn, để hoạt động nhường lượt. hunt trả false tới khi có chỗ hết hạn.
    TickResult rest(GameIo& io,const std::string& why){
        const auto& role=io.view.server_state->character.role;const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        std::cout<<"main-hunt=REST monster="<<goal_->monster<<" map="<<map<<" task="<<task()<<" reason="<<why<<"\n"<<std::flush;
        std::vector<geo::Position> spots;
        const auto near=std::find_if(shut_.begin(),shut_.end(),[&](const Shut& s){
            return s.map==map&&now_<s.until&&s.radius<whole_map&&(here-s.at).length()<s.radius;});
        if(const auto grid=terrain(map);grid&&near!=shut_.end()){
            const auto* res=resource(map,*goal_);const auto safe=res?safe_field(*res,map,io):std::nullopt;
            spots=open_ground(*grid,safe?&*safe:nullptr,near->at,here,near->radius);
        }
        const auto label="task="+task()+" leave-blocker=1";
        drop_goal();too_strong_.reset();
        TickResult r=TickResult::idle;
        for(const auto& to:spots){
            if(!mover_.go({map,{int(to.x),int(to.y)},0,label}))continue;
            moving_=true;chase_to_.reset();std::string refusal;
            r=drive_mover(io,&refusal);
            if(moving_||r!=TickResult::working)break;
            r=TickResult::idle;
        }
        if(r!=TickResult::failed)reason_=why;
        return r;
    }
    // Không trúng con nào quá lâu: hết cách đổi chỗ thì sau hai lần hunt_probe_ms, còn đang dời thì hunt_max_kill_ms.
    std::optional<TickResult> review_misses(GameIo& io){
        if(!goal_||goal_->special||!io.view.fresh_for(io.view.session)||role_dead(io.view))return {};
        const auto& rule=clock().rule();const auto dry=clock().dry_ms(goal_->monster);
        if(dry<(guard_.cornered&&guard_.aside?std::min(2*rule.probe_ms,rule.limit_ms):rule.limit_ms))return {};
        return leave_place(io);
    }
    // Quá mốc vì đòn trượt chứ không vì quái khỏe: đang trượt liền, hoặc bỏ thời gian trượt ra thì vừa sức.
    bool only_missed(const KillClock::Fight& f,const KillOutlook& look)const{
        if(clock().dry_ms(f.monster)>=clock().rule().probe_ms)return true;
        return f.wasted&&look.total_ms&&f.fought>f.wasted&&
            double(look.total_ms)*double(f.fought-f.wasted)/double(f.fought)<=double(clock().rule().limit_ms);
    }
    static constexpr int horse_slot=10;   // GoodsData.Using của ngựa: lên xuống ngựa không phải mạnh lên
    bool unresolved(const contracts::FinishIntent& finish,std::string reason="mainline lost receipt; no replay"){
        if((!pending_&&!buff_)||!finish)return false;
        const auto& request=pending_?pending_->request:buff_->request;
        return finish({request,contracts::RequestPhase::indeterminate,false,false},request.session,reason,false);
    }
    std::shared_ptr<const Terrain> terrain(int map){
        auto& t=terrain_[map];
        if(!t){const auto* m=data_?data_->map(map):nullptr;if(m&&Terrain::usable(*m))t=std::make_shared<const Terrain>(*m);}
        return t;
    }
    // QuestResources::hunts_from cho một quái: map cho đánh, quái thường, điểm xuất hiện đi được.
    // area >= 0: chỉ bãi thứ đó của MonsterSpawn::areas (#331).
    const HuntResource* resource(int map,const HuntGoal& goal){
        if(lent(goal)){
            if(!lent_||lent_->map!=map||lent_->monster!=goal.monster||lent_->area!=goal.area||!same_areas(lent_->areas,goal.areas))
                lent_=Lent{map,goal.monster,goal.area,goal.areas,build_resource(map,goal)};
            return lent_->res?&*lent_->res:nullptr;
        }
        const auto key=std::tuple{map,goal.monster,goal.special,goal.area};   // special: nhiệm vụ chỉ đích danh quái không thường
        auto it=resources_.find(key);
        if(it==resources_.end())it=resources_.emplace(key,build_resource(map,goal)).first;
        return it->second?&*it->second:nullptr;
    }
    std::optional<HuntResource> build_resource(int map,const HuntGoal& goal){
        const auto* attack=data_?data_->basic_attack():nullptr;
        const auto* info=data_?data_->map(map):nullptr;
        if(!attack||!info||!Terrain::usable(*info)||(!info->allow_attack&&!(lent(goal)&&trial_ground(map))))return {};
        for(const auto& s:spawns_of(goal,map)){
            if(s.map!=map||(!s.ordinary&&!goal.special)||s.monster!=goal.monster)continue;
            HuntResource h{{s.map,attack->id,s.monster,attack->range,attack->min_level},{},s.areas,s.level};
            if(!h.rule.valid())continue;
            if(goal.area>=0){if(std::size_t(goal.area)>=s.areas.size())continue;h.areas={s.areas[std::size_t(goal.area)]};}
            auto grid=terrain(map);
            for(const auto& a:h.areas){
                const geo::Position p{float(a.at.x),float(a.at.y)};
                if(grid&&grid->walkable(p)&&std::find(h.spawns.begin(),h.spawns.end(),p)==h.spawns.end())h.spawns.push_back(p);
            }
            if(!h.spawns.empty())return h;
        }
        return {};
    }
    // Bỏ các bãi gần quái tự đánh; nullopt khi không có gì phải tránh. extra: con vừa áp sát, để xem trước còn bãi nào.
    std::optional<Field> safe_field(const HuntResource& res,int map,const GameIo& io,const Threat* extra=nullptr){
        if(goal_->special||io.now_ms<reckless_until_)return {};   // mục tiêu chính là loại đó thì không tránh
        auto [known,fresh]=threats_.try_emplace(map);
        if(fresh)known->second=threats_of(*data_,map);
        Field f{res,known->second};
        std::erase_if(met_,[&](const Seen& s){return io.now_ms>=s.until;});
        for(const auto& s:met_)if(s.map==map)f.threats.push_back(s.threat);
        if(extra)f.threats.push_back(*extra);
        const auto learned=learned_rows(*io.view.server_state);
        if(f.threats.empty()||!learned)return {};
        for(const auto& c:candidates(cast_context(io.view,*learned),*learned))
            f.range=std::max(f.range,float(c.range));
        const auto at=[](const contracts::SpawnArea& a){return geo::Position{float(a.at.x),float(a.at.y)};};
        auto open=res.areas;   // chỉ so các bãi đi tới được
        std::erase_if(open,[&](const auto& a){return std::find(res.spawns.begin(),res.spawns.end(),at(a))==res.spawns.end();});
        f.clear=safe_margin(f.threats,open,f.range);
        std::erase_if(f.res.areas,[&](const auto& a){return margin(f.threats,a)<f.clear;});
        std::erase_if(f.res.spawns,[&](auto p){
            return std::none_of(f.res.areas.begin(),f.res.areas.end(),[&](const auto& a){return at(a)==p;});});
        return f;
    }
    // Đội hạ trùm đánh đúng một con (#318): con khác cùng mã đứng gần hơn cũng bỏ qua.
    void keep_actor(std::vector<geo::Monster>& monsters)const{
        if(goal_->actor)std::erase_if(monsters,[&](const auto& m){return m.id!=goal_->actor;});
    }
    // Chỉ giữ quái trong bãi được chọn, quái ở chỗ an toàn hẳn, và quái đang trong tầm chiêu khi cả nó và bot đều ngoài tầm tự đánh.
    void keep_safe(const Field& f,std::vector<geo::Monster>& monsters,geo::Position here)const{
        const float edge=std::min(0.f,f.clear);const bool stay=margin(f.threats,here)>=edge;
        std::erase_if(monsters,[&](const auto& m){
            const float d=margin(f.threats,m.point);
            return d<f.range&&!in_spawn_area(f.res,m.point)&&!(stay&&d>=edge&&(m.point-here).length()<=f.range);});
    }
    static geo::Position nearest(const std::vector<geo::Position>& all,geo::Position here){
        return *std::min_element(all.begin(),all.end(),[&](auto a,auto b){return (here-a).length()<(here-b).length();});
    }
    void log_avoid(const Field& f,const HuntResource& all,int map,geo::Position here){
        const auto skip=nearest(all.spawns,here),to=nearest(f.res.spawns,here);
        if(skip==to)return;
        const auto* t=closest(f.threats,skip);std::ostringstream out;
        out<<"main-hunt=AVOID monster="<<t->monster<<" actor="<<t->actor<<" map="<<map<<" distance="<<int((skip-t->at).length())
           <<" skip-x="<<int(skip.x)<<" skip-y="<<int(skip.y)<<" to-x="<<int(to.x)<<" to-y="<<int(to.y)
           <<" away="<<int(clearance(f.threats,to))<<" task="<<task()<<"\n";
        if(out.str()!=avoided_)std::cout<<(avoided_=out.str())<<std::flush;
    }
    // Farm (#331, #421): chỉ có một bãi, bãi khác do hoạt động chọn. Con tự đánh nào đang đuổi được bot ở bãi này; đang trên đường tới thì chưa xét.
    std::optional<Threat> area_threat(const HuntResource& res,int map,geo::Position here,const std::vector<LearnedRow>& learned,const GameIo& io)const{
        if(goal_->area<0||goal_->special||!near_area(res,here,reach_of(res,learned,io)))return {};
        for(const auto& [id,mob]:io.view.server_state->population.monsters)if(const auto t=live_threat(map,id,mob.get());t&&(here-t->at).length()<=t->seek)return t;
        return {};
    }
    // Con loại 3–7 còn sống đang thấy, có tầm tự đánh.
    std::optional<Threat> live_threat(int map,std::int64_t id,const ktmcore::state::Entity* mob)const{
        if(!mob||mob->number(17)<3||mob->number(17)>7||mob->number(9)<=0)return {};
        if(goal_&&lent(*goal_)&&lent_kind(mob->number(17)))return {};   // phụ bản: cả phòng là loại này, tránh thì không còn chỗ đánh
        const Threat t{{float(mob->number(6)),float(mob->number(7))},0,int(mob->number(11)),id,seek(map,int(mob->number(11)))};
        return t.seek>0?std::optional{t}:std::nullopt;
    }
    // Đang ở bãi mà một con tự đánh vào tới tầm tìm người: nhớ chỗ đó và bỏ bãi, miễn là còn bãi ngoài tầm của nó. Tinh Anh, Thủ
    // Lĩnh (loại 1, 2) sinh ra ngay trong bãi khi giết quái thường (EliteMonsterManager.cs) nên vẫn theo luật chắn đòn #276.
    bool threatened(const HuntResource& res,int map,geo::Position here,const GameIo& io){
        if(goal_->special||io.now_ms<reckless_until_)return false;
        for(const auto& [id,mob]:io.view.server_state->population.monsters){
            const auto live=live_threat(map,id,mob.get());if(!live)continue;
            const Threat& t=*live;
            if((here-t.at).length()>t.seek||std::any_of(met_.begin(),met_.end(),[&](const Seen& s){
                return s.map==map&&s.threat.seek>=t.seek&&(s.threat.at-t.at).length()<=t.seek;}))continue;
            const auto left=safe_field(res,map,io,&t);
            if(!left||std::any_of(left->res.spawns.begin(),left->res.spawns.end(),[&](auto p){return (p-t.at).length()<=t.seek;}))continue;
            met_.push_back({map,t,io.now_ms+avoid_ms});
            return true;
        }
        return false;
    }
    // #252: bot đang ở trong một vùng xuất hiện của quái. Server đặt quái trong hình vuông tâm vùng, nửa cạnh Radius
    // (KTGlobal_Conversion.cs:297-316), nên xét từng trục; cộng sai số tới nơi vì bot tới gần tâm trong mức đó là đã tới.
    bool in_spawn_area(const HuntResource& res,geo::Position here)const{
        return std::any_of(res.areas.begin(),res.areas.end(),[&](const contracts::SpawnArea& a){
            const float reach=float(a.radius)+arrival_tolerance();
            return std::abs(here.x-float(a.at.x))<=reach&&std::abs(here.y-float(a.at.y))<=reach;
        });
    }
    // Một kỹ năng ứng viên cho đòn kế tiếp.
    // Trạng thái server báo đủ để biết kỹ năng nào dùng được (contract CastContext).
    CastContext cast_context(const contracts::CoreStateView& view,const std::vector<LearnedRow>& learned)const{
        return ktmbot::gameplay::combat::cast_context(*data_,*config_,view,learned);
    }
    bool horse_limited(int skill)const{const auto* def=data_->skill(skill);return def&&def->horse_limit;}
    // Khóa bảng kỹ năng (#340), đọc ở mỗi quyết định: danh sách mã, và danh sách "số:số" theo thứ tự đã ghi.
    std::vector<int> skill_ids(std::string_view key)const{return configured_skills(*config_,key);}
    std::map<int,int> bar_pins()const{
        std::map<int,int> out;
        for(const std::string_view v:config_->list("skill_bar"))
            if(const auto colon=v.find(':');colon!=v.npos)out.try_emplace(number_of(v.substr(0,colon)),number_of(v.substr(colon+1)));   // ô lặp: mục đầu
        return out;
    }
    // support_skills của các chiêu không bị tắt. Bỏ chiêu bị tắt trước khi chọn, để tắt vòng sáng cao nhất thì còn vòng sáng kế.
    std::vector<int> buff_skills(CastContext ctx)const{
        for(const int id:skill_ids("skill_off"))ctx.learned.erase(id);
        return support_skills(*data_,ctx);
    }
    // player_only_skills của các chiêu không bị tắt: chỉ để xếp lên thanh, không đường ra chiêu nào đọc.
    std::vector<int> bar_only_skills(CastContext ctx)const{
        for(const int id:skill_ids("skill_off"))ctx.learned.erase(id);
        return player_only_skills(*data_,ctx);
    }
    // Chiêu được chọn cho ô 1 của thanh: thứ tự attack_skills cố định, không theo số đo, để ô chính không nhảy giữa trận (KiemTheMobile#414).
    std::vector<int> main_candidates(const CastContext& ctx)const{
        auto ids=attack_skills(*data_,ctx);
        if(data_->basic_attack()&&!ids.empty())ids.pop_back();
        return choose_skills(ids,config_->choice("hunt_skill_order")=="basic_only"?std::vector<int>{}:skill_ids("skill_priority"),skill_ids("skill_off"));
    }
    // Chiêu tấn công của phái, không có đòn thường. Thứ tự theo khóa hunt_skill_order: strongest là attack_skills; measured xếp theo sát
    // thương đo được; route_order theo thứ tự trong Faction.xml. Rồi tới chỉ định của người quản lý (choose_skills).
    std::vector<int> faction_skills(const CastContext& ctx)const{
        return ktmbot::gameplay::combat::faction_skills(*data_,*config_,ctx,[this](const std::vector<int>& ids){return meter_.order(ids);});
    }
    // Trạng thái lúc đứng dưới đất: danh sách chiêu không đổi theo việc bot lên, xuống ngựa.
    CastContext on_foot(CastContext ctx)const{ctx.riding=false;return ctx;}
    void log_order(const CastContext& ctx){
        if(!meter_.changed()||config_->choice("hunt_skill_order")!="measured")return;
        auto base=attack_skills(*data_,on_foot(ctx));
        if(data_->basic_attack()&&!base.empty())base.pop_back();
        auto now=faction_skills(on_foot(ctx));
        if(now.empty()&&order_.empty())return;
        if(now==(order_.empty()?base:order_)){order_=std::move(now);return;}
        order_=std::move(now);
        std::cout<<"main-hunt=ORDER skills=";
        for(std::size_t i=0;i<order_.size();++i){
            const auto average=meter_.average(order_[i]);
            std::cout<<(i?",":"")<<order_[i]<<":"<<(average?std::to_string(*average):"-");   // "-": chưa đo đủ
        }
        std::cout<<" task="<<task()<<"\n"<<std::flush;
    }
    // Đòn server đã nhận, đã đóng: ghi máu mục tiêu mất. Sát thương của mình trong lúc chờ mà không thuộc biên nhận là của đòn trước.
    // damage nullopt: không đo được (đòn kết liễu chỉ lấy phần máu còn lại, mục tiêu đã mất).
    void learn(const Pending& p,std::optional<std::int64_t> damage,std::int64_t taken,std::uint64_t now){
        const auto rest=p.lines-taken;const bool poison=earlier_.ticking(p.actor,now);
        if(!poison)meter_.late(p.actor,rest,false);
        if(damage)meter_.record(p.skill,p.actor,*damage);
        meter_.closed(p.actor,p.skill);
        if(poison)meter_.late(p.actor,rest,true);
    }
    // Server đang báo buff của chiêu này trên nhân vật (thẻ 36: 45015 và danh sách lúc vào game).
    static bool has_buff(const ktmcore::session::World& world,int skill){
        const auto* rows=wire::get<wire::List>(world.character.role.fields,36);
        return rows&&std::any_of(rows->begin(),rows->end(),[&](const auto& v){
            const auto* row=std::get_if<wire::Object>(&v.data);return row&&wire::number(*row,1)==skill;});
    }
    static void say_buff(int skill,int level,bool on){
        std::cout<<"main-hunt=BUFF skill="<<skill<<" level="<<level<<" result="<<(on?"on":"rejected")<<"\n"<<std::flush;}
    void refuse_buff(int skill,int level){refused_buffs_.insert(skill);say_buff(skill,level,false);}
    // Buff gửi rồi mà lúc đóng ý định chưa thấy: thấy thì ghi on, quá reply_ms thì ghi rejected. Không làm bot chờ.
    void watch_buffs(const contracts::CoreStateView& view,std::uint64_t now){
        if(role_dead(view)){awaited_.clear();refused_buffs_.clear();return;}
        std::erase_if(awaited_,[&](const auto& e){
            const auto& [skill,wait]=e;
            if(has_buff(*view.server_state,skill)){say_buff(skill,wait.level,true);return true;}
            if(now<wait.until)return false;
            refuse_buff(skill,wait.level);return true;
        });
    }
    // Nhịp này gửi vòng sáng hoặc một chiêu bổ trợ đang thiếu. nullopt: không có gì để bật, đánh luôn.
    std::optional<TickResult> cast_buff(GameIo& io,CastContext ctx,const std::vector<LearnedRow>& learned,const geo::Monster& mob,
                                        const Vitals& vitals,bool riding){
        const auto& mode=config_->choice("hunt_self_buffs");
        if(mode=="off")return {};
        const auto& world=*io.view.server_state;const auto& role=world.character.role;const auto now=io.now_ms;
        // Quái thường: chỉ trước đòn trúng đầu. Trùm: cả giữa trận.
        if(fight_target_==mob.id&&!goal_->special&&world.population.monsters.at(mob.id)->number(17)==0)return {};
        ctx.riding=riding;
        for(const int id:buff_skills(ctx)){
            const auto* def=data_->skill(id);
            if((mode=="aura_only"&&!def->aura)||refused_buffs_.contains(id)||awaited_.contains(id)||has_buff(world,id))continue;
            const auto row=std::find_if(learned.begin(),learned.end(),[&](const auto& l){return l.id==id;});
            if(row==learned.end()||shortage(*data_,dojo_,io.view,*row,vitals))continue;
            Candidate c;c.id=id;c.learned=*row;
            if(!rested(c,now))continue;
            // Cổng tốc đánh chung với đòn đánh: server bỏ im lặng vòng sáng gửi sớm, nên chờ hết cổng, không quá một nhịp đánh.
            const auto gate=std::max({action_until_,results_until_,attacked_at_?attacked_at_+strike_gap(role,id):0});
            if(now<gate){
                if(gate-now>basic_attack_action_gap_ms())return {};
                strike_at_=gate;return TickResult::working;
            }
            const int level=row->level+row->bonus;
            std::optional<ktmcore::serialization::Frame> packet;
            if(def->aura){
                const auto body=std::to_string(id)+"_1";
                packet=ktmcore::serialization::Frame{45003,{body.begin(),body.end()}};
            }else packet=ktmcore::session::Outgoing{io.schema,io.view.session.role_id,true}
                .cast(id,role.number(15),-1,role.number(13),role.number(14));
            if(!packet)continue;
            Buff b{{io.view.session,"b1.combat.cast",intent(io,"hunt-buff"),now+reply_ms(),true},id,level,def->aura,now};
            if(!io.start(b.request,"task="+task()+";map="+std::to_string(role.number(12))+";buff="+std::to_string(id)+";level="+std::to_string(level))){
                fail("hunt journal admission rejected");return TickResult::failed;
            }
            cooldowns_[id].launched();end_tail(now);
            buff_=std::move(b);
            if(!def->aura){owed_until_=now+reply_ms();owed_skill_=id;}
            if(!io.send(packet->command,packet->body)){(void)unresolved(io.finish);fail("hunt send failed; no replay");return TickResult::failed;}
            return TickResult::working;
        }
        return {};
    }
    TickResult tick_buff(GameIo& io){
        const auto& view=io.view;const auto now=io.now_ms;auto& b=*buff_;
        if(!contracts::same_authority(b.request.session,view.session)){
            (void)unresolved(io.finish);fail("hunt buff authority changed; no replay");return TickResult::failed;
        }
        if(!io.budget.can_dispatch(view))return TickResult::working;
        const auto& world=*view.server_state;
        const bool on=has_buff(world,b.skill),dead=role_dead(view),denied=b.denied>=0&&b.denied!=19;
        if(!on&&!dead&&!denied&&now<b.sent+basic_attack_action_gap_ms())return TickResult::working;
        const auto evidence="server hunt-buff skill="+std::to_string(b.skill)+";level="+std::to_string(b.level)+";ack="+std::to_string(b.denied)+
            ";on="+(on?"1":"0")+";role-dead="+(dead?"1":"0");
        const bool known=on||dead||denied;
        // Chưa rõ thì đối chiếu như close_conflict: ý định treo sẽ chặn mọi đòn sau, còn một lần bật vòng sáng không có tài sản để mất.
        if((!known&&!unresolved(io.finish,"hunt buff not seen yet;no replay"))||
           !io.finish({b.request,on?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected,true,true},view.session,
                      known?evidence:evidence+";outcome=unknown;no replay",!known)){
            fail("hunt buff journal refused; no replay");return TickResult::failed;
        }
        if(on)say_buff(b.skill,b.level,true);
        else if(denied)refuse_buff(b.skill,b.level);
        else if(!dead)awaited_[b.skill]={b.level,b.sent+reply_ms()};
        if(denied)action_until_=std::max(action_until_,now+basic_attack_action_gap_ms());
        else{
            attacked_at_=b.at?b.at:b.sent;
            cooldowns_[b.skill].sent(attacked_at_,strike_gap(world.character.role,b.skill));cast_at_[b.skill]=attacked_at_;
        }
        buff_.reset();next_=now;
        return TickResult::working;
    }
    // Gói trả lời của chiêu bổ trợ (45010 của mình rồi ACK 45009, server trả theo thứ tự gửi). true: gói này không phải của đòn đánh.
    bool take_buff_reply(int command,const ktmcore::session::WorldEvent& ev,const GameIo& io){
        const auto now=io.now_ms;
        if(buff_){
            see_cooldown(io,buff_->skill);
            if(!buff_->at&&io.view.server_state&&has_buff(*io.view.server_state,buff_->skill))buff_->at=now;
        }
        if(now>=owed_until_)return false;
        if(command==45010)return ev.combat.skill&&wire::number(*ev.combat.skill,1)==io.view.session.role_id;
        if(command!=45009)return false;
        owed_until_=0;
        const auto code=ev.combat.cast?wire::number(*ev.combat.cast,1):0;   // protobuf bỏ trường 0
        if(buff_&&buff_->skill==owed_skill_){buff_->denied=code;if(code==19)buff_->at=now;}
        else if(code!=19)if(const auto it=awaited_.find(owed_skill_);it!=awaited_.end()){refuse_buff(it->first,it->second.level);awaited_.erase(it);}
        return true;
    }
    // Vòng sáng người quản lý vừa tắt mà server còn bật: hủy bằng 45003 <chiêu>_0. Server làm ngay, không xét cổng tốc đánh
    // (KT_TCPHandler_Skill.cs, ResponseSetAndActivateAura) và không trả lời, nên mỗi lần tắt chỉ gửi một gói.
    void stop_auras(GameIo& io,const CastContext& ctx){
        const auto& world=*io.view.server_state;
        std::erase_if(auras_stopped_,[&](int id){return !has_buff(world,id);});
        for(const int id:skill_ids("skill_off")){
            const auto* def=data_->skill(id);
            if(!def||!def->aura||!ctx.learned.contains(id)||!has_buff(world,id)||auras_stopped_.contains(id))continue;
            const auto body=std::to_string(id)+"_0";
            if(!io.send(45003,{reinterpret_cast<const std::uint8_t*>(body.data()),body.size()}))return;
            auras_stopped_.insert(id);
            std::cout<<"main-hunt=BUFF skill="<<id<<" level="<<ctx.learned.at(id)<<" result=off\n"<<std::flush;
        }
    }
    // Dòng skills=STATE cho bảng kỹ năng trên dashboard: ghi khi vào game và khi nội dung đổi.
    void report_skills(const GameIo& io){
        if(!data_||!config_||!io.view.fresh_for(io.view.session))return;
        const auto now=io.now_ms;
        if(said_&&!contracts::same_authority(said_->session,io.view.session))said_.reset();
        if(said_&&(now<said_->look||(said_->at&&now<said_->at+state_gap_ms)))return;
        if(!said_)said_=Said{io.view.session,{},0,0};
        said_->look=now+state_look_ms;
        const auto& world=*io.view.server_state;const auto& role=world.character.role;
        const auto learned=learned_rows(world);
        if(!learned)return;   // server chưa gửi danh sách kỹ năng
        const auto ctx=on_foot(cast_context(io.view,*learned));
        const auto fight=config_->choice("hunt_skill_order")=="basic_only"?std::vector<int>{}:faction_skills(ctx);
        auto rows=fight;
        for(const auto& f:data_->factions())if(f.id==ctx.faction)for(const auto& r:f.routes)if(r.id==ctx.route)for(const int id:r.skills)
            if(std::find(rows.begin(),rows.end(),id)==rows.end())rows.push_back(id);
        const auto off=skill_ids("skill_off");
        const auto in=[](const std::vector<int>& list,int id){return std::find(list.begin(),list.end(),id)!=list.end();};
        std::ostringstream out;out<<"skills=STATE faction="<<ctx.faction<<" route="<<ctx.route<<" points="<<role.number(49)<<" rows=";
        bool first=true;
        for(const int id:rows){
            const auto* def=data_->skill(id);if(!def)continue;
            const auto level=ctx.learned.find(id);const auto hits=meter_.measured(id);
            out<<(std::exchange(first,false)?"":",")<<id<<':'<<(level==ctx.learned.end()?0:level->second)
               <<':'<<std::max(0,std::min(def->max_level,int(role.number(5))-def->require_level+1))
               <<':'<<(hits?hits->first:-1)<<':'<<(hits?hits->second:0)
               <<':'<<(in(off,id)?"off":in(fight,id)?"use":has_buff(world,id)?"on":"idle");
        }
        if(out.str()==said_->text)return;
        said_->text=out.str();said_->at=now;
        std::cout<<said_->text<<"\n"<<std::flush;
    }
    // Đặt chiêu đã học vào ô trống của thanh kỹ năng (45002), sau khi đặt các ô người quản lý chỉ định (skill_bar). Server không trả lời, nên mỗi nội dung gửi tối đa một lần trong phiên.
    void keep_skill_bar(GameIo& io,const CastContext& ctx){
        const auto pins=bar_pins();const bool fill=config_->flag("skill_bar_auto");
        if((!fill&&pins.empty())||ctx.faction<=0)return;
        const auto text=io.view.server_state->character.role.text(30);
        std::vector<int> bar;
        for(std::size_t at=0;!text.empty()&&at<=text.size();){
            const auto end=std::min(text.find('|',at),text.size());int id=0;
            const auto [stop,error]=std::from_chars(text.data()+at,text.data()+end,id);
            if(error!=std::errc{}||stop!=text.data()+end)return;   // không hiểu thanh hiện có thì không động vào
            bar.push_back(id<=0?-1:id);at=end+1;
        }
        if(bar.size()>kSkillBarSlots)return;
        bar.resize(kSkillBarSlots,-1);
        if(bar_&&bar_->first==text)bar=bar_->second;   // server không báo lại: World còn thanh cũ thì thanh thật là thanh vừa gửi
        const auto foot=on_foot(ctx);
        std::vector<int> learned;for(const auto& [id,level]:ctx.learned)if(level>0)learned.push_back(id);
        auto full=bar;
        if(fill)if(const auto rows=learned_rows(*io.view.server_state)){   // ô 1 là chiêu đánh liên tục được (KiemTheMobile#414)
            std::map<int,std::int64_t> wait;for(const auto& row:*rows)wait[row.id]=row.cooldown;
            const auto attacks=main_candidates(foot);full=set_main_slot(full,main_slot_skill(attacks,wait),attacks);
        }
        full=pin_skill_bar(full,pins,learned);
        if(fill){
            auto wanted=faction_skills(foot);
            for(const int id:buff_skills(foot))if(!data_->skill(id)->aura)wanted.push_back(id);
            for(const int id:bar_only_skills(foot))wanted.push_back(id);   // sau cùng: thiếu ô thì bỏ trước (#336)
            full=fill_skill_bar(full,wanted);
        }
        if(full==bar)return;
        std::string body;
        for(const int id:full)body+=(body.empty()?"":"|")+std::to_string(id);
        if(bars_sent_.contains(body)||!io.send(45002,{reinterpret_cast<const std::uint8_t*>(body.data()),body.size()}))return;
        std::cout<<"main-hunt=BAR skills="<<body<<"\n"<<std::flush;
        bars_sent_.insert(std::move(body));bar_={text,full};
    }
    // attack_skills + đòn thường theo loại vũ khí (kỹ năng đã học không thuộc nhánh nào, WeaponLimit đúng Category
    // vũ khí: SkillData 1..6) trước đòn thường GameData, vì cầm vũ khí thì đòn tay không bị từ chối (14).
    // Chiêu phái xếp theo faction_skills; hunt_skill_order = basic_only chỉ giữ đòn thường (theo loại vũ khí rồi đòn thường GameData).
    std::vector<Candidate> candidates(const CastContext& ctx,const std::vector<LearnedRow>& learned)const{
        return attack_candidates(*data_,ctx,learned,config_->choice("hunt_skill_order")=="basic_only"?std::vector<int>{}:faction_skills(ctx));
    }
    // Log một lần khi kỹ năng đứng đầu chuyển sang thiếu tài nguyên (contract nội lực, AGENTS combat).
    void log_low(const GameIo& io,const Candidate& c,int code,const Vitals& v)const{
        const auto& cost=data_->skill(c.id)->cost;
        const auto need=cost[std::size_t(c.learned.level+c.learned.bonus-1)];
        const char* resource=code==17?"hp":code==18?"stamina":"mp";
        const auto have=code==17?v.hp:code==18?v.stamina:v.mp;
        std::cout<<"main-hunt=LOW skill="<<c.id<<" need="<<need<<" have="<<have<<" resource="<<resource
                 <<" task="<<task()<<"\n"<<std::flush;
        trace(io,"cast","skill=",c.id," need=",need," have=",have," resource=",resource);
    }
    // Cổng tốc đánh server sẽ áp cho đòn kế tiếp nếu dùng kỹ năng này, theo tốc độ hiện tại (KTSkillManager.cs:222-245 đọc
    // tốc độ lúc kiểm, không phải lúc ra đòn trước). Không biết kỹ năng thuộc loại nào thì theo loại chậm hơn.
    std::uint64_t strike_gap(const ktmcore::state::Entity& role,int skill)const{
        const auto attack=role.number(48),cast=role.number(55);   // server gửi lúc vào map và mỗi khi đổi (45025)
        const auto* def=data_->skill(skill);
        return attack_gap_ms(def?(def->physical?attack:cast):std::min(attack,cast));
    }
    std::uint64_t ready_at(const ktmcore::state::Entity& role,const Candidate& c)const{
        const auto cd=cooldowns_.find(c.id);
        return std::max({action_until_,results_until_,attacked_at_?attacked_at_+strike_gap(role,c.id):0,
                         cd==cooldowns_.end()?0:cd->second.ready_at()});
    }
    // Server đã nhận đòn: hồi chiêu và cổng tốc đánh tính từ lúc nhận (ACK). Đòn sau còn phải chờ hết kết quả của đòn này để
    // không nhận nhầm; muộn nhất là một cửa sổ động tác sau khi đóng đòn, như trước #286.
    void struck(const Pending& p,const contracts::CoreStateView& view,std::uint64_t now,bool alive){
        const auto& role=view.server_state->character.role;
        attacked_at_=p.hit.ack_at().value_or(now);
        cooldowns_[p.skill].sent(attacked_at_,strike_gap(role,p.skill));cast_at_[p.skill]=attacked_at_;
        const std::pair key{p.skill,p.level};
        if(p.hit.repeats())single_[key]=false;
        const auto known=single_.find(key);
        results_until_=std::min(p.hit.results_until(now,known!=single_.end()&&known->second),
                                std::max(attacked_at_+watch_ms,now+basic_attack_action_gap_ms()));
        // Đòn không có đạn mà quái đã chết thì đợt sau không còn gì để thấy: không học được từ đòn này.
        tail_=Tail{key,p.actor,attacked_at_,p.hit.bulletless(),!p.hit.bulletless()||alive};
        strike_at_=std::max({now,results_until_,attacked_at_+attack_gap_ms(std::max(role.number(48),role.number(55)))});
    }
    static constexpr std::uint64_t watch_ms=HuntReceipt::round_ms+HuntReceipt::flush_ms;
    // Sau khi đóng đòn mà server còn báo đạn mới hoặc kết quả mới của mình vào quái đó: chiêu nhiều đợt.
    void watch_tail(const ktmcore::session::WorldEvent& ev,const contracts::SessionIdentity& id,int command,std::uint64_t now){
        if(!tail_||now-tail_->from<=HuntReceipt::same_round_ms)return;
        bool more=false;
        if(command==45012||command==45017)for(const auto& row:ev.combat.visuals)
            more=more||(wire::number(row,12)==id.role_id&&wire::number(row,1)>0);
        if(tail_->bulletless)for(const auto& value:ev.combat.hits){
            const auto& h=value.hit;
            if(!value.monster||h.source!=id.role_id||h.target!=tail_->actor)continue;
            if(h.kind==4&&(h.amount==0||earlier_.ticking(h.target,now)))tail_->sees=false;   // có thể là độc: không kết luận
            else more=true;
        }
        if(more){single_[tail_->skill]=false;tail_.reset();}
    }
    // Trước khi ra đòn mới: đã theo dõi đủ lâu mà không thấy đợt nào nữa thì chiêu vừa rồi chỉ có một đợt.
    void end_tail(std::uint64_t now){
        if(tail_&&tail_->sees&&now-tail_->from>=watch_ms)single_.emplace(tail_->skill,true);
        tail_.reset();
    }
    bool skill_ready(const ktmcore::state::Entity& role,const Candidate& c,std::uint64_t now){
        if(now<action_until_||now<results_until_||(attacked_at_&&now<attacked_at_+strike_gap(role,c.id)))return false;
        return rested(c,now);
    }
    // Chỉ xét hồi chiêu của chính kỹ năng, như SkillManager.IsSkillCooldown của client; chưa xét cổng tốc đánh chung.
    bool rested(const Candidate& c,std::uint64_t now){
        auto& cd=cooldowns_[c.id];
        if(auto at=cast_at_.find(c.id);at!=cast_at_.end()&&cd.waiting()&&
           now-at->second>std::max<std::uint64_t>(std::uint64_t(c.learned.cooldown),reply_ms()))cd.give_up_update();
        return cd.ready(c.id,c.learned.start,c.learned.cooldown,now);
    }
    static std::uint64_t walk_ms(const ktmcore::state::Entity& role,float distance){
        geo::Motion motion;motion.walking=geo::Motion::should_walk(int(role.number(20)),int(role.number(21)));
        const auto speed=motion.velocity(int(role.number(50)));
        return speed>0?std::uint64_t(distance*1000/speed):std::numeric_limits<std::uint32_t>::max();
    }
    static constexpr std::int64_t caster_is_dead=10;   // KTSkillManager.UseSkillResult.Caster_Is_Dead
    static constexpr std::int64_t target_not_in_range=2;   // KTSkillManager.UseSkillResult.Target_Not_In_Range
    static constexpr std::int64_t being_locked=12;   // KTSkillManager.UseSkillResult.Can_Not_Use_Skill_While_Being_Locked
    static std::uint64_t skip_ms(std::int64_t code){
        if(code==6)return 1000;                        // hồi chiêu: thử lại sớm
        if(code==3||code==17||code==18)return 5000;    // thiếu nội lực, sinh lực, thể lực
        return 60000;                                  // sai vũ khí, phái, nhánh, đang cưỡi, bị động, không có
    }
    std::string intent(const GameIo& io,const char* action){
        return std::string("main-")+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+action;
    }
    // refusal khác null: chỉ ghi lại lý do Mover không đi được, để nơi gọi thử đích khác rồi báo một lần.
    TickResult drive_mover(GameIo& io,std::string* refusal=nullptr){
        const auto r=mover_.tick(io);
        if(r==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
        if(mover_.status().busy)return TickResult::working;
        // Tới nơi khi đang đuổi quái: client đánh ngay (DoFollowTarget gọi done), không chờ nhịp quyết định.
        if(chase_to_&&mover_.arrived())strike_at_=std::max(io.now_ms+1,chase_at_);
        if(!chase_to_)lost_=mover_.arrived()||mover_.status().reason.empty()?0:lost_+1;
        moving_=roaming_=false;chase_to_.reset();glancing_.reset();
        if(!mover_.arrived()&&!mover_.status().reason.empty()){
            if(refusal)*refusal=mover_.status().reason;else block(mover_.status().reason);
        }
        return TickResult::working;
    }
    // Tên quái trong config, bỏ thẻ màu (<color=...>).
    std::string monster_name(int map)const{return monster_name(map,goal_->monster);}
    std::string monster_name(int map,int monster)const{
        for(const auto& s:data_->spawns(monster))if(s.map==map||map<=0){
            std::string out;bool tag=false;
            for(char ch:s.name){if(ch=='<')tag=true;if(!tag&&ch!='\n'&&ch!='\r')out+=ch;if(ch=='>')tag=false;}
            return out;
        }
        return {};
    }
    // Bãi hết trống: đã bắt đầu đánh hoặc đi tới một con quái.
    void found(int map,geo::ActorId id,geo::Position at,geo::Position here,std::uint64_t now){
        if(search_.wide())std::cout<<"main-hunt=FOUND"<<spot(map,id,at,here)<<" seconds="<<search_.seconds(now)<<" task="<<task()<<"\n"<<std::flush;
        search_.reset();
    }
    // Đang đi xem bãi: true khi đã thấy quái nhiệm vụ đánh được, hoặc đã nhìn rõ điểm sinh cần nhìn lại, tức là dừng được.
    bool look_around(const GameIo& io){
        const auto& view=io.view;
        if(!view.fresh_for(view.session)||role_dead(view))return false;
        const auto& role=view.server_state->character.role;const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const auto* res=(goal_->map<=0||goal_->map==map)?resource(map,*goal_):nullptr;
        auto seen=res?observed_targets(res->rule,view,goal_->elite,goal_->special,lent(*goal_)):std::nullopt;
        if(!seen)return false;
        keep_area(*res,*seen,io);
        keep_actor(seen->monsters);
        drop_unreachable(seen->monsters,map,here,io.now_ms);
        if(const auto safe=safe_field(*res,map,io))keep_safe(*safe,seen->monsters,here);
        const auto radius=float(config_->integer("hunt_target_radius"));
        if(std::any_of(seen->monsters.begin(),seen->monsters.end(),[&](const auto& m){
            return (m.point-here).length()<=radius&&!left_behind(m.point);}))return true;
        search_.look(map,here,io.now_ms);
        return glancing_&&search_.fresh(*glancing_);
    }
    // Không thấy quái nào: ghé điểm sinh chưa xem, hết thì tìm rộng dần quanh bãi (#297). Chỉ đi trong map này.
    TickResult seek(GameIo& io,const HuntResource& res,const Terrain& grid,int map,geo::Position here,const Field* safe){
        const auto now=io.now_ms;std::string refusal;bool refused=false;
        const auto depart=[&](const FieldSearch::Look& look)->std::optional<TickResult>{
            const bool wide=search_.wide();
            if(go(map,look.at,"monster="+std::to_string(goal_->monster)+" actor=-1")){
                moving_=roaming_=true;chase_to_.reset();roam_at_=now+client_loop_ms;
                const auto r=drive_mover(io,&refusal);
                if(moving_||r!=TickResult::working){
                    search_.went(look,true);field_open_=field_open_||!wide;
                    if(moving_&&wide&&look.spawn)glancing_=look.id;
                    // Đi xem không phải là đánh hay đuổi một con quái: không tính vào attempts_.
                    target_.admitted(-1);wait_until_=0;seeking_=!wide;last_block_.clear();
                    if(wide){
                        reason_="searching for stray quest monster "+std::to_string(goal_->monster);
                        std::cout<<"main-hunt=SEARCH monster="<<goal_->monster<<" map="<<map<<" x="<<int(look.at.x)<<" y="<<int(look.at.y)
                                 <<" hero-x="<<int(here.x)<<" hero-y="<<int(here.y)<<" look="<<(look.spawn?"spawn":"field")
                                 <<" away="<<int(look.away)<<" seconds="<<search_.seconds(now)<<" task="<<task()
                                 <<" name="<<monster_name(map)<<"\n"<<std::flush;
                    }
                    return r;
                }
            }
            search_.went(look,false);refused=true;
            return {};
        };
        const auto avoid=[&](geo::Position p){return left_behind(p);};   // #276
        // Vòng thứ hai: đã xem hết map tới được thì bắt đầu lượt mới từ các điểm sinh.
        for(int turn=0;turn<2&&!refused;++turn){
            auto spots=search_.unvisited(here,arrival_tolerance(),reply_ms());
            std::stable_partition(spots.begin(),spots.end(),[&](const auto& s){return !avoid(s.at);});
            for(const auto& look:spots)if(const auto r=depart(look))return *r;
            if(refused)break;
            for(int i=0;i<3;++i){   // mỗi nhịp thử vài chỗ, không tìm đường cho cả map một lúc
                auto look=search_.next(*data_->map(map),grid,here,now,reply_ms(),avoid);
                while(look&&safe&&margin(safe->threats,look->at)<std::min(0.f,safe->clear)){   // #308
                    search_.went(*look,false);look=search_.next(*data_->map(map),grid,here,now,reply_ms(),avoid);
                }
                if(!look)break;
                if(const auto r=depart(*look))return *r;
            }
        }
        if(refused&&safe&&!search_.wide()&&!in_spawn_area(res,here)){   // #308: không tới được bãi an toàn nào thì săn như thường, không đứng yên
            reckless_until_=now+avoid_ms;search_.reset();
            std::cout<<"main-hunt=AVOID-OFF map="<<map<<" reason="<<(refusal.empty()?"no-route":refusal)<<" for-ms="<<avoid_ms<<" task="<<task()<<"\n"<<std::flush;
            return TickResult::working;
        }
        if(refused&&!search_.wide()&&std::any_of(shut_.begin(),shut_.end(),[&](const Shut& s){   // #276: không tới được bãi khác
            return s.map==map&&s.monster==goal_->monster&&now<s.until;})){
            shut_map(map);search_.reset();next_=now;
            const auto why=closed(*goal_);
            return why.empty()?TickResult::working:rest(io,why);
        }
        spawn_retry_=now+reply_ms();
        if(refused&&goal_->special&&!field_open_){   // chưa bãi nào đi tới được: thử lại đúng các bãi đó vài lần, không đi tìm khắp map
            count_cut(refusal.empty()?"không có đường tới bãi":refusal);search_.reset();
        }
        if(refused)block("no reachable hunt approach"+(refusal.empty()?std::string():": "+refusal));   // không chặn im lặng
        else {wait_until_=0;block("waiting for visible quest monsters");}   // cả map đã trong tầm nhìn: chờ quái hồi
        return TickResult::working;
    }
    bool go(int map,geo::Position at,const std::string& extra){
        return mover_.go({map,{int(at.x),int(at.y)},0,"task="+task()+" "+extra});
    }
    // #496: server dời quái về chỗ cũ mà không báo ai khi có người khác tới gần (Global.cs:5902, KTMonsterTimerManager_Monster.cs:115,
    // Monster.Reset), cả nhóm cùng lúc. Hỏi lại từng con bằng 211 như client hỏi khi quái vừa hiện; server trả chỗ đứng thật.
    static void ask_places(const GameIo& io){
        for(const auto& [id,mob]:io.view.server_state->population.monsters)if(mob&&mob->number(9)>0){
            const auto body=std::to_string(io.view.session.role_id)+":"+std::to_string(id);
            if(!io.send(211,{reinterpret_cast<const std::uint8_t*>(body.data()),body.size()}))return;
        }
    }
    // ----- Đòn báo trước (#517) -----
    void see_blast(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io){
        if(ev.map_reply&&ev.map_reply->transfer){blasts_.clear();return;}
        if(frame.command==50051){   // "mã:map", lúc nổ
            const auto id=number_of({reinterpret_cast<const char*>(frame.body.data()),frame.body.size()});
            std::erase_if(blasts_,[&](const Blast& b){return b.id==id;});
        }
        if(frame.command!=50050)return;
        const auto row=ktmcore::serialization::decode_message(io.schema,"dynamic_area",frame.body,{1});
        if(!row)return;
        const auto cell=[&](int tag){return wire::number(*row,tag,0);};
        const auto blast=read_blast(cell(1),{int(cell(2)),int(cell(3))},int(cell(6)),cell(7),io.now_ms);
        std::erase_if(blasts_,[&](const Blast& b){return b.id==cell(1);});
        if(blast)blasts_.push_back(*blast);
    }
    [[nodiscard]] bool risky(geo::Position from,geo::Position to)const{
        return crosses_blast({int(from.x),int(from.y)},{int(to.x),int(to.y)},blasts_,now_);}
    // Lối đi thẳng ra khỏi vệt. nullopt: không có, hoặc không biết địa hình.
    std::optional<Point> way_out(Point me,int map,std::uint64_t now){
        const auto grid=terrain(map);const geo::Position here{float(me.x),float(me.y)};
        return grid?blast_exit(me,blasts_,now,[&](Point p){const geo::Position to{float(p.x),float(p.y)};return grid->walkable(to)&&grid->clear(here,to);}):std::nullopt;
    }
    // Đòn server đã nhận (ACK 19) mà chưa có kết quả, bot lại đang đứng trong vệt: đóng đòn bằng chính ACK đó rồi đi ngay. Kết quả tới sau đi
    // theo đường của mọi dòng tới muộn (observe): máu cộng vào số đo của chiêu, quái chết thì see_fall đếm.
    std::optional<TickResult> leave_blast(GameIo& io){
        const auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;const Point me{int(role.number(13)),int(role.number(14))};
        if(!goal_||p.hit.ack()!=std::optional<std::int64_t>(19)||!view.fresh_for(view.session)||role_dead(view)||
           !in_blast(me,blasts_,now)||!way_out(me,p.map,now))return {};
        const auto evidence="server hunt-accepted task="+task()+";map="+std::to_string(p.map)+";actor="+std::to_string(p.actor)+
            ";ack=19;result=later;skill="+std::to_string(p.skill);
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("accepted cast journal refused");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<task()<<" kind=hunt-cast generation="<<view.session.connection_generation<<"\n"
                 <<"main-hunt=ACCEPTED skill="<<p.skill<<" actor="<<p.actor<<" result=later task="<<task()<<"\n"<<std::flush;
        struck(p,view,now,true);learn(p,0,0,now);measure(p,false,false);
        earlier_.expect(p.actor,std::min(p.hit.results_until(now,false),p.request.deadline_monotonic_ms));   // đòn kế không nhận nhầm kết quả của đòn này
        if(p.actor!=fight_target_){fight_target_=p.actor;fight_start_=now;}
        fight_kind_=p.kind;
        pending_.reset();next_=now;last_block_.clear();
        return dodge(io);
    }
    // Đứng trong vệt thì bước ra; đang đi vào vệt thì dừng. nullopt: không vướng vệt nào, đánh như thường.
    std::optional<TickResult> dodge(GameIo& io){
        const auto now=io.now_ms;
        std::erase_if(blasts_,[&](const Blast& b){return !blast_live(b,now);});
        if(!goal_||!io.view.fresh_for(io.view.session)||role_dead(io.view)){dodge_to_.reset();return {};}
        if(dodge_to_&&!moving_){dodge_to_.reset();next_=now;}   // ra xong: đánh tiếp ngay
        if(blasts_.empty())return dodge_to_?std::optional(drive_mover(io)):std::nullopt;
        const auto& role=io.view.server_state->character.role;const int map=int(role.number(12));
        const Point me{int(role.number(13)),int(role.number(14))};const geo::Position here{float(me.x),float(me.y)};
        if(dodge_to_&&!in_blast(*dodge_to_,blasts_,now))return drive_mover(io);
        if(!in_blast(me,blasts_,now)){
            if(!moving_||!chase_to_||!risky(here,*chase_to_))return {};
            mover_.cancel();next_=now;const auto r=drive_mover(io);chase_to_.reset();return r;
        }
        const auto out=way_out(me,map,now);
        const auto& blast=*std::find_if(blasts_.begin(),blasts_.end(),[&](const Blast& b){return in_blast(me,{b},now);});
        const bool went=out&&go(map,{float(out->x),float(out->y)},"dodge="+std::to_string(blast.id));
        if(std::exchange(dodged_,blast.id)!=blast.id){
            if(went)std::cout<<"main-hunt=DODGE blast="<<blast.id<<" radius="<<blast.radius<<" left-ms="<<(blast.boom_ms>now?blast.boom_ms-now:0)
                <<" from-x="<<me.x<<" from-y="<<me.y<<" to-x="<<out->x<<" to-y="<<out->y<<"\n"<<std::flush;
            else std::cout<<"main-hunt=DODGE-NONE blast="<<blast.id<<"\n"<<std::flush;
        }
        if(!went)return {};   // không có lối ra thì đánh tiếp
        moving_=true;roaming_=false;chase_to_.reset();dodge_to_=out;
        return drive_mover(io);
    }
    // Role đã chết theo snapshot server mới (thẻ 16 có mặt và <= 0). Thiếu thẻ thì không coi là chết.
    static bool role_dead(const contracts::CoreStateView& view){
        if(!view.fresh_for(view.session))return false;
        for(const auto& [key,value]:view.server_state->character.role.fields)if(key==16){
            const auto* n=std::get_if<std::int64_t>(&value.data);
            return n&&*n<=0;
        }
        return false;
    }
    // Đòn đang chờ mà role chết (hoặc server trả Caster_Is_Dead): server không xuất chiêu cho role chết
    // (KTSkillManager.UseSkill trả Caster_Is_Dead), đóng rejected bằng snapshot, bỏ mục tiêu, để Survival hồi sinh.
    TickResult close_dead(GameIo& io,const char* why){
        auto& p=*pending_;const auto& view=io.view;const auto& role=view.server_state->character.role;
        const auto evidence="server hunt-rejected task="+task()+";map="+std::to_string(role.number(12))+
            ";actor="+std::to_string(p.actor)+";role-dead=1;hp="+std::to_string(role.number(16))+";"+why;
        if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
            fail("dead role cast journal refused");return TickResult::failed;
        }
        std::cout<<"main-step=REJECTED task="<<task()<<" kind=hunt-cast role-dead=1 generation="
                 <<view.session.connection_generation<<"\n"<<std::flush;
        pending_.reset();target_.reset();end_fight();wait_until_=0;next_=io.now_ms+decision_ms();
        block("role dead; survival owns revival");
        return TickResult::idle;
    }
    // Mục tiêu theo snapshot server mới nhất: "gone" (đã xóa khỏi tầm nhìn), "dead" (máu 0) hoặc "alive".
    static std::string target_state(const contracts::CoreStateView& view,std::int64_t actor){
        const auto& monsters=view.server_state->population.monsters;
        const auto mob=monsters.find(actor);
        if(mob==monsters.end()||!mob->second)return "gone";
        return mob->second->number(9)<=0?"dead":"alive";
    }
    // #239: server nhận đòn nhưng không có kết quả vào mục tiêu (đạn bay hụt vì quái đã đi chỗ khác, trúng quái khác
    // trên đường bay...). Server không gửi gì khi đạn không chạm ai (KTBulletManager_Logic.cs:62-66), client thật cũng
    // không chờ kết quả: nhận ACK là đánh tiếp (KTTCPSkilManager.cs:219, KTAutoFightManager_Logic.cs:470-527). Đóng
    // rejected (không có hiệu lực) bằng bằng chứng server, không cách ly bot, không đăng nhập lại.
    TickResult close_no_effect(GameIo& io,const char* why){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;
        const auto state=target_state(view,p.actor);
        std::int64_t hp=-1;
        if(state!="gone")hp=view.server_state->population.monsters.at(p.actor)->number(9);
        const auto evidence="server hunt-rejected task="+task()+";map="+std::to_string(role.number(12))+
            ";actor="+std::to_string(p.actor)+";ack=19;no-effect="+why+";own-action="+(p.hit.own_action()?"1":"0")+
            ";bullets="+std::to_string(p.hit.bullets())+";target="+state+";hp-before="+
            std::to_string(p.attack.target_hp_before)+";hp="+std::to_string(hp)+";skill="+std::to_string(p.skill);
        if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
            fail("no-effect cast journal refused");return TickResult::failed;
        }
        std::cout<<"main-step=REJECTED task="<<task()<<" kind=hunt-cast ack=19 no-effect="<<why<<" generation="
                 <<view.session.connection_generation<<"\n"<<std::flush;
        std::cout<<"main-hunt=NO-EFFECT skill="<<p.skill<<" actor="<<p.actor<<" reason="<<why<<" target="<<state
                 <<" hp="<<hp<<" task="<<task()<<"\n"<<std::flush;
        if(p.hit.other()&&std::string_view(why)=="hit-other-target"){
            count_blocked(view,p,now);
            const auto& all=view.server_state->population.monsters;const auto mob=all.find(guard_.id);
            guard_.again=guard_.casts==1&&goal_&&mob!=all.end()&&mob->second&&mob->second->number(11)==goal_->monster&&mob->second->number(17)==0;
        }else guard_.again=false;
        trace(io,"cast","target=",p.actor," no-effect=",why," target-state=",state," hp=",hp);
        // Server đã nhận đòn: kỹ năng vào hồi chiêu và cổng tốc đánh tính từ lúc server nhận (ACK), không phải từ lúc bot
        // kết luận đòn không có hiệu lực (#267).
        struck(p,view,now,state=="alive");
        learn(p,state=="alive"?std::optional<std::int64_t>(0):std::nullopt,0,now);
        if(state=="alive"){
            measure(p,true,false);
            if(goal_&&!goal_->special)clock().miss(p.actor,p.map,goal_->monster,hp,now);
        }
        if(state!="alive"){
            // Quái đã chết hoặc biến mất (bot khác kết liễu): chọn con khác.
            target_.confirmed_dead(p.attack.target,view.session);end_fight();
        }else if(hp>=p.attack.target_hp_before){
            // Không ai làm quái mất máu trong lúc chờ: như client đánh hụt mà máu quái không đổi thì đổi mục tiêu
            // (KTAutoFightManager_Logic.cs:513-519). Quái vẫn mất máu (người khác đang đánh) thì đánh tiếp con này.
            // Quái trong ô bị chặn mà đòn không tới được: bỏ có thời hạn, không đánh hụt mãi một con (#249).
            if(p.direct)exclude(io,geo::ActorId(p.actor),std::string("no-effect:")+why);
            else if(!p.keep){target_.denied(geo::ActorId(p.actor));end_fight();}
        }
        pending_.reset();next_=now+decision_ms();last_block_.clear();
        return TickResult::working;
    }
    // #271: bằng chứng của một đòn mâu thuẫn nhau. Không biết đòn có trúng không nên không bao giờ ghi confirmed và không gửi
    // lại đòn đó. Ghi indeterminate, rồi đối chiếu bằng snapshot quái của server và đóng rejected (outcome=unknown), như
    // Mover đối chiếu chặng đi: một đòn đánh không có tài sản để mất, còn ý định treo thì Store chặn mọi việc sau và bot
    // đứng im. Client chỉ báo lỗi rồi đánh tiếp (KTTCPSkilManager.cs:160-225). Mâu thuẫn liên tiếp quá
    // hunt_reject_limit lần (không đòn nào được xác nhận ở giữa) thì dừng.
    TickResult close_conflict(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        const auto why=std::string("ack=")+std::to_string(p.hit.ack().value_or(-1))+";"+p.hit.reason()+";skill="+
            std::to_string(p.skill)+p.hit.rejected_text(';');
        const auto state=target_state(view,p.actor);
        const auto hp=state=="gone"?-1:view.server_state->population.monsters.at(p.actor)->number(9);
        const auto evidence="server hunt-reconciled task="+task()+";map="+std::to_string(p.map)+";actor="+
            std::to_string(p.actor)+";conflict="+why+";outcome=unknown;counted=0;target="+state+";hp="+std::to_string(hp)+";no replay";
        if(!unresolved(io.finish,"hunt ambiguous "+why+";no replay")||
           !io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,true)){
            fail("conflicting cast journal refused; no replay");return TickResult::failed;
        }
        std::cout<<"main-hunt=RECONCILED skill="<<p.skill<<" actor="<<p.actor<<" outcome=unknown target="<<state<<" hp="<<hp
                 <<" task="<<task()<<"\n"<<std::flush;
        if(++rejections_>std::uint64_t(config_->integer("hunt_reject_limit"))){
            fail("conflicting cast evidence over hunt_reject_limit; no replay");return TickResult::failed;
        }
        const auto cast_at=p.hit.ack_at().value_or(now);
        cooldowns_[p.skill].sent(cast_at,basic_attack_action_gap_ms());cast_at_[p.skill]=cast_at;
        action_until_=std::max(action_until_,cast_at+basic_attack_action_gap_ms());
        // Chiêu trúng nhiều lần thường chết theo đường này: đồng hồ hạ quái vẫn phải biết con đó đã chết (KiemTheMobile#392).
        if(state=="dead"&&goal_&&!goal_->special)clock().hit(p.actor,p.map,goal_->monster,0,0,now,false);
        if(state!="alive"){
            if(const auto& h=p.hit.hit();h&&h->hp==0)felled(p.actor,p.kind,now);   // hai dòng cùng về 0: không rõ dòng nào của đòn, nhưng đều của mình
            target_.confirmed_dead(p.attack.target,view.session);end_fight();
        }
        meter_.closed(p.actor,0);
        pending_.reset();next_=now+decision_ms();last_block_.clear();
        return TickResult::working;
    }
    // #387: server đưa bot sang map khác giữa đòn (sang ải, bot chết, hết giờ). Đòn đã gửi không hại gì: đóng như close_conflict rồi làm
    // tiếp, không tính vào hunt_reject_limit vì không ai làm sai.
    TickResult close_moved(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;
        const auto evidence="server hunt-reconciled task="+task()+";map="+std::to_string(p.map)+";actor="+std::to_string(p.actor)+
            ";moved-to="+std::to_string(view.server_state->character.role.number(12))+";outcome=unknown;counted=0;no replay";
        if(!unresolved(io.finish,"hunt moved by server;no replay")||
           !io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,true)){
            fail("moved cast journal refused; no replay");return TickResult::failed;
        }
        std::cout<<"main-hunt=MOVED actor="<<p.actor<<" from="<<p.map<<" to="<<view.server_state->character.role.number(12)
                 <<" task="<<task()<<"\n"<<std::flush;
        meter_.closed(p.actor,0);
        pending_.reset();target_.reset();end_fight();wait_until_=0;next_=io.now_ms;last_block_.clear();
        return TickResult::working;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        if(!contracts::same_authority(p.request.session,view.session)){
            (void)unresolved(io.finish);fail("hunt cast authority changed; no replay");return TickResult::failed;
        }
        if(!io.budget.can_dispatch(view))return TickResult::working;
        const auto& role=view.server_state->character.role;const int map=int(role.number(12));
        if(map==p.map&&role_dead(view)&&!p.hit.hit()&&!p.hit.ambiguous()&&!p.hit.denial(now))return close_dead(io,"no-hit-observed");
        if(now>=p.request.deadline_monotonic_ms){
            // #239: server đã nhận đòn (ACK 19) mà tới hạn không có kết quả vào mục tiêu: đòn không có hiệu lực, không
            // phải mất gói. Không có ACK hay bằng chứng mâu thuẫn mới là chưa rõ kết quả.
            if(map==p.map)if(const auto* why=p.hit.no_effect(now))return close_no_effect(io,why);
            // KiemTheMobile#283: phiên còn sống mà server im lặng thì xử lý như bằng chứng mâu thuẫn (đóng, không gửi lại đòn đó, trần
            // hunt_reject_limit). Một đòn đánh không có tài sản để mất.
            return close_conflict(io);
        }
        if(map!=p.map&&p.lent)return close_moved(io);
        if(map!=p.map){(void)unresolved(io.finish);fail("hunt cast authority changed; no replay");return TickResult::failed;}
        if(p.hit.ambiguous()){
            std::cout<<"main-hunt=AMBIGUOUS task="<<task()<<" actor="<<p.actor
                     <<" ack="<<p.hit.ack().value_or(-1)<<" skill="<<p.skill<<p.hit.rejected_text(' ')
                     <<" hp-before="<<p.attack.target_hp_before<<" reason="<<p.hit.reason()<<"\n"<<std::flush;
            return close_conflict(io);
        }
        if(auto denied=p.hit.denial(now)){
            if(*denied==caster_is_dead)return close_dead(io,"ack=10");
            const auto evidence="server hunt-rejected task="+task()+";map="+std::to_string(map)+
                ";actor="+std::to_string(p.actor)+";ack="+std::to_string(*denied);
            if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
                fail("cast rejection journal refused");return TickResult::failed;
            }
            std::cout<<"main-step=REJECTED task="<<task()<<" kind=hunt-cast ack="<<*denied
                     <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
            const int skill=p.skill;
            pending_.reset();
            if(HuntReceipt::skill_denial(*denied)){
                // Lỗi riêng của kỹ năng: bỏ qua nó một lúc, đòn sau dùng kỹ năng kế; không tính là lỗi săn.
                skip_until_[skill]=now+skip_ms(*denied);
                action_until_=std::max(action_until_,now+basic_attack_action_gap_ms());
                std::cout<<"main-hunt=SKIP skill="<<skill<<" ack="<<*denied<<" task="<<task()<<"\n"<<std::flush;
                // Contract nội lực: vào lại game không sửa được nội lực, vũ khí hay phái.
                next_=now+decision_ms();last_block_.clear();return TickResult::working;
            }
            if(*denied==being_locked){
                // Server từ chối khi role đang bị khống chế hoặc câm lặng (KTSkillManager.cs:426-434). Client chỉ báo
                // "Không thể sử dụng kỹ năng khi đang trong trạng thái bị khống chế!" rồi tự đánh tiếp khi hết khống chế
                // (KTTCPSkilManager.cs:201-202), không đăng nhập lại; vào lại game cũng không gỡ khống chế. Không tính
                // vào hunt_reject_limit, như lỗi riêng của kỹ năng.
                action_until_=std::max(action_until_,now+basic_attack_action_gap_ms());
                std::cout<<"main-hunt=LOCKED actor="<<p.actor<<" ack=12 task="<<task()<<"\n"<<std::flush;
                next_=now+decision_ms();last_block_.clear();return TickResult::working;
            }
            const bool over=++rejections_>std::uint64_t(config_->integer("hunt_reject_limit")),far=*denied==target_not_in_range;
            if(!HuntReceipt::transient_denial(*denied)||(over&&!far)){
                fail("cast denial outside recovery policy");return TickResult::failed;
            }
            action_until_=std::max(action_until_,now+basic_attack_action_gap_ms());
            if(far)ask_places(io);
            const auto& mobs=view.server_state->population.monsters;
            if(const auto mob=mobs.find(p.actor);far&&!over&&mob!=mobs.end()&&mob->second){
                // Client chỉ báo "Mục tiêu không nằm trong phạm vi" và đổi mục tiêu (KTTCPSkilManager.cs:183-224), không đăng nhập lại.
                resync_actor_=int(p.actor);resync_at_={float(mob->second->number(6)),float(mob->second->number(7))};
                std::cout<<"main-hunt=RESYNC actor="<<p.actor<<" ack=2 task="<<task()<<"\n"<<std::flush;
                next_=now+decision_ms();last_block_.clear();return TickResult::working;
            }
            // ack 0 (None), 7 (No_Target_Found): client chỉ báo lỗi rồi đổi mục tiêu (KTTCPSkilManager.cs:160-225);
            // vào lại game không sửa được. Bỏ con này, nhịp sau chọn con khác (hoặc chính nó khi chỉ còn nó).
            // Ack 2 quá hunt_reject_limit lần liền: bỏ con này có thời hạn để đánh con khác hoặc sang bãi khác, không dừng (#496).
            if(far)rejections_=0;
            if(p.direct||far)exclude(io,geo::ActorId(p.actor),"ack="+std::to_string(*denied));
            else{target_.denied(geo::ActorId(p.actor));end_fight();}
            std::cout<<"main-hunt=RETARGET actor="<<p.actor<<" ack="<<*denied<<" task="<<task()<<"\n"<<std::flush;
            next_=now+decision_ms();last_block_.clear();return TickResult::working;
        }
        if(p.hit.target_lost(now)){
            const auto evidence="server hunt-rejected task="+task()+";map="+std::to_string(map)+
                ";actor="+std::to_string(p.actor)+";ack=19;target-dead=1;target="+target_state(view,p.actor);
            if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
                fail("lost target journal refused");return TickResult::failed;
            }
            std::cout<<"main-step=REJECTED task="<<task()<<" kind=hunt-cast ack=19 target-dead=1 generation="
                     <<view.session.connection_generation<<"\n"<<std::flush;
            struck(p,view,now,false);
            // Độc hoặc đạn của đòn trước của mình giết quái: vẫn là quái mình hạ, nhưng không phải nhờ đòn đang chờ (#271).
            if(p.hit.killed_earlier()){
                felled(p.actor,p.kind,now);
                clock().hit(p.actor,map,goal_?goal_->monster:0,0,0,now,false);
                std::cout<<"main-hunt=KILLED-BY-EARLIER-CAST task="<<task()<<" target="<<p.actor<<" kills="<<kills_<<"\n"<<std::flush;
            }
            target_.confirmed_dead(p.attack.target,view.session);end_fight();
            pending_.reset();next_=now+decision_ms();last_block_.clear();
            return enough()?TickResult::done:TickResult::working;
        }
        if(const auto* why=p.hit.no_effect(now))return close_no_effect(io,why);
        if(!p.hit.confirmed(now))return leave_blast(io).value_or(TickResult::working);
        const auto& h=*p.hit.hit();
        const auto evidence="server hunt-cast task="+task()+";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+
            ";level="+std::to_string(role.number(5))+";monster="+std::to_string(goal_?goal_->monster:0)+
            ";actor="+std::to_string(p.attack.target)+";hp-before="+std::to_string(p.attack.target_hp_before)+
            ";hp-after="+std::to_string(h.hp)+";damage="+std::to_string(h.amount)+";hit-kind="+std::to_string(h.kind)+
            ";skill="+std::to_string(p.skill);
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<task()<<" kind=hunt-cast generation="
                 <<view.session.connection_generation<<"\n"<<std::flush;
        struck(p,view,now,h.hp>0);
        learn(p,h.hp>0?std::optional(std::int64_t(h.amount)):std::nullopt,std::int64_t(h.amount),now);
        p.dealt=std::max(p.dealt,std::int64_t(h.amount));measure(p,false,h.hp==0);
        struck_=true;
        rejections_=0;strikes_={};guard_.casts=0;guard_.fled=guard_.aside=false;guard_.front=guard_.focused=0;guard_.passed.clear();
        if(std::int64_t(p.attack.target)!=fight_target_){fight_target_=std::int64_t(p.attack.target);fight_start_=now;}
        fight_kind_=p.kind;
        if(goal_&&!goal_->special)clock().hit(p.actor,map,goal_->monster,p.attack.target_hp_before,h.hp,now);
        // Quái chết là có tiến triển: attempts_ tính cho từng mục tiêu (một con quái), không cộng dồn cả nhiệm vụ.
        // Cộng dồn thì nhiệm vụ cần nhiều con quái lâu chết (20 Cường Tặc, ~70 đòn mỗi con) hết trần giữa chừng, bot đứng yên.
        if(h.hp==0){target_.confirmed_dead(p.attack.target,view.session);felled(p.actor,p.kind,now);end_fight();}
        std::cout<<"main-hunt=HIT skill="<<p.skill<<" task="<<task()<<" target="<<p.attack.target<<" amount="<<h.amount
                 <<" hp="<<h.hp<<" kills="<<kills_<<"\n"<<std::flush;
        pending_.reset();next_=now+decision_ms();last_block_.clear();
        return enough()?TickResult::done:TickResult::working;
    }
public:
    BasicHunter(std::shared_ptr<const contracts::GameData> data,Ports ports):mover_(ports.mover),rider_(ports.rider),data_(std::move(data)),dojo_(data_?data_->dojo():std::nullopt){
        if(!data_)fail("main quest requires loaded game data");
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        const auto old=std::exchange(config_,std::move(config));
        if(!config_)return;
        if(old&&old->list("skill_bar")!=config_->list("skill_bar"))bars_sent_.clear();   // người quản lý đổi rồi đổi lại thì phải gửi lại đúng nội dung cũ
        if(said_)said_->look=0;
        // Tắt hay đổi thứ tự chiêu cũng đổi tốc độ hạ quái như hunt_skill_order: số đo và các lần từ chối cũ không còn đúng.
        auto order=config_->choice("hunt_skill_order");
        for(const auto& v:config_->list("skill_off"))order+=" -"+v;
        for(const auto& v:config_->list("skill_priority"))order+=" +"+v;
        for(auto* c:{&solo_,&team_})
            c->configure({std::uint64_t(config_->integer("hunt_max_kill_ms")),std::uint64_t(config_->integer("hunt_probe_ms")),
                          int(config_->integer("hunt_kill_slack_percent"))},order);
    }
    bool hunt(const HuntGoal& goal)override{
        handed_=!moving_&&mover_.status().busy;
        if(failed_||goal.monster<=0)return false;
        if(goal_&&goal_->monster==goal.monster&&goal_->map==goal.map&&goal_->why==goal.why&&goal_->area==goal.area&&goal_->elite==goal.elite&&
           goal_->actor==goal.actor&&with_party(*goal_)==with_party(goal)&&lent(*goal_)==lent(goal)){
            if(!same_areas(goal_->areas,goal.areas)){search_.reset();seeking_=false;wait_until_=spawn_retry_=0;cut_tries_=0;}   // chỗ khác: tìm lại từ đầu, giữ tiến độ
            const bool trial=goal_->trial;goal_=goal;goal_->trial=trial||goal.trial;return true;
        }
        if(pending_)return false;
        sync_power();
        if(with_party(goal))team_.trial(goal.map,goal.monster);   // mỗi trận theo đội đo từ đầu
        else if(goal.trial)solo_.trial(goal.map,goal.monster);
        else if(!goal.special&&!allowed(goal))return false;
        if(const auto why=closed(goal);!why.empty()){if(goal_)drop_goal();too_strong_.reset();reason_=why;return false;}
        if(cut_off_&&goal.special&&cut_off_->map==goal.map&&cut_off_->monster==goal.monster&&same_areas(cut_off_->areas,goal.areas)){reason_=cut_off_->why;return false;}
        if(goal.special&&!(lent(goal)&&!world_)&&no_field(goal)){   // quái chỉ đích danh: không con khác, bãi khác nào thay được
            if(goal_)drop_goal();
            too_strong_.reset();
            reason_="không có bãi đánh được quái "+std::to_string(goal.monster)+(goal.map>0?" ở map "+std::to_string(goal.map):"");return false;
        }
        too_strong_.reset();cut_off_.reset();cut_tries_=0;struck_=field_open_=false;
        goal_=goal;attempts_=rejections_=0;wait_until_=0;seeking_=false;search_.reset();kills_=0;reached_=false;target_.reset();end_fight();last_block_.clear();resync_actor_=0;
        unreachable_.clear();spawn_retry_=0;direct_logged_=-1;reckless_until_=0;avoided_.clear();
        tally_={};held_.clear();lost_=0;
        return true;
    }
    // Đã từ chối mục tiêu này và chưa có gì đổi, hoặc máu trong config cho thấy quá lâu: không nhận, không đi tới.
    bool allowed(const HuntGoal& goal){
        if(const auto* old=solo_.refused(goal.map,goal.monster)){too_strong_=*old;say_too_strong();drop_goal();return false;}
        const auto hp=config_hp(goal.map,goal.monster);const auto rate=solo_.rate();const auto need=kill_need_ms(hp,rate);
        if(may_start(need,solo_.rule()))return true;
        TooStrong why;why.hp=hp;why.rate=*rate;why.need_ms=*need;
        give_up(goal,goal.map,why,hp);
        return false;
    }
    void stop()override{
        cut_off_.reset();
        if(pending_)return;   // đòn đang chờ xác nhận vẫn phải được đóng
        goal_.reset();target_.reset();end_fight();wait_until_=0;seeking_=false;search_.reset();
        if(moving_&&!mover_.status().busy){mover_.cancel();moving_=false;}
    }
    [[nodiscard]] std::optional<TooStrong> too_strong()const override{return too_strong_;}
    [[nodiscard]] PowerMark power_mark(const GameIo& io)const override{
        if(io.view.server_state)world_=io.view.server_state;
        trying_=io.view.trying();
        now_=io.now_ms;
        auto m=io.view.server_state?mark_of(*io.view.server_state):std::nullopt;
        return m?std::move(*m):solo_.mark().value_or(PowerMark{});
    }
    [[nodiscard]] HuntTally tally()const override{return tally_;}
    [[nodiscard]] double usual_rate()const override{return solo_.rate().value_or(0);}
    [[nodiscard]] double team_rate()const override{return team_.last_rate();}
    [[nodiscard]] double boss_rate()const override{return boss_.rate();}
    // Contract trang-bi-theo-cap: từ đòn đầu server nhận vào mục tiêu hiện tại; 0 khi không đánh mục tiêu nào.
    [[nodiscard]] std::uint64_t fight_ms(std::uint64_t now_ms)const override{
        return fight_start_&&now_ms>fight_start_&&!(goal_&&goal_->special)?now_ms-fight_start_:0;
    }
    // Contract thú cưỡi: chiêu đứng đầu lúc đứng dưới đất có HorseLimit không.
    [[nodiscard]] bool needs_foot(const GameIo& io)const override{
        if(!data_||!config_||!io.view.server_state)return false;
        const auto learned=learned_rows(*io.view.server_state);
        if(!learned)return false;
        const auto ctx=cast_context(io.view,*learned);
        const auto all=candidates(ctx,*learned);
        return !all.empty()&&horse_limited(all.front().id);
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        const auto& view=io.view;const auto now=io.now_ms;now_=now;trying_=view.trying();
        if(view.fresh_for(view.session)&&!contracts::same_authority(bound_,view.session)){
            bound_=view.session;wait_until_=0;seeking_=false;search_.reset();cooldowns_.clear();cast_at_.clear();target_.reset();end_fight();resync_actor_=0;
            unreachable_.clear();spawn_retry_=0;direct_logged_=-1;guard_={};results_until_=strike_at_=0;tail_.reset();single_.clear();
            met_.clear();reckless_until_=0;avoided_.clear();solo_.new_session();team_.new_session();boss_.new_session();
            awaited_.clear();refused_buffs_.clear();owed_until_=0;bars_sent_.clear();bar_.reset();auras_stopped_.clear();alive_=false;
        }
        watch_death(io);
        if(view.fresh_for(view.session)){
            world_=view.server_state;sync_power();report_skills(io);
            const auto& mobs=world_->population.monsters;
            // Xác quái còn nằm lại với máu 0 trước khi đòn kết liễu của mình được chốt ở tick_pending: để đòn đó ghi số đo, không coi là người khác hạ.
            if(const auto mob=mobs.find(clock().current());mob!=mobs.end()&&mob->second)
                if(const auto hp=mob->second->number(9);hp>0||!pending_||pending_->actor!=clock().current())clock().see(hp,now);
            watch_area(now);watch_buffs(view,now);
        }
        if(buff_)return tick_buff(io);
        if(pending_)return tick_pending(io);
        // Người gọi vừa cho đi tới đây bằng chính Mover này: lệnh đi còn chờ server thì đóng xong mới ra đòn, nhật ký chỉ giữ một ý định (#396).
        if(handed_&&(moving_||!mover_.status().busy))handed_=false;
        if(handed_&&goal_){
            mover_.cancel();
            if(mover_.tick(io)==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
            return TickResult::working;
        }
        if(const auto r=dodge(io))return *r;
        if(const auto r=review_fight(io))return *r;
        if(!moving_)if(const auto r=review_misses(io))return *r;
        // Đang đi tới quái: mỗi nhịp quyết định xem lại quái như client đuổi mục tiêu (KTLeaderMovingManager.cs:50-107):
        // vào tầm thì dừng để đánh, quái chạy thì đổi đích giữa đường. Đi map hoặc tới điểm xuất hiện thì đi tiếp.
        // Vào tầm hay chưa thì xem theo vòng 0,2 giây của client; đổi đích thì theo decision_ms.
        // Đã chết thì không đuổi nữa: để Mover đóng lệnh đi đang chờ, Survival mới tới lượt hồi sinh.
        const bool chasing=!role_dead(view)&&moving_&&chase_to_&&mover_.walking()&&goal_&&(now>=next_||now>=chase_at_);
        if(chasing)chase_at_=now+client_loop_ms;
        // Đang đi xem bãi trống (#297): thấy quái thì dừng, nhịp sau đánh.
        if(moving_&&roaming_&&mover_.walking()&&goal_&&now>=roam_at_){
            roam_at_=now+client_loop_ms;
            if(look_around(io)){mover_.cancel();next_=now;}
        }
        if(moving_&&!chasing)return drive_mover(io);
        if(!goal_)return TickResult::idle;
        if(role_dead(view)){
            // Chết khi đang săn hoặc đang tới map săn: giữ mục tiêu, không đi, không đánh; Survival hồi sinh rồi săn tiếp.
            target_.reset();end_fight();wait_until_=0;seeking_=false;search_.reset();block("role dead; survival owns revival");return TickResult::idle;
        }
        // Giữa hai nhịp quyết định chỉ làm việc đánh đang dở, như vòng tự đánh của client (#286): ra đòn kế khi server vừa cho
        // phép, chọn con khác và đi tới nó. Đổi map, dời chỗ, tìm vùng quái vẫn theo decision_ms.
        if(!chasing&&cut_tries_>=lost_limit&&!struck_&&view.server_state)return cut_off(int(view.server_state->character.role.number(12)));
        if(!chasing&&std::exchange(reached_,false))return TickResult::done;
        const bool early=now<next_;
        if(early&&!chasing&&(!strike_at_||now<strike_at_))return TickResult::working;
        strike_at_=0;
        if(!early)next_=now+decision_ms();
        if(!io.budget.can_dispatch(view)||!io.start||!io.finish){block("authority/policy unavailable");return TickResult::working;}
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const auto* res=(goal_->map<=0||goal_->map==map)?resource(map,*goal_):nullptr;
        const auto part=res?open_part(map,*res):std::nullopt;   // #276: bỏ các bãi đang bị chắn
        if(part)res=part->spawns.empty()?nullptr:&*part;
        if(chasing&&!res)return drive_mover(io);
        if(early&&!res)return TickResult::working;
        if(goal_->area>=0&&lost_>=lost_limit)return area_lost(map);
        if(!res&&lent(*goal_)){   // #387: chỉ đánh ở map đang đứng, không tự đi đâu; người gọi đổi mục tiêu
            target_.reset();end_fight();wait_until_=0;seeking_=false;search_.reset();
            block("không có chỗ đánh được quái "+std::to_string(goal_->monster)+" ở map "+std::to_string(map));
            return TickResult::working;
        }
        if(!res){
            // Nhiệm vụ đã nhận vẫn còn sau khi đi map hoặc hồi sinh: tới map có quái qua Mover (cổng đủ cấp).
            target_.reset();end_fight();wait_until_=0;seeking_=false;search_.reset();
            std::vector<std::pair<int,geo::Position>> maps;
            for(const auto& s:spawns_of(*goal_,map)){
                if(s.map==map||(goal_->map>0&&s.map!=goal_->map))continue;
                if(const auto* r=resource(s.map,*goal_);r&&int(role.number(5))>=r->rule.min_level){
                    const auto open=open_part(s.map,*r);
                    if(open&&open->spawns.empty())continue;
                    const auto& left=open?*open:*r;
                    const auto safe=safe_field(left,s.map,io);
                    maps.emplace_back(s.map,(safe?safe->res:left).spawns.front());
                }
            }
            for(const auto& [to,at]:maps)if(go(to,at,"monster="+std::to_string(goal_->monster)+" return-hunt=1 from="+std::to_string(map)+" to="+std::to_string(to))){
                moving_=true;return drive_mover(io);
            }
            if(part){   // bãi ở map này bị chắn hết, không sang được map khác
                for(const auto& [to,at]:maps)shut_map(to);
                if(const auto why=closed(*goal_);!why.empty())return rest(io,why);
            }
            if(goal_->area>=0)return area_lost(map);
            block(goal_->map>0&&goal_->map==map?"hunt requires current-map monster/skill metadata":
                  "hunt map not reachable through level-eligible gates");
            return TickResult::working;
        }
        if(moving_==false&&!mover_.status().busy)mover_.cancel();
        auto seen=observed_targets(res->rule,view,goal_->elite,goal_->special,lent(*goal_));
        if(!seen){block("alive role or learned skill list not observed");return TickResult::working;}
        keep_area(*res,*seen,io);
        keep_actor(seen->monsters);
        auto grid=terrain(map);
        if(!grid){block("hunt requires current-map monster/skill metadata");return TickResult::working;}
        const auto skipped=drop_unreachable(seen->monsters,map,here,now);
        if(const auto t=area_threat(*res,map,here,seen->learned,io))return area_lost(map,&*t);
        if(threatened(*res,map,here,io)){
            if(chasing){mover_.cancel();(void)drive_mover(io);chase_to_.reset();}
            target_.reset();end_fight();search_.reset();seeking_=false;wait_until_=0;next_=now;return TickResult::working;
        }
        const auto safe=safe_field(*res,map,io);
        if(safe){log_avoid(*safe,*res,map,here);keep_safe(*safe,seen->monsters,here);res=&safe->res;}
        review_guard(view,map,here);
        if(!chasing&&std::exchange(guard_.leaving,false))guard_.clear_until=now+reply_ms();
        if(!guard_.left.empty()&&!guard_.cornered){
            // Đã dời: chỉ đánh quái ở xa các chỗ đã rời. Hết con như vậy thì chờ hồi sinh reply_ms rồi mới quay lại.
            // Con vừa hứng đòn thì vẫn đánh, tới khi nó lùi xa bot: không đuổi theo về chỗ cũ.
            const float close=std::max(float(res->rule.range),guard_.reach);
            const auto near=[&](const geo::Monster& m){
                if(m.id==guard_.fresh&&(guard_.casts>0||(m.point-here).length()<=close))return false;
                return left_behind(m.point);
            };
            if(!std::all_of(seen->monsters.begin(),seen->monsters.end(),near)){
                guard_.clear_until=now+reply_ms();std::erase_if(seen->monsters,near);
            }else if(!chasing&&!seen->monsters.empty()&&now<guard_.clear_until){
                block("waiting for quest monsters away from the blocking monster");return TickResult::working;
            }else if(!chasing&&!seen->monsters.empty())guard_.left.clear();
        }
        // Con vừa hứng đòn là quái nhiệm vụ (loại 0, xem observed_targets) thì nhắm chính nó. Nhiều con thay nhau hứng đòn thì
        // bộ đếm vẫn tăng, đủ hunt_blocked_limit thì dời; đòn đầu luôn được nhắm lại một lần.
        // Vừa xông tới sát mục tiêu thì đánh tiếp chính mục tiêu: con hứng đòn đã nằm lại chỗ cũ.
        const auto quest=[&](geo::ActorId x){return x&&std::any_of(seen->monsters.begin(),seen->monsters.end(),
            [&](const auto& m){return m.id==x;});};
        const auto next=quest(guard_.landed)?guard_.landed:guard_.id;
        const bool prey=!chasing&&guard_.casts>0&&quest(next);
        // Con chắn không phải quái nhiệm vụ thường (Tinh Anh) thì luật dời chỗ đi trước.
        const bool aim=prey&&(quest(guard_.id)?guard_.cornered||guard_.casts==1||
            guard_.casts<std::uint64_t(config_->integer("hunt_blocked_limit")):!must_leave());
        if(aim){
            if(guard_.focused!=next)std::cout<<"main-hunt=FOCUS actor="<<next<<" casts="<<guard_.casts<<" task="<<task()<<"\n"<<std::flush;
            guard_.focused=next;target_.focus(next);
        }
        const auto front=chasing||prey?0:in_front(view,seen->monsters,here);
        if(front){
            if(front!=guard_.front)std::cout<<"main-hunt=FRONT actor="<<front<<" blocked-by="<<guard_.id<<" task="<<task()<<"\n"<<std::flush;
            guard_.front=front;target_.focus(front);
        }
        if(const auto big=chasing||prey||front?0:big_target(seen->monsters,here))target_.focus(big);   // #331: con to trước
        geo::Population scene{seen->monsters,{},here,int(role.number(51)),0,false,{}};
        const auto id=target_.select(scene,view.session,task_id(),map,goal_->monster,
                                   float(config_->integer("hunt_target_radius")));
        const auto* mob=scene.monster(id);
        if(mob)if(const auto r=forecast(io,map,*mob))return *r;
        auto ctx=cast_context(view,seen->learned);
        // Đang cưỡi mà xuống được ngay: chọn chiêu như đứng dưới đất, tới lúc ra đòn mới xuống. Còn khóa 15 giây thì chỉ dùng chiêu
        // đánh được trên ngựa (AGENTS.md, "Thú cưỡi").
        const auto footing=rider_?rider_->footing(io):Footing::ground;
        const bool mounted=footing==Footing::mounted;
        ctx.riding=footing!=Footing::ground&&!mounted;
        log_order(ctx);stop_auras(io,ctx);
        if(!early)keep_skill_bar(io,ctx);
        std::vector<Candidate> usable;bool short_any=false;int lead_short=0,main_skill=0;   // main_skill: chiêu đứng đầu, kể cả khi đang thiếu nội lực
        const Vitals vitals{role.number(16),role.number(18),role.number(20)};
        for(const auto& c:candidates(ctx,seen->learned)){
            if(auto it=skip_until_.find(c.id);it!=skip_until_.end()&&now<it->second)continue;
            if(!main_skill)main_skill=c.id;
            // Contract nội lực: bỏ kỹ năng server chắc chắn từ chối vì thiếu sinh lực/nội lực/thể lực (không gửi gói).
            if(const auto code=shortage(*data_,dojo_,view,c.learned,vitals)){
                if(!short_any&&usable.empty()){lead_short=c.id;if(c.id!=low_skill_)log_low(io,c,*code,vitals);}
                short_any=true;continue;
            }
            usable.push_back(c);
        }
        low_skill_=lead_short;spent_=short_any&&std::all_of(usable.begin(),usable.end(),[](const auto& c){return c.plain;});
        if(usable.empty()){block(short_any?"not enough hp/mp/stamina for any attack skill":
                                 "no attack skill usable now (learned, weapon, server refusals)");return TickResult::working;}
        const bool leave=!chasing&&!front&&blasts_.empty()&&((!aim&&must_leave())||must_step_out());
        if(early&&leave)return TickResult::working;
        if(leave&&leave_blocker(io,*res,*grid,seen->monsters,map,here,usable.front().range,safe?&*safe:nullptr))return TickResult::working;
        // Dời không thoát hoặc hết chỗ dời: dùng chiêu chưa bị con đó chắn, mỗi reply_ms thử lại chiêu bị chắn một lần. Chiêu nào
        // cũng bị chắn thì đánh tiếp như thường.
        if(mob&&!chasing)if(const auto r=cast_buff(io,ctx,seen->learned,*mob,vitals,footing!=Footing::ground))return *r;
        weigh(usable,ctx.weapon_category,now);
        const auto other=[&](const Candidate& c){return !held(c.id,now)&&fits(c,ctx.weapon_category);};
        const bool alternate=guard_.cornered&&now>=guard_.plain_until&&std::any_of(usable.begin(),usable.end(),other)&&
            std::any_of(usable.begin(),usable.end(),[&](const auto& c){return held(c.id,now);});
        if(alternate)std::erase_if(usable,[&](const auto& c){return !other(c);});
        const auto& lead=usable.front();
        trace(io,"hunt","task=",task_id()," progress=",kills_," visible=",seen->monsters.size()," target=",id,
              " distance=",mob?(here-mob->point).length():-1.f," skill=",lead.id," range=",lead.range);
        std::vector<geo::Position> destinations;
        // Như tự đánh của client: chọn kỹ năng đầu tiên hết hồi chiêu và đủ nội lực (KTAutoFightManager_Logic.cs:280), rồi mới tiến
        // tới tầm của chính kỹ năng đó (SkillManager_UseSkill.cs:559-575). Không đứng xa đánh bằng chiêu yếu hơn (#308).
        std::optional<CastPlan> plan;const Candidate* pick=nullptr;std::string refused;bool in_range=false;
        auto wake=std::numeric_limits<std::uint64_t>::max();   // lúc sớm nhất một kỹ năng trong tầm dùng được
        const bool resync=mob&&id==resync_actor_&&(mob->point-resync_at_).length()<1;
        const Candidate* want=nullptr;   // kỹ năng phải tiến tới gần mới dùng được
        const float away=mob?(here-mob->point).length():0;
        const bool open=mob&&!resync&&grid->strikes(here,mob->point);
        const bool stay=mob&&id==stay_actor_&&now<stay_until_;
        if(mob&&!resync)for(const auto& c:usable){
            // Đang đuổi thì như client: tới tầm − 20 mới dừng; đứng yên thì đánh khi quái trong tầm.
            if(!open||away>float(chasing?c.range-client_chase_margin:c.range)){
                // Chiêu mạnh hơn đang trong tầm mà còn hồi thì chưa bỏ chỗ đứng: xét ở dưới.
                if(!in_range&&!stay&&rested(c,now)){want=&c;break;}
                continue;
            }
            in_range=true;
            if(!skill_ready(role,c,now)){wake=std::min(wake,ready_at(role,c));continue;}
            geo::Spells book;
            geo::Skill skill;skill.id=c.id;skill.type=c.type;skill.weapon=c.weapon;skill.radius=c.range;
            skill.target="enemy";skill.cost_type=1;skill.maximum=c.max_level;skill.requirement=c.require;
            book.skills.emplace(skill.id,std::move(skill));
            // Mốc hồi chiêu đã được kiểm ở skill_ready (theo đồng hồ của bot); core chỉ kiểm vũ khí, tầm, mục tiêu.
            std::vector<geo::Learned> learned{{c.id,c.learned.level,c.learned.bonus,0,0,true}};
            geo::School school;
            if(ctx.weapon_category>=0){school.category=ctx.weapon_category;school.equipped=true;}
            geo::CombatSkills skills{book,school,learned,true,{role.number(16),role.number(18),role.number(20)},std::int64_t(now)};
            auto one=scene;one.monsters=std::span<const geo::Monster>(mob,1);
            auto cast=plan_cast(view,io.budget,one,skills,c.id,c.range,true,io.schema,now,now+reply_ms(),intent(io,"hunt-cast"));
            if(cast.command){plan=std::move(cast);pick=&c;break;}
            if(refused.empty())refused=cast.result.reason;
        }
        // Chiêu mạnh hơn trong tầm còn hồi: tới gần dùng chiêu phái tầm ngắn hơn nếu kịp đánh trước khi nó hồi xong. Đòn thường thì
        // không đáng, để phái đánh xa không lao vào quái. Đang bị con khác chắn (#276) thì luật chắn đòn lo việc đổi chỗ.
        if(open&&!stay&&!guard_.casts&&!want&&in_range&&wake<std::numeric_limits<std::uint64_t>::max())for(const auto& c:usable){
            if(&c==pick)break;
            if(c.plain||away<=float(c.range)||!rested(c,now)||
               std::max(ready_at(role,c),now+walk_ms(role,away-float(c.range)))>=wake)continue;
            want=&c;pick=nullptr;plan.reset();break;
        }
        // Chiêu đứng đầu phải đi bộ: xuống trước khi vào tầm đánh của quái, không đợi tới lúc ra đòn. Client xuống ngay khi chọn
        // chiêu (KTAutoFightManager_Logic.cs:349). Đang thiếu nội lực cũng xuống: chờ hồi đủ thì lại phải xuống giữa trận.
        const bool step_down=mob&&mounted&&horse_limited(main_skill)&&away<=std::max(float(lead.range),monster_reach(res->level));
        if(step_down&&!chasing&&rider_->dismount(io)){next_=now;return TickResult::working;}
        if(chasing&&mob&&((in_range&&!want)||step_down)){
            // Vào tầm giữa đường: dừng như client (C413 tại vị trí đang tin), nhịp sau đánh.
            mover_.cancel();next_=now;const auto r=drive_mover(io);chase_to_.reset();return r;
        }
        if(chasing&&!mob)return drive_mover(io);
        if(mob){seeking_=false;wait_until_=0;}   // thấy quái: bãi trống lần sau thì chờ lại từ đầu
        if(mob&&!pick&&in_range&&!want){
            if(alternate&&!refused.empty())guard_.plain_until=now+reply_ms();
            if(wake>now&&wake<std::numeric_limits<std::uint64_t>::max())strike_at_=wake;
            block(refused.empty()?"waiting for observed skill or action cooldown":refused);return TickResult::working;
        }
        if(pick&&mounted&&horse_limited(pick->id)&&rider_->dismount(io)){
            next_=now;return TickResult::working;   // xuống xong thì đánh ngay ở nhịp kế
        }
        if(pick&&mounted&&horse_limited(pick->id)){
            // Không gửi được lệnh xuống (đang bị khống chế...): không gửi chiêu server chắc chắn từ chối.
            block("riding; dismount not possible now");return TickResult::working;
        }
        if(pick){
            Pending p;p.sent=now;p.map=map;
            p.keep=guard_.cornered&&std::any_of(usable.begin(),usable.end(),[&](const auto& c){return c.id!=pick->id&&other(c);});
            p.skill=pick->id;p.level=pick->learned.level+pick->learned.bonus;p.actor=id;p.kind=int(world.population.monsters.at(id)->number(17));p.direct=!grid->walkable(mob->point);p.from=here;p.lent=lent(*goal_);p.request=plan->command->request;p.attack=std::move(*plan->command);p.hit.begin(p.attack);
            auto before="task="+task()+";map="+std::to_string(map)+";monster="+std::to_string(goal_->monster)+
                ";actor="+std::to_string(id)+";hp="+std::to_string(p.attack.target_hp_before)+";skill="+std::to_string(pick->id);
            if(!io.start(p.request,before)){fail("hunt journal admission rejected");return TickResult::failed;}
            found(map,id,mob->point,here,now);
            target_.admitted(id);++attempts_;cooldowns_[pick->id].launched();end_tail(now);
            const auto packet=p.attack.packet;
            if(p.direct&&id!=direct_logged_){
                direct_logged_=id;
                std::cout<<"main-hunt=DIRECT"<<spot(map,id,mob->point,here)<<" blocked-cell=1 task="<<task()<<"\n"<<std::flush;
            }
            pending_=std::move(p);
            if(!io.send(packet.command,packet.body)){(void)unresolved(io.finish);fail("hunt send failed; no replay");return TickResult::failed;}
            std::cout<<"main-step=QUEUED task="<<task()<<" kind=hunt-cast monster="<<goal_->monster<<" actor="<<id
                     <<" skill="<<pending_->skill<<"\n"<<std::flush;
            return TickResult::working;
        }
        if(!mob)strike_at_=now+client_loop_ms;   // quái hiện ra thì đánh ngay, không chờ nhịp quyết định
        if(early&&!mob)return TickResult::working;
        if(!mob&&alternate&&skipped){
            // Không con nào tiến tới tầm của chiêu chưa bị chắn được: đánh bằng mọi chiêu một lúc rồi thử lại, không đứng yên.
            unreachable_.clear();guard_.plain_until=now+reply_ms();next_=now;return TickResult::working;
        }
        // Có vệt sắp nổ: chỉ đi chỗ khác ở dưới, khi biết chắc đường đi không qua vệt.
        if(!blasts_.empty()&&(!mob||resync)){block("waiting for an announced strike");return TickResult::working;}
        const auto range=want?want->range:lead.range;
        if(resync&&!chasing){
            // Sau ack 2: một chặng C107 (gốc là vị trí bot đang tin) tới điểm trong tầm, đi hết chặng, không dừng giữa
            // đường. Điểm trong tầm quá gần thì đi tới chính chỗ quái hoặc phía bên kia quái.
            const auto delta=here-mob->point;const auto length=delta.length();
            std::vector<geo::Position> points;
            if(length>0){const auto step=delta*(float(range)*0.45f/length);points={mob->point+step,mob->point,mob->point-step};}
            else points={mob->point};
            for(const auto& point:points){
                if((here-point).length()<=arrival_tolerance()||!grid->walkable(point)||!grid->strikes(point,mob->point))continue;
                if(!go(map,point,"monster="+std::to_string(goal_->monster)+" actor="+std::to_string(id)+" resync=1"))continue;
                resync_actor_=0;moving_=true;chase_to_.reset();
                trace(io,"resync","actor=",id," to-x=",int(point.x)," to-y=",int(point.y));
                const auto r=drive_mover(io);
                if(moving_||r!=TickResult::working){++attempts_;wait_until_=0;return r;}
            }
            // Không có chặng nào đi được tới chỗ trong tầm: bỏ con này, chọn con khác ở nhịp sau. Không đăng nhập lại.
            resync_actor_=0;exclude(io,id,"no-resync-leg");
            std::cout<<"main-hunt=RETARGET actor="<<id<<" ack=2 reason=no-resync-leg task="<<task()<<"\n"<<std::flush;
            next_=now+decision_ms();return TickResult::working;
        }
        if(mob){
            // Tới một điểm trong tầm đánh, cách xa hơn sai số tới nơi; không đánh vào điểm xuất hiện tĩnh.
            const auto delta=here-mob->point;const auto length=delta.length();
            if(length>0){auto point=mob->point+delta*(float(range)*0.45f/length);
                if(grid->walkable(point)&&grid->strikes(point,mob->point))destinations.push_back(point);}
            if(destinations.empty()&&grid->walkable(mob->point))destinations.push_back(mob->point);
            if(!grid->walkable(mob->point)){
                // Quái trong ô bị chặn (#249): không đi vào chỗ quái được, tìm chỗ đứng khác quanh nó, gần bot trước.
                const float reach=float(range)*0.45f,side=reach*0.70710678f;
                std::vector<geo::Position> around;
                for(const auto& step:{geo::Position{reach,0},{-reach,0},{0,reach},{0,-reach},
                                      {side,side},{side,-side},{-side,side},{-side,-side}}){
                    const auto point=mob->point+step;
                    if(grid->walkable(point)&&grid->strikes(point,mob->point))around.push_back(point);
                }
                std::stable_sort(around.begin(),around.end(),[&](auto a,auto b){return (here-a).length()<(here-b).length();});
                destinations.insert(destinations.end(),around.begin(),around.end());
            }
        }else if(goal_->area>=0){
            return wait_in_area(io,*res,map,here);
        }else{
            // Quái đang thấy đều không tới được (#249): sang vùng quái khác ngay, không chờ quái hiện ra.
            // Trong bãi thì chờ quái hồi sinh (hoặc danh sách quái chưa tới); ở xa mọi bãi thì đi ngay (#252). Chặng đi tới
            // bãi dừng giữa đường thì cũng chờ, để không đi lại mỗi nhịp.
            const bool inside=in_spawn_area(*res,here);
            if(inside){seeking_=false;field_open_=true;}
            search_.begin(map,res->spawns,res->areas,now);search_.look(map,here,now);
            if(!skipped&&!search_.wide()&&(inside||seeking_)){
                if(!wait_until_)wait_until_=now+reply_ms();
                if(now<wait_until_){block("waiting for visible quest monsters");return TickResult::working;}
            }
            if(now<spawn_retry_)return TickResult::working;   // vừa thử hết các chỗ, lý do đã báo
            if(!search_.wide())search_.waited(here,arrival_tolerance());
            return seek(io,*res,*grid,map,here,safe?&*safe:nullptr);
        }
        if(const auto all=destinations.size();std::erase_if(destinations,[&](auto to){return risky(here,to);})==all&&all){
            if(chasing)return drive_mover(io);   // đường đang đi thì an toàn, dodge() đã xét
            block("waiting for an announced strike");return TickResult::working;
        }
        if(chasing&&early)return drive_mover(io);
        if(chasing){
            // Quái chạy: đổi đích khi điểm tới mới lệch quá sai số tới nơi; không tính là một lượt săn mới.
            if(std::any_of(destinations.begin(),destinations.end(),[&](const auto& d){
                return (d-*chase_to_).length()<=arrival_tolerance();}))return drive_mover(io);
            for(const auto& destination:destinations){
                if(!go(map,destination,"monster="+std::to_string(goal_->monster)+" actor="+std::to_string(id)+" chase=1"))continue;
                trace(io,"chase","actor=",id," from-x=",int(chase_to_->x)," from-y=",int(chase_to_->y),
                      " to-x=",int(destination.x)," to-y=",int(destination.y));
                chase_to_=destination;return drive_mover(io);
            }
            return drive_mover(io);
        }
        std::string refusal;
        for(const auto& destination:destinations){
            if((here-destination).length()<=arrival_tolerance())continue;
            if(!go(map,destination,"monster="+std::to_string(goal_->monster)+" actor="+std::to_string(id)))continue;
            moving_=true;chase_at_=now+client_loop_ms;chase_to_=destination;
            const auto r=drive_mover(io,&refusal);
            if(moving_||r!=TickResult::working){
                found(map,id,mob->point,here,now);
                target_.admitted(id);++attempts_;wait_until_=0;last_block_.clear();return r;
            }
        }
        // Không tới được tầm chiêu mạnh hơn nhưng chiêu khác đang trong tầm thì đánh bằng chiêu đó.
        if(want&&open&&std::any_of(usable.begin(),usable.end(),[&](const auto& c){return away<=float(c.range);})){
            stay_actor_=id;stay_until_=now+reply_ms();next_=now;return TickResult::working;
        }
        // Không chỗ nào đánh được con này: bỏ có thời hạn, nhịp sau chọn con khác hoặc vùng quái khác (#249).
        exclude(io,id,refusal.empty()?"no-approach":refusal);
        return TickResult::working;
    }
    // Mốc hồi chiêu mới tới gần như cùng lúc với ACK, trước kết quả đòn: ghi lúc nó tới, không phải lúc bot xét đòn sau (#286).
    void see_cooldown(const GameIo& io,int skill){
        if(!io.view.server_state)return;
        auto& cd=cooldowns_[skill];
        if(cd.updated())return;
        for(const auto& [tag,value]:io.view.server_state->character.role.fields){
            if(tag!=28)continue;
            const auto* rows=std::get_if<ktmcore::serialization::List>(&value.data);
            if(!rows)return;
            for(const auto& entry:*rows)if(const auto* row=std::get_if<wire::Object>(&entry.data))
                if(wire::number(*row,2)==skill){
                    (void)cd.ready(skill,wire::number(*row,4,0),wire::number(*row,5,0),io.now_ms);return;
                }
        }
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const auto& id=io.view.session;
        see_blast(frame,ev,io);
        report_skills(io);   // cả khi bot không săn hoặc người đang điều khiển
        for(const auto& value:ev.combat.hits){const auto& h=value.hit;
            if(h.source==id.role_id||h.target==id.role_id||(pending_&&h.target==pending_->actor))
                trace(io,"hit","source=",h.source," target=",h.target," kind=",h.kind," amount=",h.amount," hp=",h.hp);
            if(!value.monster||h.source!=id.role_id)continue;
            measure_boss(h,io);
            see_fall(h,io);
            const bool poison=h.kind==4&&earlier_.ticking(h.target,io.now_ms);
            if(pending_&&h.target==pending_->actor)pending_->lines+=h.amount;
            else if(!pending_||poison)meter_.late(h.target,h.amount,poison);
            if(pending_){if(h.target==pending_->actor&&pending_->hit.ack())pending_->dealt+=h.amount;}
            else if(guard_.open&&h.target==guard_.open_actor)
                if(auto& last=guard_.tries[guard_.open].back();!last.missed)last.damage+=double(h.amount);}
        boss_gone(frame.command,io);
        earlier_.state(ev,io.now_ms);watch_casters(ev,io);watch_death(io);
        if(!refused_buffs_.empty()&&role_dead(io.view))refused_buffs_.clear();   // hồi sinh xong thì thử lại
        if(using Cue=ktmcore::session::CombatUpdate::Actor;ev.combat.steering&&ev.combat.steering->actor==Cue::monster){
            const auto& row=ev.combat.steering->fields;const auto actor=wire::number(row,1);
            if(wire::number(row,2)==EarlierDamage::poison_state&&wire::number(row,4)==1)
                if(const int by=pending_&&pending_->actor==actor?pending_->skill:meter_.last(actor))meter_.poisoned(actor,by);
        }
        if(take_buff_reply(frame.command,ev,io))return;
        if(!pending_)watch_tail(ev,id,frame.command,io.now_ms);
        if(!pending_)for(const auto& value:ev.combat.hits)
            if(value.monster&&value.hit.source==id.role_id)earlier_.add(value.hit,io.now_ms);
        if(!pending_||!contracts::same_authority(pending_->request.session,io.view.session))return;
        const int cmd=frame.command;
        pending_->hit.observe(cmd,ev,io.view.session,io.now_ms,&earlier_);
        see_cooldown(io,pending_->skill);
        if(io.view.server_state){
            // Quái chết (183, máu 0) hoặc server xóa quái khỏi tầm nhìn (#239: bot khác kết liễu, gói xóa đối tượng).
            const auto& monsters=io.view.server_state->population.monsters;
            const auto mob=monsters.find(pending_->actor);
            const bool gone=mob==monsters.end()||!mob->second;
            if(!pending_->hit.fallen()&&(gone||(cmd==183&&mob->second->number(9)==0))){
                pending_->hit.target_fell(io.view.session,io.now_ms);
                trace(io,"cast","target=",pending_->actor,gone?" gone":" died");
            }
        }
        if(cmd==45009||!ev.combat.hits.empty())trace(io,"cast","target=",pending_->actor," cmd=",cmd,
            " ack=",pending_->hit.ack().value_or(-1)," hit=",pending_->hit.hit().has_value()," ambiguous=",pending_->hit.ambiguous());
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        world_=nullptr;blasts_.clear();dodge_to_.reset();
        if(pending_||buff_){(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
    }
    [[nodiscard]] CapabilityStatus status()const override{return {pending_||buff_||moving_,reason_};}
};
} // namespace

std::unique_ptr<Hunter> make_hunter(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<BasicHunter>(std::move(data),ports);
}
} // namespace ktmbot::gameplay::combat
