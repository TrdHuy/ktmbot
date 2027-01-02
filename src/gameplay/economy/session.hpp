#pragma once
// Phần dùng chung của Buyer, Outfitter, Crafter (cài đặt riêng của module, không phải contract): đọc túi và nhân
// vật từ World của ktmcore, theo dõi hội thoại NPC (50005/50030/50033), chờ server ghi lại túi sau đăng nhập.
#include "contract/economy.hpp"
#include "../../../libs/gametypes/src/contract/behavior_config.hpp"
#include "quest_purchase.hpp"
#include <ktmcore/gameplay/motion.hpp>
#include <limits>
#include <set>
#include <sstream>
#include <string>

namespace ktmbot::gameplay::economy::detail {
namespace geo=ktmcore::gameplay;
using purchase_detail::number;
using purchase_detail::Object;

// plan_craft như trước KiemTheMobile#331, không tính rương: dùng khi army_craft hoặc craft_allow_cost tắt (rules.cpp).
[[nodiscard]] CraftPlan plan_without_boxes(const contracts::GameData& data,int item,int count,const std::map<int,int>& skill_levels,
                                           const std::map<int,std::int64_t>& bag,bool allow_cost);

// Một dòng GoodsData của túi (KiemThe GoodsData: 1 Id, 2 GoodsID, 3 Using, 4 Forge_level, 6 Endtime, 7 Site,
// 9 GCount, 10 Binding, 11 BagIndex).
struct BagRow {
    std::int64_t db=0,item=0,slot=-1,forge=0,site=0,count=0,binding=0,index=-1;
    std::string endtime;
    std::string props;               // GoodsData.Props (trường 8): base64 độ lệch chỉ số cơ bản (rolled_basic)
    [[nodiscard]] ktmcore::protocol::Item core()const{return {db,item,slot,forge,site,count,binding,index};}
};
inline std::vector<BagRow> bag(const ktmcore::session::World& w){
    std::vector<BagRow> out;
    for(const auto& row:w.goods.storage.rows(0)){
        BagRow r;r.db=number(row,1);r.item=number(row,2);r.slot=number(row,3,-1);r.forge=number(row,4);
        r.site=number(row,7);r.count=number(row,9);r.binding=number(row,10);r.index=number(row,11,-1);
        for(const auto& [k,v]:row)if(k==6||k==8)if(const auto* s=std::get_if<std::string>(&v.data))(k==6?r.endtime:r.props)=*s;
        if(r.site==0&&r.db>0&&r.count>0)out.push_back(std::move(r));
    }
    return out;
}
// GoodsData.Endtime khác Global.ConstGoodsEndTime là đồ có hạn (KT_TCPHandler_Shop.cs:357-362).
inline bool expires(const BagRow& r){return !r.endtime.empty()&&r.endtime!="1900-01-01 12:00:00";}
inline const BagRow* find(const std::vector<BagRow>& rows,std::int64_t db){
    for(const auto& r:rows)if(r.db==db)return &r;
    return nullptr;
}
inline std::map<int,std::int64_t> counts(const std::vector<BagRow>& rows){
    std::map<int,std::int64_t> out;
    for(const auto& r:rows)if(r.slot<0)out[int(r.item)]+=r.count;
    return out;
}
inline std::vector<Gear> gear(const std::vector<BagRow>& rows){
    std::vector<Gear> out;
    for(const auto& r:rows)out.push_back({r.db,int(r.item),int(r.forge),r.slot>=0?int(r.slot):-1,rolled_basic(r.props),r.binding==1});
    return out;
}
// Nhân vật như server truyền cho IsCanUsing: nhánh RoleData 45, cấp 5, phái (CoreStateView::joined_faction), giới tính 3; ngũ hành là ngũ hành của
// phái (KPlayer.m_Series = KFaction.GetSeries(faction), KPlayer.cs:97-103).
inline Wearer wearer(const ktmcore::session::World& w,const contracts::GameData& data,int faction){
    const auto& role=w.character.role;
    Wearer who{int(role.number(5)),faction,int(role.number(45)),0,int(role.number(3))};
    for(const auto& f:data.factions())if(f.id==who.faction)who.series=f.element;
    return who;
}
inline const contracts::FactionRoute* route(const std::vector<contracts::FactionDef>& factions,int faction,int sub){
    for(const auto& f:factions)if(f.id==faction)for(const auto& r:f.routes)if(r.id==sub)return &r;
    return nullptr;
}
// Cấp kỹ năng sống: RoleData 56 (Dictionary<int, LifeSkillPram>: 2 cấp), ktmcore cập nhật theo 50057.
inline std::map<int,int> life_skills(const ktmcore::session::World& w){
    std::map<int,int> out;
    for(const auto& [k,v]:w.character.role.fields)if(k==56)if(const auto* jobs=std::get_if<Object>(&v.data))
        for(const auto& [id,job]:*jobs)if(const auto* row=std::get_if<Object>(&job.data))out[id]=int(number(*row,2,1));
    return out;
}
inline geo::Position here(const ktmcore::session::World& w){
    return {float(w.character.role.number(13)),float(w.character.role.number(14))};
}
// Chỗ đặt NPC gần nhất trên map.
inline std::optional<geo::Position> spot(const contracts::GameData& data,int npc,int map,geo::Position from){
    std::optional<geo::Position> best;float d=std::numeric_limits<float>::max();
    for(const auto& n:data.npcs(npc))if(n.map==map&&n.npc==npc){
        const geo::Position p{float(n.at.x),float(n.at.y)};
        if(auto x=(p-from).length();x<d){best=p;d=x;}
    }
    return best;
}
// NPC đang đứng ở chỗ đặt (actor của server).
inline std::int64_t actor(const ktmcore::session::World& w,int npc,geo::Position at,float tolerance){
    std::int64_t out=-1;float best=std::numeric_limits<float>::max();
    const auto me=here(w);
    for(const auto& [id,e]:w.population.residents)if(e&&e->number(2)==npc){
        const geo::Position p{float(e->number(5)),float(e->number(6))};
        if(auto d=(me-p).length();d<best&&(at-p).length()<=tolerance){best=d;out=id;}
    }
    return out;
}

// Hội thoại NPC đang mở (gói 50005; 50030/50033 đóng).
// Lựa chọn Lua (NpcService::selections, ShopOffer::selections là id của AddSelection) đi trên dây với khóa âm: server
// ghi Selections[-id] (Lua_NPCDialog.cs:59) và nhận lại đúng khóa đó, như Mover, Builder, chính tuyến.
inline std::int64_t lua_choice(int selection){return -std::int64_t(selection);}
struct Menu {
    std::int64_t conversation=-1,actor=-1;
    int npc=-1;
    bool select_reward=false;
    std::map<std::int64_t,std::string> labels;
    std::uint64_t serial=0;
    contracts::SessionIdentity session;
};
struct Dialogs {
    std::optional<Menu> menu;
    std::uint64_t serial=0;
    void reset(){menu.reset();}
    void observe(int cmd,const ktmcore::session::WorldEvent& ev,const contracts::GameIo& io){
        if(cmd==50033||cmd==50030){menu.reset();++serial;}
        if(cmd!=50005||!ev.dialog_row||!io.view.server_state)return;
        ++serial;menu.reset();
        const auto& row=*ev.dialog_row;
        const auto who=number(row,2,0),id=number(row,1);
        const auto& residents=io.view.server_state->population.residents;
        auto it=residents.find(who);
        if(who<0||id<0||it==residents.end()||!it->second)return;
        const auto code=it->second->number(2);
        if(code<=0||code>INT32_MAX)return;
        Menu m;m.serial=serial;m.session=io.view.session;m.conversation=id;m.actor=who;m.npc=int(code);
        for(const auto& [key,value]:row)if(key==4)if(const auto* options=std::get_if<Object>(&value.data))
            for(const auto& [k,v]:*options)if(auto label=std::get_if<std::string>(&v.data))m.labels.emplace(k,*label);
        std::size_t rewards=0;
        if(const auto* list=purchase_detail::list(row,5))rewards=list->size();
        for(const auto& [key,value]:row)if(key==6)if(const auto* b=std::get_if<bool>(&value.data))m.select_reward=*b&&rewards>0;
        menu=std::move(m);
    }
    // Menu mới (sau serial) của đúng actor.
    [[nodiscard]] const Menu* fresh(std::uint64_t after,std::int64_t who,const contracts::SessionIdentity& s)const{
        if(!menu||menu->serial<=after||menu->actor!=who||menu->select_reward||!contracts::same_authority(menu->session,s))return nullptr;
        return &*menu;
    }
};

// GameServer ghi lại cả túi (237) 10 giây sau đăng nhập và khóa click 500 ms ngay sau đó: không thao tác vật phẩm
// trong lúc này (chép từ Buyer cũ).
struct BagGuard {
    static constexpr std::uint64_t guard_ms=7000,overdue_ms=12000,click_lock_ms=500;
    std::uint64_t bound_at=0,rewritten_at=0;
    bool rewritten=false;
    void bind(std::uint64_t now){bound_at=now?now:1;rewritten=false;rewritten_at=0;}
    void observe(int cmd,const ktmcore::session::WorldEvent& ev,std::uint64_t now){
        if(cmd==237&&ev.goods.reload){rewritten=true;rewritten_at=now;}
    }
    [[nodiscard]] bool ready(std::uint64_t now)const{
        const bool settled=rewritten||!bound_at||now<bound_at||now-bound_at<guard_ms||now-bound_at>=overdue_ms;
        const bool unlocked=!rewritten||(now>=rewritten_at&&now-rewritten_at>=click_lock_ms);
        return settled&&unlocked;
    }
};

// Mỗi con đếm sequence riêng, nên mã phải có tên con (owner): trùng mã thì nhật ký từ chối và việc đó hỏng.
inline std::string intent(const contracts::GameIo& io,const char* owner,std::uint64_t& sequence,const char* op){
    return std::string("eco-")+owner+"-"+std::to_string(io.view.session.lease_epoch)+"-"+
        std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence)+"-"+op;
}
} // namespace ktmbot::gameplay::economy::detail
