// make_pirate: hoạt động truy nã Hải Tặc (AGENTS.md mục "Hải Tặc (contract Hải Tặc)"). Nhiệm vụ TaskClass 4 tra
// GameData::quests_of_kind lúc chạy; khung về NPC, nhận, trả, hủy ở daily_quest.hpp (hội thoại server mở:
// PirateTaskManager.GetNpcDataQuest, viết tắt P); săn giao Hunter với HuntGoal::special. Thua một lần là đổi hướng: không đánh
// lại khi chưa có gì đổi và chưa mạnh hơn hẳn.
#include "daily_quest.hpp"
#include "pirate_fight.hpp"
#include <algorithm>
#include <iostream>

namespace ktmbot::gameplay::quest {
namespace {
using contracts::QuestTarget;

// Lựa chọn hội thoại Hải Tặc là hằng của server (P:538-629, 968-1061). Lựa chọn hoàn thành nhanh trừ 300 đồng: không bao giờ
// được chọn nên không có hằng ở đây.
constexpr std::int64_t kAccept=1,kTurnIn=2,kCancel=3;
constexpr std::string_view kLeftLabel="Tổng số lượt còn lại ";   // P:1006
constexpr int kTurnsPerDay=6;                                     // P:293
constexpr std::int64_t kMinPrestige=20;                           // P:281; RoleData 47
// Không thấy hải tặc lâu chừng này dù đứng gần chỗ thấy nó lần cuối thì coi như nó đã chết ngoài tầm nhìn; Hunter đứng yên
// ngoài map đích lâu chừng này thì coi như không có đường. Đây là thời gian để loại dao động của gói tin.
constexpr std::uint64_t kSettledMs=10000;
constexpr float kNear=600;                                        // tầm đuổi của hải tặc (MapConfig, Monsters.xml)

std::string whole(double v){return std::to_string(std::llround(v));}

class Pirate final : public DailyQuest {
    struct Boss {std::int64_t actor=-1,hp=0;ktmcore::gameplay::Position at;bool alive=false;};
    Power power_;
    Boss boss_;
    std::optional<Fight> fight_;
    std::vector<Loss> losses_;
    std::uint64_t weak_since_=0,absent_since_=0,astray_since_=0;
    std::string stopped_;
    std::optional<int> left_;   // số lượt còn lại NPC ghi lần gần nhất
    int cancels_=0,talk_misses_=0;
    int lost_task_=0;           // nhiệm vụ Hunter không tìm được đường tới
    std::string lost_way_;

    // ----- Sức mạnh và các lần thua -----
    [[nodiscard]] double strength(const Shape& s)const{return power_.dps()*double(s.hp_max);}
    [[nodiscard]] double strongest_loss()const{
        double best=0;for(const auto& l:losses_)best=std::max(best,l.strength);return best;
    }
    [[nodiscard]] double needed_strength()const{
        return strongest_loss()*(1+double(config_->integer("pirate_stronger_percent"))/100);
    }
    // Đánh lại được: có thứ đã đổi so với lần thua gần nhất, và mạnh hơn hẳn lần thua mạnh nhất.
    [[nodiscard]] bool stronger(const ktmcore::session::World& world)const{
        const auto now=Shape::of(world);
        return !losses_.empty()&&!losses_.back().shape.changes(now).empty()&&strength(now)>=needed_strength()&&power_.dps()>0;
    }
    [[nodiscard]] static std::string fight_line(const Fight& f,const Shape& s,double dps,std::uint64_t now){
        std::ostringstream out;
        out<<"task="<<f.task<<" monster="<<f.monster<<" level="<<s.level<<" hp-max="<<s.hp_max<<" gear="<<s.gear_text()
           <<" strength="<<whole(dps*double(s.hp_max))<<" seconds="<<(now-f.start)/1000<<" dealt="<<f.dealt<<" dps="<<whole(dps)
           <<" taken="<<f.taken<<" taken-max="<<f.taken_max<<" taken-other="<<f.taken_other<<" boss-hp-start="<<f.hp_start
           <<" boss-hp-left="<<f.hp_left;
        return out.str();
    }
    void win(const ktmcore::session::World& world,std::uint64_t now){
        if(!fight_)return;
        std::cout<<"pirate=WIN "<<fight_line(*fight_,Shape::of(world),power_.dps(),now)<<"\n"<<std::flush;
        fight_.reset();
    }
    void lose(const contracts::QuestDef& q,const ktmcore::session::World& world,std::uint64_t now,const char* why){
        Loss l;l.task=q.id;l.monster=q.target_id;l.min_level=q.min_level;l.max_level=q.max_level;
        l.shape=Shape::of(world);l.strength=strength(l.shape);
        l.line=fight_line(*fight_,l.shape,power_.dps(),now)+" why="+why+" attempt="+std::to_string(losses_.size()+1);
        fight_.reset();
        std::cout<<"pirate=LOSE "<<l.line<<"\n"<<std::flush;
        losses_.push_back(std::move(l));
        if(hunting_)release_hunter();
        weak_since_=std::max<std::uint64_t>(now,1);
        std::cout<<"pirate=WEAK task="<<q.id<<" strength="<<whole(losses_.back().strength)<<" need="<<whole(needed_strength())
                 <<"\n"<<std::flush;
        last_reason_="thua hải tặc của nhiệm vụ "+std::to_string(q.id)+": làm việc khác tới khi mạnh hơn";
    }
    void retry(const contracts::QuestDef& q,const ktmcore::session::World& world){
        const auto now=Shape::of(world);
        std::cout<<"pirate=RETRY task="<<q.id<<" attempt="<<losses_.size()+1<<" changed="<<losses_.back().shape.changes(now)
                 <<" strength="<<whole(losses_.back().strength)<<">"<<whole(strength(now))<<"\n"<<std::flush;
        weak_since_=0;last_reason_.clear();
    }
    // Yếu quá lâu mà chưa mạnh lên đủ: hết hướng. Xét trong observe vì hoạt động không sẵn sàng thì không được tick.
    void give_up_if_stuck(const ktmcore::session::World& world,std::uint64_t now){
        if(!weak_since_||!stopped_.empty()||now-weak_since_<std::uint64_t(config_->integer("pirate_weak_max_ms"))||stronger(world))return;
        const auto& last=losses_.back();
        std::cout<<"pirate=STOP reason=no-option task="<<last.task<<" monster="<<last.monster<<" losses="<<losses_.size()<<"\n";
        for(const auto& l:losses_)std::cout<<"pirate=LOSS-HISTORY "<<l.line<<"\n";
        std::cout<<std::flush;
        stopped_="dừng Hải Tặc: thua "+std::to_string(losses_.size())+" lần và không mạnh lên đủ; lần cuối "+last.line;
    }
    void forget_losses(){losses_.clear();weak_since_=0;stopped_.clear();}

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
    void blows(const contracts::QuestDef* q,const ktmcore::session::WorldEvent& ev,const ktmcore::session::World& world,
               std::int64_t me,std::uint64_t now){
        const auto is_boss=[&](std::int64_t actor){
            const auto it=world.population.monsters.find(actor);
            return q&&(actor==boss_.actor||(it!=world.population.monsters.end()&&it->second&&it->second->number(11)==q->target_id));
        };
        for(const auto& row:ev.combat.hits){
            const auto& h=row.hit;
            if(h.source==me&&h.target!=me&&row.monster)power_.hit(now,h.amount);
            if(is_boss(h.target)){
                if(h.source==me&&h.amount>0){
                    if(!fight_){
                        fight_=Fight{};fight_->task=q->id;fight_->monster=q->target_id;fight_->actor=h.target;
                        fight_->start=now;fight_->hp_start=h.hp+h.amount;
                    }
                    fight_->dealt+=h.amount;
                }
                if(fight_&&h.target==fight_->actor){
                    fight_->hp_left=h.hp;
                    if(h.hp<=0&&!fight_->dead_at)fight_->dead_at=now;
                }
            }else if(h.target==me&&h.source!=me&&fight_&&h.amount>0){
                if(is_boss(h.source)){fight_->taken+=h.amount;fight_->taken_max=std::max(fight_->taken_max,h.amount);}
                else fight_->taken_other+=h.amount;
            }
        }
    }
    // Hải tặc đã chết (hoặc biến mất ngay cạnh bot) mà tiến độ không tăng: người khác được tính. Không phải thua.
    void check_stolen(const contracts::QuestDef& q,const ktmcore::session::World& world,std::uint64_t now){
        if(!fight_)return;
        const auto& role=world.character.role;
        if(role.number(12)!=q.target_map){fight_.reset();return;}   // sống mà đã rời map: trận dở, không kết luận gì
        const bool dead=fight_->dead_at&&now-fight_->dead_at>=reply_ms();
        const bool gone=fight_->gone_at&&now-fight_->gone_at>=kSettledMs&&
            (ktmcore::gameplay::Position{float(role.number(13)),float(role.number(14))}-boss_.at).length()<=kNear;
        if(!dead&&!gone)return;
        std::cout<<"pirate=STOLEN task="<<q.id<<" monster="<<q.target_id<<" evidence="<<(dead?"dead":"gone")<<" dealt="<<fight_->dealt
                 <<" seconds="<<(now-fight_->start)/1000<<"\n"<<std::flush;
        fight_.reset();
    }

    TickResult hunt(GameIo& io,const contracts::QuestDef& q,const Active& a){
        const auto now=io.now_ms;const auto& world=*io.view.server_state;
        std::string unfit;
        if(!pirate_supported(q.target))unfit="loại mục tiêu "+std::to_string(int(q.target))+" chưa hỗ trợ";
        else if(lost_task_==q.id)unfit=lost_way_;
        else if(!ports_.hunter.hunt({q.target_map,q.target_id,q.target_count,0,0,"pirate "+std::to_string(q.id),true}))
            unfit="không săn được hải tặc "+std::to_string(q.target_id)+": "+ports_.hunter.status().reason;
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
            const auto max=config_->integer("pirate_max_per_day");
            if(max>0&&kTurnsPerDay-*left>=max)
                return {0,"đã dùng "+std::to_string(kTurnsPerDay-*left)+"/"+std::to_string(max)+" lượt hôm nay (pirate_max_per_day)"};
            return {kAccept,{}};
        }
        case Want::turnin:
            if(!choices.contains(kTurnIn))return {0,"server chưa cho trả nhiệm vụ "+std::to_string(a?a->task_id:0)};
            return {kTurnIn,{}};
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
            forget_losses();
            return;
        case Kind::cancel:
            if(left_)--*left_;
            ++cancels_;lost_task_=0;
            std::cout<<"pirate=CANCEL task="<<task<<" reason="<<why<<"\n"<<std::flush;
            return;
        }
    }
    // Lần bấm đầu có thể không mở hội thoại vì server chưa chọn sẵn nhiệm vụ (P:999-1002): bấm lại đúng một lần.
    TickResult unconfirmed(GameIo& io,Kind kind)override{
        if(kind==Kind::talk&&++talk_misses_>1){
            talk_misses_=0;pause(io.now_ms,"NPC không mở hội thoại");return TickResult::idle;
        }
        return DailyQuest::unconfirmed(io,kind);
    }
    void switched_off(GameIo&)override{fight_.reset();absent_since_=astray_since_=0;}
    void dropped()override{fight_.reset();boss_={};absent_since_=astray_since_=0;}
    TickResult decide(GameIo& io)override{
        const auto now=io.now_ms;const auto& world=*io.view.server_state;
        const auto* a=current();
        if(!a)return visit_acceptor(io,Want::accept);
        const auto& q=*quest_of(a->task_id);
        if(complete(q,*a)){
            if(hunting_)release_hunter();
            return visit(io,{q.finish_npc},Want::turnin,a,{});
        }
        if(!stopped_.empty()||weak_since_){
            if(!stopped_.empty()||!stronger(world)){if(hunting_)release_hunter();return TickResult::idle;}
            retry(q,world);
        }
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
        return hunt(io,q,*a);
    }
public:
    Pirate(std::shared_ptr<const contracts::GameData> data,Ports ports)
        :DailyQuest("pirate","Hải Tặc",contracts::QuestKind::pirate,std::move(data),ports){}
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        DailyQuest::set_behavior_config(std::move(config));
        forget_losses();
    }
    [[nodiscard]] bool ready(const GameIo& io)const override{
        if(!available(io)||!stopped_.empty())return false;
        const auto& world=*io.view.server_state;
        // Đội của người vận hành: đồng đội nhận kèm mà không tự trả thì cả đội kẹt (P:575-602).
        if(world.team.id()>=0)return false;
        if(!current()&&world.character.role.number(47)<kMinPrestige)return false;
        return !weak_since_||stronger(world);
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        DailyQuest::observe(frame,ev,io);
        if(!config_||!io.view.server_state)return;
        const auto& world=*io.view.server_state;const auto now=io.now_ms;
        const auto* q=target();
        blows(q,ev,world,io.view.session.role_id,now);
        // Thua khi chưa đo được sức (chưa đủ hai đòn): lấy số đo đầu tiên có được làm mức đã thua.
        if(weak_since_&&!losses_.empty()&&losses_.back().strength<=0)
            losses_.back().strength=power_.dps()*double(losses_.back().shape.hp_max);
        if(!q)fight_.reset();
        else if(complete(*q,*current()))win(world,now);
        else{
            watch(*q,world,now);
            // Chết thì Sống sót giữ nhịp, hoạt động không được tick, nên phải nhận ra ở đây.
            if(fight_&&!fight_->dead_at&&world.character.role.number(16)<=0)lose(*q,world,now,"death");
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
