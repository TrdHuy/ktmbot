// make_army: hoạt động Nghĩa Quân (contract B5, AGENTS.md mục "Nghĩa Quân (contract B5)"). Nhiệm vụ lặp TaskClass 2
// tra GameData::quests_of_kind lúc chạy; khung về NPC, nhận, trả, hủy ở daily_quest.hpp (hội thoại server mở:
// TaskDailyArmyManager.GetNpcDataQuest); săn giao Hunter, chế đồ giao Crafter. Không có code riêng cho từng nhiệm vụ, NPC
// hay map.
#include "daily_quest.hpp"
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

class Army final : public DailyQuest {
    bool crafting_=false;
    int crafting_task_=0;
    std::optional<int> done_today_,cancels_today_;
    // Nhiệm vụ Hunter đã từ chối ({db_id, lý do}, KiemTheMobile#298): giữ kết luận tới khi hủy xong hoặc hết lần tạm thôi, không hỏi
    // lại giữa đường về NPC rồi quay ra đánh tiếp.
    std::optional<std::pair<std::int64_t,std::string>> refused_;

    TickResult drive_crafter(GameIo& io){
        const auto r=ports_.crafter->tick(io);
        if(r==TickResult::failed)return port_result(r,ports_.crafter->status(),"craft");
        if(r==TickResult::done||r==TickResult::idle){crafting_=false;next_=io.now_ms+decision_ms();}
        return TickResult::working;
    }
    // Làm mục tiêu của nhiệm vụ đang dở. Trả lý do khi không làm được; rỗng khi đã giao việc hoặc đang chờ tiến độ.
    std::string work(GameIo& io,const contracts::QuestDef& q,const Active& a,TickResult& result){
        const auto why="army "+std::to_string(q.id);
        switch(q.target){
        case QuestTarget::kill_monster:case QuestTarget::monster_drop: {
            const bool drop=q.target==QuestTarget::monster_drop;
            if(drop&&q.target_item<=0)return "nhiệm vụ "+std::to_string(q.id)+" rơi đồ thiếu vật phẩm mục tiêu";
            if(refused_&&refused_->first==a.db_id)return refused_->second;
            HuntGoal h{q.target_map>0?q.target_map:0,q.target_id,drop?0:q.target_count,drop?q.target_item:0,
                       drop?q.target_count:0,why};
            if(!ports_.hunter.hunt(h)){
                const auto reason=ports_.hunter.status().reason;
                refused_={a.db_id,"không săn được quái "+std::to_string(q.target_id)+(reason.empty()?"":": "+reason)};
                return refused_->second;
            }
            hunting_=true;result=drive_hunter(io);return {};
        }
        case QuestTarget::crafting: {
            if(!config_->flag("army_craft"))return "nhiệm vụ chế đồ, army_craft tắt";
            if(!ports_.crafter)return "chưa có Crafter";
            if(q.target_items.size()!=1)return "nhiệm vụ chế đồ cần đúng một vật phẩm mục tiêu";
            if(crafting_task_!=q.id){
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
        if(auto n=number_after(menu.text,kCancelLabel))cancels_today_=n;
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
        const auto max=config_->integer("army_cancel_max");
        if(!cancels_today_)return {0,unfit+"; không đọc được số lần hủy hôm nay"};
        if(*cancels_today_>=max)return {0,unfit+"; đã hủy "+std::to_string(*cancels_today_)+"/"+std::to_string(max)+" lần hôm nay (army_cancel_max)"};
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
            std::cout<<"army=PASS task="<<task<<" today="<<count(done_today_)<<" exp="<<gain<<"\n"<<std::flush;
            break;
        case Kind::cancel:
            if(cancels_today_)++*cancels_today_;
            std::cout<<"army=CANCEL task="<<task<<" cancels="<<count(cancels_today_)<<" reason="<<why<<"\n"<<std::flush;
            break;
        }
        crafting_task_=0;
    }
    std::optional<TickResult> own_work(GameIo& io)override{
        if(crafting_&&ports_.crafter)return drive_crafter(io);
        return {};
    }
    [[nodiscard]] bool own_busy()const override{return crafting_&&ports_.crafter&&ports_.crafter->status().busy;}
    void dropped()override{crafting_=false;crafting_task_=0;refused_.reset();}
    void paused(std::uint64_t)override{refused_.reset();}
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
        std::string unfit=army_supported(q->target)?work(io,*q,*a,result):
            "loại mục tiêu "+std::to_string(int(q->target))+" chưa hỗ trợ";
        if(unfit.empty())return result;
        if(hunting_)release_hunter();
        const auto why="nhiệm vụ "+std::to_string(q->id)+" không làm được: "+unfit;
        if(config_->choice("army_unfit")=="skip"||config_->integer("army_cancel_max")==0){pause(now,why);return TickResult::idle;}
        return visit(io,{q->finish_npc},Want::cancel,a,why);
    }
public:
    Army(std::shared_ptr<const contracts::GameData> data,Ports ports)
        :DailyQuest("army","Nghĩa Quân",contracts::QuestKind::army,std::move(data),ports){}
    [[nodiscard]] bool ready(const GameIo& io)const override{return available(io);}
};
} // namespace

std::unique_ptr<Activity> make_army(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<Army>(std::move(data),ports);
}
bool army_supported(ktmbot::contracts::QuestTarget target){
    return target==QuestTarget::kill_monster||target==QuestTarget::monster_drop||target==QuestTarget::crafting;
}
} // namespace ktmbot::gameplay::quest
