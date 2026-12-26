#pragma once
#include "mainline.hpp"
#include <ktmcore/session/outgoing.hpp>

namespace ktmbot::gameplay::quest {
// Dùng vật phẩm có script: B4 dựng từ dịch vụ consume của GameData (ScriptIndex + Lua :OnSelection gọi
// Player.RemoveItem) và MapSetting. Lua AddSelection(id) uses -id on the wire.
// Never infer an option or treat a reward selection as an ordinary action. choice_label rỗng: không đối chiếu nhãn
// (dịch vụ consume không mang nhãn; lựa chọn đã là nhánh gọi RemoveItem). choice 0: dịch vụ selections rỗng, :OnUse
// xóa thẳng vật phẩm, gửi gói dùng là xong, không có hộp thoại để chọn (contract dùng vật phẩm tại chỗ).
struct ItemUseRule {
    int map=0, item=0, min_level=0;
    std::int64_t choice=0;
    std::string script_sha, choice_label;
    bool valid()const{return map>0&&item>0&&min_level>=0&&choice<=0&&choice>=INT32_MIN&&
        script_sha.size()==64&&script_sha.find_first_not_of("0123456789abcdef")==std::string::npos&&choice_label.size()<=256;}
};
struct UseObjective {
    int task=0,item=0,progress=0;
    std::int64_t task_db=0,item_db=0,before_count=0;
    std::uint64_t menu_serial=0;
    bool selected=false;
};
inline std::optional<UseObjective> plan_use(const Task& t,const Active& a,const ItemUseRule& rule,
        const ktmcore::session::World& world,std::uint64_t serial){
    const auto& role=world.character.role;
    auto item=required_item(t);auto totals=item_totals(world);
    if(!item||!totals||t.target_type!=4||a.task_id!=t.id||a.db_id<=0||ready(t,a)||a.progress<0||
       !rule.valid()||rule.item!=*item||rule.map!=role.number(12)||role.number(5)<rule.min_level||
       role.number(16)<=0||!item_position_allowed(t,rule.map)||count_item(*totals,*item)<=0)return {};
    // Reviewed dialog removes the selected item, not a guessed template ID.
    // Until stack semantics are separately supported, use one singleton row.
    for(const auto& row:world.goods.storage.rows(0))
        if(wire::number(row,2)==*item&&wire::number(row,7,-1)==0&&wire::number(row,3,0)<0&&
           wire::number(row,9)==1&&wire::number(row,1)>0)
            return UseObjective{t.id,*item,a.progress,a.db_id,wire::number(row,1),count_item(*totals,*item),serial,false};
    return {};
}
inline std::optional<ktmcore::serialization::Frame> confirm_use(const UseObjective& objective,
        const ItemUseRule& rule,const ObservedItemMenu& menu,const contracts::SessionIdentity& current,
        const ktmcore::session::World& world,const ktmcore::serialization::Schema& schema){
    if(objective.selected||rule.item!=objective.item||!rule.valid()||rule.choice==0||menu.selectable||menu.serial<=objective.menu_serial||
       !contracts::same_authority(menu.session,current)||!menu.identity.item||
       menu.identity.item->id!=objective.item||menu.identity.item->db!=objective.item_db)return {};
    auto choice=menu.choices.find(rule.choice);
    if(choice==menu.choices.end()||(!rule.choice_label.empty()&&choice->second!=rule.choice_label))return {};
    auto totals=item_totals(world);
    if(!totals||count_item(*totals,objective.item)!=objective.before_count)return {};
    return world.dialog_reply(schema,menu.identity,rule.choice,-1);
}
inline bool used(const UseObjective& objective,const Active* current,const ktmcore::session::World& world){
    if(!objective.selected||!current||current->task_id!=objective.task||current->db_id!=objective.task_db||
       current->progress!=std::int64_t(objective.progress)+1||objective.before_count<=0)return false;
    auto totals=item_totals(world);
    if(!totals||count_item(*totals,objective.item)!=objective.before_count-1)return false;
    // The selected DB row itself must have gone, not a different copy.
    for(const auto& row:world.goods.storage.rows(0))if(wire::number(row,1)==objective.item_db)return false;
    return true;
}
}
