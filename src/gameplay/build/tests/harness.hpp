#pragma once
#include <set>
// Khung test chung (chép trong từng module vì test của module không include module khác):
// GameData giả trong bộ nhớ, World của core, GameIo với nhật ký và gửi gói ghi lại.
#include "behavior_fixture.hpp"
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
    std::vector<c::FactionDef> faction_list;std::map<int,c::SkillDef> skill_list;std::vector<c::NpcService> joins;
    c::MapInfo& add_map(int id,int level=0){
        auto& m=maps[id];m.id=id;m.level=level;m.allow_attack=true;m.width=m.height=640;m.cols=m.rows=32;m.walkable.assign(32*32,1);return m;
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{std::vector<c::NpcSpot> o;for(auto& n:npc_spots)if(n.npc==npc)o.push_back(n);return o;}
    const std::vector<c::Gate>& gates()const override{return gate_list;}
    std::vector<c::MonsterSpawn> spawns(int m)const override{std::vector<c::MonsterSpawn> o;for(auto& x:monsters)if(x.monster==m)o.push_back(x);return o;}
    const c::AttackSkill* basic_attack()const override{return attack?&*attack:nullptr;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return chain;}
    std::vector<c::FactionDef> factions()const override{return faction_list;}
    const c::SkillDef* skill(int id)const override{auto it=skill_list.find(id);return it==skill_list.end()?nullptr:&it->second;}
    std::vector<c::NpcService> services(c::NpcServiceKind kind)const override{
        return kind==c::NpcServiceKind::join_faction?joins:std::vector<c::NpcService>{};
    }
};
// Config hành vi của test: behavior.default.json + nhịp ngắn của test + extra (cặp khóa JSON, không có ngoặc ngoài).
inline std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(std::string(R"({"decision_ms":500,"reply_ms":3000)")+(extra.empty()?"":","+extra)+"}");
}
struct World {
    ktmcore::session::Receiver receiver;
    s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<int> sent;
    std::vector<s::Bytes> bodies;
    std::vector<std::string> intents;
    std::vector<c::RequestPhase> outcomes;
    std::vector<std::string> refused;   // ý định nhật ký từ chối (journal=true)
    // journal=true: như nhật ký thật (store.hpp start_gameplay_intent), chỉ nhận một ý định chưa đóng mỗi bot.
    bool journal=false;std::set<std::string> open;
    bool store_busy=false;              // kho bận: start ném StoreBusy, chưa ghi gì (KiemTheMobile#275)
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
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){
            if(store_busy)throw c::StoreBusy("database is locked");
            if(journal&&!open.empty()){refused.push_back(r.capability_id);return false;}
            intents.push_back(r.capability_id);if(journal)open.insert(r.intent_id);return true;
        };
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){
            outcomes.push_back(o.phase);open.erase(o.request.intent_id);return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){sent.push_back(command);bodies.emplace_back(body.begin(),body.end());return true;};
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
    bool busy=false;int ticks=0;   // busy: Mover còn ý định dở (vd. chờ đối chiếu sau đăng nhập lại)
    c::TickResult tick(c::GameIo&)override{++ticks;return busy?c::TickResult::working:c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {busy,"mock"};}
};
// Nhịp click giả: luôn sẵn sàng, đếm số lần click.
struct MockClicks final : ktmbot::gameplay::ClickClock {
    unsigned notes=0;bool open=true;
    bool ready(std::uint64_t)const override{return open;}
    void note(std::uint64_t)override{++notes;}
};
} // namespace t
