// make_pirate: hoạt động truy nã Hải Tặc (AGENTS.md mục "Hải Tặc (contract Hải Tặc)"). Nhiệm vụ TaskClass 4 tra
// GameData::quests_of_kind lúc chạy; khung về NPC, nhận, trả, hủy ở daily_quest.hpp (hội thoại server mở:
// PirateTaskManager.GetNpcDataQuest, viết tắt P); săn giao Hunter với HuntGoal::special. Thua một lần là đổi hướng: không đánh
// lại khi chưa có gì đổi và chưa mạnh hơn hẳn.
#include "contract/boss_party.hpp"
#include "daily_quest.hpp"
#include "meeting_spot.hpp"
#include "pirate_fight.hpp"
#include "saved.hpp"
#include <algorithm>
#include <climits>
#include <iostream>

namespace ktmbot::gameplay::quest {
namespace {
using contracts::QuestTarget;

// Lựa chọn hội thoại Hải Tặc là hằng của server (P:538-629, 968-1061). Lựa chọn hoàn thành nhanh trừ 300 đồng: không bao giờ
// được chọn nên không có hằng ở đây.
constexpr std::int64_t kAccept=1,kTurnIn=2,kCancel=3;
constexpr std::string_view kLeftLabel="Tổng số lượt còn lại ";   // P:1006
constexpr int kTurnsPerDay=6;                                     // P:293
constexpr std::int64_t kDayMs=86400000;                           // KPlayer_Data.cs:83-133: lượt tính lại theo ngày của máy chủ
constexpr std::int64_t kMinPrestige=20;                           // P:281; RoleData 47
// Không thấy hải tặc lâu chừng này dù đứng gần chỗ thấy nó lần cuối thì coi như nó đã chết ngoài tầm nhìn; Hunter đứng yên
// ngoài map đích lâu chừng này thì coi như không có đường. Đây là thời gian để loại dao động của gói tin.
constexpr std::uint64_t kSettledMs=10000;
constexpr float kNear=600;                                        // đứng cách chừng này là đang ở chỗ hải tặc; số của bot
constexpr int kMaxSquad=6;                                        // KTTeamManager.cs:17
constexpr float kShare=2000;                                      // MonsterDeadHelper.cs:726: xa hơn thì không được tính
constexpr float kPresent=1500;                                    // coi là đã tới chỗ hẹn đánh (AGENTS.md)
constexpr float kApart=200;                                       // chỗ chờ cách vùng trận đánh ít nhất chừng này (AGENTS.md)
constexpr std::uint64_t kNever=UINT64_MAX;

std::string whole(double v){return std::to_string(std::llround(v));}

class Pirate final : public DailyQuest {
    struct Boss {std::int64_t actor=-1,hp=0;ktmcore::gameplay::Position at;bool alive=false;};
    Power power_;
    Boss boss_;
    std::optional<Fight> fight_;
    std::vector<Loss> losses_;
    std::uint64_t weak_since_=0,absent_since_=0,astray_since_=0;
    std::string stopped_;
    ServerClock clock_;   // giờ đi ghi trong câu rao
    std::optional<int> left_;   // số lượt còn lại NPC ghi lần gần nhất
    int cancels_=0,talk_misses_=0;
    std::int64_t day_=-1;       // ngày của máy chủ theo gói nhịp tim gần nhất; -1 là chưa có gói nào
    int lost_task_=0;           // nhiệm vụ Hunter không tìm được đường tới
    std::string lost_way_;
    Outing outing_;
    bool retry_due_=false;      // đã thua, lần đánh tới phải ghi khác lần trước ở đâu
    std::int64_t solo_db_=0;    // nhiệm vụ đã đánh trúng hải tặc một mình: không đổi ý giữa chừng khi số đo dao động
    std::int64_t open_db_=0;std::uint64_t open_since_=0,away_since_=0,unseen_since_=0;   // đánh dở một mình, từ lúc nào; rời map; quay lại mà không thấy hải tặc
    std::uint64_t skip_slot_=kNever,look_slot_=kNever,next_review_=0;   // mốc hẹn đã thôi; mốc đã đọc số lượt
    // Trí nhớ qua lần khởi động lại (KiemTheMobile#363).
    std::map<std::string,std::string> keys_;     // các khóa Hải Tặc đang dùng: đổi một khóa thì quên trận thua
    double told_=0;                              // số thường ngày để nhớ: chép lần đầu đo đủ, rồi mỗi kTellMs
    std::optional<std::uint64_t> told_at_;
    static constexpr std::uint64_t kTellMs=300000;
    mutable std::map<int,std::int64_t> hp_of_;   // máu hải tặc theo nhiệm vụ (GameData không đổi trong phiên)

    // ----- Sức mạnh và các lần thua -----
    // Chưa đo lại đủ sau khi khởi động lại thì dùng số đã nhớ.
    [[nodiscard]] double usual()const{const auto fresh=power_.usual();return fresh>0?fresh:told_;}
    [[nodiscard]] static std::map<std::string,std::string> keys_of(const contracts::BehaviorConfig& c){
        std::map<std::string,std::string> out;
        for(const auto& k:c.schema().keys){
            if(!k.key.starts_with("pirate_")&&k.key!="activity_pirate")continue;
            std::ostringstream v;v.precision(17);
            switch(k.type){
            case contracts::BehaviorType::boolean:v<<c.flag(k.key);break;
            case contracts::BehaviorType::integer:v<<c.integer(k.key);break;
            case contracts::BehaviorType::number:v<<c.number(k.key);break;
            case contracts::BehaviorType::choice:v<<c.choice(k.key);break;
            case contracts::BehaviorType::list:for(const auto& x:c.list(k.key))v<<x<<',';break;
            }
            out[k.key]=v.str();
        }
        return out;
    }
    // Khóa chỉ có ở một bên (bản mới thêm hoặc bỏ khóa) không tính là đổi.
    [[nodiscard]] static bool same_keys(const std::map<std::string,std::string>& a,const std::map<std::string,std::string>& b){
        return std::all_of(a.begin(),a.end(),[&](const auto& x){const auto it=b.find(x.first);return it==b.end()||it->second==x.second;});
    }
    // Lần thua kèm số đo máu tối đa mới nhất so được với lúc thua.
    [[nodiscard]] static Loss measured(Loss l,const Shape& now){l.measure(now);return l;}
    [[nodiscard]] double strongest_loss()const{
        double best=0;for(const auto& l:losses_)best=std::max(best,l.strength);return best;
    }
    [[nodiscard]] double needed_strength()const{
        return strongest_loss()*(1+double(config_->integer("pirate_stronger_percent"))/100);
    }
    // Tốc độ dự kiến khi đánh hải tặc: số thường ngày, sửa theo lần thua gần nhất cùng khoảng cấp nhiệm vụ. 0: chưa biết.
    [[nodiscard]] double expected_dps(const ktmcore::session::World& world)const{
        const auto everyday=usual();const auto range=band(world.character.role.number(5));
        const auto l=std::find_if(losses_.rbegin(),losses_.rend(),[&](const Loss& x){return x.min_level==range.first&&x.max_level==range.second;});
        if(l==losses_.rend())return everyday;
        return everyday>0?expected_rate(l->fight,everyday):l->fight.rate;
    }
    // dps của trận; 0 khi trận quá ngắn hoặc bot chưa đánh trúng lần nào: chưa nói gì về sức.
    [[nodiscard]] double fight_dps(const Fight& f,std::uint64_t end)const{
        const auto ms=end>f.start?end-f.start:0;
        return f.dealt>0&&ms>0&&ms>=std::uint64_t(config_->integer("hunt_probe_ms"))?double(f.dealt)*1000/double(ms):0;
    }
    // Đánh lại được: có thứ đã đổi so với lần thua gần nhất, và mạnh hơn hẳn lần thua mạnh nhất.
    [[nodiscard]] bool stronger(const ktmcore::session::World& world)const{
        const auto dps=expected_dps(world);
        if(losses_.empty()||dps<=0)return false;
        const auto now=Shape::of(world);const auto last=measured(losses_.back(),now);
        return !last.changes(now).empty()&&dps*double(last.hp_plain)>=needed_strength();
    }
    [[nodiscard]] static std::string fight_line(const Fight& f,const Shape& s,double usual,double rate,std::uint64_t end,int size,double strength){
        std::ostringstream out;
        out<<"task="<<f.task<<" monster="<<f.monster<<" level="<<s.level<<" hp-max="<<s.hp_max<<" gear="<<s.gear_text()
           <<" size="<<size
           <<" strength="<<whole(strength)<<" seconds="<<(end-std::min(end,f.start))/1000<<" dealt="<<f.dealt<<" dps="<<whole(usual)<<" fight-dps="<<whole(rate)
           <<" taken="<<f.taken<<" taken-max="<<f.taken_max<<" taken-other="<<f.taken_other<<" boss-hp-start="<<f.hp_start
           <<" boss-hp-left="<<f.hp_left;
        return out.str();
    }
    void win(const ktmcore::session::World& world,std::uint64_t now){
        if(!fight_)return;
        const auto s=Shape::of(world);const int size=std::max(1,outing_.size);
        const auto everyday=fight_->usual>0?fight_->usual:usual(),rate=fight_dps(*fight_,now);
        std::cout<<"pirate=WIN "<<fight_line(*fight_,s,everyday,rate,now,size,(rate>0?rate:everyday)*size*double(team_hp(s)))<<"\n"<<std::flush;
        fight_.reset();
    }
    void lose(const contracts::QuestDef& q,const ktmcore::session::World& world,std::uint64_t now,const char* why){
        Loss l;l.task=q.id;l.monster=q.target_id;l.min_level=q.min_level;l.max_level=q.max_level;
        l.shape=Shape::of(world);
        if(fight_&&fight_->hp_max>0){l.shape.hp_max=fight_->hp_max;l.shape.effects=fight_->effects;}   // chết là mất buff: lấy lúc đang đánh
        l.hp_same=l.hp_plain=l.shape.hp_max;
        l.size=std::max(1,outing_.size);l.team_hp=team_hp(l.shape);
        if(!fight_){fight_=Fight{};fight_->task=q.id;fight_->monster=q.target_id;fight_->start=outing_.engaged_at;fight_->hp_left=boss_.hp;}
        // Cả đội chết thì trận hết lúc người cuối ngã, không phải lúc bot kết luận.
        const auto end=outing_.wipe_since?outing_.wipe_since:outing_.missed&&outing_.alone_since?outing_.alone_since:now;
        const auto rate=fight_dps(*fight_,end);
        l.fight.map=q.target_map;l.fight.monster=q.target_id;l.fight.hp=hp_of(q);
        l.fight.why=std::string_view(why)=="timeout"?PowerWhy::limit:PowerWhy::defeat;
        l.fight.rate=rate;l.rate_strength();
        l.settle(fight_->usual>0?fight_->usual:usual());
        l.line=fight_line(*fight_,l.shape,l.fight.usual,rate,end,l.size,l.strength)+" why="+why+" attempt="+std::to_string(losses_.size()+1);
        fight_.reset();solo_db_=open_db_=0;retry_due_=true;
        std::cout<<"pirate=LOSE "<<l.line<<"\n"<<std::flush;
        losses_.push_back(std::move(l));
        if(hunting_)release_hunter();
        if(outing_.gathering||outing_.formed)disband(now,"lost");
        if(party_on())review(world,now);else weaken(now);
        last_reason_="thua hải tặc của nhiệm vụ "+std::to_string(q.id)+": làm việc khác tới khi mạnh hơn";
    }
    void weaken(std::uint64_t now){
        if(weak_since_)return;
        weak_since_=std::max<std::uint64_t>(now,1);
        std::cout<<"pirate=WEAK task="<<(losses_.empty()?0:losses_.back().task)<<" strength="
                 <<whole(losses_.empty()?0:losses_.back().strength)<<" need="<<whole(needed_strength())<<"\n"<<std::flush;
    }
    [[nodiscard]] std::int64_t team_hp(const Shape& own)const{
        const int others=std::max(1,outing_.size)-1;
        std::int64_t sum=own.hp_max;int seen=0;
        for(const auto& [role,hp]:outing_.hp_max)if(seen<others){sum+=hp;++seen;}
        return sum+own.hp_max*(others-seen);   // chưa thấy máu của ai thì coi như bằng mình
    }
    void retry(const contracts::QuestDef& q,const ktmcore::session::World& world){
        auto now=Shape::of(world);const auto last=measured(losses_.back(),now);const int size=std::max(1,outing_.size);
        auto changed=last.changes(now);now.hp_max=last.hp_plain;
        if(size!=last.size)changed+=(changed.empty()?"":",")+std::string("size:")+std::to_string(last.size)+">"+std::to_string(size);
        std::cout<<"pirate=RETRY task="<<q.id<<" attempt="<<losses_.size()+1<<" changed="<<changed
                 <<" strength="<<whole(last.strength)<<">"<<whole(expected_dps(world)*size*double(team_hp(now)))<<"\n"<<std::flush;
        weak_since_=0;retry_due_=false;last_reason_.clear();
    }
    // Yếu quá lâu mà chưa mạnh lên đủ: hết hướng. Xét trong observe vì hoạt động không sẵn sàng thì không được tick.
    void give_up_if_stuck(const ktmcore::session::World& world,std::uint64_t now){
        if(!weak_since_||!stopped_.empty()||now-weak_since_<std::uint64_t(config_->integer("pirate_weak_max_ms"))||(!party_on()&&stronger(world)))return;
        const Loss none;const auto& last=losses_.empty()?none:losses_.back();
        std::cout<<"pirate=STOP reason=no-option task="<<last.task<<" monster="<<last.monster<<" losses="<<losses_.size()<<"\n";
        for(const auto& l:losses_)std::cout<<"pirate=LOSS-HISTORY "<<l.line<<"\n";
        std::cout<<std::flush;
        stopped_="dừng Hải Tặc: thua "+std::to_string(losses_.size())+" lần và không mạnh lên đủ"+
            (losses_.empty()?"; cần "+std::to_string(need(world).size())+" người mới hạ kịp, quá "+std::to_string(kMaxSquad):"; lần cuối "+last.line);
    }
    void forget_losses(){losses_.clear();weak_since_=0;stopped_.clear();retry_due_=false;}

    // ----- Đi săn theo đội -----
    [[nodiscard]] bool party_on()const{return ports_.squad&&config_->flag("pirate_party");}
    [[nodiscard]] bool may_cancel()const{
        return config_->choice("pirate_unfit")!="skip"&&cancels_<config_->integer("pirate_cancel_max");
    }
    // Lý do không được nhận thêm hôm nay; rỗng là còn lượt (hoặc chưa đọc được). held: đang giữ một nhiệm vụ chưa xong và phải hủy nó trước. Server chỉ
    // trừ lượt lúc hủy và lúc trả (P:556-562, 788-790), nên số lượt NPC ghi còn gồm cả lượt của nhiệm vụ đang giữ.
    [[nodiscard]] std::string turns_left(bool held=false)const{
        if(!left_)return {};
        if(held){
            const int after=*left_-1;const auto max=config_->integer("pirate_max_per_day");
            if(after>0&&(max<=0||kTurnsPerDay-after<max))return {};
            return "hủy nhiệm vụ đang giữ thì hết lượt để nhận chung";
        }
        if(*left_<=0)return "hết lượt hôm nay";
        const auto max=config_->integer("pirate_max_per_day");
        if(max>0&&kTurnsPerDay-*left_>=max)
            return "đã dùng "+std::to_string(kTurnsPerDay-*left_)+"/"+std::to_string(max)+" lượt hôm nay (pirate_max_per_day)";
        return {};
    }
    // Khoảng cấp của nhiệm vụ đang giữ, hoặc của các nhiệm vụ hợp cấp bot.
    [[nodiscard]] std::pair<int,int> band(std::int64_t level)const{
        if(const auto* a=current())if(const auto* q=quest_of(a->task_id))return {q->min_level,q->max_level};
        for(int id:ids_)if(const auto* q=quest_of(id);q&&level>=q->min_level&&(q->max_level<=0||level<=q->max_level))
            return {q->min_level,q->max_level};
        return {0,0};
    }
    [[nodiscard]] std::int64_t hp_of(const contracts::QuestDef& q)const{
        if(const auto it=hp_of_.find(q.id);it!=hp_of_.end())return it->second;
        std::int64_t best=0;
        for(const auto& s:data_->spawns(q.target_id))if(q.target_map<=0||s.map==q.target_map)best=std::max(best,s.max_hp);
        return hp_of_[q.id]=best;
    }
    [[nodiscard]] Need need(const ktmcore::session::World& world)const{
        Need n;
        const auto shape=Shape::of(world);const auto range=band(shape.level);
        const auto* a=current();
        for(int id:ids_)if(const auto* q=quest_of(id);q&&pirate_supported(q->target)&&(a?a->task_id==id:
                q->min_level==range.first&&q->max_level==range.second))n.max_hp=std::max(n.max_hp,hp_of(*q));
        n.dps=expected_dps(world);
        if(n.max_hp>0&&n.dps>0)
            n.damage=int(std::min(1000.0,std::ceil(double(n.max_hp)*1000/(n.dps*double(config_->integer("pirate_fight_goal_ms"))))));
        const Loss* last=nullptr;double top=0;
        for(const auto& l:losses_)if(l.min_level==range.first&&l.max_level==range.second){last=&l;top=std::max(top,l.strength);}
        if(!last){n.cap=kMaxSquad;return n;}
        const auto lost=measured(*last,shape);
        const double enough=top*(1+double(config_->integer("pirate_stronger_percent"))/100);
        const auto strength=[&](int size){return n.dps*size*size*double(lost.hp_plain);};
        if(n.dps>0&&strength(last->size)>=enough&&!lost.changes(shape).empty())n.loss=last->size;
        else for(n.loss=last->size+1;n.loss<=kMaxSquad&&strength(n.loss)<enough;)++n.loss;
        const bool full=std::any_of(losses_.begin(),losses_.end(),[&](const Loss& l){return l.min_level==range.first&&l.max_level==range.second&&l.size>=kMaxSquad;});
        if(!full||n.loss<=kMaxSquad)n.cap=kMaxSquad;
        return n;
    }
    // Cần quá 6 người là yếu: làm việc khác để mạnh lên, quá pirate_weak_max_ms thì hết hướng.
    void review(const ktmcore::session::World& world,std::uint64_t now){
        if(const auto* a=current();a&&a->db_id==solo_db_)return;   // đang đánh một mình: đánh xong đã
        if(band(world.character.role.number(5)).first>0&&need(world).size()>kMaxSquad)weaken(now);
        else weak_since_=0;
    }
    // Giờ hẹn: pirate_party_wait_ms đầu của mỗi mốc pirate_party_every_ms, theo đồng hồ chung của máy. 0 là ngoài giờ, hoặc đã thôi mốc này.
    [[nodiscard]] std::uint64_t slot(std::uint64_t now)const{return now-now%std::uint64_t(config_->integer("pirate_party_every_ms"));}
    [[nodiscard]] std::uint64_t meeting_until(std::uint64_t now)const{
        const auto until=slot(now)+std::uint64_t(config_->integer("pirate_party_wait_ms"));
        return now<until&&slot(now)!=skip_slot_?until:0;
    }
    [[nodiscard]] std::optional<contracts::NpcSpot> meeting(std::int64_t level)const{
        return meeting_spot(*data_,accept_npcs_,level);
    }
    // Đi tới chỗ hẹn; nullopt là đang đứng đó.
    std::optional<TickResult> go_meeting(GameIo& io){
        const auto& role=io.view.server_state->character.role;
        const auto spot=meeting(role.number(5));
        if(!spot){pause(io.now_ms,"không có chỗ hẹn cho lập đội");return TickResult::idle;}
        const float dx=float(role.number(13)-spot->at.x),dy=float(role.number(14)-spot->at.y);
        if(role.number(12)==spot->map&&std::hypot(dx,dy)<=arrival_tolerance())return {};
        if(!ports_.mover.go({spot->map,spot->at,0,"pirate meet"})){pause(io.now_ms,"không tới được chỗ hẹn");return TickResult::idle;}
        moving_=true;return drive_mover(io);
    }
    void next_quest(){   // xong nhiệm vụ này, vẫn ở trong đội
        // Đội trưởng có thể đã nhận nhiệm vụ mới trước khi bot xử lý xong gói trả của nhiệm vụ cũ: giữ nhiệm vụ mới.
        if(const auto* a=current();a&&outing_.quest_db&&a->db_id==outing_.quest_db)return;
        const auto old=std::move(outing_);
        outing_={};
        outing_.gathering=old.gathering;outing_.formed=old.formed;outing_.need=old.need;outing_.until=old.until;
        outing_.leader=old.leader;outing_.leader_at=old.leader_at;outing_.declined=old.declined;outing_.led=old.led;
        outing_.handed=old.handed;outing_.hand_since=old.hand_since;
        outing_.formed_at=old.formed_at;outing_.shrunk_at=old.shrunk_at;outing_.members=old.members;outing_.hp_max=old.hp_max;
    }
    void disband(std::uint64_t now,const std::string& why){
        std::cout<<"pirate=DISBAND reason="<<why<<" size="<<outing_.members<<" need="<<outing_.need<<"\n"<<std::flush;
        ports_.squad->leave();
        if(hunting_)release_hunter();
        if(outing_.errand)fight_.reset();   // đang đi mua mà hết đội: không biết trận ra sao, không kết luận gì
        outing_={};skip_slot_=slot(now);
        last_reason_="thôi đi săn theo đội: "+why;
    }
    TickResult seek(GameIo& io,const Need& n){
        const auto now=io.now_ms;const auto until=meeting_until(now);
        if(!outing_.gathering){
            outing_={};outing_.gathering=true;outing_.until=until;
            std::cout<<"pirate=SEEK need="<<n.size()<<" need-damage="<<n.damage<<" need-loss="<<n.loss<<" dps="<<whole(n.dps)
                     <<" max-hp="<<n.max_hp<<" until="<<until<<"\n"<<std::flush;
        }
        outing_.need=n.size();
        if(auto r=go_meeting(io))return *r;
        if(look_slot_!=outing_.until)return visit_acceptor(io,Want::look);   // hết lượt thì không vào đội
        const auto& role=io.view.server_state->character.role;
        const auto range=band(role.number(5));
        SquadGoal goal{int(role.number(12)),{int(role.number(13)),int(role.number(14))},range.first,
                             range.second>0?range.second:INT_MAX,2,outing_.until,"pirate"};
        goal.title="Hải Tặc";goal.leave_server_ms=clock_.at(outing_.until);
        if(!ports_.squad->gather(goal)){pause(now,"không gom được đội: "+ports_.squad->status().reason);return TickResult::idle;}
        (void)ports_.squad->tick(io);say_squad();
        return TickResult::working;
    }
    // Đã rao lúc nào, còn mấy chỗ, hoặc đang chờ gì: hiện trên dashboard.
    void say_squad(){
        const auto note=ports_.squad->status().reason;
        last_reason_="đang lập đội đi săn"+(note.empty()?note:"; "+note);
    }
    // Đội trưởng thấy chưa đủ người cho mình: nhường người kế; quay lại mình lần nữa là không ai nhận dẫn.
    TickResult hand_over(GameIo& io,const SquadView& squad){
        const auto now=io.now_ms;const auto me=io.view.session.role_id;
        if(outing_.declined&&!outing_.led){disband(now,"nobody-leads");return TickResult::idle;}
        if(!outing_.led)outing_.hand_since=now;
        outing_.declined=outing_.led=true;
        if(hunting_)release_hunter();
        // Đồng đội đang giữ nhiệm vụ chờ đội trưởng đứng yên nửa reply_ms rồi hủy: phải nhường hoặc rời xong trước lúc đó.
        const auto* map=data_->map(int(io.view.server_state->character.role.number(12)));
        if(!map||!map->team.change_leader||now-outing_.hand_since>=reply_ms()/3){disband(now,"cannot-hand-over");return TickResult::idle;}
        if(!outing_.handed){
            std::vector<std::int64_t> ids;for(const auto& m:squad.members)ids.push_back(m.role);
            const auto to=next_leader(ids,me);
            if(ports_.squad->promote(to)){
                outing_.handed=true;
                std::cout<<"pirate=HANDOVER to="<<to<<" need="<<outing_.need<<" size="<<squad.members.size()<<"\n"<<std::flush;
            }
        }
        (void)ports_.squad->tick(io);return TickResult::working;
    }
    // Đội trưởng theo bảng đội; bảng chưa có thì xem thẻ đội trưởng của người đang thấy, như đội hạ trùm. 0: chưa biết.
    [[nodiscard]] static std::int64_t leader_of(const GameIo& io,const SquadView& squad){
        const auto& world=*io.view.server_state;const auto me=io.view.session.role_id;
        if(squad.leader)return me;
        if(const auto id=world.team.leader();id>0&&id!=me)return id;
        for(const auto& m:squad.members)
            if(const auto it=world.character.peers.find(m.role);it!=world.character.peers.end()&&it->second&&it->second->number(35)==m.role)return m.role;
        return 0;
    }
    // Đang ở đội do Squad lập.
    TickResult together(GameIo& io,const SquadView& squad,const Active* a){
        const auto now=io.now_ms;
        const int size=int(squad.members.size());
        if(!outing_.formed){
            if(!squad.complete){
                if(now>=outing_.until){disband(now,"not-enough-people");return TickResult::idle;}
                if(auto r=go_meeting(io))return *r;
                (void)ports_.squad->tick(io);say_squad();return TickResult::working;
            }
            last_reason_.clear();
            outing_.formed=true;outing_.gathering=false;outing_.formed_at=now;outing_.size=size;
            std::cout<<"pirate=SQUAD size="<<size<<" leader="<<int(squad.leader)<<" levels=";
            for(std::size_t i=0;i<squad.members.size();++i)std::cout<<(i?",":"")<<squad.members[i].level;
            std::cout<<"\n"<<std::flush;
        }
        const auto* q=a?quest_of(a->task_id):nullptr;
        if(a&&complete(*q,*a)){   // trả ở chỗ hẹn để nhận tiếp cùng nhau
            if(hunting_)release_hunter();
            if(auto r=go_meeting(io))return *r;
            return visit(io,{q->finish_npc},Want::turnin,a,{});
        }
        const bool ours=a&&a->db_id==outing_.quest_db&&!outing_.missed;
        const auto lead=leader_of(io,squad);
        if(lead!=outing_.leader){outing_.leader=lead;outing_.leader_at=now;outing_.handed=false;}
        if(!squad.leader)outing_.led=false;
        // Đi mua về mà hết đồng đội thì cũng thôi: không một mình đánh trận của đội.
        if(size<2&&!(ours&&fight_&&!outing_.errand)){disband(now,"too-few");return TickResult::idle;}
        if(squad.leader&&size<outing_.need&&!(ours&&fight_))return hand_over(io,squad);
        if(ours)ports_.squad->under_way();   // cả đội đã nhận chung nhiệm vụ: đổi người là người mới không có nhiệm vụ
        if(ours)return outing_.engaged?rejoin(io,squad,*q,*a):rally(io,squad,*q,*a);
        if(hunting_)release_hunter();
        if(!a&&now-outing_.formed_at>=std::uint64_t(config_->integer("pirate_party_outing_ms"))){disband(now,"outing-over");return TickResult::idle;}
        if(const auto why=turns_left(a);!why.empty()){disband(now,why);return TickResult::idle;}
        if(a&&!may_cancel()){disband(now,"cannot-cancel-old-quest");return TickResult::idle;}
        if(!outing_.accept_by){
            outing_.accept_by=now+std::uint64_t(config_->integer("pirate_party_wait_ms"));
            outing_.next_accept=now+reply_ms();
        }
        if(now>=outing_.accept_by){disband(now,"no-quest");return TickResult::idle;}
        if(auto r=go_meeting(io))return *r;
        // Server không cho đội nhận khi có người đang giữ nhiệm vụ Hải Tặc (P:216-231): đội đã đủ người mới hủy.
        // Người thấy đội chưa đủ cho mình rời ngay sau khi hết giờ gom, và mỗi người rời có thể kéo theo người khác. Chờ đội thôi vơi rồi mới hủy, nhưng
        // xong trước lúc đội trưởng bấm nhận (reply_ms).
        if(a&&(outing_.leader<=0||now<std::max({outing_.formed_at,outing_.shrunk_at,outing_.leader_at})+reply_ms()/2)){block("đội vừa đủ người: chờ chắc không ai rời rồi mới hủy nhiệm vụ đang giữ");return TickResult::idle;}
        if(a)return visit(io,{q->finish_npc},Want::cancel,a,"nhận chung với đội");
        if(!squad.leader){block("chờ đội trưởng nhận nhiệm vụ");return TickResult::idle;}
        if(now<std::max(outing_.next_accept,outing_.leader_at+reply_ms()))return TickResult::idle;
        return visit_acceptor(io,Want::accept);
    }
    [[nodiscard]] static float apart(contracts::Point a,contracts::Point b){return std::hypot(float(a.x-b.x),float(a.y-b.y));}
    // Chỗ hải tặc hay hiện ra nhất. Rỗng khi không bãi nào đánh được, cùng luật với Hunter::hunt nên hai bên không nói khác nhau.
    [[nodiscard]] std::optional<contracts::Point> lair(const contracts::QuestDef& q)const{
        const auto* map=data_->map(q.target_map);
        if(!map||!map->allow_attack)return {};
        for(const auto& a:lairs(q))if(walkable(map,{float(a.at.x),float(a.at.y)}))return a.at;
        return {};
    }
    // Mọi chỗ hải tặc có thể hiện ra, hay gặp nhất trước (GameData).
    [[nodiscard]] std::vector<contracts::SpawnArea> lairs(const contracts::QuestDef& q)const{
        for(auto& s:data_->spawns(q.target_id))if(s.map==q.target_map)return s.areas;
        return {};
    }
    // Chờ nhau ngoài tầm đuổi của hải tặc rồi mới đánh.
    TickResult rally(GameIo& io,const SquadView& squad,const contracts::QuestDef& q,const Active& a){
        const auto now=io.now_ms;const auto& world=*io.view.server_state;const auto& role=world.character.role;
        const auto at=lair(q);
        if(!at||!pirate_supported(q.target))return hunt(io,q,a);   // không làm được: hủy hoặc tạm thôi như khi đi một mình
        const contracts::Point here{int(role.number(13)),int(role.number(14))};
        if(role.number(12)!=q.target_map||apart(here,*at)>kPresent){
            if(!outing_.travel_since)outing_.travel_since=now;
            if(now-outing_.travel_since>=std::uint64_t(config_->integer("pirate_wait_max_ms"))){disband(now,"cannot-reach");return TickResult::idle;}
            outing_.rally_since=0;
            const auto spots=waiting_spots(q,*at,role.number(12)==q.target_map?here:entrance(q,*at));
            for(std::size_t i=0;i<spots.size();++i)   // lần đi trước không tới thì thử chỗ kế
                if(ports_.mover.go({q.target_map,spots[outing_.spots++%spots.size()],0,"pirate rally"})){moving_=true;return drive_mover(io);}
            pause(now,"không tới được chỗ chờ đánh ở map "+std::to_string(q.target_map));return TickResult::idle;
        }
        if(!outing_.rally_since)outing_.rally_since=now;
        const int size=int(squad.members.size());
        const int present=int(std::count_if(squad.members.begin(),squad.members.end(),[&](const SquadMember& m){
            return m.map==q.target_map&&m.hp>0&&apart(m.at,*at)<=kPresent;}));
        if(present!=outing_.present){
            outing_.present=present;std::cout<<"pirate=RALLY present="<<present<<" size="<<size<<"\n"<<std::flush;
        }
        if(present<size){
            const auto waited=now-outing_.rally_since,limit=std::uint64_t(config_->integer("pirate_rally_ms"));
            // Đội trưởng đã vào vùng trận đánh. Nó có thể hiện ra ở chỗ khác chỗ hẹn; chỗ khác mà mình đang chờ sẵn trong vùng đó thì không nói lên gì.
            // Tầm quá dài thì chỗ chờ (kPresent) nằm ngay trong vùng: thu vùng lại để người đang chờ không bị coi là đã vào đánh.
            const auto areas=lairs(q);const float zone=std::min(field(q),kPresent-kApart);
            const auto lead=leader_of(io,squad);
            const bool begun=!squad.leader&&std::any_of(squad.members.begin(),squad.members.end(),[&](const SquadMember& m){
                return m.role==lead&&m.map==q.target_map&&m.hp>0&&(apart(m.at,*at)<=zone||std::any_of(areas.begin(),areas.end(),[&](const auto& x){
                    return apart(here,x.at)>zone&&apart(m.at,x.at)<=zone;}));});
            if(!begun&&waited<limit){block("chờ đồng đội tới");return TickResult::idle;}
            if(outing_.errand&&std::none_of(squad.members.begin(),squad.members.end(),[&](const SquadMember& m){
                   return m.role!=io.view.session.role_id&&m.map==q.target_map;})){
                outing_.missed=outing_.engaged=true;outing_.errand=false;
                outing_.size=size;   // ai rời đội trong lúc mình đi mua thì không nói lên là đội đã thua
                std::cout<<"pirate=MISSED task="<<q.id<<" monster="<<q.target_id<<" down="<<int(outing_.down)<<"\n"<<std::flush;
                return TickResult::idle;
            }
            if(!begun&&!squad.leader){
                if(waited>=limit+std::uint64_t(config_->integer("pirate_wait_max_ms"))){disband(now,"rally");return TickResult::idle;}
                block("chờ đội trưởng vào đánh");return TickResult::idle;
            }
            if(squad.leader&&present<std::max(2,outing_.need)){
                if(present<2){disband(now,"rally");return TickResult::idle;}
                return hand_over(io,squad);
            }
        }
        if(!outing_.errand||!fight_){outing_.engaged_at=now;outing_.size=size;}   // đi mua về: vẫn là trận đó
        else fight_->gone_at=0;                                              // lúc đi mua không thấy nó không phải là nó biến mất
        outing_.engaged=true;absent_since_=0;outing_.errand=outing_.down=false;
        if(retry_due_)retry(q,world);
        return attack(io,q,a);
    }
    [[nodiscard]] contracts::Point entrance(const contracts::QuestDef& q,contracts::Point fallback)const{
        for(const auto& g:data_->gates())if(g.to_map==q.target_map&&g.from_map!=g.to_map)return g.arrive;
        return fallback;
    }
    // Vùng trận đánh quanh hải tặc: tầm đuổi của nó, không dưới tầm đội trưởng đứng đánh.
    [[nodiscard]] float field(const contracts::QuestDef& q)const{return std::max(kNear,float(data_->seek_range(q.target_id).value_or(0)));}
    // Các điểm đi được ngoài tầm đuổi mà vẫn tính là có mặt, gần from trước.
    [[nodiscard]] std::vector<contracts::Point> waiting_spots(const contracts::QuestDef& q,contracts::Point at,contracts::Point from)const{
        std::vector<contracts::Point> out;
        const auto* map=data_->map(q.target_map);
        // Mover dừng cách đích tới arrival_tolerance vẫn là tới: chừa đúng chừng đó để còn trong kPresent, không thì bot đi mãi từ chỗ chờ này
        // sang chỗ chờ khác. Cộng 1 vì int() bên dưới cắt phần lẻ.
        const float zone=field(q),far=kPresent-arrival_tolerance()+1;
        for(const float more:{400.f,kApart,600.f})for(int i=0;i<16;++i){
            const float radius=std::min(zone+more,far);
            const float angle=float(i)*float(M_PI)/8;
            const contracts::Point p{at.x+int(radius*std::cos(angle)),at.y+int(radius*std::sin(angle))};
            if(walkable(map,{float(p.x),float(p.y)}))out.push_back(p);
        }
        std::stable_sort(out.begin(),out.end(),[&](const auto& a,const auto& b){return apart(a,from)<apart(b,from);});
        const auto areas=lairs(q);   // nó có thể hiện ra ở chỗ khác: ngoài tầm đuổi của mọi chỗ thì đứng trước
        std::stable_partition(out.begin(),out.end(),[&](const auto& p){return std::all_of(areas.begin(),areas.end(),[&](const auto& a){
            return apart(p,a.at)>zone+float(a.radius)*float(M_SQRT2);});});
        return out;
    }
    // Đang trong trận. Chết rồi hồi sinh thì quay lại, nhưng chỉ khi còn đồng đội ở đó: không một mình đánh trận của đội.
    TickResult rejoin(GameIo& io,const SquadView& squad,const contracts::QuestDef& q,const Active& a){
        const auto me=io.view.session.role_id;
        if(outing_.errand){   // mua xong: quay lại, gặp nhau như lúc mới tới rồi đánh tiếp trận đó
            if(hunting_)release_hunter();
            outing_.engaged=false;outing_.present=-1;outing_.travel_since=outing_.rally_since=0;
            return rally(io,squad,q,a);
        }
        if(outing_.down&&std::none_of(squad.members.begin(),squad.members.end(),[&](const SquadMember& m){
               return m.role!=me&&m.map==q.target_map;})){
            if(hunting_)release_hunter();
            block("chờ biết trận của đội ra sao");return TickResult::idle;
        }
        return attack(io,q,a);
    }
    // Gọi ở mỗi gói server khi đội đang đánh; hoạt động không được tick lúc chết nên mọi kết luận về trận nằm ở đây.
    void watch_team(const contracts::QuestDef& q,const ktmcore::session::World& world,const SquadView& squad,std::uint64_t now){
        const auto& role=world.character.role;
        const bool here=role.number(12)==q.target_map;
        const auto me=role.number(1);
        for(const auto& m:squad.members)if(m.role!=me&&m.hp_max>0)outing_.hp_max[m.role]=m.hp_max;
        if(role.number(16)<=0){
            if(!outing_.dead){
                std::cout<<"pirate=DOWN task="<<q.id<<" level="<<role.number(5)<<" size="<<squad.members.size()
                         <<" boss-hp-left="<<(fight_?fight_->hp_left:boss_.hp)<<"\n"<<std::flush;
                outing_.dead=outing_.down=true;
            }
        }else outing_.dead=false;
        if(outing_.missed){
            // Không thấy trận kết thúc ra sao. Đồng đội rời đội là họ đã tính thua; còn ở lại là họ đã hạ được.
            if(int(squad.members.size())<outing_.size)lose(q,world,now,"wipe");
            return;
        }
        if(fight_&&fight_->dead_at)return;   // hải tặc đã chết: chờ tiến độ
        if(role.number(16)>0&&ports_.buyer.status().busy)outing_.errand=true;
        if(outing_.errand){outing_.wipe_since=outing_.alone_since=0;return;}   // đi mua: chưa kết luận gì về trận
        const auto spawn=lair(q);
        const contracts::Point at=boss_.actor>=0?contracts::Point{int(boss_.at.x),int(boss_.at.y)}:spawn.value_or(contracts::Point{});
        bool near=false,others=false;
        for(const auto& m:squad.members){
            if(m.map!=q.target_map)continue;
            if(m.role!=me)others=true;
            if(m.hp<0||(m.hp>0&&apart(m.at,at)<=kShare))near=true;   // máu -1: bot ở map khác nên không biết
        }
        if(near)outing_.wipe_since=0;
        else if(!outing_.wipe_since){outing_.wipe_since=now;outing_.witnessed=here&&boss_.alive;}
        if(outing_.wipe_since&&outing_.witnessed&&now-outing_.wipe_since>=kSettledMs){lose(q,world,now,"wipe");return;}
        // Không còn đồng đội nào ở đó mà mình không thấy hải tặc: nó chết lúc mình chưa về kịp, nên mình không được tính.
        if(others||boss_.alive||(outing_.wipe_since&&outing_.witnessed))outing_.alone_since=0;
        else if(!outing_.alone_since)outing_.alone_since=now;
        else if(now-outing_.alone_since>=kSettledMs){
            outing_.missed=true;
            std::cout<<"pirate=MISSED task="<<q.id<<" monster="<<q.target_id<<" down="<<int(outing_.down)<<"\n"<<std::flush;
        }
    }


    // ----- Theo dõi hải tặc và trận đánh theo gói server -----
    [[nodiscard]] const contracts::QuestDef* target()const{
        const auto* a=current();const auto* q=a?quest_of(a->task_id):nullptr;
        return q&&pirate_supported(q->target)?q:nullptr;
    }
    void watch(const contracts::QuestDef& q,const ktmcore::session::World& world,std::uint64_t now){
        if(fight_&&fight_->task!=q.id)fight_.reset();
        const bool there=world.character.role.number(12)==q.target_map;
        bool alive=false;
        if(there)for(const auto& [id,mob]:world.population.monsters){
            if(!mob||mob->number(11)!=q.target_id)continue;
            const auto hp=mob->number(9);
            if(hp<=0){if(fight_&&fight_->actor==id&&!fight_->dead_at)fight_->dead_at=now;continue;}
            if(fight_&&fight_->actor==id&&(id!=boss_.actor||hp!=boss_.hp))fight_->hp_left=hp;
            boss_={id,hp,{float(mob->number(6)),float(mob->number(7))},true};
            alive=true;
        }
        boss_.alive=alive;
        if(alive||!there)absent_since_=0;
        else if(!absent_since_)absent_since_=now;
        if(fight_){if(alive)fight_->gone_at=0;else if(!fight_->gone_at)fight_->gone_at=now;}
    }
    [[nodiscard]] static std::int64_t mob_hp(std::int64_t actor,const ktmcore::session::World& world){
        const auto it=world.population.monsters.find(actor);
        return it!=world.population.monsters.end()&&it->second?it->second->number(9):0;
    }
    // Hải tặc của bất kỳ nhiệm vụ nào: đòn vào nó không tính vào dps thường ngày.
    [[nodiscard]] bool is_pirate(std::int64_t actor,const ktmcore::session::World& world)const{
        if(actor==boss_.actor)return true;
        const auto it=world.population.monsters.find(actor);
        return it!=world.population.monsters.end()&&it->second&&std::any_of(ids_.begin(),ids_.end(),[&](int id){
            const auto* q=quest_of(id);return q&&pirate_supported(q->target)&&q->target_id==it->second->number(11);});
    }
    void blows(const contracts::QuestDef* q,const ktmcore::session::WorldEvent& ev,const ktmcore::session::World& world,
               std::int64_t me,std::uint64_t now){
        const auto body=[&]{
            if(world.character.role.number(16)<=0)return;
            auto s=Shape::of(world);fight_->hp_max=s.hp_max;fight_->effects=std::move(s.effects);
        };
        const auto open=[&](std::int64_t actor,std::int64_t hp){
            if(!fight_){
                fight_=Fight{};fight_->task=q->id;fight_->monster=q->target_id;fight_->actor=actor;
                fight_->start=now;fight_->hp_start=fight_->hp_left=hp;fight_->usual=usual();
            }
            fight_->last=now;
        };
        const auto is_boss=[&](std::int64_t actor){
            const auto it=world.population.monsters.find(actor);
            return q&&(actor==boss_.actor||(it!=world.population.monsters.end()&&it->second&&it->second->number(11)==q->target_id));
        };
        for(const auto& row:ev.combat.hits){
            const auto& h=row.hit;
            if(h.source==me&&h.target!=me&&row.monster&&!is_pirate(h.target,world))power_.hit(now,h.amount);
            // Gói đủ tiến độ có thể tới trước gói đòn cuối: trận đã ghi thắng rồi, đòn đó không mở trận mới.
            const bool counts=h.amount>0&&q&&(fight_||!complete(*q,*current()));
            if(is_boss(h.target)){
                // Đã thua mà chưa quyết đánh lại: độc còn trên người hải tặc vẫn trừ máu sau khi bot chết. Đòn đó không mở trận mới, không thì bot
                // coi như đang đánh dở một mình và quay lại y như cũ (KiemTheMobile#363, 175, 29/12/2026).
                if(h.source==me&&counts&&!retry_due_){
                    open(h.target,h.hp+h.amount);
                    if(!fight_->dealt&&!outing_.engaged){
                        solo_db_=current()->db_id;
                        if(open_db_!=solo_db_){open_db_=solo_db_;open_since_=now;away_since_=unseen_since_=0;}
                    }
                    fight_->dealt+=h.amount;body();
                }
                if(fight_&&h.target==fight_->actor){
                    fight_->hp_left=h.hp;
                    if(h.hp<=0&&!fight_->dead_at)fight_->dead_at=now;
                }
            }else if(h.target==me&&h.source!=me&&counts){
                const bool boss=is_boss(h.source);
                if(!boss&&!fight_)continue;
                if(boss){open(h.source,mob_hp(h.source,world));body();fight_->taken+=h.amount;fight_->taken_max=std::max(fight_->taken_max,h.amount);}
                else fight_->taken_other+=h.amount;
            }
        }
    }
    // Sang ngày (giờ máy chủ, SCClientHeart thẻ 3) thì server cho lại đủ lượt: số đã đọc và số lần đã hủy không còn đúng. Nhờ vậy bot giữ nhiệm vụ ở lượt cuối không phải
    // tới NPC mỗi giờ hẹn để hỏi. Chưa có gói nhịp tim thì chưa sang ngày.
    void heart(const ktmcore::serialization::Frame& frame){
        const auto fields=ktmcore::serialization::decode_fields(frame.body);
        const auto ms=fields?ktmcore::state::Entity(*fields).number(3):0;
        if(ms<=0)return;
        new_day(ms/kDayMs);
    }
    void new_day(std::int64_t day){
        if(day_>=0&&day!=day_){left_.reset();cancels_=0;}
        day_=day;
    }
    // Hải tặc đã chết (hoặc biến mất ngay cạnh bot) mà tiến độ không tăng: người khác được tính. Không phải thua.
    void check_stolen(const contracts::QuestDef& q,const ktmcore::session::World& world,std::uint64_t now){
        if(!fight_)return;
        const auto& role=world.character.role;
        if(role.number(12)!=q.target_map){   // sống mà đã rời map: trận dở, không kết luận gì. Theo đội thì còn quay lại
            if(!outing_.engaged)fight_.reset();
            return;
        }
        const bool dead=fight_->dead_at&&now-fight_->dead_at>=reply_ms();
        const bool gone=fight_->gone_at&&now-fight_->gone_at>=kSettledMs&&
            (ktmcore::gameplay::Position{float(role.number(13)),float(role.number(14))}-boss_.at).length()<=kNear;
        if(!dead&&!gone)return;
        open_db_=0;
        std::cout<<"pirate=STOLEN task="<<q.id<<" monster="<<q.target_id<<" evidence="<<(dead?"dead":"gone")<<" dealt="<<fight_->dealt
                 <<" seconds="<<(now-fight_->start)/1000<<"\n"<<std::flush;
        fight_.reset();
    }

    // Hunter không nhận: nhớ lại để đi hủy một mạch. Đang bận nốt việc cũ thì lần sau hỏi lại.
    std::string refused(const contracts::QuestDef& q){
        const auto hunter=ports_.hunter.status();
        const auto why="không săn được hải tặc "+std::to_string(q.target_id)+": "+hunter.reason;
        if(!hunter.busy){lost_task_=q.id;lost_way_=why;}
        return why;
    }
    TickResult hunt(GameIo& io,const contracts::QuestDef& q,const Active& a){
        const auto now=io.now_ms;const auto& world=*io.view.server_state;
        std::string unfit;
        if(!in_level_band(q,io))unfit="cấp ngoài khoảng "+std::to_string(q.min_level)+"-"+std::to_string(q.max_level)+" của nhiệm vụ";
        else if(!pirate_supported(q.target))unfit="loại mục tiêu "+std::to_string(int(q.target))+" chưa hỗ trợ";
        else if(lost_task_==q.id)unfit=lost_way_;
        else if(!ports_.hunter.hunt({q.target_map,q.target_id,q.target_count,0,0,"pirate "+std::to_string(q.id),true}))
            unfit=refused(q);
        else{
            hunting_=true;
            const auto r=drive_hunter(io);
            // Hunter đứng yên ngoài map đích và nêu lý do: không có đường tới đó.
            const auto hunter=ports_.hunter.status();
            if(hunter.busy||hunter.reason.empty()||world.character.role.number(12)==q.target_map)astray_since_=0;
            else if(!astray_since_)astray_since_=now;
            if(!astray_since_||now-astray_since_<kSettledMs)return r;
            unfit=lost_way_="không tới được map "+std::to_string(q.target_map)+": "+hunter.reason;
            lost_task_=q.id;astray_since_=0;
        }
        if(hunting_)release_hunter();
        const auto why="nhiệm vụ "+std::to_string(q.id)+" không làm được: "+unfit;
        if(config_->choice("pirate_unfit")=="skip"||cancels_>=config_->integer("pirate_cancel_max")){
            lost_task_=0;pause(now,why);return TickResult::idle;   // hết giờ tạm thôi thì thử lại đường
        }
        return visit(io,{q.finish_npc},Want::cancel,&a,why);
    }
protected:
    [[nodiscard]] std::uint64_t recheck_ms()const override{return std::uint64_t(config_->integer("pirate_recheck_ms"));}
    void read_menu(const ObservedMenu& menu)override{
        const auto n=number_after(menu.text,kLeftLabel);
        if(!n)return;
        if(!left_||*n>*left_)cancels_=0;   // lượt tăng: đã sang ngày mới
        left_=n;
    }
    Choice choose(Want want,const ObservedMenu& menu,const Active* a,const std::string& unfit)override{
        const auto& choices=menu.dialog.choices;
        switch(want){
        case Want::accept: {
            if(!choices.contains(kAccept))return {0,"server không giao nhiệm vụ (hết lượt hôm nay hoặc chưa đủ điều kiện)"};
            const auto left=number_after(menu.text,kLeftLabel);
            if(!left)return {0,"không đọc được số lượt còn lại"};
            if(*left<=0)return {0,"hết lượt hôm nay"};
            if(auto why=turns_left();!why.empty())return {0,why};
            return {kAccept,{}};
        }
        case Want::turnin:
            if(!choices.contains(kTurnIn))return {0,"server chưa cho trả nhiệm vụ "+std::to_string(a?a->task_id:0)};
            return {kTurnIn,{}};
        case Want::look:
            look_slot_=outing_.until;
            // Đang giữ nhiệm vụ: decide xét số lượt vừa đọc. Không tạm thôi, vì mạnh lên thì vẫn được đánh một mình.
            if(current()&&left_)return {};
            return {0,left_&&*left_>0?turns_left():"hết lượt hôm nay"};
        case Want::cancel:break;
        }
        if(!choices.contains(kCancel))return {0,unfit+"; server không cho hủy"};
        return {kCancel,{}};
    }
    void confirmed(Kind kind,int task,std::int64_t gain,const std::string& why)override{
        const auto count=[&]{return left_?std::to_string(*left_):std::string("?");};
        talk_misses_=0;
        switch(kind){
        case Kind::talk:return;
        case Kind::accept:
            if(const auto* a=current())
                std::cout<<"pirate=ACCEPT task="<<a->task_id<<" db="<<a->db_id<<" left="<<count()<<"\n"<<std::flush;
            return;
        case Kind::turnin:
            if(left_)--*left_;
            std::cout<<"pirate=PASS task="<<task<<" left="<<count()<<" exp="<<gain<<"\n"<<std::flush;
            forget_losses();solo_db_=0;next_quest();
            return;
        case Kind::cancel:
            if(left_)--*left_;
            ++cancels_;lost_task_=0;solo_db_=0;next_quest();
            std::cout<<"pirate=CANCEL task="<<task<<" reason="<<why<<"\n"<<std::flush;
            return;
        }
    }
    // Lần bấm đầu có thể không mở hội thoại vì server chưa chọn sẵn nhiệm vụ (P:999-1002): bấm lại đúng một lần.
    TickResult unconfirmed(GameIo& io,Kind kind)override{
        if(kind==Kind::talk&&++talk_misses_>1){
            talk_misses_=0;pause(io.now_ms,"NPC không mở hội thoại");return TickResult::idle;
        }
        // Có người trong đội chưa đủ điều kiện (còn nhiệm vụ cũ, chưa về map): thử lại, tới hết giờ chờ thì giải tán.
        if(kind==Kind::accept&&outing_.formed){
            outing_.next_accept=io.now_ms+std::uint64_t(config_->integer("social_retry_ms"));
            block("server chưa cho cả đội nhận nhiệm vụ");return TickResult::idle;
        }
        return DailyQuest::unconfirmed(io,kind);
    }
    void switched_off(GameIo& io)override{
        // Hết giờ hẹn thì ready sai, bộ não tắt hoạt động trước khi decide kịp xét: lý do thật là không đủ người.
        const bool late=outing_.gathering&&io.now_ms>=outing_.until;
        if(outing_.gathering||outing_.formed)disband(io.now_ms,late?"not-enough-people":"switched-off");
        fight_.reset();absent_since_=astray_since_=0;
    }
    void paused(std::uint64_t now)override{if(outing_.gathering||outing_.formed)disband(now,"paused");}
    void dropped()override{fight_.reset();boss_={};absent_since_=astray_since_=0;outing_={};}
    // Gói đội đang chờ server, hoặc còn phải rời đội. Nhật ký mỗi lúc nhận một ý định nên chờ việc khác xong đã.
    std::optional<TickResult> own_work(GameIo& io)override{
        if(!ports_.squad||!ports_.squad->status().busy||waiting_server()||(hunting_&&ports_.hunter.status().busy))return {};
        (void)ports_.squad->tick(io);return TickResult::working;
    }
    // Bị tắt khi còn trong đội thì vẫn bận tới lúc giải tán xong, để bộ não còn tick.
    [[nodiscard]] bool own_busy()const override{
        return ports_.squad&&(ports_.squad->status().busy||(!active_&&(outing_.gathering||outing_.formed)));
    }
    TickResult decide(GameIo& io)override{
        const auto now=io.now_ms;const auto& world=*io.view.server_state;
        const auto* a=current();
        if(!stopped_.empty()){if(hunting_)release_hunter();return TickResult::idle;}
        const auto squad=ports_.squad?ports_.squad->view(io):SquadView{};
        const int members=squad.in_team?int(squad.members.size()):0;
        if(members<outing_.members)outing_.shrunk_at=now;
        outing_.members=members;
        if(squad.gave_seat&&(outing_.gathering||outing_.formed)){disband(now,"gave-seat");last_reason_="đã nhường chỗ cho người chơi xin vào, thôi chuyến này";return TickResult::idle;}
        if(outing_.gathering&&!squad.in_team&&now>=outing_.until){disband(now,"not-enough-people");return TickResult::idle;}
        if(squad.in_team){
            if(!party_on()){disband(now,"switched-off");return TickResult::idle;}
            return together(io,squad,a);
        }
        if(outing_.formed){disband(now,"team-gone");return TickResult::idle;}   // bị đội bỏ ra hoặc đội tan
        const auto* q=a?quest_of(a->task_id):nullptr;
        if(a&&complete(*q,*a)){
            if(hunting_)release_hunter();
            return visit(io,{q->finish_npc},Want::turnin,a,{});
        }
        if(party_on()&&!(a&&a->db_id==solo_db_)){
            const auto n=need(world);
            if(n.size()>1){
                if(hunting_)release_hunter();
                if(const auto why=a?turns_left(true):std::string{};!why.empty()){   // không vào đội; giữ nhiệm vụ tới khi mạnh lên hoặc sang ngày
                    if(outing_.gathering)disband(now,why);
                    block("cần "+std::to_string(n.size())+" người nhưng "+why);return TickResult::idle;
                }
                if(n.size()>kMaxSquad||!meeting_until(now)||(a&&!may_cancel())){block("cần "+std::to_string(n.size())+" người: chờ giờ hẹn hoặc mạnh lên");return TickResult::idle;}
                return seek(io,n);
            }
            if(outing_.gathering)disband(now,"strong-enough");
        }else if(weak_since_&&!stronger(world)){if(hunting_)release_hunter();return TickResult::idle;}
        if(!a)return visit_acceptor(io,Want::accept);
        if(retry_due_)retry(*q,world);
        return attack(io,*q,*a);
    }
    // Đánh, dùng chung cho một mình và theo đội: xét mất công, quá giờ, chờ quá lâu, rồi giao Hunter.
    TickResult attack(GameIo& io,const contracts::QuestDef& q,const Active& a){
        const auto now=io.now_ms;const auto& world=*io.view.server_state;
        if(target()){
            watch(q,world,now);
            check_stolen(q,world,now);
            if(fight_&&now-fight_->start>=std::uint64_t(config_->integer("pirate_fight_max_ms"))){
                lose(q,world,now,"timeout");return TickResult::idle;
            }
            if(absent_since_&&now-absent_since_>=std::uint64_t(config_->integer("pirate_wait_max_ms"))){
                absent_since_=0;pause(now,"no-target");return TickResult::idle;
            }
        }
        return hunt(io,q,a);
    }
public:
    Pirate(std::shared_ptr<const contracts::GameData> data,Ports ports)
        :DailyQuest("pirate","Hải Tặc",contracts::QuestKind::pirate,std::move(data),ports){}
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        DailyQuest::set_behavior_config(std::move(config));
        skip_slot_=look_slot_=kNever;
        if(!config_)return;
        auto now=keys_of(*config_);if(!same_keys(keys_,now))forget_losses();
        keys_=std::move(now);
    }
    [[nodiscard]] std::string memory()const override{
        if(losses_.empty()&&stopped_.empty()&&told_<=0&&!solo_db_&&!left_&&!cancels_)return {};
        Saver out(1);
        out<<keys_.size();for(const auto& [k,v]:keys_)out<<k<<v;
        out<<losses_.size();
        for(const auto& l:losses_){
            out<<l.task<<l.monster<<l.min_level<<l.max_level<<l.size<<l.shape.level<<l.shape.hp_max<<l.strength<<l.team_hp<<l.line;
            out<<l.shape.effects.size();for(const auto& [id,level]:l.shape.effects)out<<id<<level;
            out<<l.shape.gear.size();for(const auto& [slot,g]:l.shape.gear)out<<slot<<g.first<<g.second;
            save(out,l.fight);
        }
        out<<stopped_<<told_<<solo_db_<<left_.value_or(-1)<<cancels_<<day_;
        return out.text();
    }
    [[nodiscard]] bool recall(const std::string& saved,const GameIo& io)override{
        Loader in(saved);int version=0;in>>version;if(version!=1)return false;
        std::map<std::string,std::string> keys;std::vector<Loss> losses;std::string stopped;double told=0;std::int64_t solo=0,day=0;int left=0,cancels=0;
        for(auto n=in.count();n--&&in.ok();){std::string k,v;in>>k>>v;keys[k]=v;}
        for(auto n=in.count();n--&&in.ok();){
            Loss l;in>>l.task>>l.monster>>l.min_level>>l.max_level>>l.size>>l.shape.level>>l.shape.hp_max>>l.strength>>l.team_hp>>l.line;
            for(auto m=in.count();m--&&in.ok();){std::int64_t a=0,b=0;in>>a>>b;l.shape.effects.insert({a,b});}
            for(auto m=in.count();m--&&in.ok();){std::int64_t a=0,b=0,c=0;in>>a>>b>>c;l.shape.gear[a]={b,c};}
            load(in,l.fight);l.hp_same=l.hp_plain=l.shape.hp_max;losses.push_back(std::move(l));
        }
        in>>stopped>>told>>solo>>left>>cancels>>day;
        if(!in.done())return false;
        told_=told;cancels_=cancels;left_.reset();if(left>=0)left_=left;
        if(const auto today=std::exchange(day_,day);today>=0)new_day(today);   // gói nhịp tim đã tới trước lúc đọc được
        bind(io);
        if(const auto* a=current();a&&a->db_id==solo)solo_db_=solo;            // nhiệm vụ đó có thể đã bị hủy trong lúc bot tắt
        if(same_keys(keys,keys_)){
            losses_=std::move(losses);stopped_=std::move(stopped);
            retry_due_=!losses_.empty();
            if(!party_on()&&retry_due_&&!solo_db_)weak_since_=std::max<std::uint64_t>(io.now_ms,1);
        }
        std::cout<<"pirate=RECALL losses="<<losses_.size()<<" dps="<<whole(told_)<<" cancels="<<cancels_<<" stopped="<<!stopped_.empty()<<"\n"<<std::flush;
        return true;
    }
    // KiemTheMobile#388: món thưởng của nhiệm vụ hợp cấp. Giờ hẹn, đang tạm thôi thì vẫn tính là còn.
    [[nodiscard]] std::string gives(int item,const GameIo& io)const override{
        if(failed_||!config_||!io.view.server_state||!stopped_.empty())return {};
        const auto& world=*io.view.server_state;const auto& role=world.character.role;const auto level=role.number(5);
        const auto rewards=[&](const contracts::QuestDef* q){
            return q&&std::ranges::any_of(q->reward.items,[&](const auto& r){return r.item==item;});};
        const auto* a=current();const auto* held=a?quest_of(a->task_id):nullptr;
        if(held&&rewards(held)&&complete(*held,*a))return "Hải Tặc";
        if(io.view.joined_faction()==0||(!a&&role.number(47)<kMinPrestige)||!turns_left().empty()||(weak_since_&&!party_on()&&!stronger(world)))return {};
        return std::ranges::any_of(ids_,[&](int id){const auto* q=quest_of(id);
            return rewards(q)&&level>=q->min_level&&(q->max_level<=0||level<=q->max_level);})?"Hải Tặc":"";
    }
    [[nodiscard]] bool ready(const GameIo& io)const override{
        if(!available(io)||!stopped_.empty())return false;
        const auto& world=*io.view.server_state;
        // Đội của người vận hành: đồng đội nhận kèm mà không tự trả thì cả đội kẹt (P:575-602).
        if(world.team.id()>=0)return ports_.squad&&ports_.squad->view(io).in_team;
        const auto* a=current();
        if(!a&&world.character.role.number(47)<kMinPrestige)return false;
        if(a&&complete(*quest_of(a->task_id),*a))return true;   // chỉ còn về trả
        if(party_on()&&!(a&&a->db_id==solo_db_)){
            const auto n=need(world).size();
            return n==1||(n<=kMaxSquad&&meeting_until(io.now_ms)&&(!a||(may_cancel()&&turns_left(true).empty())));
        }
        return !weak_since_||stronger(world);
    }
    // Từ lúc vào đội tới lúc xong chuyến hoặc giải tán: việc đứng trước trong activity_order phải chờ (KiemTheMobile#363). Đã giải tán mà
    // server chưa đưa ra khỏi đội thì không còn hẹn.
    [[nodiscard]] bool meeting(const GameIo& io)const override{
        return (outing_.gathering||outing_.formed)&&ready(io)&&party_on()&&ports_.squad->view(io).in_team;
    }
    [[nodiscard]] bool unfinished(const GameIo& io)const override{
        const auto* a=current();
        return a&&open_db_&&a->db_id==open_db_&&!complete(*quest_of(a->task_id),*a)&&io.view.server_state&&io.view.server_state->team.id()<0&&ready(io);
    }
    // Trận dở hết hạn: rời map quá lâu, về đúng chỗ mà hải tặc không còn, hoặc đi mua nhiều lần (mỗi lần về là một trận mới) mà cộng lại đã quá pirate_fight_max_ms.
    // Một trận liền mạch quá giờ thì để attack ghi thua.
    void watch_open(const contracts::QuestDef& q,const ktmcore::session::World& world,std::uint64_t now){
        const auto& role=world.character.role;const bool there=role.number(12)==q.target_map;
        if(there)away_since_=0;else if(!away_since_)away_since_=now;
        const auto spawn=lair(q);   // vừa nối lại phiên thì chưa biết nó đứng đâu
        const contracts::Point at=boss_.actor>=0?contracts::Point{int(boss_.at.x),int(boss_.at.y)}:spawn.value_or(contracts::Point{});
        const bool near=there&&apart({int(role.number(13)),int(role.number(14))},at)<=kNear;
        if(!near||boss_.alive)unseen_since_=0;else if(!unseen_since_)unseen_since_=now;
        if((away_since_&&now-away_since_>=std::uint64_t(config_->integer("pirate_wait_max_ms")))||(unseen_since_&&now-unseen_since_>=kSettledMs)||
           (now-open_since_>=std::uint64_t(config_->integer("pirate_fight_max_ms"))&&(!fight_||fight_->start>open_since_)))open_db_=0;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const auto db=[&]{const auto* a=current();return a?a->db_id:0;};
        const auto before=db();
        DailyQuest::observe(frame,ev,io);
        if(frame.command==23)heart(frame);
        clock_.observe(frame,io.now_ms);
        if(!config_||!io.view.server_state)return;
        const auto& world=*io.view.server_state;const auto now=io.now_ms;
        const auto* q=target();
        blows(q,ev,world,io.view.session.role_id,now);
        if(!losses_.empty()){const auto now_shape=Shape::of(world);for(auto& l:losses_)l.measure(now_shape);}
        for(auto& l:losses_)l.settle(usual());
        if(const auto fresh=power_.usual();fresh>0&&(!told_at_||now-*told_at_>=kTellMs)){told_=std::round(fresh);told_at_=now;}
        const auto squad=ports_.squad?ports_.squad->view(io):SquadView{};
        if(squad.in_team&&db()&&db()!=before){next_quest();outing_.quest_db=db();}   // nhận chung qua gói 125
        const bool team=squad.in_team&&outing_.engaged;
        if(party_on()&&now>=next_review_){next_review_=now+decision_ms();review(world,now);}
        if(!q)fight_.reset();
        else if(complete(*q,*current()))win(world,now);
        else{
            watch(*q,world,now);
            if(open_db_)watch_open(*q,world,now);
            // Chết thì Sống sót giữ nhịp, hoạt động không được tick, nên phải nhận ra ở đây.
            if(team)watch_team(*q,world,squad,now);
            else if(fight_&&!fight_->dead_at&&!outing_.errand&&world.character.role.number(16)<=0){
                if(squad.in_team&&outing_.quest_db&&db()==outing_.quest_db){   // còn đang chờ nhau: một người chết chưa phải là đội thua
                    std::cout<<"pirate=DOWN task="<<q->id<<" level="<<world.character.role.number(5)<<" size="<<squad.members.size()
                             <<" boss-hp-left="<<fight_->hp_left<<"\n"<<std::flush;
                    fight_.reset();
                }else lose(*q,world,now,"death");
            // Đã sống sót rời map của hải tặc: trận dở. Xét ở đây vì hoạt động có thể không được tick, và chết ở nơi khác sau đó không phải thua.
            }else if(fight_&&!outing_.errand&&world.character.role.number(12)!=q->target_map&&now-fight_->last>=kSettledMs)fight_.reset();
        }
        give_up_if_stuck(world,now);
    }
    [[nodiscard]] CapabilityStatus status()const override{
        auto s=DailyQuest::status();
        if(!stopped_.empty())s.reason=stopped_;
        return s;
    }
};
} // namespace

std::unique_ptr<Activity> make_pirate(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<Pirate>(std::move(data),ports);
}
bool pirate_supported(ktmbot::contracts::QuestTarget target){return target==QuestTarget::kill_monster;}
} // namespace ktmbot::gameplay::quest
