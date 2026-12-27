#pragma once
// GameData giả cho test worker: cài contracts::GameData trong bộ nhớ, không đọc config server.
#include "../../libs/gametypes/src/contract/game_data.hpp"
#include <map>
#include <vector>

namespace ktmbot::tests {
class FakeGameData final : public contracts::GameData {
public:
    std::string sha=std::string(64,'d');
    std::map<int,contracts::MapInfo> maps;
    std::vector<contracts::NpcSpot> npc_spots;
    std::vector<contracts::Gate> gate_list;
    std::vector<contracts::MonsterSpawn> monsters;
    std::optional<contracts::AttackSkill> attack=contracts::AttackSkill{1,200,0};
    std::map<int,contracts::QuestDef> quests;
    std::vector<int> chain;                 // main_line(): thứ tự chính tuyến
    std::vector<contracts::ShopOffer> shop;  // offers(): mọi ưu đãi, lọc theo vật phẩm
    std::vector<contracts::RevivePoint> villages;   // revive_points(): NewbieVillages
    std::map<int,contracts::ItemDef> item_list;     // item(): vật phẩm (thuốc, thức ăn) của ca cần
    std::vector<contracts::FactionDef> faction_list;   // factions(), skill(): chiêu phái của ca cần
    std::map<int,contracts::SkillDef> skill_list;
    // Map 640x640, ô 20: 32x32 ô theo cột, mọi ô đi được.
    contracts::MapInfo& add_map(int id,int level=0,bool copy_scene=false,bool allow_attack=true){
        auto& m=maps[id];m.id=id;m.level=level;m.copy_scene=copy_scene;m.allow_attack=allow_attack;
        m.width=m.height=640;m.cols=m.rows=32;m.walkable.assign(32*32,1);return m;
    }
    const std::string& source_sha() const override { return sha; }
    const contracts::MapInfo* map(int id) const override { auto it=maps.find(id); return it==maps.end()?nullptr:&it->second; }
    std::vector<contracts::NpcSpot> npcs(int npc) const override {
        std::vector<contracts::NpcSpot> out;for(const auto& n:npc_spots)if(n.npc==npc)out.push_back(n);return out;
    }
    const std::vector<contracts::Gate>& gates() const override { return gate_list; }
    std::vector<contracts::MonsterSpawn> spawns(int monster) const override {
        std::vector<contracts::MonsterSpawn> out;for(const auto& s:monsters)if(s.monster==monster)out.push_back(s);return out;
    }
    const contracts::AttackSkill* basic_attack() const override { return attack?&*attack:nullptr; }
    std::vector<contracts::ShopOffer> offers(int item) const override {
        std::vector<contracts::ShopOffer> out;for(const auto& o:shop)if(o.item==item)out.push_back(o);return out;
    }
    const contracts::QuestDef* quest(int id) const override { auto it=quests.find(id); return it==quests.end()?nullptr:&it->second; }
    std::vector<int> main_line() const override { return chain; }
    std::vector<contracts::RevivePoint> revive_points() const override { return villages; }
    const contracts::ItemDef* item(int id) const override { auto it=item_list.find(id); return it==item_list.end()?nullptr:&it->second; }
    std::vector<contracts::FactionDef> factions() const override { return faction_list; }
    const contracts::SkillDef* skill(int id) const override { auto it=skill_list.find(id); return it==skill_list.end()?nullptr:&it->second; }
    std::vector<contracts::ItemDef> items() const override {
        std::vector<contracts::ItemDef> out;for(const auto& [id,i]:item_list)out.push_back(i);return out;
    }
};
} // namespace ktmbot::tests
