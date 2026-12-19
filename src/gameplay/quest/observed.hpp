#pragma once
#include "engine.hpp"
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
struct ObservedMenu {
    npc::Dialog dialog;
    std::map<int,std::string> params;
    std::uint64_t serial=0;
};
class Observed {
    contracts::SessionIdentity authority_;
    std::map<int,Active> active_;
    std::set<int> completed_;
    std::optional<ObservedMenu> menu_;
    std::uint64_t serial_=0;
    std::int64_t gained_=0;
    bool valid_=false;
public:
    void bind(const ktmcore::session::World& world,const contracts::SessionIdentity& authority){
        authority_=authority;active_.clear();completed_.clear();menu_.reset();serial_=0;gained_=0;
        valid_=authority.valid()&&world.character.role.number(1)==authority.role_id;
        if(!valid_)return;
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
    }
    bool valid_for(const contracts::SessionIdentity& a)const{return valid_&&contracts::same_authority(a,authority_);}
    const Active* active(int id)const{auto it=active_.find(id);return it==active_.end()?nullptr:&it->second;}
    bool completed(int id)const{return completed_.contains(id);}
    const std::optional<ObservedMenu>& menu()const{return menu_;}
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
                        else if(progress>=0)it->second.progress=progress;
                    }
                }
            }
        }
        if(command==50033){menu_.reset();++serial_;}
        if(command==50005&&event.dialog_row){
            ++serial_;menu_.reset();
            const auto& row=*event.dialog_row;
            auto actor=wire::number(row,2,-1),id=wire::number(row,1);
            auto it=world.population.residents.find(actor);
            if(actor<=0||id<0||it==world.population.residents.end()||!it->second)return;
            auto code=it->second->number(2);
            if(code<=0||code>INT32_MAX)return;
            ObservedMenu m;
            m.serial=serial_;m.dialog.session=authority_;m.dialog.conversation_id=id;
            m.dialog.actor_id=actor;m.dialog.template_id=int(code);m.dialog.observed_at_monotonic_ms=now;
            if(auto options=wire::get<wire::Object>(row,4))
                for(const auto& [key,value]:*options)if(std::holds_alternative<std::string>(value.data))m.dialog.choices.insert(key);
            if(auto rewards=wire::get<wire::List>(row,5))m.dialog.reward_count=rewards->size();
            if(auto selectable=wire::get<bool>(row,6))m.dialog.select_reward=*selectable&&m.dialog.reward_count>0;
            if(auto params=wire::get<wire::Object>(row,7))
                for(const auto& [key,value]:*params)if(auto s=std::get_if<std::string>(&value.data))m.params[key]=*s;
            menu_=std::move(m);
        }
    }
};
}
