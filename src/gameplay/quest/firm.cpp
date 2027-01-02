// make_firm: hoạt động Thương Hội (contract KiemTheMobile#388, AGENTS.md mục "Thương Hội"). Nhiệm vụ TaskClass 3 tra GameData::quests_of_kind lúc
// chạy; khung về NPC, nhận, trả, hủy ở daily_quest.hpp (hội thoại server mở: FirmTaskManager.GetNpcDataQuest). Hái giao Gatherer, hạ con canh giao
// Hunter, món của hoạt động khác thì chờ hoạt động đó. Không có code riêng cho từng nhiệm vụ, NPC hay map.
#include "contract/firm.hpp"
#include "daily_quest.hpp"
#include "firm_rally.hpp"
#include "mainline.hpp"
#include "saved.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>

namespace ktmbot::gameplay::quest {
namespace {
using contracts::QuestTarget;

// Lựa chọn hội thoại là hằng của server (FirmTaskManager.cs). 2525 (Hoàn Thành Nhanh, trừ đồng) không bao giờ được chọn nên không có hằng ở đây.
constexpr std::int64_t kAccept=1,kTurnIn=2,kCancel=3;
constexpr std::string_view kDoneLabel="Tuần này bạn đã hoàn thành :";
constexpr std::string_view kLeftLabel="Số lượt còn lại :";
constexpr std::int64_t kDayMs=24*3600000LL;
constexpr int kLooks=2;                    // mở hội thoại chừng này lần mà server không đưa món, không cho trả: hủy
constexpr int kMute=3;                     // trong trận, bấm NPC chừng này lần mà không mở hội thoại: thôi
constexpr float kBattleTalk=100;           // KTLuaLib_Player.cs:1000; Tống Kim đưa tới trong tầm này, ở đây không tự đi
constexpr std::uint64_t kStepMs=5000;      // hai nhịp cách nhau hơn chừng này là vừa đi làm việc khác, không tính vào thời gian hái

double apart(contracts::Point a,contracts::Point b){return std::hypot(double(a.x)-b.x,double(a.y)-b.y);}
// Tầm một chỗ sinh quái với tới: tầm tự tìm người cộng độ lệch lúc sinh.
double reach_of(const contracts::GameData& data,int monster,const contracts::SpawnArea& area){return data.seek_range(monster).value_or(0)+area.radius;}

class Firm final : public DailyQuest, public BattleErrand {
    enum class Step {accept,turnin,look,gather,help,cancel,wait,slots};
    struct Plan {Step step=Step::wait;std::string why;int slots=0;std::string held,battle;};   // held: letter hoặc token khi đang giữ chờ trận battle
    // Điều nhớ về nhiệm vụ đang giữ.
    struct Job {
        std::int64_t db=0;
        std::int64_t have=0;       // số món lớn nhất từng thấy trong túi
        std::int64_t since=0;      // giờ máy chủ lúc túi thêm món gần nhất, hoặc lúc nhận; 0: chưa biết giờ
        std::uint64_t spent=0;     // đã hái chừng này ms mà không thêm món nào
        int looks=0;               // số lần đã mở hội thoại để lấy món
        int refused=0;             // số lần server không cho trả dù bot thấy đủ
        bool helped=false;         // đã nhờ giúp cho nhiệm vụ này (KiemTheMobile#468)
        std::string broken;        // khác rỗng: không làm được nữa và vì sao
    } job_;
    std::optional<int> done_,left_;
    std::int64_t clock_=0;             // giờ máy chủ, SCClientHeart thẻ 3
    std::int64_t week_=-1;             // tuần của done_, left_
    std::int64_t skip_day_=-1;         // NPC không mời nhận trong ngày này của máy chủ
    int unread_=0;                     // số lần liền nhau server không xác nhận trả
    bool gathering_=false,stopped_=false,short_=false;
    std::int64_t foe_=0;               // con canh đang đánh
    std::uint64_t foe_until_=0,seen_at_=0;
    std::int64_t free_=0;              // ô trống lúc quyết định, cho choose()
    mutable std::string wait_;         // vì sao chưa sẵn sàng
    mutable std::string held_;         // nhiệm vụ đang giữ chờ trận, đã ghi log
    mutable std::map<int,bool> battle_drops_;
    mutable bool full_=false;          // trong trận có việc trả mà thiếu ô túi, đã ghi log
    // ----- Đang nói chuyện với NPC trong trận (KiemTheMobile#466) -----
    bool visiting_=false,halted_=false;
    int mute_=0;
    std::uint64_t alone_since_=0;      // từ lúc nào chưa thấy NPC
    mutable int slots_=0;
    FirmRally rally_;                  // nhờ giúp khi con canh quá sức (KiemTheMobile#468)

    [[nodiscard]] static int in_bag(const contracts::GameIo& io,int item){
        std::int64_t n=0;
        for(const auto& row:io.view.server_state->goods.storage.rows(0))if(wire::number(row,2)==item&&wire::number(row,9)>0)n+=wire::number(row,9);
        return int(std::min<std::int64_t>(n,INT32_MAX));
    }
    [[nodiscard]] static bool handed(const contracts::QuestDef& q){return q.target==QuestTarget::transfer_item||q.target==QuestTarget::collect;}
    [[nodiscard]] static int item_of(const contracts::QuestDef& q){return q.target_items.size()==1?q.target_items[0].item:0;}
    [[nodiscard]] static std::string some(int have,int want){return std::to_string(have)+"/"+std::to_string(want);}

    // Con canh sinh ở chỗ với tới một điểm hái của nhiệm vụ.
    [[nodiscard]] std::vector<int> guard_codes(const contracts::QuestDef& q)const{
        std::vector<int> out;
        for(const auto& s:firm_guard_spawns(*data_,q))out.push_back(s.monster);
        return out;
    }
    // Con canh còn sống trong tầm nhìn, đang với tới một điểm hái hoặc tới bot; gần nhất. Đang đánh dở con nào thì giữ con đó.
    [[nodiscard]] std::pair<std::int64_t,int> threat(const contracts::GameIo& io,const contracts::QuestDef& q)const{
        const auto& world=*io.view.server_state;const auto& role=world.character.role;
        if(role.number(12)!=q.target_map)return {};
        const contracts::Point here{int(role.number(13)),int(role.number(14))};
        const auto codes=guard_codes(q);const auto points=data_->grow_points(q.target_id);
        std::pair<std::int64_t,int> out{};double best=0;
        for(const auto& [id,mob]:world.population.monsters){
            if(!mob||mob->number(9)<=0)continue;
            const int code=int(mob->number(11));
            if(std::find(codes.begin(),codes.end(),code)==codes.end())continue;
            const contracts::Point at{int(mob->number(6)),int(mob->number(7))};
            const double reach=data_->seek_range(code).value_or(0),d=apart(here,at);
            if(d>reach&&std::none_of(points.begin(),points.end(),[&](const auto& p){return p.map==q.target_map&&apart(p.at,at)<=reach;}))continue;
            if(id==foe_)return {id,code};
            if(!out.first||d<best){out={id,code};best=d;}
        }
        return out;
    }
    [[nodiscard]] std::int64_t collect_ms(const contracts::QuestDef& q)const{
        std::int64_t out=0;
        for(const auto& p:data_->grow_points(q.target_id))if(p.map==q.target_map)out=std::max(out,p.collect_ms);
        return out;
    }
    // Món do quái trong trận Tống Kim rơi. Trận nào đi được thì Tống Kim trả lời (Ports::battle), ở đây chỉ để biết nên nói gì.
    [[nodiscard]] bool battle_drop(int item)const{
        if(const auto it=battle_drops_.find(item);it!=battle_drops_.end())return it->second;
        bool any=false;
        if(const auto from=data_->droppers(item);!from.empty())
            for(const auto& d:data_->song_jin())any=any||std::any_of(d.foes.begin(),d.foes.end(),[&](const auto& f){return !f.general&&std::find(from.begin(),from.end(),f.monster)!=from.end();});
        return battle_drops_[item]=any;
    }
    [[nodiscard]] bool battle_on()const{return config_&&config_->flag("firm_song_jin")&&ports_.battle;}
    [[nodiscard]] int reward_slots(const contracts::QuestDef& q)const{return firm_slots(*data_,*data_->firm(),q,done_.value_or(-1));}
    // Nhiệm vụ nộp món đang giữ: chờ trận, chờ hoạt động khác, hay hủy. nullopt: đủ món.
    [[nodiscard]] std::optional<Plan> hold(const contracts::GameIo& io,const contracts::QuestDef& q,int item,int have)const{
        const bool letter=firm_battle_delivery(q);
        const auto who=!letter&&ports_.source?ports_.source(item,io):std::string();
        const auto battle=battle_on()?ports_.battle(q,io):std::string();
        const bool fresh=job_.since<=0||clock_-job_.since<kFirmPatienceMs;
        const auto count="món "+std::to_string(item)+", có "+some(have,q.target_count);
        switch(firm_hold({letter,have,q.target_count,!battle.empty(),!who.empty(),fresh,clock_>0})){
        case FirmHold::turn_in:return {};
        case FirmHold::wait_clock:return Plan{Step::wait,"chờ giờ máy chủ"};
        case FirmHold::wait_source:return Plan{Step::wait,"chờ "+who+" cho "+count};
        case FirmHold::wait_battle:
            if(letter)return Plan{Step::wait,"chờ "+battle+" để giao thư",0,"letter",battle};
            return Plan{Step::wait,"chờ "+battle+", món "+std::to_string(item)+" có "+some(have,q.target_count),0,"token",battle};
        case FirmHold::cancel:break;
        }
        if(letter&&have<q.target_count)return Plan{Step::cancel,"letter-lost: mất thư, không giao được trong chiến trường Tống Kim"};
        if(letter)return Plan{Step::cancel,"no-battle: phải giao trong chiến trường Tống Kim, "+std::string(battle_on()?"không còn trận nào đi được":"khóa firm_song_jin đang tắt")};
        if(who.empty()&&battle_drop(item))return Plan{Step::cancel,"no-battle: không còn trận Tống Kim nào cho "+count};
        if(who.empty())return Plan{Step::cancel,"không hoạt động nào còn cho "+count};
        return Plan{Step::cancel,"chờ "+who+" quá lâu không thêm "+count};
    }
    // Nhiệm vụ đang giữ trả được ngay, không kể chỗ trả và ô túi.
    [[nodiscard]] bool finished(const contracts::GameIo& io,const contracts::QuestDef& q,const Active& a)const{
        const int item=item_of(q);
        return handed(q)?item>0&&in_bag(io,item)>=q.target_count:complete(q,a);
    }
    // Vì sao không hái được; rỗng là hái được.
    [[nodiscard]] std::string gather_unfit(const contracts::QuestDef& q)const{
        if(!ports_.gatherer)return "chưa có Gatherer";
        if(q.target_map<=0||item_of(q)<=0)return "nhiệm vụ hái thiếu map hoặc món";
        const auto points=data_->grow_points(q.target_id);
        if(std::none_of(points.begin(),points.end(),[&](const auto& p){return p.map==q.target_map;}))return "map "+std::to_string(q.target_map)+" không có điểm hái "+std::to_string(q.target_id);
        const double rate=ports_.hunter.boss_rate();
        const auto guards=firm_guards(*data_,q);
        if(firm_gather(guards,collect_ms(q),rate,std::uint64_t(config_->integer("hunt_max_kill_ms")))!=FirmGather::cancel)return {};
        return "con canh quá sức: "+std::to_string(guards.size())+" con, máu "+std::to_string(guards.front().hp)+", bot gây "+std::to_string(std::int64_t(rate))+" mỗi giây";
    }
    [[nodiscard]] Plan need_slots(int n,const char* what,std::int64_t free)const{
        return {Step::slots,std::string("chờ dọn túi: ")+what+" cần "+std::to_string(n)+" ô, còn "+std::to_string(std::max<std::int64_t>(free,0)),n};
    }
    // Việc lúc này, chỉ đọc. ready hỏi ở mọi nhịp chọn hoạt động, decide làm theo.
    [[nodiscard]] Plan plan(const contracts::GameIo& io)const{
        const auto def=data_->firm();
        const auto& role=io.view.server_state->character.role;
        const auto free=free_slots(*io.view.server_state);
        const auto* a=current();
        if(!a){
            if(role.number(47)<def->min_prestige)return {Step::wait,"thiếu uy danh: có "+std::to_string(role.number(47))+", cần "+std::to_string(def->min_prestige)};
            if(left_&&*left_<=0)return {Step::wait,"hết lượt Thương Hội tuần này"};
            if(skip_day_>=0&&skip_day_==clock_/kDayMs)return {Step::wait,"Chủ Thương Hội hôm nay không giao thêm nhiệm vụ"};
            if(free<1)return need_slots(1,"nhận nhiệm vụ",free);
            return {Step::accept,"nhận nhiệm vụ Thương Hội"};
        }
        const auto& q=*quest_of(a->task_id);
        const auto name="nhiệm vụ "+std::to_string(q.id);
        const int item=item_of(q),have=item>0?in_bag(io,item):0;
        const auto turnin=[&]()->Plan{
            // Chưa đọc được đã trả mấy nhiệm vụ thì cứ tới NPC: chữ ở đó có số, choose() xét lại.
            const int slots=reward_slots(q);
            if(free<slots)return need_slots(slots,("trả "+name).c_str(),free);
            return {Step::turnin,"trả "+name};
        };
        if(!in_level_band(q,io))return {Step::cancel,"cấp ngoài khoảng "+std::to_string(q.min_level)+"-"+std::to_string(q.max_level)+" của nhiệm vụ"};
        if(!job_.broken.empty())return {Step::cancel,job_.broken};
        // Xét trước khi đếm món: có thư rồi thì trong thành server cũng không cho trả.
        if(firm_battle_delivery(q))return *hold(io,q,item,handed(q)?have:complete(q,*a)?q.target_count:0);
        if(handed(q)&&item<=0)return {Step::cancel,"nhiệm vụ cần đúng một món mục tiêu"};
        // Server còn đếm lại túi lúc trả, nên tiến độ đủ mà túi thiếu thì vẫn phải kiếm thêm.
        if(handed(q)?have>=q.target_count:complete(q,*a))return turnin();
        switch(q.target){
        case QuestTarget::get_item:
            if(job_.looks>=kLooks)return {Step::cancel,"Chủ Thương Hội không đưa món"};
            if(free<1)return need_slots(1,("nhận món của "+name).c_str(),free);
            return {Step::look,"lấy món của "+name};
        case QuestTarget::collect: {
            auto why=rally_.active()?std::string():gather_unfit(q);
            const bool help=rally_.active()||(!why.empty()&&!job_.helped&&help_for(q));
            if(!why.empty()&&!help)return {Step::cancel,std::move(why)};
            if(!help&&job_.spent>=kFirmGatherMs)return {Step::cancel,"hái mãi không thêm món "+std::to_string(item)};
            if(free<1&&have==0)return need_slots(1,("hái cho "+name).c_str(),free);
            if(help)return {Step::help,rally_.active()&&!rally_.reason().empty()?rally_.reason():"nhờ giúp cho "+name+": "+why};
            return {Step::gather,"hái món "+std::to_string(item)+" cho "+name+", có "+some(have,q.target_count)};
        }
        case QuestTarget::transfer_item:
            if(auto p=hold(io,q,item,have))return *std::move(p);
            return turnin();
        default:return {Step::cancel,"loại mục tiêu "+std::to_string(int(q.target))+" chưa hỗ trợ"};
        }
    }
    [[nodiscard]] std::optional<FirmHelp> help_for(const contracts::QuestDef& q)const{return rally_.worth(q,ports_.hunter.boss_rate(),collect_ms(q));}
    // Theo dõi số món của nhiệm vụ đang giữ.
    void follow(const contracts::GameIo& io){
        const auto* a=current();
        if(!a){if(job_.db)job_=Job{};return;}
        const auto* q=quest_of(a->task_id);
        const int item=item_of(*q),have=item>0?in_bag(io,item):0;
        if(job_.db!=a->db_id){job_=Job{};job_.db=a->db_id;job_.have=have;job_.since=clock_;return;}
        if(!job_.since)job_.since=clock_;
        if(have>job_.have){job_.have=have;job_.since=clock_;job_.spent=0;rally_.gained();}
    }
    void set_clock(std::int64_t ms){
        if(ms<=0)return;
        clock_=ms;
        const auto week=ms/kDayMs/7;   // gốc giờ là 01/01/0001, một ngày thứ Hai
        if(week_>=0&&week!=week_){done_.reset();left_.reset();skip_day_=-1;}
        week_=week;
    }
    void break_job(const std::string& why){if(job_.broken.empty())job_.broken=why;}

    // Một nhịp hái: con canh còn sống ở gần thì hạ trước.
    TickResult gather(GameIo& io,const contracts::QuestDef& q){
        const auto now=io.now_ms;
        if(io.view.server_state->character.role.number(12)==q.target_map&&seen_at_&&now>seen_at_)job_.spent+=std::min(now-seen_at_,kStepMs);
        seen_at_=now;
        if(const auto [actor,code]=threat(io,q);actor)return attack(io,q,actor,code,1,now+2*std::uint64_t(config_->integer("hunt_max_kill_ms")));   // chặn trường hợp đánh không trúng, không có số đo
        return collect(io,q);
    }
    TickResult attack(GameIo& io,const contracts::QuestDef& q,std::int64_t actor,int code,int party,std::uint64_t until){
        const auto now=io.now_ms;
        if(actor!=foe_){
            foe_=actor;foe_until_=until;
            std::cout<<"firm=GUARD monster="<<code<<" actor="<<actor<<"\n"<<std::flush;
        }
        if(now>=foe_until_){break_job("đánh con canh "+std::to_string(code)+" mãi không hạ được");release_hunter();return TickResult::working;}
        HuntGoal h{q.target_map,code,0,0,0,"firm "+std::to_string(q.id)};h.special=true;h.actor=actor;h.party=party;
        if(!hunting_&&ports_.hunter.status().busy){block("chờ Hunter đóng xong đòn dở");return TickResult::idle;}
        if(!ports_.hunter.hunt(h)){break_job("không đánh được con canh: "+ports_.hunter.status().reason);release_hunter();return TickResult::working;}
        hunting_=true;return drive_hunter(io);
    }
    TickResult collect(GameIo& io,const contracts::QuestDef& q){
        foe_=0;
        if(hunting_){release_hunter();if(hunting_)return TickResult::working;}
        if(!ports_.gatherer->gather({q.target_map,q.target_id,item_of(q),q.target_count,"firm "+std::to_string(q.id)})){
            if(ports_.gatherer->status().busy){block("chờ Gatherer làm nốt việc dở");return TickResult::idle;}
            break_job("không hái được: "+ports_.gatherer->status().reason);return TickResult::working;
        }
        gathering_=true;stopped_=false;
        return drive_gatherer(io);
    }
    // Một nhịp của việc nhờ giúp (AGENTS.md "Nhờ giúp khi quá sức").
    TickResult rally(GameIo& io,const contracts::QuestDef& q){
        if(!rally_.active()){
            const auto help=help_for(q);if(!help)return TickResult::idle;
            rally_.begin(q,*help,ports_.hunter.boss_rate(),collect_ms(q));
        }
        const auto next=rally_.step(io,q,threat(io,q));
        if(rally_.asked())job_.helped=true;
        last_reason_=rally_.reason();
        const auto over=[&](const char* why){rally_.end(&io,false);if(hunting_)release_hunter();if(why)break_job(why);job_.helped=true;return TickResult::working;};
        switch(next.what){
        case FirmRally::Do::go:
            if(hunting_){release_hunter();if(hunting_)return TickResult::working;}
            if(!ports_.mover.go({q.target_map,next.at,0,"firm help "+std::to_string(q.id)})){if(!ports_.mover.status().busy)rally_.no_way();return TickResult::idle;}
            moving_=true;return drive_mover(io);
        case FirmRally::Do::stay:
            if(hunting_){release_hunter();if(hunting_)return TickResult::working;}
            return ports_.squad->tick(io);
        case FirmRally::Do::fight:return attack(io,q,next.actor,next.code,next.party,rally_.deadline());
        case FirmRally::Do::collect:return collect(io,q);
        case FirmRally::Do::nobody:return over("nobody-came");
        case FirmRally::Do::lost:return over("help-failed");
        case FirmRally::Do::refused:return over(nullptr);   // không nhờ được: hủy với lý do quá sức như trước
        }
        return TickResult::idle;
    }
    TickResult drive_gatherer(GameIo& io){
        const auto r=ports_.gatherer->tick(io);
        if(r==TickResult::working)return r;
        if(r==TickResult::failed)break_job("hái hỏng: "+ports_.gatherer->status().reason);
        if(r!=TickResult::done)ports_.gatherer->stop();
        gathering_=ports_.gatherer->status().busy;stopped_=true;
        next_=io.now_ms+decision_ms();
        return TickResult::working;
    }
    [[nodiscard]] static std::string count(const std::optional<int>& n){return n?std::to_string(*n):"?";}
protected:
    [[nodiscard]] std::uint64_t recheck_ms()const override{return kFirmRecheckMs;}
    void read_menu(const ObservedMenu& menu)override{
        const auto seen=firm_menu(menu.text);
        if(seen.done)done_=seen.done;
        if(seen.left)left_=seen.left;
    }
    Choice choose(Want want,const ObservedMenu& menu,const Active* a,const std::string& unfit)override{
        const auto& choices=menu.dialog.choices;
        switch(want){
        case Want::look:++job_.looks;return {};
        case Want::accept:
            if(choices.contains(kAccept))return {kAccept,{}};
            // Hết lượt thì NPC mở bảng thông tin, không ghi số lượt. Mọi điều kiện khác bot đã xét trước khi tới.
            if(clock_>0)skip_day_=clock_/kDayMs;
            return {0,"Chủ Thương Hội không giao nhiệm vụ (hết lượt tuần này)"};
        case Want::turnin: {
            const auto* q=a?quest_of(a->task_id):nullptr;const auto def=data_->firm();
            if(q&&def)if(const int need=firm_slots(*data_,*def,*q,done_.value_or(-1));free_<need){
                short_=true;return {0,"thiếu ô túi để nhận thưởng mốc"};
            }
            if(choices.contains(kTurnIn))return {kTurnIn,{}};
            if(++job_.refused>=kLooks)break_job("có đủ món mà server không cho trả");
            return {0,"server chưa cho trả nhiệm vụ "+std::to_string(a?a->task_id:0)};
        }
        case Want::cancel:break;
        }
        if(!choices.contains(kCancel))return {0,unfit+"; server không cho hủy"};
        return {kCancel,{}};
    }
    // Thiếu ô hoặc server không cho trả: plan() đã biết phải làm gì, không cần đợi hết giờ tạm thôi.
    void paused(std::uint64_t)override{
        halted_=true;
        if(short_||!job_.broken.empty())pause_until_=0;
        short_=false;
    }
    void confirmed(Kind kind,int task,std::int64_t gain,const std::string& why)override{
        unread_=0;
        switch(kind){
        case Kind::talk:return;
        case Kind::accept:
            if(const auto* a=current())std::cout<<"firm=ACCEPT task="<<a->task_id<<" db="<<a->db_id<<" left="<<count(left_)<<"\n"<<std::flush;
            return;
        case Kind::turnin:
            if(done_)++*done_;
            if(left_)--*left_;
            std::cout<<"firm=PASS task="<<task<<" done="<<count(done_)<<" left="<<count(left_)<<" exp="<<gain<<(visiting_?" at=battle":"")<<"\n"<<std::flush;
            return;
        case Kind::cancel:
            if(left_)--*left_;
            std::cout<<"firm=CANCEL task="<<task<<" left="<<count(left_)<<" reason="<<why<<"\n"<<std::flush;
            return;
        }
    }
    [[nodiscard]] float talk_range()const override{return visiting_?kBattleTalk:DailyQuest::talk_range();}
    TickResult unconfirmed(GameIo& io,Kind kind)override{
        if(visiting_&&kind==Kind::talk&&++mute_>=kMute){pause(io.now_ms,"NPC trong trận không mở hội thoại");return TickResult::idle;}
        if(kind==Kind::turnin&&++unread_>=kLooks){unread_=0;pause(io.now_ms,"server không xác nhận trả nhiệm vụ");return TickResult::idle;}
        return DailyQuest::unconfirmed(io,kind);
    }
    // Đang hái: dừng khi có con canh, khi đã đủ, khi không còn nên hái, khi bị tắt; vẫn tick tới khi lần bấm dở đóng ý định.
    std::optional<TickResult> own_work(GameIo& io)override{
        // Ngã lúc đang nói chuyện trong trận: thôi chờ ngay, để Tống Kim còn bấm về khu của phe (nhật ký mỗi lúc một ý định).
        if(visiting_&&waiting_server()&&io.view.server_state&&io.view.server_state->character.role.number(16)<=0){leave(io);return TickResult::working;}
        if(!gathering_){
            // Gói đội đang chờ server, hoặc còn phải rời đội. Nhật ký mỗi lúc nhận một ý định nên chờ việc khác xong đã.
            if(!ports_.squad||!ports_.squad->status().busy||waiting_server()||(hunting_&&ports_.hunter.status().busy))return {};
            (void)ports_.squad->tick(io);return TickResult::working;
        }
        if(!io.view.server_state)return TickResult::working;
        const auto* a=current();const auto* q=a?quest_of(a->task_id):nullptr;
        const bool dead=io.view.server_state->character.role.number(16)<=0;
        const bool over=stopped_||!active_||dead||!q||!data_->firm()||(rally_.active()?plan(io).step!=Step::help||!rally_.may_collect(io,threat(io,*q)):plan(io).step!=Step::gather||threat(io,*q).first);
        if(over&&!stopped_&&!dead&&active_&&q&&rally_.working()&&!rally_.may_collect(io,threat(io,*q)))rally_.cut();
        if(over&&!stopped_){ports_.gatherer->stop();stopped_=true;}
        if(!over){
            const auto now=io.now_ms;
            if(io.view.server_state->character.role.number(12)==q->target_map&&seen_at_&&now>seen_at_)job_.spent+=std::min(now-seen_at_,kStepMs);
            seen_at_=now;
            return drive_gatherer(io);
        }
        if(ports_.gatherer->status().busy){(void)drive_gatherer(io);return TickResult::working;}
        gathering_=false;next_=io.now_ms;
        return {};
    }
    [[nodiscard]] bool own_busy()const override{
        return (gathering_&&ports_.gatherer&&ports_.gatherer->status().busy)||(ports_.squad&&ports_.squad->status().busy)||(!active_&&rally_.active());
    }
    void switched_off(GameIo&)override{rally_.end(nullptr,false);}   // hẹn của chính mình, hoặc vừa tắt
    void dropped()override{
        if(gathering_&&ports_.gatherer)ports_.gatherer->stop();
        gathering_=stopped_=false;foe_=0;seen_at_=0;unread_=0;visiting_=false;rally_.end(nullptr,false);
    }
    TickResult decide(GameIo& io)override{
        const auto def=data_->firm();
        if(!def){block("server không có Thương Hội");return TickResult::idle;}
        visiting_=false;
        follow(io);
        const auto p=plan(io);
        const auto* a=current();const auto* q=a?quest_of(a->task_id):nullptr;
        free_=free_slots(*io.view.server_state);
        if(rally_.active()&&p.step!=Step::help)rally_.end(&io,p.step==Step::turnin);   // xong việc thì chào, rời đội rồi mới đi trả
        if(p.step!=Step::gather&&p.step!=Step::help&&hunting_){release_hunter();if(hunting_)return TickResult::working;}
        if(p.step!=Step::wait&&p.step!=Step::slots)last_reason_=p.why;
        switch(p.step){
        case Step::accept:return visit_acceptor(io,Want::accept);
        case Step::turnin:return DailyQuest::visit(io,{q->finish_npc},Want::turnin,a,{});
        case Step::look:return DailyQuest::visit(io,{q->finish_npc},Want::look,a,{});
        case Step::gather:return gather(io,*q);
        case Step::help:return rally(io,*q);
        case Step::cancel:return DailyQuest::visit(io,{q->finish_npc},Want::cancel,a,p.why);
        case Step::wait:case Step::slots:break;
        }
        block(p.why);return TickResult::idle;
    }
public:
    Firm(std::shared_ptr<const contracts::GameData> data,Ports ports)
        :DailyQuest("firm","Thương Hội",contracts::QuestKind::firm,std::move(data),std::move(ports)),rally_(data_,ports_.squad,ports_.desk){}
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{rally_.configure(config);DailyQuest::set_behavior_config(std::move(config));}
    // Từ lúc nhờ tới lúc rời đội: người khác đang tới hoặc đang đánh giúp mình.
    [[nodiscard]] bool unfinished(const GameIo&)const override{return !failed_&&rally_.asked();}
    [[nodiscard]] bool ready(const GameIo& io)const override{
        slots_=0;
        const auto say=[&](std::string why){
            if(why!=wait_){if(!why.empty())std::cout<<"firm=SKIP reason="<<why<<"\n"<<std::flush;wait_=std::move(why);}
        };
        if(failed_||!config_||!io.view.server_state){say({});return false;}
        const auto def=data_?data_->firm():std::nullopt;
        if(!def||ids_.empty()){say("server không có Thương Hội");return false;}
        const auto& role=io.view.server_state->character.role;
        if(role.number(5)<def->min_level){say("chưa đủ cấp "+std::to_string(def->min_level));return false;}
        if(io.view.joined_faction()==0){say("chưa vào phái");return false;}
        if(rally_.asked()){say({});return true;}
        if(!available(io)){say({});return false;}   // tạm thôi: lý do của khung đã nói
        auto p=plan(io);
        const bool go=p.step!=Step::wait&&p.step!=Step::slots;
        const auto key=p.held.empty()?std::string():std::to_string(current()->db_id)+p.held+p.battle;
        if(key!=held_&&!key.empty())std::cout<<"firm=HOLD task="<<current()->task_id<<" for="<<p.held<<" battle="<<p.battle<<"\n"<<std::flush;
        held_=key;
        slots_=p.slots;say(go?std::string():std::move(p.why));
        return go;
    }
    [[nodiscard]] int bag_slots()const override{return slots_;}

    // ----- Việc trong trận Tống Kim (AGENTS.md "Nhiệm vụ làm trong Tống Kim") -----
    [[nodiscard]] BattleErrand* errand()override{return this;}
    [[nodiscard]] BattleWant want(const GameIo& io)const override{
        if(failed_||!battle_on()||!config_->flag("activity_firm")||!io.view.server_state||!data_||!data_->firm())return {};
        const auto* a=current();if(!a)return {};
        const auto& q=*quest_of(a->task_id);
        if(!job_.broken.empty()||!in_level_band(q,io))return {};
        if(finished(io,q,*a)){
            const auto free=free_slots(*io.view.server_state);const int slots=reward_slots(q);
            const bool full=free<slots;
            if(full&&!full_){
                const auto* m=data_->map(int(io.view.server_state->character.role.number(12)));
                if(m&&m->type=="battle"){full_=true;std::cout<<"firm=SKIP reason=trong trận: trả nhiệm vụ "<<q.id<<" cần "<<slots<<" ô, còn "<<free<<"\n"<<std::flush;}
            }
            if(full)return {};
            full_=false;
            return {q.finish_npc,firm_battle_delivery(q)};
        }
        const int item=item_of(q);
        if(q.target!=QuestTarget::transfer_item||firm_battle_delivery(q)||item<=0||!battle_drop(item))return {};
        return {0,false,item,q.target_count-in_bag(io,item)};
    }
    TickResult visit(GameIo& io)override{
        if(failed_)return TickResult::failed;
        const auto stop=[&](TickResult r){visiting_=halted_=false;pause_until_=0;return r;};
        if(!battle_on()||!config_->flag("activity_firm")||!io.view.server_state||!data_->firm())return stop(TickResult::idle);
        bind(io);
        if(!visiting_){visiting_=true;halted_=false;mute_=0;alone_since_=0;pause_until_=next_=0;}
        if(waiting_server()){
            if(tick_pending(io)==TickResult::failed)return TickResult::failed;
            return halted_?stop(TickResult::idle):TickResult::working;
        }
        if(halted_)return stop(TickResult::idle);          // lần bấm vừa rồi đóng ở nhịp của bộ não
        if(!io.budget.can_dispatch(io.view)||!io.start||!io.finish)return TickResult::working;
        if(io.now_ms<next_)return TickResult::working;
        next_=io.now_ms+decision_ms();
        follow(io);
        const auto& role=io.view.server_state->character.role;
        free_=free_slots(*io.view.server_state);
        const auto* a=current();const auto* q=a?quest_of(a->task_id):nullptr;
        auto want=Want::accept;
        if(q){
            if(!job_.broken.empty()||!in_level_band(*q,io))return stop(TickResult::done);
            if(finished(io,*q,*a)&&free_>=reward_slots(*q))want=Want::turnin;
            else if(q->target==QuestTarget::get_item&&!finished(io,*q,*a)&&job_.looks<kLooks&&free_>=1)want=Want::look;
            else return stop(TickResult::done);
        }else if(plan(io).step!=Step::accept)return stop(TickResult::done);
        const auto npcs=q?std::vector<int>{q->finish_npc}:std::vector<int>{accept_npcs_.begin(),accept_npcs_.end()};
        const auto beside=[&](const contracts::NpcSpot& n){return n.map==role.number(12)&&apart(n.at,{int(role.number(13)),int(role.number(14))})<=kBattleTalk;};
        if(std::none_of(npcs.begin(),npcs.end(),[&](int npc){const auto all=spots(npc);return std::any_of(all.begin(),all.end(),beside);}))return stop(TickResult::done);
        const auto r=DailyQuest::visit(io,npcs,want,a,{});
        if(r==TickResult::failed)return r;
        if(halted_)return stop(TickResult::idle);
        if(r==TickResult::working){alone_since_=0;return r;}
        if(!alone_since_)alone_since_=io.now_ms;           // NPC chưa vào tầm nhìn
        return io.now_ms>=alone_since_+reply_ms()?stop(TickResult::idle):TickResult::working;
    }
    void leave(GameIo& io)override{
        if(waiting_server()&&io.view.server_state&&io.finish)(void)tick_pending(io,true);
        visiting_=halted_=false;pause_until_=0;
    }
    [[nodiscard]] CapabilityStatus status()const override{
        auto out=DailyQuest::status();
        if(!wait_.empty())out.reason=wait_;
        return out;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        DailyQuest::observe(frame,ev,io);
        rally_.heart(frame,io.now_ms);rally_.watch(io);
        if(frame.command==23)
            if(const auto fields=ktmcore::serialization::decode_fields(frame.body))set_clock(ktmcore::state::Entity(*fields).number(3));
        if(!io.view.server_state)return;
        follow(io);
        const auto* a=current();
        if(a&&(hunting_||gathering_||rally_.asked())&&job_.broken.empty()&&io.view.server_state->character.role.number(16)<=0){
            break_job(rally_.asked()?"help-failed":"bot chết khi đang làm nhiệm vụ");
            std::cout<<"firm=LOSE task="<<a->task_id<<" why=dead\n"<<std::flush;
        }
    }
    [[nodiscard]] std::string memory()const override{
        if(!job_.db&&!done_&&!left_&&skip_day_<0)return {};
        Saver out(2);
        out<<job_.db<<job_.have<<job_.since<<job_.looks<<job_.refused<<job_.broken<<done_.value_or(-1)<<left_.value_or(-1)<<week_<<skip_day_<<job_.helped;
        return out.text();
    }
    [[nodiscard]] bool recall(const std::string& saved,const GameIo& io)override{
        Loader in(saved);int version=0;in>>version;if(version!=1&&version!=2)return false;
        Job job;int done=0,left=0;std::int64_t week=0,skip=0;
        in>>job.db>>job.have>>job.since>>job.looks>>job.refused>>job.broken>>done>>left>>week>>skip;
        if(version>1)in>>job.helped;   // bản 1 chưa biết nhờ giúp
        if(!in.done())return false;
        done_.reset();left_.reset();if(done>=0)done_=done;if(left>=0)left_=left;
        skip_day_=skip;week_=week;
        set_clock(clock_);             // gói nhịp tim đã tới trước lúc đọc được
        bind(io);
        if(const auto* a=current();a&&a->db_id==job.db)job_=std::move(job);   // nhiệm vụ đó có thể đã bị hủy trong lúc bot tắt
        std::cout<<"firm=RECALL db="<<job_.db<<" done="<<count(done_)<<" left="<<count(left_)<<"\n"<<std::flush;
        return true;
    }
};
} // namespace

FirmMenu firm_menu(const std::string& text){return {number_after(text,kDoneLabel),number_after(text,kLeftLabel)};}

FirmGather firm_gather(const std::vector<FirmGuard>& guards,std::int64_t collect_ms,double rate,std::uint64_t max_kill_ms){
    if(guards.empty())return FirmGather::go;
    if(rate<=0)return FirmGather::measure;
    double all=0,quickest=0;std::uint64_t respawn=0;
    for(const auto& g:guards){
        const double need=double(g.hp)/rate*1000;
        if(max_kill_ms>0&&need>double(max_kill_ms))return FirmGather::cancel;
        quickest=all==0?need:std::min(quickest,need);all+=need;
        if(g.respawn_ms>0)respawn=respawn?std::min(respawn,g.respawn_ms):g.respawn_ms;
    }
    // Đếm từ lúc con đầu chết: còn phải hạ các con kia rồi hái một lần.
    if(respawn&&all-quickest+double(collect_ms)>double(respawn))return FirmGather::cancel;
    return FirmGather::go;
}
std::vector<FirmGuard> firm_guards(const contracts::GameData& data,const contracts::QuestDef& quest){
    std::vector<FirmGuard> worst;std::int64_t most=-1;
    const auto spawns=data.map_spawns(quest.target_map);
    for(const auto& p:data.grow_points(quest.target_id)){
        if(p.map!=quest.target_map)continue;
        std::vector<FirmGuard> here;std::int64_t hp=0;
        for(const auto& s:spawns)if(!s.ordinary)for(const auto& a:s.areas)if(apart(p.at,a.at)<=reach_of(data,s.monster,a))
            for(int n=0;n<std::max(a.count,1);++n){here.push_back({s.max_hp,s.respawn_ms});hp+=s.max_hp;}
        if(hp>most||(hp==most&&here.size()>worst.size())){most=hp;worst=std::move(here);}
    }
    return worst;
}
int firm_slots(const contracts::GameData& data,const contracts::FirmDef& def,const contracts::QuestDef& quest,int done){
    int out=int(quest.reward.items.size());
    for(const auto& m:def.milestones)if(m.count==done+1&&m.item>0&&m.number>0){
        const auto* item=data.item(m.item);const int stack=item?std::max(item->stack,1):1;
        out+=(m.number+stack-1)/stack;
    }
    return out;
}
FirmHold firm_hold(const FirmHeld& h){
    if(h.battle_only){
        if(h.have<h.count)return FirmHold::cancel;
        if(!h.clock)return FirmHold::wait_clock;
        return h.battle?FirmHold::wait_battle:FirmHold::cancel;
    }
    if(h.have>=h.count)return FirmHold::turn_in;
    if(!h.clock)return FirmHold::wait_clock;
    if(h.source&&h.fresh)return FirmHold::wait_source;
    return h.battle?FirmHold::wait_battle:FirmHold::cancel;
}
std::unique_ptr<Activity> make_firm(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<Firm>(std::move(data),std::move(ports));
}
} // namespace ktmbot::gameplay::quest
