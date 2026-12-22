#pragma once
#include "mainline.hpp"
#include <iomanip>
#include <sstream>

namespace ktmbot::gameplay::quest {
// The JoinFaction (9) objective, generated for ONE faction chosen by the bot's
// owner: village envoy -> faction map -> grandmaster -> faction porter ->
// village. Lua AddSelection(id) is -id on the wire. Never infer the faction.
struct FactionRule {
    struct Choice {std::int64_t id=0;std::string label;
        bool valid()const{return id<0&&id>=INT32_MIN&&!label.empty()&&label.size()<=256;}};
    struct Exit {int map=0,x=-1,y=-1;bool valid()const{return map>0&&x>=0&&y>=0;}};
    int faction=0,sex_limit=-1,free_slots=0,home=0;
    int envoy=0,master=0,porter=0;
    Choice travel,join,villages,village;
    Exit entry,back;
    std::map<int,std::int64_t> gifts;
    std::string source_sha;
    bool valid()const{
        std::int64_t total=0;for(const auto& [id,count]:gifts){if(id<=0||count<=0||count>100)return false;total+=count;}
        return faction>0&&sex_limit>=-1&&sex_limit<=1&&home>0&&envoy>0&&master>0&&porter>0&&
            travel.valid()&&join.valid()&&villages.valid()&&village.valid()&&entry.valid()&&back.valid()&&
            entry.map!=home&&back.map==home&&!gifts.empty()&&free_slots>=total&&free_slots<=100&&
            source_sha.size()==64&&source_sha.find_first_not_of("0123456789abcdef")==std::string::npos;
    }
    // Whitespace separated, quoted labels; the last field repeats "item count".
    static std::optional<FactionRule> parse(std::string_view text){
        std::istringstream in{std::string(text)};FactionRule r;int item=0;std::int64_t count=0;
        if(!(in>>r.faction>>r.sex_limit>>r.free_slots>>r.home>>r.envoy>>r.travel.id>>std::quoted(r.travel.label)
              >>r.entry.map>>r.entry.x>>r.entry.y>>r.master>>r.join.id>>std::quoted(r.join.label)
              >>r.porter>>r.villages.id>>std::quoted(r.villages.label)>>r.village.id>>std::quoted(r.village.label)
              >>r.back.map>>r.back.x>>r.back.y>>r.source_sha))return {};
        while(in>>item){if(!(in>>count)||!r.gifts.emplace(item,count).second)return {};}
        if(!in.eof()||!r.valid())return {};
        return r;
    }
};
// go_home: ordinary gate travel to the village; reload: the server recounts an
// already joined faction at login (KT_TCPHandler_Core -> FixMainTaskID).
enum class FactionStep { blocked, go_home, open, travel, join, back, reload, done };
struct FactionDecision {
    FactionStep step=FactionStep::blocked;
    int npc=0;
    std::int64_t choice=0;
    std::string reason;
};
inline FactionDecision faction_step(const Task& t,const Active* a,const FactionRule& rule,
        const ktmcore::session::World& world,const ObservedMenu* menu,const contracts::SessionIdentity& identity){
    const auto deny=[](const char* why){return FactionDecision{FactionStep::blocked,0,0,why};};
    const auto& role=world.character.role;const auto map=role.number(12),faction=role.number(4);
    if(t.target_type!=9||!rule.valid())return deny("no reviewed faction rule");
    if(!a||a->task_id!=t.id||a->db_id<=0)return deny("accept the quest before joining");
    if(role.number(16)<=0||map<=0)return deny("role not alive on a map");
    const auto talk=[&](int npc,FactionStep step,std::initializer_list<const FactionRule::Choice*> choices){
        if(menu&&contracts::same_authority(menu->dialog.session,identity)&&menu->dialog.template_id==npc&&!menu->dialog.select_reward)
            for(const auto* c:choices){
                const auto label=menu->labels.find(c->id);
                if(menu->dialog.choices.contains(c->id)&&label!=menu->labels.end()&&label->second==c->label)
                    return FactionDecision{step,npc,c->id,{}};
            }
        return FactionDecision{FactionStep::open,npc,0,{}};
    };
    if(ready(t,*a)){
        if(map==rule.entry.map)return talk(rule.porter,FactionStep::back,{&rule.village,&rule.villages});
        return {FactionStep::done,0,0,{}};
    }
    if(faction!=0){
        if(faction!=rule.faction)return deny("role already belongs to another faction");
        return {FactionStep::reload,0,0,"faction joined without quest progress"};
    }
    if(rule.sex_limit!=-1&&role.number(3)!=rule.sex_limit)return deny("faction does not take this sex");
    if(!item_totals(world))return deny("bag not verified");
    // Lua only asks for 3 slots, but the 2 faction items are placed first and the
    // 3 tokens are then silently lost when fewer than 3 slots remain.
    if(role.number(25)<=0||world.goods.storage.rows(0).size()+std::size_t(rule.free_slots)>std::uint64_t(role.number(25)))
        return deny("not enough free bag slots for the faction gifts");
    if(map==rule.entry.map)return talk(rule.master,FactionStep::join,{&rule.join});
    if(map==rule.home)return talk(rule.envoy,FactionStep::travel,{&rule.travel});
    return {FactionStep::go_home,rule.envoy,0,{}};
}
// Server-led travel: 162 names the destination, core turns it into the single
// 123 reply (teleport -1). Reply only when it is the exit this intent asked for.
inline bool expected_exit(const FactionRule::Exit& exit,const wire::Object& forced,std::int64_t role){
    return exit.valid()&&wire::number(forced,1)==role&&wire::number(forced,2)==-1&&wire::number(forced,3)==exit.map&&
        wire::number(forced,4)==exit.x&&wire::number(forced,5)==exit.y;
}
inline bool arrived(const FactionRule::Exit& exit,const ktmcore::session::World& world){
    const auto& r=world.character.role;
    return exit.valid()&&r.number(12)==exit.map&&r.number(13)==exit.x&&r.number(14)==exit.y;
}
inline bool joined(const FactionRule& rule,const Active& before,const std::map<int,std::int64_t>& items,
                   const Active* now,const ktmcore::session::World& world){
    const auto after=item_totals(world);
    if(!now||!after||now->task_id!=before.task_id||now->db_id!=before.db_id||before.progress!=0||now->progress!=1||
       world.character.role.number(4)!=rule.faction)return false;
    for(const auto& [id,count]:rule.gifts)if(count_item(*after,id)!=count_item(items,id)+count)return false;
    return true;
}
}
