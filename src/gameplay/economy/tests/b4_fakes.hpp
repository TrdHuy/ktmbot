#pragma once
// Khung test hành vi B4 của economy: GameData giả có đủ hàm B4 (vật phẩm, cửa hàng, dịch vụ NPC, công thức), World
// của ktmcore với túi/ví/NPC đặt tay, GameIo ghi lại gói đã gửi (lệnh và nội dung), Mover và Buyer giả. Mã vật phẩm,
// NPC, map trong test chỉ là dữ liệu giả, không phải danh sách duyệt tay.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include "behavior_fixture.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace fake {
namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
inline unsigned checks=0;
inline void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
inline s::Value n(I v){return s::Value{v};}

struct Data final : c::GameData {
    std::string sha=std::string(64,'f');
    std::map<int,c::MapInfo> maps;std::vector<c::NpcSpot> spots;std::vector<c::Gate> gate_list;
    std::map<int,c::ItemDef> item_list;std::map<int,c::SkillDef> skill_list;std::vector<c::FactionDef> faction_list;
    std::vector<c::RecipeDef> recipe_list;std::vector<c::ShopOffer> offer_list;std::vector<c::NpcService> service_list;
    c::EquipValueTable table;
    c::MapInfo& add_map(int id,const char* type){
        auto& m=maps[id];m.id=id;m.type=type;m.allow_attack=true;m.width=m.height=640;m.cols=m.rows=32;m.walkable.assign(32*32,1);return m;
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{std::vector<c::NpcSpot> o;for(auto& x:spots)if(x.npc==npc)o.push_back(x);return o;}
    const std::vector<c::Gate>& gates()const override{return gate_list;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return nullptr;}
    std::vector<c::ShopOffer> offers(int item)const override{std::vector<c::ShopOffer> o;for(auto& x:offer_list)if(x.item==item)o.push_back(x);return o;}
    std::optional<c::FirmDef> firm_def;
    std::optional<c::FirmDef> firm()const override{return firm_def;}
    std::map<int,c::QuestDef> quest_list;   // chính tuyến theo thứ tự id
    const c::QuestDef* quest(int id)const override{auto it=quest_list.find(id);return it==quest_list.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{std::vector<int> o;for(auto& [id,q]:quest_list)o.push_back(id);return o;}
    std::vector<int> quests_of_kind(int kind)const override{std::vector<int> o;for(auto& [id,q]:quest_list)if(q.kind==kind)o.push_back(id);return o;}
    std::vector<c::FactionDef> factions()const override{return faction_list;}
    const c::SkillDef* skill(int id)const override{auto it=skill_list.find(id);return it==skill_list.end()?nullptr:&it->second;}
    std::vector<c::NpcService> services(c::NpcServiceKind kind)const override{
        std::vector<c::NpcService> o;for(auto& x:service_list)if(x.kind==kind)o.push_back(x);return o;
    }
    const c::ItemDef* item(int id)const override{auto it=item_list.find(id);return it==item_list.end()?nullptr:&it->second;}
    std::vector<c::ItemDef> items()const override{std::vector<c::ItemDef> o;for(auto& [id,i]:item_list)o.push_back(i);return o;}
    c::EquipValueTable equip_values()const override{return table;}
    std::vector<c::RecipeDef> recipes()const override{return recipe_list;}
    std::vector<c::LifeSkillDef> life_skill_list;
    std::vector<c::LifeSkillDef> life_skills()const override{return life_skill_list;}
};
inline c::ItemDef equip(int id,int detail,int category,int level,I value,std::vector<c::ItemRequirement> req={}){
    c::ItemDef i;i.id=id;i.genre=1;i.detail=detail;i.category=category;i.level=level;i.value=value;i.requirements=std::move(req);
    i.price=20;return i;
}
// Config hành vi của test: behavior.default.json + nhịp ngắn của test + extra (đối tượng JSON, không có ngoặc ngoài).
inline std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(std::string(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10)")+
                             (extra.empty()?"":","+extra)+"}");
}
// Gắn config cho Capability vừa tạo.
template<class T> T configured(T cap,const std::string& extra=""){cap->set_behavior_config(cfg(extra));return cap;}
// Một dòng GoodsData của túi.
inline s::Object goods(I db,I item,I count=1,I slot=-1,I forge=0,I binding=1){
    return {{1,n(db)},{2,n(item)},{3,n(slot)},{4,n(forge)},{6,s::Value{std::string("1900-01-01 12:00:00")}},{7,n(0)},
            {9,n(count)},{10,n(binding)},{11,n(db)}};
}
struct Frame { int command; std::string body; };
struct World {
    ktmcore::session::Receiver receiver;
    s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<Frame> sent;
    std::vector<std::string> started;   // before_state của từng ý định, dạng "<loại>;<before_state>;"
    std::vector<std::string> ids;       // mã của từng ý định; nhật ký thật từ chối mã đã dùng
    std::uint64_t now=1000;
    World(){
        receiver.context.active=true;
        schema=*s::build_schema({{"gift","int int int",{}},{"c2_g_lua_npcdialog","int int int gift %text",{}},
                                 {"equip_enhance","int *int int",{}}});
    }
    ktmcore::session::World& w(){return receiver.world;}
    // Nhân vật: phái, nhánh, giới tính, cấp, map, toạ độ, số ô túi, bạc khóa, bạc.
    void bind(int map,int x,int y,I level=12,I faction=0,I route=0,I sex=0,I bag=60,I bound=1000,I silver=0,s::Object life={}){
        receiver.world.bind({{1,n(17)},{3,n(sex)},{4,n(faction)},{5,n(level)},{12,n(map)},{13,n(x)},{14,n(y)},
            {16,n(100)},{17,n(100)},{25,n(bag)},{41,n(bound)},{7,n(silver)},{45,n(route)},{56,s::Value{std::move(life)}}});
    }
    void put(std::vector<s::Object> rows){check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi giả");}
    void npc(I actor,I code,int x,int y){
        receiver.world.population.residents[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{{2,n(code)},{5,n(x)},{6,n(y)}});
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string& before){started.push_back(r.capability_id+";"+before+";");ids.push_back(r.intent_id);return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){   // luật của Store
            check(o.phase==c::RequestPhase::indeterminate||(o.server_observed&&o.postcondition_verified&&!receipt.empty()&&
                (o.phase==c::RequestPhase::confirmed||o.phase==c::RequestPhase::rejected)),"Store không nhận cách đóng này: "+receipt);
            return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){sent.push_back({command,std::string(body.begin(),body.end())});return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(g::Capability& cap,std::uint64_t step=600){now+=step;return with([&](c::GameIo& io){return cap.tick(io);});}
    void observe(g::Capability& cap,int command,const ktmcore::session::WorldEvent& ev={},std::string body={}){
        with([&](c::GameIo& io){cap.observe({command,s::Bytes(body.begin(),body.end())},ev,io);return 0;});
    }
    // Server mở hội thoại NPC (50005) với các lựa chọn.
    void menu(g::Capability& cap,I actor,std::vector<I> choices){
        s::Object options;for(auto ch:choices)options.emplace_back(int(ch),s::Value{std::string("lựa chọn")});
        receiver.world.dialog.open({{5,actor,{}},{choices.begin(),choices.end()},{},false,{}});
        ktmcore::session::WorldEvent ev;ev.dialog_row=s::Object{{1,n(5)},{2,n(actor)},{4,s::Value{options}}};
        observe(cap,50005,ev);
    }
    // Server mở cửa hàng (50032).
    void shop(g::Capability& cap,I shop_id,I money,std::vector<std::pair<I,I>> rows,I discount=0){
        s::List list;for(auto [offer,item]:rows)list.push_back(s::Value{s::Object{{1,n(offer)},{2,n(item)}}});
        receiver.world.shop.open({{2,n(shop_id)},{3,s::Value{list}},{4,n(money)},{5,n(discount)}});
        observe(cap,50032);
    }
    // Ý định gần nhất của loại này có đủ các mảnh khóa=giá trị (bảng khóa trong economy/AGENTS.md).
    bool recorded(const std::string& operation,std::initializer_list<const char*> parts)const{
        for(auto it=started.rbegin();it!=started.rend();++it){
            if(!it->starts_with(operation+";"))continue;
            for(auto part:parts)if(it->find(";"+std::string(part)+";")==std::string::npos)return false;
            return true;
        }
        return false;
    }
    int count(int command)const{int k=0;for(auto& f:sent)if(f.command==command)++k;return k;}
};
struct Mover final : g::Mover {
    std::vector<g::MoveGoal> goals;bool accept=true;
    bool busy=false;int ticks=0;   // busy: còn chặng dở (ví dụ cổng chờ đăng nhập lại); ticks: số lần được tick
    bool go(const g::MoveGoal& goal)override{if(accept)goals.push_back(goal);return accept;}
    void cancel()override{}
    bool arrived()const override{return false;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo&)override{++ticks;return busy?c::TickResult::working:c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {busy,""};}
};
struct Buyer final : g::Buyer {
    std::vector<g::PurchaseGoal> goals;bool accept=true;c::TickResult next=c::TickResult::working;std::map<int,int> bag;
    bool buy(const g::PurchaseGoal& goal)override{if(accept)goals.push_back(goal);return accept;}
    int count_in_bag(int item)const override{auto it=bag.find(item);return it==bag.end()?0:it->second;}
    c::TickResult tick(c::GameIo&)override{return goals.empty()?c::TickResult::idle:next;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {next==c::TickResult::working,""};}
};
} // namespace fake
