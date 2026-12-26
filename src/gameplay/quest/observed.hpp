#pragma once
#include "engine.hpp"
#include "../../../libs/gametypes/src/contract/game_data.hpp"
#include <ktmcore/session/world.hpp>
#include <map>
#include <limits>

namespace ktmbot::gameplay::quest {
// Only typed server observations: role_data tags 26/61, task events 125/139/156
// and the actual NPC dialog. No catalog-driven task acceptance or reward credit.
namespace wire {
using Object=ktmcore::serialization::Object;
using List=ktmcore::serialization::List;
template<class T> const T* get(const Object& object,int key){
    for(const auto& [tag,value]:object)if(tag==key)return std::get_if<T>(&value.data);
    return nullptr;
}
inline std::int64_t number(const Object& o,int key,std::int64_t fallback=0){
    if(auto n=get<std::int64_t>(o,key))return *n;return fallback;
}
}
// Map này có chỗ quái đó xuất hiện: không thì việc săn mở đầu bằng một chặng đi sang map khác.
inline bool spawns_on(const contracts::GameData& data,int map,int monster){
    const auto all=data.spawns(monster);
    return std::any_of(all.begin(),all.end(),[&](const auto& s){return s.map==map;});
}
struct ObservedMenu {
    npc::Dialog dialog;
    std::string text;   // G2C_LuaNPCDialog.Text (thẻ 3): Nghĩa Quân đọc số lượt hôm nay từ đây
    std::map<int,std::string> params;
    std::map<std::int64_t,std::string> labels;
    std::uint64_t serial=0;
};
struct ObservedItemMenu {
    contracts::SessionIdentity session;
    ktmcore::protocol::DialogIdentity identity;
    std::map<std::int64_t,std::string> choices;
    std::uint64_t serial=0;
    bool selectable=false;
};
class Observed {
    contracts::SessionIdentity authority_;
    std::map<int,Active> active_;
    std::set<int> completed_,loaded_completed_;
    std::int64_t loaded_level_=0,loaded_xp_=0;
    std::optional<ObservedMenu> menu_;
    std::optional<ObservedItemMenu> item_menu_;
    std::uint64_t serial_=0;
    std::int64_t gained_=0;
    bool valid_=false;
public:
    void bind(const ktmcore::session::World& world,const contracts::SessionIdentity& authority){
        authority_=authority;active_.clear();completed_.clear();menu_.reset();item_menu_.reset();serial_=0;gained_=0;
        valid_=authority.valid()&&world.character.role.number(1)==authority.role_id;
        loaded_completed_.clear();loaded_level_=loaded_xp_=0;
        if(!valid_)return;
        loaded_level_=world.character.role.number(5);loaded_xp_=world.character.role.number(9);
        const auto& fields=world.character.role.fields;
        if(const auto* rows=wire::get<wire::List>(fields,26)){
            for(const auto& v:*rows)if(const auto* row=std::get_if<wire::Object>(&v.data)){
                const auto id=wire::number(*row,2),db=wire::number(*row,1),progress=wire::number(*row,3);
                if(id>0&&id<=INT32_MAX&&db>0&&progress>=0&&progress<=INT32_MAX)
                    active_[int(id)]={int(id),int(progress),db};
            }
        }
        // QuestInfo provides the last persisted task per class, not the whole chain.
        if(const auto* rows=wire::get<wire::List>(fields,61)){
            for(const auto& v:*rows)if(const auto* row=std::get_if<wire::Object>(&v.data)){
                auto id=wire::number(*row,2,-1);
                if(id>0&&id<=INT32_MAX)completed_.insert(int(id));
            }
        }
        for(int id:completed_)if(!active_.contains(id))loaded_completed_.insert(id);
    }
    bool valid_for(const contracts::SessionIdentity& a)const{return valid_&&contracts::same_authority(a,authority_);}
    const Active* active(int id)const{auto it=active_.find(id);return it==active_.end()?nullptr:&it->second;}
    bool completed(int id)const{return completed_.contains(id);}
    const auto& active_tasks()const{return active_;}
    const auto& completed_tasks()const{return completed_;}
    bool loaded_completion(int id,std::int64_t level,std::int64_t xp)const{
        return loaded_completed_.contains(id)&&loaded_level_==level&&loaded_xp_==xp;
    }
    const std::optional<ObservedMenu>& menu()const{return menu_;}
    const std::optional<ObservedItemMenu>& item_menu()const{return item_menu_;}
    std::uint64_t serial()const{return serial_;}
    std::int64_t gained()const{return gained_;}
    void observe(int command,const ktmcore::session::WorldEvent& event,const ktmcore::session::World& world,
                 const contracts::SessionIdentity& authority,std::uint64_t now){
        if(!valid_for(authority))return;
        for(const auto& [gain,value]:event.changes.gains)
            if(gain==ktmcore::state::Gain::experience&&value>0&&value<=INT64_MAX-gained_)gained_+=value;
        if(event.task){
            if(const auto* row=std::get_if<wire::Object>(&*event.task)){
                const auto id=wire::number(*row,2),db=wire::number(*row,1),progress=wire::number(*row,3);
                if(id>0&&id<=INT32_MAX&&command==125&&db>0&&progress>=0&&progress<=INT32_MAX)
                    active_[int(id)]={int(id),int(progress),db};
                if(id>0&&id<=INT32_MAX&&command==156){
                    auto it=active_.find(int(id));
                    if(it!=active_.end()&&db==it->second.db_id)active_.erase(it);
                }
            }else if(const auto* row=std::get_if<std::vector<std::int32_t>>(&*event.task)){
                if(command==139&&row->size()==5){
                    auto it=active_.find((*row)[1]);
                    if(it!=active_.end()&&it->second.db_id==(*row)[0]){
                        auto progress=(*row)[2];
                        if(progress==-2){completed_.insert(it->first);active_.erase(it);}
                        // Hủy nhiệm vụ: NotifyUpdateTask(db, task, -1, 0, 0) (TaskDailyArmyManager.cs:786).
                        else if(progress==-1)active_.erase(it);
                        else if(progress>=0)it->second.progress=progress;
                    }
                }
            }
        }
        if(command==50033){menu_.reset();item_menu_.reset();++serial_;}
        if(command==50030){
            ++serial_;menu_.reset();item_menu_.reset();
            if(!event.dialog_row)return;
            const auto& row=*event.dialog_row;
            const auto template_id=wire::number(row,2),db=wire::number(row,3),id=wire::number(row,1,0);
            if(template_id<=0||db<=0||id<0)return;
            ObservedItemMenu m;m.session=authority;m.identity={id,0,ktmcore::protocol::ItemIdentity{template_id,db}};m.serial=serial_;
            if(auto choices=wire::get<wire::Object>(row,5))for(const auto& [key,value]:*choices)
                if(auto label=std::get_if<std::string>(&value.data))m.choices.emplace(key,*label);
            // KItemDialog defaults ItemSelectable=true even with no reward items.
            // Match core Dialog::open: only actual reward rows make it selectable.
            if(auto selectable=wire::get<bool>(row,7))
                if(auto rewards=wire::get<wire::List>(row,6))m.selectable=*selectable&&!rewards->empty();
            item_menu_=std::move(m);
        }
        if(command==50005&&event.dialog_row){
            ++serial_;menu_.reset();item_menu_.reset();
            const auto& row=*event.dialog_row;
            auto actor=wire::number(row,2,0),id=wire::number(row,1);
            auto it=world.population.residents.find(actor);
            if(actor<0||id<0||it==world.population.residents.end()||!it->second)return;
            auto code=it->second->number(2);
            if(code<=0||code>INT32_MAX)return;
            ObservedMenu m;
            m.serial=serial_;m.dialog.session=authority_;m.dialog.conversation_id=id;
            m.dialog.actor_id=actor;m.dialog.template_id=int(code);m.dialog.observed_at_monotonic_ms=now;
            if(auto words=wire::get<std::string>(row,3))m.text=*words;
            if(auto options=wire::get<wire::Object>(row,4))
                for(const auto& [key,value]:*options)if(auto label=std::get_if<std::string>(&value.data)){m.dialog.choices.insert(key);m.labels.emplace(key,*label);}
            if(auto rewards=wire::get<wire::List>(row,5))m.dialog.reward_count=rewards->size();
            if(auto selectable=wire::get<bool>(row,6))m.dialog.select_reward=*selectable&&m.dialog.reward_count>0;
            if(auto params=wire::get<wire::Object>(row,7))
                for(const auto& [key,value]:*params)if(auto s=std::get_if<std::string>(&value.data))m.params[key]=*s;
            menu_=std::move(m);
        }
    }
};

// A talk-quest fixture can prove a fixed XP reward only if the server persisted
// completion and the exact same-level gain on a newer connection. Other
// reward shapes need their own proof; a missing or ambiguous receipt is not a
// rejection and never gives permission to resend.
struct TurnInBaseline {
    int task_id=0;
    std::int64_t level=0,xp=0,gain=0;
};
[[nodiscard]] inline bool reconciled_fixed_xp_turn_in(
    const TurnInBaseline& before,const contracts::ProtocolRequest& original,
    const contracts::CoreStateView& current,const Observed& tasks){
    const auto& previous=original.session;
    const auto& fresh=current.session;
    if(!original.valid()||!original.has_side_effect||!current.fresh_for(fresh)||
       !tasks.valid_for(fresh)||fresh.bot_id!=previous.bot_id||fresh.world_id!=previous.world_id||
       fresh.role_id!=previous.role_id||fresh.lease_epoch!=previous.lease_epoch||
       fresh.connection_generation<=previous.connection_generation||before.task_id<=0||
       before.level<=0||before.xp<0||before.gain<=0||before.xp>INT64_MAX-before.gain||
       tasks.active(before.task_id)||!tasks.loaded_completion(before.task_id,before.level,before.xp+before.gain))return false;
    const auto& role=current.server_state->character.role;
    return role.number(1)==fresh.role_id&&role.number(5)==before.level&&role.number(9)==before.xp+before.gain;
}
}
