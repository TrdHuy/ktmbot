// make_army: hoạt động Nghĩa Quân (contract B5, AGENTS.md mục "Nghĩa Quân (contract B5)"). Nhiệm vụ lặp TaskClass 2
// tra GameData::quests_of_kind lúc chạy; khung về NPC, nhận, trả, hủy ở daily_quest.hpp (hội thoại server mở:
// TaskDailyArmyManager.GetNpcDataQuest); săn giao Hunter, chế đồ giao Crafter. Không có code riêng cho từng nhiệm vụ, NPC
// hay map.
#include "daily_quest.hpp"
#include "too_strong.hpp"
#include <iostream>

namespace ktmbot::gameplay::quest {
namespace {
using contracts::QuestTarget;

// Lựa chọn hội thoại Nghĩa Quân là hằng của server (TaskDailyArmyManager.cs:309-331, xử lý :768-823). 31 (Hoàn Thành
// Nhanh, trừ 300 đồng) không bao giờ được chọn nên không có hằng ở đây.
constexpr std::int64_t kAccept=1,kTurnIn=2,kCancel=3;
// Chữ server ghi số lượt hôm nay trong hội thoại (TaskDailyArmyManager.cs:290).
constexpr std::string_view kDoneLabel="Tổng nhiệm vụ đã hoàn thành : ";
constexpr std::string_view kCancelLabel="Số lần hủy còn lại :";
constexpr std::string_view kStreakLabel="liên tục hoàn thành ";
// Nghĩa Quân lệnh bài: nhiệm vụ thứ 10 liên tiếp, một cái mỗi ngày. Server viết cứng mã món (ProcessTask.cs:496-506), config không có.
constexpr int kStreakToken=343;
constexpr std::int64_t kDayMs=24*3600000LL;

class Army final : public DailyQuest {
    bool crafting_=false;
    int crafting_task_=0;
    std::pair<std::int64_t,std::string> craft_failed_{};   // nhiệm vụ (db_id) Crafter bỏ dở và vì sao
    std::optional<int> done_today_,cancels_today_;
    std::optional<int> cancel_limit_,streak_;   // N của "C/N" (hủy quá N thì mất chuỗi) và chuỗi liên tiếp, đọc từ chữ của NPC
    int row_=0;                    // số lần hủy liền nhau chưa trả xong nhiệm vụ nào, chỉ trong phiên (KiemTheMobile#327)
    std::uint64_t row_until_=0;    // đã đủ army_cancel_row_max: tới lúc này thì đếm lại từ 0
    std::int64_t hunted_=0;                  // nhiệm vụ (db_id) Hunter đã nhận săn
    std::pair<std::int64_t,int> yielded_{};  // nhiệm vụ và tiến độ lúc tạm thôi vì Hunter đang săn thì hết chỗ săn (#276)
    PowerWall wall_;   // con quái quá sức đang phải dừng (KiemTheMobile#298)
    std::int64_t day_=-1,token_day_=-1,tokens_=-1;   // ngày máy chủ; ngày túi được thêm lệnh bài; số lệnh bài trong túi (KiemTheMobile#388)

    void watch_token(const ktmcore::serialization::Frame& frame,const GameIo& io){
        if(frame.command==23)
            if(const auto fields=ktmcore::serialization::decode_fields(frame.body))
                if(const auto ms=ktmcore::state::Entity(*fields).number(3);ms>0)day_=ms/kDayMs;
        const auto rows=io.view.server_state->goods.storage.rows(0);
        if(rows.empty())return;   // server chưa gửi túi: món thấy sau đó không phải vừa nhận
        std::int64_t n=0;
        for(const auto& row:rows)if(wire::number(row,2)==kStreakToken)n+=wire::number(row,9);
        if(tokens_>=0&&n>tokens_)token_day_=day_;
        tokens_=n;
    }

    TickResult drive_crafter(GameIo& io){
        const auto r=ports_.crafter->tick(io);
        if(r==TickResult::failed){
            // Hết điểm giữa chừng, server từ chối, không mua được: nhiệm vụ này không làm được (army_unfit), không dừng cả hoạt động.
            const auto* a=crafting_task_?current():nullptr;   // việc lúc rảnh hỏng thì không tính cho nhiệm vụ
            craft_failed_={a?a->db_id:0,ports_.crafter->status().reason};crafting_=false;next_=io.now_ms+decision_ms();
            return TickResult::working;
        }
        if(r==TickResult::done||r==TickResult::idle){crafting_=false;next_=io.now_ms+decision_ms();}
        return TickResult::working;
    }
    void forget_row(){row_=0;row_until_=0;}
    // cancel_any: đã hủy liền đủ army_cancel_row_max thì giữ nhiệm vụ, nghỉ army_recheck_ms.
    bool row_spent(std::uint64_t now){
        if(row_until_&&now>=row_until_)forget_row();
        if(row_<config_->integer("army_cancel_row_max"))return false;
        if(!row_until_)row_until_=now+recheck_ms();
        return true;
    }
    // Chuỗi vừa mất vì lần hủy này: server chỉ xóa chuỗi khi đã hủy đủ N lần trước đó (TaskDailyArmyManager.cs:788-796).
    [[nodiscard]] std::optional<int> lost_streak()const{
        if(!cancels_today_||!cancel_limit_)return {};
        return *cancels_today_<*cancel_limit_?std::optional<int>(0):streak_;
    }
    // Hunter dùng chung với chính tuyến: con quá sức trong trận theo đội, hay con của việc khác, không phải của nhiệm vụ này (KiemTheMobile#318).
    [[nodiscard]] std::optional<TooStrong> too_strong(const contracts::QuestDef& q)const{
        auto strong=ports_.hunter.too_strong();
        if(strong&&(strong->party>1||strong->monster!=q.target_id))strong.reset();
        return strong;
    }
    // Làm mục tiêu của nhiệm vụ đang dở. Trả lý do khi không làm được; rỗng khi đã giao việc hoặc đang chờ tiến độ.
    std::string work(GameIo& io,const contracts::QuestDef& q,const Active& a,TickResult& result){
        const auto why="army "+std::to_string(q.id);
        switch(q.target){
        case QuestTarget::kill_monster:case QuestTarget::monster_drop: {
            const auto give_way=[&]{wall_.refuse(q.id,*data_,*too_strong(q));release_hunter();result=TickResult::idle;return std::string();};
            if(wall_.upgrading()){result=TickResult::idle;return {};}
            if(wall_.stopped())return wall_.reason();   // đã nâng hết cỡ: như nhiệm vụ không làm được
            if(hunting_&&too_strong(q))return give_way();
            const bool drop=q.target==QuestTarget::monster_drop;
            if(drop&&q.target_item<=0)return "nhiệm vụ "+std::to_string(q.id)+" rơi đồ thiếu vật phẩm mục tiêu";
            HuntGoal h{q.target_map>0?q.target_map:0,q.target_id,drop?0:q.target_count,drop?q.target_item:0,
                       drop?q.target_count:0,why};
            h.trial=wall_.trial(q.id);
            if(!ports_.hunter.hunt(h)){
                if(too_strong(q))return give_way();
                const auto reason=ports_.hunter.status().reason;
                // Đã săn được mà giờ không săn được (mọi bãi đang bị chắn đòn): tạm thôi rồi thử lại, chưa hủy. Thử lại vẫn không thêm con
                // nào thì mới là nhiệm vụ không làm được.
                if(const std::pair now{a.db_id,a.progress};hunted_==a.db_id&&yielded_!=now){
                    yielded_=now;pause(io.now_ms,reason);result=TickResult::idle;return {};
                }
                return "không săn được quái "+std::to_string(q.target_id)+(reason.empty()?"":": "+reason);
            }
            hunted_=a.db_id;hunting_=true;result=drive_hunter(io);return {};
        }
        case QuestTarget::crafting: {
            if(!config_->flag("army_craft"))return "nhiệm vụ chế đồ, army_craft tắt";
            if(!ports_.crafter)return "chưa có Crafter";
            if(q.target_items.size()!=1)return "nhiệm vụ chế đồ cần đúng một vật phẩm mục tiêu";
            if(craft_failed_.first==a.db_id)return "Crafter bỏ dở: "+craft_failed_.second;
            if(crafting_task_!=q.id){
                // Còn món đang chế dở, đang mua hay đang uống bình từ lúc rảnh: làm nốt đã.
                if(ports_.crafter->status().busy){
                    crafting_=true;block("chờ Crafter làm nốt việc đang dở");result=drive_crafter(io);return {};
                }
                if(!ports_.crafter->craft({q.target_items[0].item,q.target_count,why}))
                    return "Crafter từ chối: "+ports_.crafter->status().reason;
                crafting_task_=q.id;crafting_=true;
                std::cout<<"army-step=QUEUED task="<<q.id<<" kind=craft item="<<q.target_items[0].item
                         <<" count="<<q.target_count<<"\n"<<std::flush;
                result=drive_crafter(io);return {};
            }
            block("chờ server báo tiến độ chế đồ nhiệm vụ "+std::to_string(q.id));result=TickResult::idle;return {};
        }
        default:
            return "loại mục tiêu "+std::to_string(int(q.target))+" chưa hỗ trợ";
        }
    }
protected:
    [[nodiscard]] std::uint64_t recheck_ms()const override{return std::uint64_t(config_->integer("army_recheck_ms"));}
    void read_menu(const ObservedMenu& menu)override{
        if(auto n=number_after(menu.text,kDoneLabel))done_today_=n;
        if(auto n=number_after(menu.text,kCancelLabel)){
            cancels_today_=n;
            cancel_limit_=number_after(menu.text,std::string(kCancelLabel)+std::to_string(*n)+"/");
        }
        streak_=number_after(menu.text,kStreakLabel);
    }
    Choice choose(Want want,const ObservedMenu& menu,const Active* a,const std::string& unfit)override{
        const auto& choices=menu.dialog.choices;
        switch(want){
        case Want::accept:
            if(!choices.contains(kAccept))return {0,"server không giao nhiệm vụ (hết lượt hôm nay hoặc chưa đủ điều kiện)"};
            if(const auto max=config_->integer("army_max_per_day");max>0){
                if(!done_today_)return {0,"không đọc được số nhiệm vụ đã làm hôm nay"};
                if(*done_today_>=max)return {0,"đã làm "+std::to_string(*done_today_)+"/"+std::to_string(max)+" nhiệm vụ hôm nay (army_max_per_day)"};
            }
            return {kAccept,{}};
        case Want::turnin:
            if(!choices.contains(kTurnIn))return {0,"server chưa cho trả nhiệm vụ "+std::to_string(a?a->task_id:0)};
            return {kTurnIn,{}};
        case Want::cancel:break;
        }
        if(config_->choice("army_unfit")!="cancel_any"){
            const auto max=config_->integer("army_cancel_max");
            if(!cancels_today_)return {0,unfit+"; không đọc được số lần hủy hôm nay"};
            if(*cancels_today_>=max)return {0,unfit+"; đã hủy "+std::to_string(*cancels_today_)+"/"+std::to_string(max)+" lần hôm nay (army_cancel_max)"};
        }
        if(!choices.contains(kCancel))return {0,unfit+"; server không cho hủy"};
        return {kCancel,{}};
    }
    void confirmed(Kind kind,int task,std::int64_t gain,const std::string& why)override{
        const auto count=[](const std::optional<int>& n){return n?std::to_string(*n):std::string("?");};
        switch(kind){
        case Kind::talk:return;
        case Kind::accept:
            if(const auto* a=current())std::cout<<"army=ACCEPT task="<<a->task_id<<" db="<<a->db_id<<"\n"<<std::flush;
            return;
        case Kind::turnin:
            if(done_today_)++*done_today_;
            forget_row();
            std::cout<<"army=PASS task="<<task<<" today="<<count(done_today_)<<" exp="<<gain<<"\n"<<std::flush;
            break;
        case Kind::cancel: {
            const auto lost=lost_streak();
            if(cancels_today_&&(!cancel_limit_||*cancels_today_<*cancel_limit_))++*cancels_today_;
            ++row_;
            std::cout<<"army=CANCEL task="<<task<<" cancels="<<count(cancels_today_)<<" row="<<row_<<" lost-streak="<<count(lost)
                     <<" reason="<<why<<"\n"<<std::flush;
            break;
        }
        }
        crafting_task_=0;
    }
    std::optional<TickResult> own_work(GameIo& io)override{
        if(crafting_&&!crafting_task_&&ports_.crafter&&!ports_.crafter->status().busy)crafting_=false;   // đã làm nốt việc lúc rảnh
        if(crafting_&&ports_.crafter)return drive_crafter(io);
        return {};
    }
    [[nodiscard]] bool own_busy()const override{return crafting_&&ports_.crafter&&ports_.crafter->status().busy;}
    void dropped()override{crafting_=false;crafting_task_=0;craft_failed_={};forget_row();}
    TickResult decide(GameIo& io)override{
        const auto now=io.now_ms;
        const auto* a=current();
        if(!a)return visit_acceptor(io,Want::accept);
        const auto* q=quest_of(a->task_id);
        if(complete(*q,*a)){
            if(hunting_)release_hunter();
            return visit(io,{q->finish_npc},Want::turnin,a,{});
        }
        TickResult result=TickResult::working;
        // Server không tính tiến độ khi cấp ra ngoài khoảng của nhiệm vụ (IsTaskValid, ProcessTask.cs:87-97): vd. nhận lúc cấp 29 rồi lên cấp.
        std::string unfit=!in_level_band(*q,io)?"cấp ngoài khoảng "+std::to_string(q->min_level)+"-"+std::to_string(q->max_level)+" của nhiệm vụ":
            army_supported(q->target)?work(io,*q,*a,result):
            "loại mục tiêu "+std::to_string(int(q->target))+" chưa hỗ trợ";
        if(unfit.empty())return result;
        if(hunting_)release_hunter();
        const auto why="nhiệm vụ "+std::to_string(q->id)+" không làm được: "+unfit;
        const auto unfit_choice=config_->choice("army_unfit");
        if(unfit_choice=="skip"||(unfit_choice=="cancel"&&config_->integer("army_cancel_max")==0)){pause(now,why);return TickResult::idle;}
        if(unfit_choice=="cancel_any"&&row_spent(now)){
            pause(now,why+"; đã hủy liền "+std::to_string(row_)+" nhiệm vụ mà chưa làm xong cái nào (army_cancel_row_max)");
            return TickResult::idle;
        }
        return visit(io,{q->finish_npc},Want::cancel,a,why);
    }
public:
    Army(std::shared_ptr<const contracts::GameData> data,Ports ports)
        :DailyQuest("army","Nghĩa Quân",contracts::QuestKind::army,std::move(data),ports){}
    // Đang nâng sức mạnh thì chưa sẵn sàng; đã để lại thì vẫn phải tới NPC để hủy (army_unfit), rồi tạm thôi như thường.
    [[nodiscard]] bool ready(const GameIo& io)const override{return available(io)&&!wall_.upgrading();}
    // Đang tạm thôi hay đang nâng sức mạnh vẫn tính là còn: Thương Hội có hạn chờ riêng.
    [[nodiscard]] std::string gives(int item,const GameIo& io)const override{
        if(item!=kStreakToken||failed_||!config_||!io.view.server_state||(day_>=0&&token_day_==day_)||wall_.stopped())return {};
        const auto max=config_->integer("army_max_per_day");
        if(max>0&&max<10)return {};
        const auto& role=io.view.server_state->character.role;const auto level=role.number(5);
        return io.view.joined_faction()!=0&&std::ranges::any_of(ids_,[&](int id){const auto* q=quest_of(id);return q&&level>=q->min_level&&(q->max_level<=0||level<=q->max_level);})?
            "Nghĩa Quân":"";
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        if(config)wall_.configure(*config);
        forget_row();
        DailyQuest::set_behavior_config(std::move(config));
    }
    void set_power(const PowerState& power)override{if(wall_.set_power(power))pause_until_=0;}
    [[nodiscard]] std::optional<TooStrong> power_need()const override{return wall_.need();}
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        DailyQuest::observe(frame,ev,io);
        if(!io.view.server_state)return;
        watch_token(frame,io);
        const auto* a=current();const auto* q=a?quest_of(a->task_id):nullptr;
        const auto strong=q?too_strong(*q):std::nullopt;
        const bool fell=strong&&strong->why==PowerWhy::defeat&&hunting_&&!releasing_&&!wall_.stopped();   // bot chết lúc đang săn (KiemTheMobile#308)
        if(!wall_.task()&&!fell)return;
        const bool enough=q&&a&&complete(*q,*a);
        if(wall_.task())wall_.follow(a?a->task_id:0,enough);
        if(fell&&q&&!enough){wall_.refuse(q->id,*data_,*strong);release_hunter();}
    }
    [[nodiscard]] CapabilityStatus status()const override{
        auto out=DailyQuest::status();
        if(wall_.stopped())out.reason=wall_.reason();
        return out;
    }
};
} // namespace

std::unique_ptr<Activity> make_army(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<Army>(std::move(data),ports);
}
bool army_supported(ktmbot::contracts::QuestTarget target){
    return target==QuestTarget::kill_monster||target==QuestTarget::monster_drop||target==QuestTarget::crafting;
}
} // namespace ktmbot::gameplay::quest
