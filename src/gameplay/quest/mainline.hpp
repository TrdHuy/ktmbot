#pragma once
#include "observed.hpp"
#include <algorithm>
#include <limits>
#include <string>

namespace ktmbot::gameplay::quest {
// Main-quest selection never manufactures an active or completed task.
// An unaccepted candidate can only be used to discover an NPC/dialog.
struct MainGoal {
    const Task* task=nullptr;
    bool active=false;
    std::string reason;
};
inline MainGoal main_goal(const Catalog& catalog,const Observed& observed,int level,int sex,int faction){
    const Task* selected=nullptr;
    for(const auto& [id,task]:observed.active_tasks()){
        const auto* row=catalog.find(id);
        if(!row)return {nullptr,false,"active task missing from config"};
        if(row->category!=0)continue;
        if(selected)return {nullptr,false,"multiple active main quests"};
        selected=row;
    }
    if(selected)return {selected,true,{}};
    // Completion history may contain only the last persisted main task.
    // Identify a frontier by explicit prev/next links, not numerical task ID order.
    // The server only accepts a main task after its predecessor, so a completed
    // task implies its whole chain. Without this, a stale login entry (the server
    // reports the last DB row, in storage order) forks the frontier.
    std::set<int> done;
    for(int id:observed.completed_tasks())
        for(const auto* row=catalog.find(id);row&&row->category==0&&done.insert(row->id).second;){
            const auto* prev=row->prev>0?catalog.find(row->prev):nullptr;
            if(!prev||prev->next!=row->id)break;
            row=prev;
        }
    std::set<int> candidates;
    const bool has_history=!done.empty();
    for(int id:done){
        const auto* prev=catalog.find(id);
        if(prev->next<=0||done.contains(prev->next))continue;
        const auto* next=catalog.find(prev->next);
        if(!next||next->prev!=id||next->category!=0)
            return {nullptr,false,"invalid main quest chain"};
        candidates.insert(next->id);
    }
    if(!has_history)for(const auto& [id,row]:catalog.all())
        if(row.category==0&&row.prev<=0&&level>=row.min_level&&level<=row.max_level)
            candidates.insert(id);
    if(candidates.size()!=1)return {nullptr,false,"no unique main quest frontier"};
    selected=catalog.find(*candidates.begin());
    if(!selected||level<selected->min_level||level>selected->max_level||
       (selected->sex!=0&&selected->sex!=sex)||(selected->faction!=0&&selected->faction!=faction))
        return {nullptr,false,"next task conditions not met"};
    return {selected,false,{}};
}
// B3: 9 (vào phái) qua Builder; B4: 10 (chế đồ) qua Crafter.
inline bool supported_main_target(int type){return type==0||type==1||type==2||type==3||type==4||type==5||type==7||type==8||type==9||type==10;}
inline std::optional<int> required_item(const Task& t){
    int id=0;const auto& v=t.props;
    const auto [end,ec]=std::from_chars(v.data(),v.data()+v.size(),id);
    if(ec!=std::errc{}||end!=v.data()+v.size()||id<=0||t.target_num<=0)return {};
    return id;
}
inline std::int64_t count_item(const std::map<int,std::int64_t>& items,int id){
    const auto it=items.find(id);return it==items.end()?0:it->second;
}
inline bool item_position_allowed(const Task& t,int map){
    // Không có TargetPos: dùng ở map bất kỳ hoặc đúng map chỉ định (chỗ dùng là NPC trả). Có TargetPos (contract dùng vật
    // phẩm tại chỗ): phải đúng target_map; khoảng cách tới điểm do quest kiểm trước khi dùng.
    if(t.target_position=="-1|-1"||t.target_position=="0|0")return t.target_map==-1||t.target_map==0||t.target_map==map;
    return t.target_map>0&&t.target_map==map;
}
enum class TalkAction { wait, open, offer, accept, turnin, complete, answer, blocked };
struct TalkDecision {TalkAction action=TalkAction::blocked;std::int64_t choice=0;std::string reason;};
inline TalkDecision talk_decision(const Task& t,const Active* active,const ObservedMenu* menu,
                                  const contracts::SessionIdentity& identity,std::int64_t npc_actor,int npc_code){
    if(t.category!=0||!supported_main_target(t.target_type))return {TalkAction::blocked,0,"target capability not implemented"};
    if(!menu)return {TalkAction::open,0,{}};
    const auto& dialog=menu->dialog;
    if(!contracts::same_authority(dialog.session,identity)||dialog.actor_id!=npc_actor||
       dialog.template_id!=npc_code||dialog.select_reward)return {TalkAction::open,0,"different dialog"};
    const auto p=menu->params.find(t.id);
    const auto param=p==menu->params.end()?std::string{}:p->second;
    if(!active){
        if(dialog.choices.contains(t.id)&&param=="ACCPECT|STEP1")return {TalkAction::offer,t.id,{}};
        if(dialog.choices.contains(t.id)&&param=="ACCPECT|STEP2")return {TalkAction::accept,t.id,{}};
        return {TalkAction::blocked,0,"quest is not offered by server"};
    }
    if(ready(t,*active)){
        if(dialog.choices.contains(t.id)&&param=="END|STEP1")return {TalkAction::turnin,t.id,{}};
        if(dialog.choices.size()==1&&dialog.choices.contains(t.id)&&param.empty())
            return {TalkAction::complete,t.id,{}};
        return {TalkAction::open,0,"need verified turn-in dialog"};
    }
    if(t.target_type==8){
        const auto choice=quiz_answer(t.question);
        if(choice&&dialog.choices.contains(*choice)&&param.empty()&&dialog.choices.contains(100))
            return {TalkAction::answer,*choice,{}};
    }
    return {TalkAction::open,0,"need target dialog"};
}
// Server AddQuestAward reads comma-separated template/count per # entry.
// Parse strictly; unknown reward shapes stay blocked rather than guessing.
inline std::optional<std::map<int,std::int64_t>> fixed_items(const Task& task){
    if(!task.other_rewards.empty()||!task.random_rewards.empty())return {};
    std::map<int,std::int64_t> out;
    std::string_view value=task.reward_items;
    while(!value.empty()){
        auto sep=value.find('#');auto entry=value.substr(0,sep);
        auto comma=entry.find(',');if(comma==entry.npos)return {};
        auto id=entry.substr(0,comma);entry.remove_prefix(comma+1);
        auto count=entry.substr(0,entry.find(','));
        int n=0;std::int64_t c=0;
        auto a=std::from_chars(id.data(),id.data()+id.size(),n);
        auto b=std::from_chars(count.data(),count.data()+count.size(),c);
        if(a.ec!=std::errc{}||a.ptr!=id.data()+id.size()||b.ec!=std::errc{}||
           b.ptr!=count.data()+count.size()||n<=0||c<=0||out[n]>INT64_MAX-c)return {};
        out[n]+=c;
        if(sep==value.npos)break;
        value.remove_prefix(sep+1);if(value.empty())return {};
    }
    return out;
}
inline std::optional<std::map<int,std::int64_t>> item_totals(const ktmcore::session::World& world){
    std::map<int,std::int64_t> out;
    std::set<std::int64_t> dbs;
    for(const auto& row:world.goods.storage.rows(0)){
        auto db=wire::number(row,1),id=wire::number(row,2),count=wire::number(row,9);
        if(db<=0||!dbs.insert(db).second||id<=0||id>INT32_MAX||count<=0||out[int(id)]>INT64_MAX-count)return {};
        out[int(id)]+=count;
    }
    return out;
}
inline std::int64_t unequipped_count(const ktmcore::session::World& world,int id){
    std::int64_t count=0;
    for(const auto& row:world.goods.storage.rows(0))if(wire::number(row,2)==id&&
        wire::number(row,7,-1)==0&&wire::number(row,3,0)<0){
        const auto n=wire::number(row,9);if(n<=0||count>INT64_MAX-n)return -1;count+=n;
    }
    return count;
}
// Ô trống như server đếm (KTGlobal.IsHaveSpace: Site 0, GCount > 0, Using < 0): đồ đang mặc không chiếm ô túi (#284).
inline std::int64_t free_slots(const ktmcore::session::World& world){
    std::int64_t used=0;
    for(const auto& row:world.goods.storage.rows(0))
        if(wire::number(row,7)==0&&wire::number(row,9)>0&&wire::number(row,3)<0)++used;
    return world.character.role.number(25)-used;
}
// Số ô server đòi khi trả nhiệm vụ: mỗi món thưởng một ô, không tính cộng dồn vào chồng có sẵn
// (MainTaskManager.CompleteTask, CountAward; ProcessTask.AddQuestAward).
inline std::int64_t reward_slots(const Task& task){
    return task.reward_items.empty()?0:1+std::count(task.reward_items.begin(),task.reward_items.end(),'#');
}
inline bool reward_capacity(const Task& task,const ktmcore::session::World& world){
    auto items=fixed_items(task);
    if(!items||!item_totals(world))return false;
    if(items->empty())return true;
    return world.character.role.number(25)>0&&free_slots(world)>=reward_slots(task);
}
inline bool rewards_observed(const Task& task,const std::map<int,std::int64_t>& before,
                             const ktmcore::session::World& world,std::int64_t gained,
                             std::int64_t old_silver,std::int64_t old_bound){
    auto items=fixed_items(task),after=item_totals(world);
    if(!items||!after||gained!=task.experience||task.bound_coins!=0)return false;
    // Transfer quests remove the quest items at turn-in; compare the net
    // delta, including a reward of the same template, without double counting.
    // Nhiệm vụ thu thập (7) cũng bị lấy TargetNum món khi trả (ProcessTask.cs:1626-1640).
    if(task.target_type==5||task.target_type==2||task.target_type==7){
        auto id=required_item(task);if(!id||count_item(before,*id)<task.target_num)return false;
        (*items)[*id]-=task.target_num;
    }
    for(const auto& [id,delta]:*items){
        const auto previous=count_item(before,id),current=count_item(*after,id);
        if((delta>0&&previous>INT64_MAX-delta)||(delta<0&&previous< -delta)||current!=previous+delta)return false;
    }
    const auto& r=world.character.role;
    return old_silver>=0&&old_bound>=0&&r.number(7)>=old_silver&&r.number(41)>=old_bound&&
        r.number(7)-old_silver==task.silver&&r.number(41)-old_bound==task.bound_silver;
}
}
