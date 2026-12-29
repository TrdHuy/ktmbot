#pragma once
// Khung test chung (chép trong từng module vì test của module không include module khác):
// GameData giả trong bộ nhớ, World của core, GameIo với nhật ký và gửi gói ghi lại.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace t {
namespace c=ktmbot::contracts;
namespace s=ktmcore::serialization;
using I=std::int64_t;
inline unsigned checks=0;
inline void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
struct Data final : c::GameData {
    std::string sha=std::string(64,'d');
    std::map<int,c::MapInfo> maps;std::vector<c::NpcSpot> npc_spots;std::vector<c::Gate> gate_list;
    std::vector<c::MonsterSpawn> monsters;std::optional<c::AttackSkill> attack=c::AttackSkill{1,200,0};
    std::map<int,c::QuestDef> quests;std::vector<int> chain;
    std::vector<c::NpcService> service_list;
    c::MapInfo& add_map(int id,int level=0){
        auto& m=maps[id];m.id=id;m.level=level;m.allow_attack=true;m.width=m.height=640;m.cols=m.rows=32;m.walkable.assign(32*32,1);return m;
    }
    // Tầm đuổi (KiemTheMobile#322): mặc định 600 như dữ liệu server; seeks đặt riêng từng mã, số âm là mã không có trong danh mục.
    std::map<int,int> seeks;
    std::optional<int> seek_range(int m)const override{
        const auto it=seeks.find(m);if(it==seeks.end())return 600;
        return it->second<0?std::nullopt:std::optional<int>(it->second);}
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{std::vector<c::NpcSpot> o;for(auto& n:npc_spots)if(n.npc==npc)o.push_back(n);return o;}
    const std::vector<c::Gate>& gates()const override{return gate_list;}
    std::vector<c::MonsterSpawn> spawns(int m)const override{std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.monster==m)o.push_back(x);return o;}
    const c::AttackSkill* basic_attack()const override{return attack?&*attack:nullptr;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return chain;}
    std::vector<c::NpcService> services(c::NpcServiceKind k)const override{
        std::vector<c::NpcService> o;for(auto& x:service_list)if(x.kind==k)o.push_back(x);return o;
    }
    std::vector<c::MonsterSpawn> map_spawns(int map)const override{
        std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.map==map)o.push_back(x);return o;
    }
};
struct World {
    ktmcore::session::Receiver receiver;
    s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<int> sent;
    std::vector<std::uint64_t> sent_at;
    std::vector<s::Bytes> bodies;                 // thân từng gói đã gửi, cùng thứ tự với sent
    std::vector<c::ProtocolOutcome> outcomes;     // mọi lần đóng ý định, kèm receipt và cờ đối chiếu
    std::vector<std::string> receipts;
    std::vector<bool> reconciled;
    unsigned started=0,confirmed=0,rejected=0,indeterminate=0;
    bool store_busy=false;                        // kho bận: start ném StoreBusy (KiemTheMobile#275)
    bool start_ok=true;                           // nhật ký nhận ý định hay không
    std::vector<std::string> befores;             // before_state của từng ý định đã nhận
    std::uint64_t now=1000;
    void bind(int map,int x,int y,s::List active={},I level=5,I faction=0){
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind({{1,{I(17)}},{4,{faction}},{5,{level}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},
            {16,{I(100)}},{17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(active)}},{28,{std::move(skills)}}});
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest&,const std::string& before){
            if(store_busy)throw c::StoreBusy("database is locked");
            if(!start_ok)return false;++started;befores.push_back(before);return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& text,bool again){
            outcomes.push_back(o);receipts.push_back(text);reconciled.push_back(again);
            if(o.phase==c::RequestPhase::confirmed)++confirmed;
            else if(o.phase==c::RequestPhase::rejected)++rejected;
            else if(o.phase==c::RequestPhase::indeterminate)++indeterminate;
            return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){
            sent.push_back(command);sent_at.push_back(now);bodies.emplace_back(body.begin(),body.end());return true;
        };
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(ktmbot::gameplay::Capability& cap,std::uint64_t step=600){
        now+=step;return with([&](c::GameIo& io){return cap.tick(io);});
    }
    void observe(ktmbot::gameplay::Capability& cap,int command,const ktmcore::session::WorldEvent& ev){
        with([&](c::GameIo& io){cap.observe({command,{}},ev,io);return 0;});
    }
};
// Cổng giả: ghi lại mục tiêu được giao, không gửi gói.
struct MockMover final : ktmbot::gameplay::Mover {
    std::vector<ktmbot::gameplay::MoveGoal> goals;bool accept=true;
    bool go(const ktmbot::gameplay::MoveGoal& g)override{if(accept)goals.push_back(g);return accept;}
    void cancel()override{}
    bool arrived()const override{return false;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,"mock"};}
};
// Nhịp click giả: luôn sẵn sàng, đếm số lần click.
struct MockClicks final : ktmbot::gameplay::ClickClock {
    unsigned notes=0;bool open=true;
    bool ready(std::uint64_t)const override{return open;}
    void note(std::uint64_t)override{++notes;}
};
} // namespace t
