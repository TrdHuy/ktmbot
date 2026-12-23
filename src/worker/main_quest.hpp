#pragma once
#include "../observability/trace.hpp"
#include "../gameplay/quest/item_objective.hpp"
#include "../gameplay/economy/quest_purchase.hpp"
#include "../gameplay/economy/food.hpp"
#include "../gameplay/quest/npc_approach.hpp"
#include "../gameplay/movement/map_route.hpp"
#include "../gameplay/combat/quest_hunt.hpp"
#include "qa_quest.hpp" // shared journal callback types; no QA quest logic is invoked
#include "../gameplay/build/attribute_session.hpp"
#include "recovery_session.hpp"
#include "recovery_exposure.hpp"
#include "loot_session.hpp"
#include "potion_session.hpp"
#include "movement_session.hpp"
#include "movement_policy.hpp"
#include "../session/protocol/wire_helpers.hpp"
#include "../../libs/gametypes/src/contract/behavior.hpp"
#include <openssl/sha.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <limits>
#include <algorithm>
#include <utility>
#include <bit>
#include <mutex>
#include <set>
#include "../../libs/gametypes/src/contract/game_data.hpp"

namespace ktmbot::worker {
namespace mq=gameplay::quest;
namespace ec=gameplay::economy;
namespace hc=gameplay::combat;
namespace gm=gameplay::movement;
namespace geo=ktmcore::gameplay;
// Lưới va chạm theo map, dựng lười từ contracts::GameData (architecture §7): config server có
// hàng trăm map nên chỉ dựng lưới của map bot thực sự cần. emplace/erase/operator[] cho phép test
// và lượt QA đặt lưới riêng; lưới đặt tay luôn thắng dữ liệu game.
class GridSet {
    std::shared_ptr<const contracts::GameData> data_;
    std::map<int,std::shared_ptr<const gm::Grid>> local_;
    std::set<int> erased_;
    mutable std::mutex lock_;
    mutable std::map<int,std::shared_ptr<const gm::Grid>> cache_;
    static int padded(int extent){return int(std::bit_ceil(unsigned((extent-1)/20+1)));}
public:
    GridSet()=default;
    explicit GridSet(std::shared_ptr<const contracts::GameData> data):data_(std::move(data)){}
    GridSet(const GridSet& o):data_(o.data_),local_(o.local_),erased_(o.erased_){}
    GridSet& operator=(const GridSet& o){if(this!=&o){data_=o.data_;local_=o.local_;erased_=o.erased_;std::lock_guard g(lock_);cache_.clear();}return *this;}
    // MapInfo đúng định dạng Obs.txt mà gm::Grid đọc được (ô 20, cạnh luỹ thừa 2, theo cột).
    static bool usable(const contracts::MapInfo& m){
        return m.cell==20&&m.width>0&&m.height>0&&m.width<=81920&&m.height<=81920&&
            m.cols==padded(m.width)&&m.rows==padded(m.height)&&m.walkable.size()==std::size_t(m.cols)*std::size_t(m.rows);
    }
    // Cùng luật với gm::Grid::walkable nhưng không cần dựng lưới.
    static bool walkable(const contracts::MapInfo& m,geo::Position p){
        if(!usable(m)||!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.y<0||p.x>=m.width||p.y>=m.height)return false;
        const int x=int(p.x/20),y=int(p.y/20);
        return x<m.cols-1&&y<m.rows-1&&m.walkable[std::size_t(x)*m.rows+y]==1;
    }
    const contracts::MapInfo* info(int map)const{
        if(!data_||erased_.contains(map))return nullptr;
        const auto* m=data_->map(map);return m&&usable(*m)?m:nullptr;
    }
    bool contains(int map)const{return local_.contains(map)||info(map);}
    bool walkable(int map,geo::Position p)const{
        if(auto it=local_.find(map);it!=local_.end())return it->second->walkable(p);
        const auto* m=info(map);return m&&walkable(*m,p);
    }
    std::shared_ptr<const gm::Grid> at(int map)const{
        if(auto it=local_.find(map);it!=local_.end())return it->second;
        const auto* m=info(map);
        if(!m)throw std::out_of_range("map lacks collision metadata");
        std::lock_guard g(lock_);
        auto& grid=cache_[map];
        if(!grid)grid=std::make_shared<const gm::Grid>(m->width,m->height,m->walkable);
        return grid;
    }
    std::size_t built()const{std::lock_guard g(lock_);return cache_.size();}
    void emplace(int map,std::shared_ptr<const gm::Grid> grid){erased_.erase(map);local_.emplace(map,std::move(grid));}
    std::shared_ptr<const gm::Grid>& operator[](int map){erased_.erase(map);return local_[map];}
    void erase(int map){local_.erase(map);erased_.insert(map);std::lock_guard g(lock_);cache_.erase(map);}
};

struct QuestResources {
    mq::Catalog tasks;
    struct Npc {int map,code;geo::Position point;};
    std::vector<Npc> npcs; // NPC đặt tay (test); NPC của server lấy qua spots() từ GameData
    std::shared_ptr<const contracts::GameData> game;
    GridSet grids;
    gm::MoveLimits limits;
    std::vector<gm::MapGate> gates;
    struct HuntResource {hc::BasicAttackRule rule;std::vector<geo::Position> spawns;std::string source_sha;};
    std::map<std::pair<int,int>,HuntResource> hunts;
    std::map<std::pair<int,int>,mq::ItemUseRule> item_rules;
    std::map<std::tuple<int,int,int>,ec::QuestShopRule> shop_rules;
    std::vector<ec::QuestShopRule> food_shops; // reviewed tavern offers for restocking food
    std::string config_sha; // SHA-256 thật của SystemTasks.xml đang đọc, chỉ để ghi bằng chứng
    int search_limit=0;
    unsigned max_completed=0; // 0 = không giới hạn; giới hạn chỉ dùng cho lượt QA
    std::optional<AttributePolicy> attribute_policy;
    std::optional<ec::FoodPolicy> food_policy;
    std::optional<hc::PotionPolicy> potion_policy;
    std::optional<gameplay::loot::LootPolicy> loot_policy;
    std::optional<gm::RecoveryPolicy> recovery_policy;
    std::optional<RecoveryExposurePolicy> qa_recovery_exposure;
    std::optional<MovementPolicy> movement_policy;
    std::optional<QaMovementCancelPolicy> qa_movement_cancel;
    unsigned npc_probes=0;float npc_probe_radius=0;
    unsigned hunt_reject_limit=0; // explicit policy; absent => fail closed
    std::uint64_t decision_ms=0,move_wait_ms=0,reply_ms=0;
    static std::string read(const std::filesystem::path& p,std::size_t max){
        if(std::filesystem::file_size(p)>max)throw std::runtime_error("quest resource exceeds budget");
        std::ifstream file(p,std::ios::binary);
        if(!file)throw std::runtime_error("quest resource missing");
        return {std::istreambuf_iterator<char>(file),{}};
    }
    static std::string hash(std::string_view s){
        unsigned char digest[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),digest);
        std::ostringstream out;out<<std::hex<<std::setfill('0');
        for(auto b:digest)out<<std::setw(2)<<unsigned(b);
        return out.str();
    }
    // Cổng đi được từ dữ liệu game: bỏ cổng sang phụ bản, cổng về chính map, cổng có điểm ra không
    // đi được; approach là điểm đi được gần tâm cổng nhất, nằm sâu trong bán kính một khoảng tolerance.
    static std::vector<gm::MapGate> gates_from(const contracts::GameData& game,const GridSet& grids,float tolerance){
        std::vector<gm::MapGate> out;std::set<std::pair<int,int>> ids;
        for(const auto& g:game.gates()){
            const auto* from=grids.info(g.from_map);const auto* to=grids.info(g.to_map);
            if(!from||!to||to->copy_scene||g.from_map==g.to_map||g.radius<=tolerance)continue;
            if(!GridSet::walkable(*to,{float(g.arrive.x),float(g.arrive.y)}))continue;
            const geo::Position centre{float(g.at.x),float(g.at.y)};
            std::optional<geo::Position> best;float distance=std::numeric_limits<float>::max();
            auto consider=[&](geo::Position p){
                const auto d=(p-centre).length();
                if(d+tolerance<g.radius&&d<distance&&GridSet::walkable(*from,p)){best=p;distance=d;}
            };
            consider(centre);
            for(int dx=-g.radius;dx<=g.radius;dx+=20)for(int dy=-g.radius;dy<=g.radius;dy+=20)
                consider({float(g.at.x+dx),float(g.at.y+dy)});
            if(!best||!ids.emplace(g.from_map,g.code).second)continue;
            gm::MapGate edge;edge.from=g.from_map;edge.min_level=std::max(0,to->level);
            edge.gate.id=g.code;edge.gate.destination=g.to_map;edge.gate.position=centre;
            edge.gate.exit={g.arrive.x,g.arrive.y};edge.gate.radius=g.radius;edge.approach=*best;
            // Cùng điều kiện với gm::MapGate::valid nhưng xét trên MapInfo để khỏi dựng lưới mọi map.
            if(g.code>=0&&g.from_map>0&&g.to_map>0)out.push_back(std::move(edge));
        }
        return out;
    }
    // Mọi quái thường trên map cho đánh mà nhiệm vụ nào đó cần (TargetType 1/2), đòn đánh thường từ SkillData.
    static std::map<std::pair<int,int>,HuntResource> hunts_from(const contracts::GameData& game,const GridSet& grids,const mq::Catalog& tasks){
        std::map<std::pair<int,int>,HuntResource> out;
        const auto* attack=game.basic_attack();
        if(!attack)return out;
        std::set<int> monsters;
        for(const auto& [id,t]:tasks.all())if((t.target_type==1||t.target_type==2)&&t.target_npc>0)monsters.insert(t.target_npc);
        for(int monster:monsters)for(const auto& s:game.spawns(monster)){
            const auto* m=grids.info(s.map);
            if(!m||!s.ordinary||!m->allow_attack||s.monster!=monster)continue;
            HuntResource h{{s.map,attack->id,monster,attack->range,attack->min_level},{},game.source_sha()};
            if(!h.rule.valid())continue;
            for(const auto& a:s.areas){
                const geo::Position p{float(a.at.x),float(a.at.y)};
                if(GridSet::walkable(*m,p)&&std::find(h.spawns.begin(),h.spawns.end(),p)==h.spawns.end())h.spawns.push_back(p);
            }
            if(!h.spawns.empty())out.emplace(std::pair{s.map,monster},std::move(h));
        }
        return out;
    }
    // policy.txt chỉ còn giới hạn lối chơi:
    //   decision_ms move_wait_ms reply_ms search_limit max_waypoints origin_tolerance arrival_tolerance [max_completed]
    // Dữ liệu game (map, NPC, cổng, quái, đòn đánh) lấy từ game; tasks_xml là SystemTasks.xml của server.
    static std::shared_ptr<const QuestResources> load(const std::filesystem::path& dir,
                                                      std::shared_ptr<const contracts::GameData> game,
                                                      const std::filesystem::path& tasks_xml){
        if(!game)throw std::runtime_error("main quest requires loaded game data");
        auto r=std::make_shared<QuestResources>();
        r->game=game;r->grids=GridSet(game);
        std::istringstream cfg(read(dir/"policy.txt",4096));
        std::string extra;
        if(!(cfg>>r->decision_ms>>r->move_wait_ms>>r->reply_ms
            >>r->search_limit>>r->limits.max_waypoints>>r->limits.origin_tolerance>>r->limits.arrival_tolerance))
            throw std::runtime_error("invalid bounded quest policy");
        if(!(cfg>>r->max_completed)){
            if(!cfg.eof())throw std::runtime_error("invalid bounded quest policy");
            r->max_completed=0;
        }
        cfg.clear();
        if((cfg>>extra)||r->decision_ms<500||r->decision_ms>60000||
            r->move_wait_ms<1000||r->move_wait_ms>120000||r->reply_ms<1000||r->reply_ms>60000||
            r->search_limit<=0||r->search_limit>200000||!r->limits.valid()||r->limits.max_waypoints>128||
            r->max_completed>1000)
            throw std::runtime_error("invalid bounded quest policy");
        const auto xml=read(tasks_xml,16*1024*1024);
        r->config_sha=hash(xml);
        std::string err;auto tasks=mq::Catalog::load(xml,r->config_sha,err);
        if(!tasks)throw std::runtime_error("invalid quest XML: "+err);
        r->tasks=std::move(*tasks);
        r->gates=gates_from(*game,r->grids,r->limits.arrival_tolerance);
        r->hunts=hunts_from(*game,r->grids,r->tasks);
        if(std::filesystem::exists(dir/"item-use.txt")){
            const auto data=read(dir/"item-use.txt",1024*1024);
            std::ifstream hash_file(dir/"item-use.sha256");std::string digest,extra;
            if(!(hash_file>>digest)||(hash_file>>extra)||hash(data)!=digest)throw std::runtime_error("item use policy SHA mismatch");
            std::istringstream rules(data);mq::ItemUseRule rule;
            while(rules>>rule.map>>rule.item>>rule.min_level>>rule.choice>>rule.script_sha>>std::quoted(rule.choice_label)){
                if(!rule.valid()||!r->grids.contains(rule.map)||r->item_rules.size()>=1024||
                   !r->item_rules.emplace(std::pair{rule.map,rule.item},rule).second)throw std::runtime_error("invalid item use rule");
            }
            if(!rules.eof()||r->item_rules.empty())throw std::runtime_error("invalid item use index");
        }
        if(std::filesystem::exists(dir/"quest-shop.txt")){
            const auto data=read(dir/"quest-shop.txt",1024*1024);
            std::ifstream hash_file(dir/"quest-shop.sha256");std::string digest,extra;
            if(!(hash_file>>digest)||(hash_file>>extra)||hash(data)!=digest)throw std::runtime_error("quest shop policy SHA mismatch");
            std::istringstream rules(data);ec::QuestShopRule rule;
            while(rules>>rule.map>>rule.npc>>rule.item>>rule.offer>>rule.tab>>rule.choice>>rule.price>>rule.max_spend>>rule.config_sha>>std::quoted(rule.choice_label)){
                if(!rule.valid()||!r->grids.contains(rule.map)||r->shop_rules.size()>=1024||
                   !r->shop_rules.emplace(std::tuple{rule.map,rule.npc,rule.item},rule).second)throw std::runtime_error("invalid quest shop rule");
            }
            if(!rules.eof()||r->shop_rules.empty())throw std::runtime_error("invalid quest shop index");
        }
        if(std::filesystem::exists(dir/"food-shop.txt")){
            const auto data=read(dir/"food-shop.txt",1024*1024);
            std::ifstream hash_file(dir/"food-shop.sha256");std::string digest;
            if(!(hash_file>>digest)||(hash_file>>extra)||hash(data)!=digest)throw std::runtime_error("food shop policy SHA mismatch");
            std::istringstream rules(data);ec::QuestShopRule rule;
            while(rules>>rule.map>>rule.npc>>rule.item>>rule.offer>>rule.tab>>rule.choice>>rule.price>>rule.max_spend>>rule.currency>>rule.config_sha>>std::quoted(rule.choice_label)){
                if(!rule.valid()||!r->grids.contains(rule.map)||r->food_shops.size()>=64)throw std::runtime_error("invalid food shop rule");
                for(const auto& o:r->food_shops)if(o.map==rule.map&&o.npc==rule.npc&&o.item==rule.item&&o.currency==rule.currency)
                    throw std::runtime_error("duplicate food shop rule");
                r->food_shops.push_back(rule);
            }
            if(!rules.eof()||r->food_shops.empty())throw std::runtime_error("invalid food shop index");
        }
        if(std::filesystem::exists(dir/"npc-probe.txt")){
            std::ifstream probe(dir/"npc-probe.txt");
            if(!(probe>>r->npc_probes>>r->npc_probe_radius)||(probe>>extra)||r->npc_probes==0||r->npc_probes>8||
               !std::isfinite(r->npc_probe_radius)||r->npc_probe_radius<=r->limits.arrival_tolerance*2||r->npc_probe_radius>1000)
                throw std::runtime_error("invalid NPC probe policy");
        }
        if(std::filesystem::exists(dir/"hunt-policy.txt")){
            std::ifstream policy(dir/"hunt-policy.txt");
            if(!(policy>>r->hunt_reject_limit)||(policy>>extra)||r->hunt_reject_limit>64)
                throw std::runtime_error("invalid hunt rejection policy");
        }
        if(std::filesystem::exists(dir/"hunt-food.txt")){
            const auto data=read(dir/"hunt-food.txt",1024*1024);
            std::ifstream hash_file(dir/"hunt-food.sha256");std::string digest;
            if(!(hash_file>>digest)||(hash_file>>extra)||hash(data)!=digest)throw std::runtime_error("food policy SHA mismatch");
            r->food_policy=ec::FoodPolicy::parse(data);
            if(!r->food_policy)throw std::runtime_error("invalid reviewed food item/buff/map policy");
        }
        if(std::filesystem::exists(dir/"combat-potions.txt")){
            const auto data=read(dir/"combat-potions.txt",1024*1024);
            std::ifstream hash_file(dir/"combat-potions.sha256");std::string digest;
            if(!(hash_file>>digest)||(hash_file>>extra)||hash(data)!=digest)
                throw std::runtime_error("potion policy SHA mismatch");
            r->potion_policy=hc::PotionPolicy::parse(data);
            if(!r->potion_policy)throw std::runtime_error("invalid reviewed potion policy");
            for(const auto& [map,item]:r->potion_policy->permissions)
                if(!r->grids.contains(map))throw std::runtime_error("potion map lacks collision metadata");
        }
        if(std::filesystem::exists(dir/"hunt-recovery.txt")){
            const auto data=read(dir/"hunt-recovery.txt",1024*1024);
            std::ifstream hash_file(dir/"hunt-recovery.sha256");std::string digest;
            if(!(hash_file>>digest)||(hash_file>>extra)||hash(data)!=digest)throw std::runtime_error("recovery policy SHA mismatch");
            r->recovery_policy=gm::RecoveryPolicy::parse(data);
            if(!r->recovery_policy)throw std::runtime_error("invalid reviewed ordinary recovery policy");
            for(const auto& [from,rule]:r->recovery_policy->towns)
                if(!r->grids.contains(int(from))||!r->grids.contains(int(rule.to_map))||
                   !r->grids.at(int(rule.to_map))->walkable({float(rule.x),float(rule.y)}))
                    throw std::runtime_error("recovery destination lacks reviewed collision metadata");
            for(const auto& [map,rule]:r->recovery_policy->sits)
                if(!r->grids.contains(int(map)))throw std::runtime_error("sitting map lacks reviewed collision metadata");
        }
        if(std::filesystem::exists(dir/"ground-loot.txt")){
            const auto data=read(dir/"ground-loot.txt",1024*1024);
            std::ifstream hash_file(dir/"ground-loot.sha256");std::string digest;
            if(!(hash_file>>digest)||(hash_file>>extra)||hash(data)!=digest)
                throw std::runtime_error("ground-loot policy SHA mismatch");
            r->loot_policy=gameplay::loot::LootPolicy::parse(data);
            if(!r->loot_policy)throw std::runtime_error("invalid reviewed ground-loot policy");
            for(const auto& [map,item]:r->loot_policy->permissions)
                if(!r->grids.contains(map))throw std::runtime_error("ground-loot map lacks collision metadata");
        }
        if(std::filesystem::exists(dir/"attribute-policy.txt"))r->attribute_policy=AttributePolicy::load(dir/"attribute-policy.txt");
        if(std::filesystem::exists(dir/"qa-recovery-exposure.txt")){
            r->qa_recovery_exposure=RecoveryExposurePolicy::parse(read(dir/"qa-recovery-exposure.txt",64));
            if(!r->qa_recovery_exposure||!r->recovery_policy)
                throw std::runtime_error("QA recovery exposure requires bounded timeout and reviewed recovery policy");
        }
        if(std::filesystem::exists(dir/"movement-recovery.txt")){
            r->movement_policy=MovementPolicy::parse(read(dir/"movement-recovery.txt",256));
            if(!r->movement_policy||r->limits.arrival_tolerance>double(UINT32_MAX)||
               std::floor(r->limits.arrival_tolerance)!=r->limits.arrival_tolerance)
                throw std::runtime_error("invalid bounded movement recovery policy or integral arrival tolerance");
        }
        if(std::filesystem::exists(dir/"qa-movement-cancel.txt")){
            r->qa_movement_cancel=QaMovementCancelPolicy::parse(read(dir/"qa-movement-cancel.txt",128));
            if(!r->qa_movement_cancel||!r->movement_policy)
                throw std::runtime_error("QA movement cancellation requires explicit bounded movement recovery policy");
        }
        return r;
    }
    // NPC đặt tay cộng NPC của server (GameData), chỉ giữ điểm đi được trên map có lưới.
    std::vector<Npc> spots(int code)const{
        std::vector<Npc> out;
        for(const auto& n:npcs)if(n.code==code)out.push_back(n);
        if(game&&code>0)for(const auto& n:game->npcs(code)){
            const geo::Position p{float(n.at.x),float(n.at.y)};
            if(n.npc==code&&grids.contains(n.map)&&grids.walkable(n.map,p))out.push_back({n.map,code,p});
        }
        return out;
    }
    std::optional<geo::Position> landmark(int map,int code,geo::Position here)const{
        std::optional<geo::Position> best;
        float distance=std::numeric_limits<float>::max();
        for(const auto& n:spots(code))if(n.map==map){
            auto d=(n.point-here).length();if(d<distance){best=n.point;distance=d;}
        }
        return best;
    }
    const gm::MapGate* hunt_gate(int map,int level,const mq::Task& task,geo::Position here)const{
        std::vector<geo::MapId> goals;
        for(const auto& [key,hunt]:hunts)
            if(key.second==task.target_npc&&key.first!=map&&hunt.rule.valid()&&
               hunt.rule.map==key.first&&hunt.rule.monster==key.second&&level>=hunt.rule.min_level&&
               !hunt.spawns.empty()&&grids.contains(key.first)&&
               (task.target_map<=0||task.target_map==key.first))goals.push_back(key.first);
        return gm::next_map_gate(gates,map,level,goals,here);
    }
    // Nhận nhiệm vụ đánh quái khi quái có ở map hiện tại hoặc tới được map có quái qua cổng đủ cấp.
    bool can_hunt(int map,int level,const mq::Task& task,geo::Position here)const{
        if(task.target_map>0&&task.target_map!=map&&!grids.contains(task.target_map))return false;
        if(auto it=hunts.find({map,task.target_npc});it!=hunts.end()&&(task.target_map<=0||task.target_map==map))return true;
        return hunt_gate(map,level,task,here)!=nullptr;
    }
};

// General mainline driver: chooses tasks and NPCs from read-only source plus
// observed active/history/menu data, never QA task IDs or synthetic progress.
// Current dispatch scope is same-map talk/quiz, reviewed use-item and shop scripts and transfer with fixed rewards; other
// targets deliberately block. Reconnect for movement is a conservative
// position-proof fallback, not the final high-throughput movement design.
class MainQuest {
    enum class Kind { move,portal,open,offer,accept,turnin,complete,answer,use_item,shop_open,shop_select,buy_item,hunt_cast,hunt_food };
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind;
        int task=0,map=0,npc=0,progress=0;
        std::int64_t actor=-1,db=0;
        std::uint64_t serial=0;
        geo::Position target{};
        std::int64_t gain=0,silver=0,bound=0;
        std::map<int,std::int64_t> items;
        bool reloading=false;
        std::optional<mq::UseObjective> use;
        std::optional<ec::QuestPurchase> buy;
        std::optional<ec::QuestShopRule> shop;
        bool tab_received=false;
        bool supply=false; // restock errand, not a quest objective
        std::optional<hc::CastCommand> attack;
        std::optional<ec::FoodUse> food;
        hc::HuntReceipt hit;
        std::optional<gm::MapGate> gate;
        bool portal_reply=false,portal_entered=false,portal_invalid=false;
        std::uint64_t confirm_after=0;
    };
    contracts::Behavior behavior_;
    bool active_=true;
    struct Supply {ec::QuestShopRule rule;std::int64_t required=0,held=0;};
    std::string supply_note_;
    // Restock food for an accepted hunt when fewer usable portions remain than
    // the bot's minimum. Only a reviewed tavern rule for a reviewed food is used.
    std::optional<Supply> supply_need(const QuestResources& cfg,const ktmcore::session::World& world,
                                      const mq::Task& t,const mq::Active* active){
        auto quiet=[&](std::string why){if(why!=supply_note_){supply_note_=why;if(!why.empty())std::cout<<"main-supply=SKIP reason="<<why<<"\n"<<std::flush;}return std::nullopt;};
        if(!behavior_.food_buy||!cfg.food_policy||!active||(t.target_type!=1&&t.target_type!=2)||mq::ready(t,*active))return quiet("");
        const auto& role=world.character.role;const auto level=role.number(5);
        std::int64_t usable=0;
        for(const auto& row:world.goods.storage.rows(0)){
            const auto id=ktmbot::gameplay::economy::purchase_detail::number(row,2),count=ktmbot::gameplay::economy::purchase_detail::number(row,9);
            const auto site=ktmbot::gameplay::economy::purchase_detail::number(row,7);
            auto food=cfg.food_policy->items.find(int(id));
            if(site==0&&count>0&&food!=cfg.food_policy->items.end()&&level>=food->second.min_level)usable+=count;
        }
        if(usable>=behavior_.food_min)return quiet("");
        // Highest food the level allows; bound silver first, then silver if the bot allows it.
        int best_level=-1;
        for(const auto& rule:cfg.food_shops){
            auto food=cfg.food_policy->items.find(rule.item);
            if(food!=cfg.food_policy->items.end()&&level>=food->second.min_level)best_level=std::max(best_level,food->second.min_level);
        }
        if(best_level<0)return quiet("no reviewed tavern offer for a usable food");
        const std::int64_t batch=behavior_.food_batch;
        const ec::QuestShopRule* best=nullptr;
        for(int currency:{0,1}){
            if(currency==1&&!behavior_.food_silver)break;
            const auto balance=role.number(currency==0?41:7);
            for(const auto& rule:cfg.food_shops)
                if(rule.currency==currency&&cfg.food_policy->items.at(rule.item).min_level==best_level&&balance>=batch*rule.price){best=&rule;break;}
            if(best)break;
        }
        if(!best)return quiet(std::string("not enough ")+(behavior_.food_silver?"bound silver or silver":"bound silver")+" for "+std::to_string(batch)+" food");
        std::int64_t held=0;
        for(const auto& row:world.goods.storage.rows(0))
            if(ktmbot::gameplay::economy::purchase_detail::number(row,2)==best->item&&ktmbot::gameplay::economy::purchase_detail::number(row,7)==0)
                held+=ktmbot::gameplay::economy::purchase_detail::number(row,9);
        const std::int64_t cost=batch*best->price;
        auto rule=*best;rule.max_spend=std::max<std::int64_t>(rule.max_spend,cost);
        quiet("");
        return Supply{rule,held+batch,held};
    }
    mq::Observed observed_;
    hc::HuntCooldown hunt_cooldown_;
    hc::HuntTarget hunt_target_;
    std::uint64_t traced_menu_=0;
    ec::FoodPlanner food_planner_;
    std::uint64_t hunt_wait_until_=0;
    unsigned hunt_attempts_=0,hunt_rejections_=0;
    int hunt_task_=0;
    AttributeSession attributes_;
    RecoverySession recovery_;
    RecoveryExposure recovery_exposure_;
    LootSession loot_;
    // GameServer rewrites the whole bag (237) once, 10 s after every login
    // (KTLogic ExpCallAddDelay). An item action spanning that rewrite has no exact
    // before/after proof, so none is admitted shortly before it is due.
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000;
    std::uint64_t bag_bound_at_=0;
    bool bag_rewritten_=false;
    // The same rewrite stamps LastClickDialog, so the server silently drops every
    // item use and NPC click for ItemClickDelay/DialogClickDelay (500 ms) after it.
    static constexpr std::uint64_t bag_rewrite_click_lock_ms=500;
    std::uint64_t bag_rewritten_at_=0;
    bool click_lock_over(std::uint64_t now)const{
        return !bag_rewritten_||(now>=bag_rewritten_at_&&now-bag_rewritten_at_>=bag_rewrite_click_lock_ms);
    }
    bool bag_settled(std::uint64_t now)const{
        return bag_rewritten_||!bag_bound_at_||now<bag_bound_at_||now-bag_bound_at_<bag_rewrite_guard_ms||
            now-bag_bound_at_>=bag_rewrite_overdue_ms;
    }
    PotionSession potion_;
    struct PotionContext {
        hc::PotionPolicy policy;
        contracts::ProtocolRequest request;
        int task=0,map=0,progress=0;
        std::int64_t task_db=0;
        std::uint64_t started_at=0;
    };
    std::optional<PotionContext> potion_context_;
    // Retained across ordinary bind/reconnect. The source item-click floor
    // covers food, potions and reviewed quest-item uses in this parent.
    std::uint64_t item_click_at_=0,item_click_not_before_=0;
    unsigned loot_approaches_=0;
    struct MoveContext {
        MovementPolicy policy;
        std::vector<std::tuple<int,int,std::int64_t>> active_tasks;
        bool completed=false;
        std::string purpose;
        std::uint64_t window_ms=0,retry_at=0;
        contracts::SessionIdentity reloaded_authority;
        geo::Position reloaded_origin{};
    };
    std::optional<MovementSession> movement_;
    std::optional<MoveContext> movement_context_;
    std::optional<contracts::ProtocolRequest> qa_cancel_request_;
    std::optional<QaMovementCancelPolicy> qa_cancel_policy_;
    std::uint64_t qa_cancel_at_=0;
    int qa_cancel_task_=0,qa_cancel_map_=0;
    bool qa_cancel_requested_=false,qa_cancel_reconciled_=false,qa_cancel_failed_=false;
    const mq::Catalog* recovery_catalog_=nullptr; // immutable resources owned by AsyncBot configuration
    std::optional<Pending> pending_;
    std::optional<std::tuple<int,int,std::uint64_t>> verified_shop_;
    std::uint64_t next_=0,sequence_=0;
    unsigned completed_=0;
    bool failed_=false,done_=false,final_reload_=false;
    int final_task_=0;
    std::int64_t final_level_=0,final_xp_=0;
    std::uint64_t final_generation_=0;
    std::string last_reason_;
    int probe_task_=0,probe_map_=0,probe_npc_=0;
    std::size_t probe_next_=0;
    std::uint64_t probe_after_=0;
    std::optional<geo::Position> probe_point_;
    void block(std::string why){
        if(why!=last_reason_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_reason_=std::move(why);}
    }
    void fail(const std::string& why){failed_=true;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    static const char* label(Kind k){
        switch(k){case Kind::move:return "move";case Kind::portal:return "portal";case Kind::open:return "open";case Kind::offer:return "offer";
            case Kind::accept:return "accept";case Kind::turnin:return "turnin";case Kind::complete:return "complete";case Kind::answer:return "answer";case Kind::use_item:return "use-item";
            case Kind::shop_open:return "shop-open";case Kind::shop_select:return "shop-select";case Kind::buy_item:return "buy-item";case Kind::hunt_cast:return "hunt-cast";case Kind::hunt_food:return "hunt-food";}
        return "invalid";
    }
    static bool same_role(const contracts::SessionIdentity& a,const contracts::SessionIdentity& b){
        return a.bot_id==b.bot_id&&a.world_id==b.world_id&&a.role_id==b.role_id&&a.lease_epoch==b.lease_epoch;
    }
    bool unresolved(const QaFinishIntent& finish,std::string reason="mainline lost receipt; no replay"){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},
                      pending_->request.session,reason,false);
    }
    static std::optional<std::uint64_t> move_deadline(std::uint64_t now,std::uint64_t wait,std::uint64_t reload){
        if(!now||!wait||!reload||now>UINT64_MAX-wait||now+wait>UINT64_MAX-reload)return {};
        return now+wait+reload;
    }
    auto movement_tasks()const{
        std::vector<std::tuple<int,int,std::int64_t>> out;
        for(const auto& [id,task]:observed_.active_tasks())out.emplace_back(id,task.progress,task.db_id);
        return out;
    }
    bool movement_context_matches(const contracts::CoreStateView& view)const{
        return pending_&&pending_->kind==Kind::move&&movement_context_&&view.fresh_for(view.session)&&
            observed_.valid_for(view.session)&&view.server_state->character.role.number(12)==pending_->map&&
            observed_.completed(pending_->task)==movement_context_->completed&&
            movement_tasks()==movement_context_->active_tasks;
    }
    QaStartIntent movement_start(const QaStartIntent& start,std::uint64_t now){
        return [this,start,now](const contracts::ProtocolRequest& request,const std::string& before){
            if(!start||!pending_||!movement_context_)return false;
            return start(request,"task="+std::to_string(pending_->task)+";task-db="+std::to_string(pending_->db)+
                ";progress="+std::to_string(pending_->progress)+";completed="+std::to_string(movement_context_->completed)+
                ";purpose="+movement_context_->purpose+";started-ms="+std::to_string(now)+
                ";deadline-ms="+std::to_string(request.deadline_monotonic_ms)+";"+before);
        };
    }
    QaFinishIntent movement_finish(const QaFinishIntent& finish,std::uint64_t now){
        return [this,finish,now](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& authority,
                                const std::string& receipt,bool reconciled){
            if(!finish||!pending_)return false;
            const auto evidence=reconciled?"server move task="+std::to_string(pending_->task)+
                ";confirmed-ms="+std::to_string(now)+";"+receipt:receipt;
            return finish(outcome,authority,evidence,reconciled);
        };
    }
    static QaFinishIntent loot_finish(const QaFinishIntent& finish,std::uint64_t now){
        return [finish,now](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& authority,
                           const std::string& receipt,bool reconciled){
            constexpr std::string_view prefix="server ground-loot ";
            if(!finish)return false;
            if(outcome.phase==contracts::RequestPhase::confirmed){
                if(!receipt.starts_with(prefix))return false;
                return finish(outcome,authority,std::string(prefix)+"confirmed-ms="+std::to_string(now)+";"+
                    receipt.substr(prefix.size()),reconciled);
            }
            return finish(outcome,authority,receipt,reconciled);
        };
    }
    static bool same_potion_policy(const hc::PotionPolicy& a,const hc::PotionPolicy& b){
        // Thresholds may change live (bot behavior); they only gate new uses.
        if(a.ids!=b.ids||a.max_uses!=b.max_uses||a.reply_ms!=b.reply_ms||
           a.excluded_buffs!=b.excluded_buffs||a.permissions!=b.permissions||a.items.size()!=b.items.size())return false;
        for(const auto& [id,x]:a.items){
            const auto it=b.items.find(id);if(it==b.items.end())return false;const auto& y=it->second;
            if(std::tie(x.item,x.resource,x.buff,x.min_level,x.per_tick,x.duration_ms,x.item_click_ms,x.source_sha)!=
               std::tie(y.item,y.resource,y.buff,y.min_level,y.per_tick,y.duration_ms,y.item_click_ms,y.source_sha))return false;
        }
        return true;
    }
    static std::uint64_t item_click_floor(const QuestResources& cfg){
        std::uint64_t gap=0;
        if(cfg.potion_policy)for(const auto& [id,rule]:cfg.potion_policy->items)gap=std::max(gap,rule.item_click_ms);
        return gap;
    }
    bool item_click_ready(const QuestResources& cfg,std::uint64_t now)const{
        if(!click_lock_over(now))return false;
        const auto gap=item_click_floor(cfg);
        return !gap||(now&&now>=item_click_at_&&now>=item_click_not_before_&&now<=UINT64_MAX-gap);
    }
    bool note_item_click(const QuestResources& cfg,std::uint64_t now){
        const auto gap=item_click_floor(cfg);if(!gap)return true;
        if(!now||now<item_click_at_||now>UINT64_MAX-gap)return false;
        item_click_at_=now;item_click_not_before_=std::max(item_click_not_before_,now+gap);return true;
    }
    bool send_item(const QuestResources& cfg,std::uint64_t now,int command,std::span<const std::uint8_t> body,
                   const ktmcore::session::Send& send){
        // Reserve before the send attempt. An uncertain send cannot reopen
        // the shared item-click slot. Confirmed effects extend it once more.
        return command==160&&send&&item_click_ready(cfg,now)&&note_item_click(cfg,now)&&send(command,body);
    }
    static QaFinishIntent potion_finish(const QaFinishIntent& finish,int task,std::uint64_t now){
        return [finish,task,now](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& authority,
                                const std::string& receipt,bool reconciled){
            if(!finish)return false;
            if(outcome.phase==contracts::RequestPhase::confirmed){
                constexpr std::string_view prefix="server;";
                if(!receipt.starts_with(prefix))return false;
                return finish(outcome,authority,"server potion task="+std::to_string(task)+
                    ";confirmed-ms="+std::to_string(now)+";"+receipt.substr(prefix.size()),reconciled);
            }
            return finish(outcome,authority,receipt,reconciled);
        };
    }
    void potion_fail(const std::string& reason,const QaFinishIntent& finish){
        if(potion_context_&&finish){
            const auto& request=potion_context_->request;
            (void)finish({request,contracts::RequestPhase::indeterminate,false,false},request.session,reason+"; no replay",false);
        }
        fail(reason+"; no replay");
    }
    void tick_pending_potion(const QuestResources& cfg,const contracts::CoreStateView& view,
                             const contracts::WorkerBudget& budget,const ktmcore::serialization::Schema& schema,
                             std::uint64_t now,const QaStartIntent& start,const QaFinishIntent& finish,
                             const ktmcore::session::Send& send){
        if(!potion_context_||!cfg.potion_policy||!same_potion_policy(*cfg.potion_policy,potion_context_->policy)||
           pending_||movement_||loot_.active()||recovery_.active()||!view.fresh_for(view.session)||
           !observed_.valid_for(view.session)||!now||now<potion_context_->started_at){
            potion_fail("pending potion context, policy or clock changed",finish);return;
        }
        const auto& context=*potion_context_;const auto* task=cfg.tasks.find(context.task);
        const auto* active=observed_.active(context.task);
        if(!task||(task->target_type!=1&&task->target_type!=2)||!active||active->db_id!=context.task_db||
           active->progress!=context.progress||observed_.completed(context.task)||
           view.server_state->character.role.number(12)!=context.map){
            potion_fail("pending potion hunt objective changed",finish);return;
        }
        const auto action=potion_.tick(potion_context_->policy,view,budget,schema,now,sequence_,start,
                                       potion_finish(finish,context.task,now),send);
        if(action.confirmed){
            if(!note_item_click(cfg,now)){fail("confirmed potion item-click clock unavailable");return;}
            potion_context_.reset();next_=now+cfg.decision_ms;last_reason_.clear();
        }
    }
    void qa_cancel_log(const char* state,std::uint64_t now,const std::string& reason={},
                       const contracts::CoreStateView* fresh=nullptr){
        if(!qa_cancel_request_)return;
        const auto& original=*qa_cancel_request_;
        std::cout<<"main-qa-movement-cancel="<<state<<" intent="<<original.intent_id<<" task="<<qa_cancel_task_
            <<" role="<<original.session.role_id<<" map="<<qa_cancel_map_<<" lease="<<original.session.lease_epoch
            <<" generation="<<(fresh?fresh->session.connection_generation:original.session.connection_generation)
            <<" old-generation="<<original.session.connection_generation<<" now-ms="<<now
            <<" delay-ms="<<qa_cancel_policy_->delay_ms<<" request-at-ms="<<qa_cancel_at_
            <<" deadline-ms="<<original.deadline_monotonic_ms;
        if(fresh)std::cout<<" x="<<fresh->server_state->character.role.number(13)
                          <<" y="<<fresh->server_state->character.role.number(14);
        if(!reason.empty())std::cout<<" reason="<<reason;
        std::cout<<"\n"<<std::flush;
    }
    void movement_fail(const std::string& reason,std::uint64_t now){
        if(qa_cancel_request_&&!qa_cancel_reconciled_&&!qa_cancel_failed_){
            qa_cancel_failed_=true;qa_cancel_log("FAIL",now,reason);
        }
        fail(reason);
    }
    bool begin_movement(Pending p,gm::MoveCommand command,const QuestResources& cfg,
                        const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
                        const ktmcore::serialization::Schema& schema,std::uint64_t now,
                        const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send,
                        std::string purpose){
        if(movement_||!cfg.movement_policy||!cfg.movement_policy->valid()||!cfg.limits.valid()||
           cfg.limits.arrival_tolerance>double(UINT32_MAX)||
           std::floor(cfg.limits.arrival_tolerance)!=cfg.limits.arrival_tolerance){
            fail("movement recovery policy or journey slot unavailable");return false;
        }
        const auto wait=gm::route_wait_ms(command.route_distance,view.server_state->character.role.number(50),cfg.move_wait_ms);
        const auto deadline=wait?move_deadline(now,*wait,cfg.movement_policy->reload_timeout_ms):std::nullopt;
        if(!deadline){fail("movement route and reload deadline budget unavailable");return false;}
        command.request.deadline_monotonic_ms=*deadline;p.request=command.request;
        if(const auto* active=observed_.active(p.task)){p.db=active->db_id;p.progress=active->progress;}
        movement_context_=MoveContext{*cfg.movement_policy,movement_tasks(),observed_.completed(p.task),
                                      std::move(purpose),*wait};
        pending_=std::move(p);movement_.emplace();
        const MovementRecoveryPolicy policy{*wait,cfg.movement_policy->reload_timeout_ms,
            cfg.movement_policy->retry_delay_ms,cfg.movement_policy->max_repaths,std::uint32_t(cfg.limits.arrival_tolerance)};
        if(!movement_->begin(std::move(command),policy,view,budget,schema,now,
                             movement_start(start,now),movement_finish(finish,now),send)){
            movement_fail(movement_->reason(),now);return false;
        }
        if(cfg.qa_movement_cancel&&!qa_cancel_request_&&cfg.qa_movement_cancel->delay_ms<*wait){
            qa_cancel_request_=pending_->request;qa_cancel_policy_=cfg.qa_movement_cancel;
            qa_cancel_at_=now+cfg.qa_movement_cancel->delay_ms;
            qa_cancel_task_=pending_->task;qa_cancel_map_=pending_->map;qa_cancel_log("ARMED",now);
        }
        return true;
    }
    bool tick_movement(const QuestResources& cfg,const contracts::CoreStateView& view,
                       const contracts::WorkerBudget& budget,const ktmcore::serialization::Schema& schema,
                       std::uint64_t now,const QaStartIntent& start,const QaFinishIntent& finish,
                       const ktmcore::session::Send& send){
        if(!movement_context_||!cfg.movement_policy||*cfg.movement_policy!=movement_context_->policy||
           !movement_context_matches(view)||
           (qa_cancel_request_&&!qa_cancel_reconciled_&&cfg.qa_movement_cancel!=qa_cancel_policy_)){
            if(movement_->active())(void)unresolved(finish,"movement task or policy changed; no replay");
            movement_fail("movement task or policy changed; no replay",now);return false;
        }
        if(qa_cancel_request_&&!qa_cancel_requested_&&!qa_cancel_reconciled_&&!qa_cancel_failed_&&now>=qa_cancel_at_){
            if(!movement_->request()||movement_->request()->intent_id!=qa_cancel_request_->intent_id||
               !movement_->request_cancel(view,now)){
                if(movement_->active())(void)unresolved(finish,"QA cancellation lost original movement authority; no replay");
                movement_fail("QA cancellation lost original movement authority",now);return false;
            }
            qa_cancel_requested_=true;qa_cancel_log("REQUESTED",now);
        }
        const auto action=movement_->tick(view,budget,schema,protocol::dotnet_ticks()/10000,now,
                                         movement_finish(finish,now),send);
        if(movement_->failed()){movement_fail(movement_->reason(),now);return false;}
        if(action.reload)return true;
        if(movement_->arrived()){
            std::cout<<"main-step=CONFIRMED task="<<pending_->task<<" kind=move generation="
                     <<view.session.connection_generation<<"\n"<<std::flush;
            pending_.reset();movement_.reset();movement_context_.reset();next_=now;last_reason_.clear();return false;
        }
        if(movement_->cancelled()){
            if(qa_cancel_requested_&&qa_cancel_reconciled_&&!qa_cancel_failed_&&qa_cancel_policy_->continue_after_reconcile)
                (void)continue_cancelled_move(view,now);
            return false;
        }
        if(!movement_->needs_replan()||now<movement_context_->retry_at||!budget.can_dispatch(view))return false;
        if(!cfg.grids.contains(pending_->map)||sequence_==UINT64_MAX){movement_fail("movement replan metadata or intent budget unavailable",now);return false;}
        const auto deadline=move_deadline(now,movement_context_->window_ms,movement_context_->policy.reload_timeout_ms);
        if(!deadline){movement_fail("movement replan deadline overflow",now);return false;}
        const auto intent="main-"+std::to_string(view.session.lease_epoch)+"-"+
            std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-move-repath";
        auto plan=gm::plan_move(view,budget,gm::terrain(cfg.grids.at(pending_->map),cfg.search_limit),pending_->target,
                                cfg.limits,schema,now,*deadline,intent);
        const auto wait=plan.command?gm::route_wait_ms(plan.command->route_distance,
            view.server_state->character.role.number(50),cfg.move_wait_ms):std::nullopt;
        if(!plan.command||!wait||*wait>movement_context_->window_ms){
            movement_fail("fresh movement replan exceeds original conservative route window or collision policy",now);return false;
        }
        const auto request=plan.command->request;
        if(!movement_->replan(std::move(*plan.command),view,budget,schema,now,
                              movement_start(start,now),movement_finish(finish,now),send)){
            movement_fail(movement_->reason(),now);return false;
        }
        pending_->request=request;pending_->reloading=false;
        std::cout<<"main-step=QUEUED task="<<pending_->task<<" kind=move repath="<<movement_->repaths()
                 <<" intent="<<request.intent_id<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        return false;
    }
public:
    void set_behavior(const contracts::Behavior& b){behavior_=b;recovery_.limit_revives(b.revive,b.revive_per_hour);}
    const contracts::Behavior& behavior()const{return behavior_;}
    // Off: finish the action in flight, keep reviving, start nothing new.
    void set_active(bool on){active_=on;}
    bool busy()const{return pending_||movement_||loot_.active()||potion_.active()||recovery_.active()||final_reload_;}
    bool failed()const{return failed_||recovery_.failed()||recovery_exposure_.failed()||loot_.failed()||potion_.failed();}
    bool done()const{return done_;}
    bool movement_pending()const{return movement_&&movement_->active();}
    bool movement_cancelled()const{return movement_&&movement_->cancelled();}
    bool request_move_cancel(const contracts::CoreStateView& view,std::uint64_t now){
        if(failed()||!movement_||!movement_context_matches(view))return false;
        const bool original=movement_->request()&&contracts::same_authority(view.session,movement_->request()->session);
        const bool terminal=movement_->cancelled()&&contracts::same_authority(view.session,movement_context_->reloaded_authority);
        if(!original&&!terminal)return false;
        const bool requested=movement_->request_cancel(view,now);
        // A real external cancellation never inherits QA permission to resume.
        // This also applies if the QA timer already requested the same stop.
        if(qa_cancel_request_&&!qa_cancel_failed_){
            qa_cancel_failed_=true;qa_cancel_log("FAIL",now,"external cancellation superseded QA timer");
        }
        return requested;
    }
    // An explicit new decision after a terminal cancellation. It clears no
    // unresolved action and admits/sends nothing itself.
    bool continue_cancelled_move(const contracts::CoreStateView& view,std::uint64_t now){
        if(failed()||!movement_||!movement_->cancelled()||movement_->active()||!movement_context_matches(view)||
           !now||view.observed_at_monotonic_ms>now||
           !contracts::same_authority(view.session,movement_context_->reloaded_authority)||
           view.server_state->character.role.number(16)<=0||
           geo::Position{float(view.server_state->character.role.number(13)),float(view.server_state->character.role.number(14))}
                !=movement_context_->reloaded_origin)return false;
        pending_.reset();movement_.reset();movement_context_.reset();next_=now;last_reason_.clear();return true;
    }
    // AsyncBot calls after destroying the old socket, never merely on a
    // reload request or a local queue-drained observation.
    bool movement_disconnected(const contracts::SessionIdentity& old,std::uint64_t now,const QaFinishIntent& finish){
        if(!movement_)return true;
        if(!movement_->active()){
            if(movement_->needs_replan()){movement_fail("movement reconnect interrupted bounded replan decision",now);return false;}
            return !failed();
        }
        if(!movement_->disconnected(old,now,movement_finish(finish,now))){
            movement_fail(movement_->reason(),now);return false;
        }
        return true;
    }
    // Only the actual S104 role-data handler may call this method. bind(), a
    // new generation, or a later ordinary World event is not this proof.
    bool fresh_role_loaded(const contracts::CoreStateView& view,std::uint64_t now,const QaFinishIntent& finish){
        if(!movement_)return true;
        if(failed()||!movement_->active()||!movement_context_matches(view)){
            if(movement_->active())(void)unresolved(finish,"fresh104 movement task context changed; no replay");
            movement_fail("fresh104 movement task context changed; no replay",now);return false;
        }
        if(!movement_->reloaded(view,now,movement_finish(finish,now))){
            movement_fail(movement_->reason().empty()?"fresh104 lacks authorized movement disconnect":movement_->reason(),now);
            return false;
        }
        if(movement_->cancelled()||movement_->needs_replan())
            std::cout<<"main-step=RECONCILED task="<<pending_->task<<" kind=move result="
                <<(movement_->cancelled()?"cancel":"nonarrival")<<" generation="<<view.session.connection_generation
                <<" intent="<<pending_->request.intent_id<<"\n"<<std::flush;
        movement_context_->reloaded_authority=view.session;
        movement_context_->reloaded_origin={float(view.server_state->character.role.number(13)),float(view.server_state->character.role.number(14))};
        if(movement_->needs_replan())movement_context_->retry_at=now+movement_context_->policy.retry_delay_ms;
        if(qa_cancel_request_&&qa_cancel_requested_&&!qa_cancel_reconciled_&&!qa_cancel_failed_){
            if(movement_->cancelled()&&pending_->request.intent_id==qa_cancel_request_->intent_id){
                qa_cancel_reconciled_=true;qa_cancel_log("RECONCILED",now,{},&view);
            }else{movement_fail("QA cancellation did not reconcile as cancelled",now);return false;}
        }
        if(movement_->failed()){movement_fail(movement_->reason(),now);return false;}
        return true;
    }
    bool scene_pulse_allowed()const{return !recovery_.active()&&(!pending_||(pending_->kind!=Kind::move&&pending_->kind!=Kind::portal));}
    // AsyncBot owns the socket handshake; the capability owns its durable intent.
    std::optional<std::pair<contracts::SessionIdentity,int>> region_entry()const{
        if(failed())return {};
        if(auto recovery=recovery_.region_entry())return recovery;
        if(!pending_||pending_->kind!=Kind::portal||!pending_->gate||pending_->reloading||
           pending_->portal_invalid||!pending_->portal_reply)return {};
        return std::pair{pending_->request.session,pending_->gate->gate.destination};
    }
    bool region_entered(const contracts::CoreStateView& view,const QaFinishIntent& finish,std::uint64_t now){
        if(recovery_.region_entry())return recovery_catalog_&&recovery_.region_entered(view,observed_,*recovery_catalog_,finish,now);
        if(!region_entry()||!view.fresh_for(pending_->request.session)||
           view.server_state->character.role.number(12)!=pending_->gate->gate.destination)return false;
        pending_->portal_entered=true;
        if(!unresolved(finish))return false;
        pending_->reloading=true;return true;
    }
    void bind(ktmcore::session::World& w,const contracts::SessionIdentity& id,const QuestResources& cfg){
        recovery_exposure_.rebound();
        recovery_catalog_=&cfg.tasks;
        for(const auto& [key,rule]:cfg.item_rules)w.items.insert(rule.item);
        for(const auto& [key,rule]:cfg.shop_rules)w.items.insert(rule.item);
        for(const auto& rule:cfg.food_shops)w.items.insert(rule.item);
        if(cfg.food_policy)for(const auto& [key,rule]:cfg.food_policy->items)w.items.insert(rule.item);
        if(cfg.potion_policy)for(const auto& [key,rule]:cfg.potion_policy->items)w.items.insert(rule.item);
        if(cfg.loot_policy)for(const auto& [key,rule]:cfg.loot_policy->items)w.items.insert(rule.item);
        verified_shop_.reset();bag_bound_at_=0;bag_rewritten_=false;bag_rewritten_at_=0;
        observed_.bind(w,id);attributes_.bind();recovery_.rebound();
        hunt_cooldown_.reset();hunt_target_.reset();food_planner_.reset();
    }
    void observe(int cmd,const ktmcore::session::WorldEvent& ev,const ktmcore::session::World& w,
                 const contracts::SessionIdentity& id,std::uint64_t now,std::span<const std::uint8_t> payload={}){observed_.observe(cmd,ev,w,id,now);
        if(const auto& menu=observed_.menu();menu&&menu->serial!=traced_menu_){
            traced_menu_=menu->serial;
            observability::trace("dialog","open id=",menu->dialog.conversation_id," actor=",menu->dialog.actor_id," choices=",menu->dialog.choices.size());
        }
        attributes_.observe(cmd,ev,id,now);
        recovery_.observe(cmd,ev,w,id,now,payload);
        recovery_exposure_.observe(cmd,w,id,observed_,now,payload);
        if(cmd==237&&ev.goods.reload){bag_rewritten_=true;bag_rewritten_at_=now;}
        loot_.observe(cmd,ev,w,id,now,payload);
        potion_.observe(cmd,ev,w,id,now,payload);
        for(const auto& value:ev.combat.hits){const auto& h=value.hit;
            if(h.source==id.role_id||h.target==id.role_id||(pending_&&h.target==pending_->actor))
                observability::trace("hit","source=",h.source," target=",h.target," kind=",h.kind," amount=",h.amount," hp=",h.hp);}
        if(pending_&&contracts::same_authority(pending_->request.session,id)){
            if(pending_->kind==Kind::portal&&pending_->gate&&ev.map_reply){
                const auto& gate=pending_->gate->gate;const auto& role=w.character.role;
                if(ev.map_reply->error||ev.map_reply->rejection||ev.map_reply->malformed)pending_->portal_invalid=true;
                if(ev.map_reply->transfer){
                    pending_->portal_reply=role.number(12)==gate.destination&&role.number(13)==gate.exit.x&&role.number(14)==gate.exit.y;
                    pending_->portal_invalid=!pending_->portal_reply;
                }
            }
            if(pending_->kind==Kind::hunt_cast){
                pending_->hit.observe(cmd,ev,id,now);
                if(cmd==183){
                    const auto mob=w.population.monsters.find(pending_->actor);
                    if(mob!=w.population.monsters.end()&&mob->second&&mob->second->number(9)==0){
                        pending_->hit.target_fell(id,now);
                        observability::trace("cast","target=",pending_->actor," died");
                    }
                }
                if(cmd==45009||!ev.combat.hits.empty())observability::trace("cast","target=",pending_->actor," cmd=",cmd,
                    " ack=",pending_->hit.ack().value_or(-1)," hit=",pending_->hit.hit().has_value()," ambiguous=",pending_->hit.ambiguous());
            }
            if(pending_->kind==Kind::hunt_food&&pending_->food)pending_->food->observe(cmd,ev,id);
            if(pending_->kind==Kind::shop_select&&cmd==50032&&!w.shop.tab().empty())pending_->tab_received=true;
            if(pending_->kind==Kind::buy_item&&pending_->buy&&ev.shop_purchase&&ev.shop_purchase->offer==pending_->buy->rule.offer)
                pending_->buy->receipt=ev.shop_purchase;
        }
    }
    void interrupted(const QaFinishIntent& finish){
        recovery_exposure_.interrupted();
        recovery_.interrupted(finish);
        loot_.interrupted(finish);
        if(!failed_)potion_.interrupted(finish);
        if(final_reload_)attributes_.interrupted(finish);
        // The movement adapter must see the actual socket-close boundary.
        // AsyncBot invokes movement_disconnected() after accumulate() closes it.
        if(movement_)return;
        if(pending_&&!pending_->reloading){
            if(pending_->kind==Kind::portal&&!pending_->portal_invalid&&unresolved(finish)){
                pending_->reloading=true; // reconcile exact exit on fresh login; never send portal again
            }else{(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
        }
    }
    // true requests a normal fresh role load; no command is resent.
    bool tick(const QuestResources& cfg,const contracts::CoreStateView& view,const contracts::WorkerBudget& budget,
              ktmcore::session::Receiver& receiver,const ktmcore::serialization::Schema& schema,std::uint64_t now,
              const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send){
        if(failed()||done_)return false;
        if(!bag_bound_at_)bag_bound_at_=now;
        // A durably admitted potion owns the parent slot even when ordinary
        // admission/policy gates close. Always evaluate its original deadline.
        if(potion_.active()){
            tick_pending_potion(cfg,view,budget,schema,now,start,finish,send);return false;
        }
        if(movement_)return tick_movement(cfg,view,budget,schema,now,start,finish,send);
        // A pending pickup owns the admission slot even if scheduling/state
        // gates close. Its original deadline must still be evaluated.
        if(loot_.active()){
            if(!cfg.loot_policy){loot_.interrupted(finish);fail("pending pickup policy removed");return false;}
            (void)loot_.tick(*cfg.loot_policy,view,budget,receiver,schema,now,sequence_,start,loot_finish(finish,now),send,false);
            return false;
        }
        if((cfg.movement_policy&&!cfg.movement_policy->valid())||
           (cfg.qa_movement_cancel&&(!cfg.qa_movement_cancel->valid()||!cfg.movement_policy))){
            fail("invalid explicit movement recovery or QA cancellation policy");return false;
        }
        if(cfg.potion_policy){
            if(!cfg.potion_policy->valid()){fail("invalid explicit potion policy");return false;}
            for(const auto& [map,item]:cfg.potion_policy->permissions)
                if(!cfg.grids.contains(map)){fail("potion map lacks collision metadata");return false;}
        }
        if(cfg.qa_recovery_exposure&&(!cfg.qa_recovery_exposure->valid()||!cfg.recovery_policy)){
            fail("QA recovery exposure requires bounded timeout and reviewed recovery policy");return false;
        }
        if(recovery_exposure_.gate(cfg.qa_recovery_exposure,bool(cfg.recovery_policy),view,budget,observed_,now,!pending_))return false;
        if(!budget.can_dispatch(view)||!observed_.valid_for(view.session)||!start||!finish){block("authority/policy unavailable");return false;}
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        if(final_reload_){
            if(view.session.connection_generation<=final_generation_)return false;
            if(!observed_.loaded_completion(final_task_,final_level_,final_xp_)){
                fail("final quest state did not persist");return false;
            }
            if(cfg.attribute_policy&&!attributes_.done()){
                bool reload=attributes_.tick(*cfg.attribute_policy,view,budget,schema,now,cfg.reply_ms,start,finish,send);
                if(attributes_.failed())fail("B3 attribute slice failed");
                if(!attributes_.done())return reload;
            }
            done_=true;
            std::cout<<"main-quest=PASS count="<<completed_<<" last="<<final_task_<<" level="<<final_level_
                     <<" xp="<<final_xp_<<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation
                     <<" config_sha="<<cfg.config_sha<<"\n"<<std::flush;
            return false;
        }
        if(pending_){
            auto& p=*pending_;const auto* task=cfg.tasks.find(p.task);
            if(!task||!same_role(p.request.session,view.session)){
                if(p.kind==Kind::hunt_food)(void)unresolved(finish,"food authority changed; no replay");
                fail("pending task authority changed");return false;
            }
            const bool newer=view.session.connection_generation>p.request.session.connection_generation;
            const auto* active=observed_.active(p.task);
            const auto& menu=observed_.menu();
            const bool new_menu=menu&&menu->serial>p.serial&&menu->dialog.actor_id==p.actor&&
                menu->dialog.template_id==p.npc&&!menu->dialog.select_reward;
            auto param=[&]()->std::string{
                if(!new_menu)return {};
                auto it=menu->params.find(p.task);return it==menu->params.end()?std::string{}:it->second;
            };
            bool proof=false,turned=false;
            if(p.kind==Kind::move){
                if(p.reloading&&newer){
                    proof=map==p.map&&(here-p.target).length()<=cfg.limits.arrival_tolerance;
                    if(!proof){fail("fresh role position did not reach goal; no replay");return false;}
                }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                    if(!unresolved(finish)){fail("movement journal update rejected");return false;}
                    p.reloading=true;return true;
                }
            }else if(p.kind==Kind::portal){
                if(p.portal_invalid||!p.gate){(void)unresolved(finish);fail("invalid portal reply; no replay");return false;}
                if(p.reloading&&newer){
                    proof=gm::reconciled_portal_entry(p.request,view,p.map,p.gate->gate);
                    if(!proof){fail("fresh role snapshot does not prove portal exit; no replay");return false;}
                }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                    if(!unresolved(finish)){fail("portal journal update rejected");return false;}
                    p.reloading=true;return true;
                }
            }else if(newer){
                if(p.kind==Kind::hunt_food)(void)unresolved(finish,"food generation changed; no replay");
                fail("unexpected generation change; no replay");return false;
            }
            else {
                switch(p.kind){
                case Kind::open:
                    if(active&&task->target_type!=8)
                        proof=new_menu&&mq::ready(*task,*active)&&param()=="END|STEP1";
                    else if(active&&task->target_type==8)
                        proof=new_menu&&(param()=="END|STEP1"||(menu->dialog.choices.contains(100)&&mq::quiz_answer(task->question).has_value()));
                    else proof=new_menu&&menu->dialog.choices.contains(p.task)&&param()=="ACCPECT|STEP1";
                    break;
                case Kind::shop_open: {
                    if(new_menu&&p.shop){auto it=menu->labels.find(p.shop->choice);proof=it!=menu->labels.end()&&it->second==p.shop->choice_label;}
                    break;
                }
                case Kind::shop_select:
                    proof=p.tab_received&&p.shop&&ec::reviewed_offer(*p.shop,world.shop);
                    if(proof)verified_shop_=std::tuple{p.task,p.shop->tab,view.session.connection_generation};
                    break;
                case Kind::hunt_food:
                    if(!p.food||!active||active->db_id!=p.db||map!=p.map||
                       !contracts::same_authority(p.request.session,view.session)){
                        (void)unresolved(finish,"food authority changed; no replay");fail("food authority changed; no replay");return false;
                    }
                    if(p.food->ambiguous()||(p.food->receipts_complete()&&!p.food->confirmed(view))){
                        const auto reason=p.food->ambiguous()?p.food->reason():"food postconditions no longer match observed state";
                        (void)unresolved(finish,reason+"; no replay");fail(reason+"; no replay");return false;
                    }
                    proof=p.food->confirmed(view);break;
                case Kind::hunt_cast: {
                    // Even timely receipts require host confirmation strictly
                    // before the original deadline. Never upgrade an expired
                    // side effect to success or a retryable server rejection.
                    if(now>=p.request.deadline_monotonic_ms){
                        (void)unresolved(finish,"hunt cast deadline elapsed; no replay");
                        fail("hunt cast deadline elapsed; no replay");return false;
                    }
                    if(!active||active->db_id!=p.db||map!=p.map||!p.attack){
                        (void)unresolved(finish);fail("hunt cast authority changed; no replay");return false;
                    }
                    if(p.hit.ambiguous()){
                        std::cout<<"main-hunt=AMBIGUOUS task="<<p.task<<" actor="<<p.actor
                                 <<" ack="<<p.hit.ack().value_or(-1)<<" reason="<<p.hit.reason()<<"\n"<<std::flush;
                        (void)unresolved(finish,std::string("hunt ambiguous ack=")+std::to_string(p.hit.ack().value_or(-1))+";"+p.hit.reason()+";no replay");
                        fail("conflicting or unreviewed cast evidence; no replay");return false;
                    }
                    if(auto denied=p.hit.denial(now)){
                        const auto evidence="server hunt-rejected task="+std::to_string(p.task)+
                            ";map="+std::to_string(map)+";actor="+std::to_string(p.actor)+";ack="+std::to_string(*denied);
                        if(!finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
                            fail("cast rejection journal refused");return false;
                        }
                        std::cout<<"main-step=REJECTED task="<<p.task<<" kind=hunt-cast ack="<<*denied
                                 <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
                        pending_.reset();
                        if(!hc::HuntReceipt::transient_denial(*denied)||++hunt_rejections_>cfg.hunt_reject_limit){
                            fail("cast denial outside recovery policy");return false;
                        }
                        // Terminal denial is not a lost ACK. Refresh the world
                        // before planning a distinct new action, never replay it.
                        hunt_cooldown_.defer(now,hc::basic_attack_action_gap_ms());
                        next_=now+cfg.decision_ms;last_reason_.clear();return true;
                    }
                    if(p.hit.target_lost(now)){
                        const auto evidence="server hunt-rejected task="+std::to_string(p.task)+
                            ";map="+std::to_string(map)+";actor="+std::to_string(p.actor)+";ack=19;target-dead=1";
                        if(!finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,evidence,false)){
                            fail("lost target journal refused");return false;
                        }
                        std::cout<<"main-step=REJECTED task="<<p.task<<" kind=hunt-cast ack=19 target-dead=1 generation="
                                 <<view.session.connection_generation<<"\n"<<std::flush;
                        // The swing was used, so its cooldown runs; only the target is given up.
                        hunt_cooldown_.sent(now,hc::basic_attack_action_gap_ms());
                        hunt_target_.confirmed_dead(p.attack->target,view.session);
                        pending_.reset();next_=now+cfg.decision_ms;last_reason_.clear();return false;
                    }
                    proof=p.hit.confirmed(now);break;
                }
                case Kind::buy_item:
                    if((!p.supply&&(!active||active->db_id!=p.db))||map!=p.map||!p.buy){(void)unresolved(finish);fail("purchase authority changed");return false;}
                    proof=ec::purchased(*p.buy,view,now)&&(p.supply||mq::ready(*task,*active));
                    if(proof&&p.supply)std::cout<<"main-supply=BOUGHT item="<<p.buy->rule.item<<" count="<<p.buy->count
                        <<(p.buy->rule.currency?" silver=":" bound-silver=")<<p.buy->before_balance-p.buy->count*p.buy->rule.price<<"\n"<<std::flush;
                    if(proof){receiver.world.shop.close();verified_shop_.reset();}
                    break;
                case Kind::offer:
                    if(task->target_type==8)
                        proof=active&&active->db_id>0&&new_menu&&menu->dialog.choices.contains(100);
                    else proof=new_menu&&param()=="ACCPECT|STEP2"&&menu->dialog.choices.contains(p.task);
                    break;
                case Kind::accept:proof=active&&active->db_id>0;break;
                case Kind::use_item: {
                    if(!p.use||!active||active->db_id!=p.use->task_db||map!=p.map){
                        (void)unresolved(finish);fail("use-item task authority changed");return false;
                    }
                    if(!p.use->selected){
                        const auto& im=observed_.item_menu();
                        auto rule=cfg.item_rules.find({map,p.use->item});
                        if(im&&im->serial>p.use->menu_serial&&rule!=cfg.item_rules.end()){
                            if(!p.confirm_after)p.confirm_after=now+cfg.decision_ms;
                            if(now>=p.confirm_after){
                                auto packet=mq::confirm_use(*p.use,rule->second,*im,view.session,world,schema);
                                if(!packet){(void)unresolved(finish);fail("unexpected item dialog; no selection sent");return false;}
                                // One durable intent spans the opening and its single confirmation.
                                // Set before send: an interruption must not replay either command.
                                p.use->selected=true;
                                if(!send(packet->command,packet->body)){(void)unresolved(finish);fail("item confirmation send failed; no replay");return false;}
                                std::cout<<"main-item-confirm=QUEUED task="<<p.task<<" item="<<p.use->item<<" db="<<p.use->item_db<<"\n"<<std::flush;
                            }
                        }
                    }else proof=mq::used(*p.use,active,world);
                    break;
                }
                case Kind::turnin:proof=new_menu&&menu->dialog.choices.size()==1&&menu->dialog.choices.contains(p.task)&&param().empty();break;
                case Kind::complete:case Kind::answer:
                    proof=observed_.completed(p.task)&&!active&&mq::rewards_observed(*task,p.items,world,
                         observed_.gained()-p.gain,p.silver,p.bound);turned=proof;break;
                default:break;
                }
            }
            if(proof){
                if((p.kind==Kind::hunt_food||p.kind==Kind::use_item)&&!note_item_click(cfg,now)){
                    (void)unresolved(finish,"item-click confirmation clock unavailable");fail("item-click confirmation clock unavailable");return false;
                }
                const std::string receipt=std::string("server ")+label(p.kind)+" task="+std::to_string(p.task)+
                    ";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+
                    ";level="+std::to_string(role.number(5))+(p.kind==Kind::move?
                    ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14)):"");
                auto evidence=p.attack&&p.hit.hit()?receipt+";monster="+std::to_string(task->target_npc)+";actor="+std::to_string(p.attack->target)+";hp-before="+std::to_string(p.attack->target_hp_before)+";hp-after="+std::to_string(p.hit.hit()->hp)+";damage="+std::to_string(p.hit.hit()->amount)+";hit-kind="+std::to_string(p.hit.hit()->kind):p.gate&&p.kind==Kind::portal?receipt+";from="+std::to_string(p.map)+";gate="+std::to_string(p.gate->gate.id)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+";same-socket="+std::to_string(p.portal_entered):p.buy?receipt+";offer="+std::to_string(p.buy->rule.offer)+";item="+std::to_string(p.buy->rule.item)+";quantity="+std::to_string(p.buy->count)+";cost="+std::to_string(p.buy->count*p.buy->rule.price)+";currency="+std::to_string(p.buy->rule.currency)+";supply="+std::to_string(p.supply)+";server-purchase-ack=0":p.use?receipt+";item="+std::to_string(p.use->item)+";db="+std::to_string(p.use->item_db)+
                    ";consumed=1;progress="+std::to_string(active->progress):receipt;
                if(p.food)evidence+=p.food->receipt_fields();
                if(!finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,newer)){
                    fail("journal receipt rejected");return false;
                }
                std::cout<<"main-step=CONFIRMED task="<<p.task<<" kind="<<label(p.kind)<<" generation="
                         <<view.session.connection_generation<<"\n"<<std::flush;
                if(p.kind==Kind::hunt_cast){
                    hunt_cooldown_.sent(now,hc::basic_attack_action_gap_ms());
                    hunt_rejections_=0;
                    if(p.hit.hit()->hp==0)hunt_target_.confirmed_dead(p.attack->target,view.session);
                    std::cout<<"main-hunt=HIT task="<<p.task<<" target="<<p.attack->target<<" amount="<<p.hit.hit()->amount<<" hp="<<p.hit.hit()->hp<<" progress="<<active->progress<<"\n"<<std::flush;
                }
                if(p.kind==Kind::portal)std::cout<<"main-portal=PASS task="<<p.task<<" from="<<p.map<<" to="<<map
                    <<" entry="<<role.number(13)<<","<<role.number(14)<<" same-socket="<<p.portal_entered<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
                // QA exposure may hold only a fully finalized, now-empty
                // action slot. It never hides, discards or replays a cast.
                std::optional<std::pair<contracts::ProtocolRequest,ktmcore::protocol::Hit>> exposure_cast;
                if(cfg.qa_recovery_exposure&&p.kind==Kind::hunt_cast&&p.hit.hit())
                    exposure_cast=std::pair{p.request,*p.hit.hit()};
                const auto task_id=p.task;pending_.reset();next_=now+cfg.decision_ms;last_reason_.clear();
                if(exposure_cast&&active)
                    (void)recovery_exposure_.arm(*cfg.qa_recovery_exposure,exposure_cast->first,view,budget,
                        *task,*active,exposure_cast->second,schema,now,!pending_);
                if(turned){
                    ++completed_;
                    std::cout<<"main-task=COMPLETE task="<<task_id<<" count="<<completed_<<" level="<<role.number(5)
                             <<" xp="<<role.number(9)<<"\n"<<std::flush;
                    if(cfg.max_completed&&completed_>=cfg.max_completed){
                        final_task_=task_id;final_level_=role.number(5);final_xp_=role.number(9);
                        final_generation_=view.session.connection_generation;final_reload_=true;return true;
                    }
                }
            }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                (void)unresolved(finish);fail("server postcondition timed out; no replay");
            }
            return false;
        }
        if(!recovery_.active()){
            if(now<next_)return false;
            next_=now+cfg.decision_ms;
        }
        if(cfg.recovery_policy){
            // Ordinary action timestamps use the host's existing .NET clock
            // representation; elapsed local time is never healing evidence.
            auto recovery=recovery_.tick(*cfg.recovery_policy,view,budget,observed_,cfg.tasks,schema,
                protocol::dotnet_ticks()/10000,now,cfg.reply_ms,sequence_,start,finish,send);
            if(recovery.handled){hunt_target_.reset();hunt_wait_until_=0;return recovery.reload;}
        }
        if(role.number(16)<=0){block("role dead; revive capability unavailable");return false;}
        if(!active_){block("activity switched off");return false;}
        auto goal=mq::main_goal(cfg.tasks,observed_,int(role.number(5)),int(role.number(3)),int(role.number(4)));
        if(!goal.task){block(goal.reason);return false;}
        const auto& t=*goal.task;
        if(!mq::supported_main_target(t.target_type)){block("target type "+std::to_string(t.target_type)+" not yet dispatched");return false;}
        auto active=observed_.active(t.id);
        if(cfg.loot_policy){
            // Parent adds task and exact original host-clock bounds to the
            // durable context; the lower capability does not know quests.
            const QaStartIntent start_loot=[&](const contracts::ProtocolRequest& request,const std::string& before){
                return start(request,"task="+std::to_string(t.id)+";started-ms="+std::to_string(now)+
                    ";deadline-ms="+std::to_string(request.deadline_monotonic_ms)+
                    ";reply-ms="+std::to_string(cfg.loot_policy->reply_ms)+";"+before);
            };
            const auto action=loot_.tick(*cfg.loot_policy,view,budget,receiver,schema,now,sequence_,start_loot,loot_finish(finish,now),send,bag_settled(now));
            if(action.approach){
                if(!cfg.grids.contains(map)||loot_approaches_>=cfg.loot_policy->max_requests||
                   now>UINT64_MAX-cfg.move_wait_ms||sequence_==UINT64_MAX){
                    fail("ground-loot approach budget or collision metadata unavailable");return false;
                }
                const auto intent="main-"+std::to_string(view.session.lease_epoch)+"-"+
                    std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-loot-move";
                auto move=gm::plan_move(view,budget,gm::terrain(cfg.grids.at(map),cfg.search_limit),
                    *action.approach,cfg.limits,schema,now,now+cfg.move_wait_ms,intent);
                if(!move.command){block(move.result.reason);return false;}
                const auto wait=gm::route_wait_ms(move.command->route_distance,role.number(50),cfg.move_wait_ms);
                if(!wait){block("ground-loot approach exceeds movement duration budget");return false;}
                Pending p;p.kind=Kind::move;p.task=t.id;p.map=map;p.db=active?active->db_id:0;
                p.target=*action.approach;p.request=move.command->request;p.request.deadline_monotonic_ms=now+*wait;
                if(cfg.movement_policy){
                    if(begin_movement(std::move(p),std::move(*move.command),cfg,view,budget,schema,now,start,finish,send,"ground-loot-approach")){
                        ++loot_approaches_;
                        std::cout<<"main-step=QUEUED task="<<t.id<<" kind=move purpose=ground-loot-approach\n"<<std::flush;
                    }
                    return false;
                }
                if(!start(p.request,"task="+std::to_string(t.id)+";map="+std::to_string(map)+";purpose=ground-loot-approach")){
                    fail("ground-loot approach journal admission rejected");return false;
                }
                ++loot_approaches_;pending_=std::move(p);
                if(!send(move.command->packet.command,move.command->packet.body)){
                    (void)unresolved(finish);fail("ground-loot approach send failed; no replay");return false;
                }
                std::cout<<"main-step=QUEUED task="<<t.id<<" kind=move purpose=ground-loot-approach\n"<<std::flush;
                return false;
            }
            if(action.handled)return false;
        }
        // The initial hunt slice is current-map only. Do not accept a new
        // kill quest unless an explicitly reviewed capability is available.
        if(!active&&(t.target_type==1||t.target_type==2)&&!cfg.can_hunt(map,int(role.number(5)),t,here)){
            block("hunt capability not enabled for this map/monster");return false;
        }
        const auto supply=pending_?std::nullopt:supply_need(cfg,world,t,active);
        const bool hunt=!supply&&active&&(t.target_type==1||t.target_type==2)&&!mq::ready(t,*active);
        if(!hunt)hunt_target_.reset();
        if(hunt){
            auto resource=cfg.hunts.find({map,t.target_npc});
            if(resource==cfg.hunts.end()&&cfg.grids.contains(map)){
                // An accepted hunt survives ordinary map travel/revival. Use
                // reviewed spawn maps and the same journaled gate/move path
                // as NPC travel; a static spawn never supplies an actor ID.
                const auto* gate=cfg.hunt_gate(map,int(role.number(5)),t,here);
                if(!gate){block("hunt map not reachable through reviewed level-eligible gates");return false;}
                if(now>UINT64_MAX-cfg.move_wait_ms||now>UINT64_MAX-cfg.reply_ms){
                    block("hunt travel deadline overflow");return false;
                }
                hunt_target_.reset();hunt_wait_until_=0;
                Pending p;p.task=t.id;p.map=map;p.db=active->db_id;p.npc=t.target_npc;p.target=gate->approach;
                auto intent=[&](const char* action){return std::string("main-")+std::to_string(view.session.lease_epoch)+"-"+
                    std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+action;};
                std::optional<ktmcore::serialization::Frame> packet;
                std::optional<gm::MoveCommand> movement;
                if((here-gate->approach).length()>cfg.limits.arrival_tolerance){
                    auto plan=gm::plan_move(view,budget,gm::terrain(cfg.grids.at(map),cfg.search_limit),gate->approach,
                        cfg.limits,schema,now,now+cfg.move_wait_ms,intent("hunt-return-move"));
                    if(!plan.command){block(plan.result.reason);return false;}
                    const auto wait=gm::route_wait_ms(plan.command->route_distance,role.number(50),cfg.move_wait_ms);
                    if(!wait){block("hunt return route exceeds bounded movement duration");return false;}
                    p.kind=Kind::move;p.request=plan.command->request;p.request.deadline_monotonic_ms=now+*wait;
                    packet=plan.command->packet;movement=std::move(*plan.command);
                }else{
                    const auto attempt=std::uint32_t(sequence_%UINT32_MAX)+1;
                    auto plan=gm::plan_portal(view,budget,gate->gate,map,schema,attempt,now,now+cfg.reply_ms,intent("hunt-return-portal"));
                    if(!plan.command){block(plan.result.reason);return false;}
                    p.kind=Kind::portal;p.request=plan.command->request;p.gate=*gate;packet=std::move(plan.command->packet);
                }
                auto before="task="+std::to_string(t.id)+";map="+std::to_string(map)+";db="+std::to_string(p.db)+
                    ";monster="+std::to_string(t.target_npc)+";return-hunt=1;destination="+std::to_string(gate->gate.destination)+
                    ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
                    ";target-x="+std::to_string(int(p.target.x))+";target-y="+std::to_string(int(p.target.y));
                if(p.gate)before+=";portal="+std::to_string(p.gate->gate.id);
                if(movement&&cfg.movement_policy){
                    if(begin_movement(std::move(p),std::move(*movement),cfg,view,budget,schema,now,start,finish,send,"hunt-return"))
                        std::cout<<"main-step=QUEUED task="<<t.id<<" kind=move return-hunt=1 from="<<map
                                 <<" to="<<gate->gate.destination<<"\n"<<std::flush;
                    return false;
                }
                if(!start(p.request,before)){fail("hunt return journal admission rejected");return false;}
                pending_=std::move(p);
                if(!send(packet->command,packet->body)){(void)unresolved(finish);fail("hunt return send failed; no replay");return false;}
                std::cout<<"main-step=QUEUED task="<<t.id<<" kind="<<label(pending_->kind)
                    <<" return-hunt=1 from="<<map<<" to="<<gate->gate.destination<<"\n"<<std::flush;
                return false;
            }
            if(resource==cfg.hunts.end()||resource->second.spawns.empty()||!cfg.grids.contains(map)){
                block("hunt requires reviewed current-map monster/skill metadata");return false;
            }
            if(hunt_task_!=t.id){hunt_task_=t.id;hunt_attempts_=hunt_rejections_=0;hunt_wait_until_=0;}
            if(hunt_attempts_>=1024){block("bounded hunt action budget exhausted");return false;}
            auto seen=hc::observed_hunt(resource->second.rule,view);
            if(!seen){block("unarmed learned skill or alive role precondition not verified");return false;}
            auto intent=[&](const char* action){return std::string("main-")+std::to_string(view.session.lease_epoch)+"-"+
                std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+action;};
            if(cfg.potion_policy&&behavior_.potion&&item_click_ready(cfg,now)&&bag_settled(now)){
                auto potion_policy=*cfg.potion_policy;
                if(behavior_.potion_hp>0&&potion_policy.ids[0])potion_policy.thresholds[0]=behavior_.potion_hp;
                if(cfg.food_policy)for(const auto& [id,food]:cfg.food_policy->items)
                    if(potion_policy.excluded_buffs.contains(food.buff))
                        potion_policy.food_growth[food.buff].emplace_back(food.min_level,food.life_growth);
                const QaStartIntent start_potion=[&](const contracts::ProtocolRequest& request,const std::string& before){
                    if(pending_||movement_||loot_.active()||recovery_.active()||potion_context_)return false;
                    const auto original="task="+std::to_string(t.id)+";started-ms="+std::to_string(now)+
                        ";deadline-ms="+std::to_string(request.deadline_monotonic_ms)+
                        ";reply-ms="+std::to_string(cfg.potion_policy->reply_ms)+";"+before;
                    if(!start(request,original))return false;
                    potion_context_=PotionContext{potion_policy,request,t.id,map,active->progress,active->db_id,now};
                    return true;
                };
                const auto action=potion_.tick(potion_policy,view,budget,schema,now,sequence_,start_potion,
                    potion_finish(finish,t.id,now),[&](int command,std::span<const std::uint8_t> body){
                        return send_item(cfg,now,command,body,send);
                    });
                if(action.admitted||potion_.active()||potion_.failed())return false;
                // No owned item, a known recovery buff, a due-time gap or an
                // exhausted optional budget defers potion use, not combat.
            }
            if(cfg.food_policy&&behavior_.food_eat){
                // Core's food selector advances its own interval when it
                // selects a packet. Do not consume that decision before the
                // shared item-click slot is available for an actual send.
                if(!item_click_ready(cfg,now)){block("waiting for shared source item-click gap before food");return false;}
                if(!bag_settled(now)){block("waiting for post-login bag rewrite before food");return false;}
                auto food=food_planner_.plan(*cfg.food_policy,view,budget,schema,now);
                if(!food.hunt_allowed&&!food.missing){
                    if(!food.use){block(food.reason);return false;}
                    const auto& learned=seen->learned.front();
                    if(!hunt_cooldown_.ready(learned.id,learned.start,learned.cooldown,now)){
                        block("waiting for attack cooldown before food use");return false;
                    }
                    Pending p;p.kind=Kind::hunt_food;p.task=t.id;p.map=map;p.db=active->db_id;
                    p.request={view.session,"b4.food.use",intent("hunt-food"),now+cfg.reply_ms,true};
                    const auto before="task="+std::to_string(t.id)+";map="+std::to_string(map)+";"+food.use->before_fields();
                    auto packet=food.use->packet;p.food=std::move(food.use);
                    if(!start(p.request,before)){fail("food journal admission rejected");return false;}
                    ++hunt_attempts_;pending_=std::move(p);
                    if(!send_item(cfg,now,packet.command,packet.body,send)){(void)unresolved(finish);fail("food send failed; no replay");return false;}
                    std::cout<<"main-step=QUEUED task="<<t.id<<" kind=hunt-food item="<<pending_->food->rule.item
                             <<" db="<<pending_->food->before.db<<"\n"<<std::flush;
                    return false;
                }
            }
            const auto& grid=*cfg.grids.at(map);
            geo::Population scene{seen->monsters,{},here,int(role.number(51)),0,false,{}};
            const auto id=hunt_target_.select(scene,view.session,t.id,map,t.target_npc,6000);
            const auto* mob=scene.monster(id);
            const auto& rule=resource->second.rule;
            observability::trace("hunt","task=",t.id," progress=",active->progress," visible=",seen->monsters.size()," target=",id,
                " distance=",mob?(here-mob->point).length():-1.f," range=",rule.range);
            Pending p;p.task=t.id;p.map=map;p.db=active->db_id;p.progress=active->progress;p.npc=t.target_npc;p.actor=id;
            std::optional<ktmcore::serialization::Frame> packet;
            std::optional<gm::MoveCommand> movement;
            std::vector<geo::Position> destinations;
            if(mob&&(here-mob->point).length()<=rule.range&&grid.clear(here,mob->point)){
                auto& learned=seen->learned.front();
                if(!hunt_cooldown_.ready(learned.id,learned.start,learned.cooldown,now)){block("waiting for observed skill or action cooldown");return false;}
                // Only the local copy is normalized after the conservative gate.
                // The authoritative World skill projection is never mutated here.
                learned.start=0;learned.cooldown=0;
                geo::CombatSkills skills{seen->book,{},seen->learned,true,{role.number(16),role.number(18),role.number(20)},std::int64_t(now)};
                // Only one actual matching monster enters the core casting scene.
                scene.monsters=std::span<const geo::Monster>(mob,1);
                auto cast=hc::plan_cast(view,budget,scene,skills,rule.skill,rule.range,true,schema,now,now+cfg.reply_ms,intent("hunt-cast"));
                if(!cast.command){block(cast.result.reason);return false;}
                p.kind=Kind::hunt_cast;p.request=cast.command->request;p.attack=std::move(cast.command);p.hit.begin(*p.attack);
                packet=p.attack->packet;
            }else if(mob){
                // Approach a reachable point inside skill range with a margin
                // larger than movement arrival tolerance; do not cast at a
                // projected or static spawn identity.
                const auto delta=here-mob->point;const auto length=delta.length();
                if(length>0){auto point=mob->point+delta*(float(rule.range)*0.45f/length);
                    if(grid.walkable(point)&&grid.clear(point,mob->point))destinations.push_back(point);}
                if(destinations.empty()&&grid.walkable(mob->point))destinations.push_back(mob->point);
            }else{
                if(!hunt_wait_until_)hunt_wait_until_=now+cfg.reply_ms;
                if(now<hunt_wait_until_){block("waiting for visible quest monsters");return false;}
                // A walkable source anchor can still have no valid journey.
                // Try the bounded reviewed list nearest first; no candidate is
                // admitted until its route and duration pass the ordinary gates.
                for(const auto& spawn:resource->second.spawns){const auto distance=(here-spawn).length();
                    if(std::isfinite(distance)&&distance>cfg.limits.arrival_tolerance)destinations.push_back(spawn);}
                std::stable_sort(destinations.begin(),destinations.end(),[&](auto a,auto b){
                    return (here-a).length()<(here-b).length();});
            }
            if(!packet){
                std::string reason="no reachable hunt approach";
                const auto move_intent=intent("hunt-move");
                for(const auto& destination:destinations){
                    if((here-destination).length()<=cfg.limits.arrival_tolerance)continue;
                    auto move=gm::plan_move(view,budget,gm::terrain(cfg.grids.at(map),cfg.search_limit),destination,cfg.limits,schema,now,now+cfg.move_wait_ms,move_intent);
                    if(!move.command){reason=move.result.reason;continue;}
                    auto wait=gm::route_wait_ms(move.command->route_distance,role.number(50),cfg.move_wait_ms);
                    if(!wait){reason="hunt route exceeds bounded movement duration";continue;}
                    p.kind=Kind::move;p.target=destination;p.request=move.command->request;p.request.deadline_monotonic_ms=now+*wait;
                    packet=move.command->packet;movement=std::move(*move.command);hunt_wait_until_=0;
                    break;
                }
                if(!packet){block(reason);return false;}
            }
            auto before="task="+std::to_string(t.id)+";map="+std::to_string(map)+";monster="+std::to_string(t.target_npc)+";actor="+std::to_string(id)+";progress="+std::to_string(active->progress);
            if(p.attack)before+=";hp="+std::to_string(p.attack->target_hp_before);
            if(movement&&cfg.movement_policy){
                if(begin_movement(std::move(p),std::move(*movement),cfg,view,budget,schema,now,start,finish,send,"hunt-move")){
                    hunt_target_.admitted(id);++hunt_attempts_;
                    std::cout<<"main-step=QUEUED task="<<t.id<<" kind=move monster="<<t.target_npc<<" actor="<<id<<"\n"<<std::flush;
                }
                return false;
            }
            if(!start(p.request,before)){fail("hunt journal admission rejected");return false;}
            hunt_target_.admitted(id);
            ++hunt_attempts_;pending_=std::move(p);
            if(!send(packet->command,packet->body)){(void)unresolved(finish);fail("hunt send failed; no replay");return false;}
            std::cout<<"main-step=QUEUED task="<<t.id<<" kind="<<label(pending_->kind)<<" monster="<<t.target_npc<<" actor="<<id<<"\n"<<std::flush;
            return false;
        }
        const bool use=active&&t.target_type==4&&!mq::ready(t,*active);
        const bool buy=supply||(active&&t.target_type==3&&!mq::ready(t,*active));
        if(active&&t.target_type==5&&!mq::ready(t,*active)){block("waiting for server-observed transfer progress");return false;}
        const int code=supply?supply->rule.npc:active?(use||mq::ready(t,*active)?t.destination_npc:t.target_npc):t.source_npc;
        // For talk quests TargetMapCode is sometimes a stale hint even when
        // the NPC is in the current starter map. Require source NPC presence
        // in this map rather than infer a forced transfer from that hint.
        if(!cfg.grids.contains(map)){block("current map lacks verified collision metadata");return false;}
        auto target=cfg.landmark(map,code,here);
        const gm::MapGate* travel=nullptr;
        if(!target){
            std::vector<geo::MapId> goals;
            for(const auto& npc:cfg.spots(code))if(std::find(goals.begin(),goals.end(),npc.map)==goals.end())goals.push_back(npc.map);
            travel=gm::next_map_gate(cfg.gates,map,int(role.number(5)),goals,here);
            if(!travel){block("target NPC not reachable through verified level-eligible gates");return false;}
            target=travel->approach;
        }
        std::int64_t actor=-1;float best=std::numeric_limits<float>::max();
        if(!travel)for(const auto& [id,npc]:world.population.residents)
            if(npc&&npc->number(2)==code){
                geo::Position p{float(npc->number(5)),float(npc->number(6))};
                auto d=(here-p).length();if(d<best&&(*target-p).length()<=cfg.limits.arrival_tolerance){best=d;actor=id;}
            }
        if(probe_task_!=t.id||probe_map_!=map||probe_npc_!=code){
            probe_task_=t.id;probe_map_=map;probe_npc_=code;probe_next_=0;probe_after_=0;probe_point_.reset();
        }
        if(travel){probe_point_.reset();probe_after_=0;}
        else if(actor>=0||use){
            if(actor>=0&&probe_point_&&(here-*probe_point_).length()<=cfg.limits.arrival_tolerance&&
               (here-*target).length()<=cfg.npc_probe_radius+cfg.limits.arrival_tolerance)target=here;
            probe_point_.reset();probe_after_=0;
        }
        else if(cfg.npc_probes){
            // If the static NPC is not yet visible after reaching a verified
            // point, walk to another nearby point using the ordinary planner.
            // Every probe is journaled and must be proven on a fresh session.
            if(probe_point_)target=probe_point_;
            if((here-*target).length()<=cfg.limits.arrival_tolerance){
                if(!probe_after_)probe_after_=now+cfg.reply_ms;
                if(now>=probe_after_){
                    auto landmark=cfg.landmark(map,code,here);
                    auto next=mq::npc_probe(*cfg.grids.at(map),*landmark,here,cfg.npc_probe_radius,
                                            cfg.limits.arrival_tolerance,probe_next_,cfg.npc_probes);
                    if(next){probe_point_=next;target=next;probe_after_=0;
                        std::cout<<"main-npc-probe=QUEUED task="<<t.id<<" npc="<<code<<" attempt="<<probe_next_<<"\n"<<std::flush;}
                }
            }
        }
        Pending p;
        p.task=t.id;p.map=map;p.npc=code;p.actor=actor;p.target=*target;p.serial=observed_.serial();
        p.progress=active?active->progress:0;p.db=active?active->db_id:0;
        auto intent=[&](const char* op){return std::string("main-")+std::to_string(view.session.lease_epoch)+"-"+
            std::to_string(view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;};
        std::optional<ktmcore::serialization::Frame> packet;
        std::optional<gm::MoveCommand> movement;
        if((here-*target).length()>cfg.limits.arrival_tolerance){
            auto plan=gm::plan_move(view,budget,gm::terrain(cfg.grids.at(map),cfg.search_limit),*target,cfg.limits,
                                   schema,now,now+cfg.move_wait_ms,intent("move"));
            if(!plan.command){block(plan.result.reason);return false;}
            const auto wait=gm::route_wait_ms(plan.command->route_distance,role.number(50),cfg.move_wait_ms);
            if(!wait||now>UINT64_MAX-*wait){block("route duration exceeds bounded movement policy or speed unknown");return false;}
            p.kind=Kind::move;p.request=plan.command->request;p.request.deadline_monotonic_ms=now+*wait;
            packet=plan.command->packet;movement=std::move(*plan.command);
            std::cout<<"main-move-budget task="<<t.id<<" distance="<<plan.command->route_distance
                     <<" speed="<<role.number(50)<<" wait-ms="<<*wait<<"\n"<<std::flush;
        }else if(travel){
            const auto attempt=std::uint32_t(sequence_%UINT32_MAX)+1;
            auto plan=gm::plan_portal(view,budget,travel->gate,map,schema,attempt,now,now+cfg.reply_ms,intent("portal"));
            if(!plan.command){block(plan.result.reason);return false;}
            p.kind=Kind::portal;p.request=plan.command->request;p.gate=*travel;packet=std::move(plan.command->packet);
        }else if(!bag_settled(now)||!click_lock_over(now)){
            // Shop, quest item and NPC clicks share the server's click clock.
            block("waiting for post-login bag rewrite before click");return false;
        }else if(buy){
            auto item=mq::required_item(t);
            auto rule=supply||!item?cfg.shop_rules.end():cfg.shop_rules.find({map,code,*item});
            if((!supply&&rule==cfg.shop_rules.end())||actor<0||(supply&&supply->rule.map!=map)){block("no reviewed shop rule or observed shop NPC");return false;}
            p.shop=supply?supply->rule:rule->second;p.supply=supply.has_value();
            const auto& menu=observed_.menu();
            const bool tab=verified_shop_&&*verified_shop_==std::tuple{t.id,p.shop->tab,view.session.connection_generation}&&ec::reviewed_offer(*p.shop,world.shop);
            if(tab){
                p.kind=Kind::buy_item;
                p.request={view.session,supply?"main.supply.buy-food":"main.quest.buy-item",intent("buy-item"),now+cfg.reply_ms,true};
                p.buy=ec::plan_quest_purchase(*p.shop,view,p.request,supply?supply->required:t.target_num,now);
                if(!p.buy){block("shop quote or inventory/budget precondition not verified");return false;}
                packet=ktmcore::serialization::Frame{p.buy->packet.opcode,p.buy->packet.body};
            }else{
                auto choice=menu?menu->labels.find(p.shop->choice):std::map<std::int64_t,std::string>::const_iterator{};
                if(menu&&contracts::same_authority(menu->dialog.session,view.session)&&menu->dialog.actor_id==actor&&
                   menu->dialog.template_id==code&&!menu->dialog.select_reward&&choice!=menu->labels.end()&&choice->second==p.shop->choice_label){
                    packet=world.dialog_reply(schema,{menu->dialog.conversation_id,actor,{}},p.shop->choice,-1);
                    if(!packet){block("core rejected shop selection");return false;}
                    receiver.world.shop.close();verified_shop_.reset();p.kind=Kind::shop_select;
                }else{receiver.world.shop.close();verified_shop_.reset();p.kind=Kind::shop_open;}
                p.request={view.session,std::string("main.quest.")+label(p.kind),intent(label(p.kind)),now+cfg.reply_ms,true};
            }
        }else if(use){
            if(!item_click_ready(cfg,now)){block("waiting for shared source item-click gap before quest item");return false;}
            auto item=mq::required_item(t);auto rule=item?cfg.item_rules.find({map,*item}):cfg.item_rules.end();
            if(rule==cfg.item_rules.end()){block("no reviewed item use policy");return false;}
            p.use=mq::plan_use(t,*active,rule->second,world,observed_.serial());
            if(!p.use){block("item use preconditions not verified");return false;}
            const ktmcore::session::Outgoing out{schema,view.session.role_id,true};
            packet=out.use({p.use->item_db});
            if(!packet){block("core refused item use packet");return false;}
            p.kind=Kind::use_item;p.request={view.session,"main.quest.use-item",intent("use-item"),now+cfg.reply_ms*2,true};
        }else{
            if(actor<0){
                std::string why="waiting for observed NPC actor code="+std::to_string(code)+" map="+std::to_string(map)+
                    " here="+std::to_string(int(here.x))+","+std::to_string(int(here.y))+" residents=";
                unsigned n=0;for(const auto& [id,npc]:world.population.residents)if(npc&&n++<24)why+=std::to_string(npc->number(2))+"@"+std::to_string(npc->number(5))+","+std::to_string(npc->number(6))+";";
                block(std::move(why));return false;
            }
            const auto& menu=observed_.menu();
            auto decision=mq::talk_decision(t,active,menu?&*menu:nullptr,view.session,actor,code);
            switch(decision.action){
            case mq::TalkAction::open:p.kind=Kind::open;break;
            case mq::TalkAction::offer:p.kind=Kind::offer;break;
            case mq::TalkAction::accept:p.kind=Kind::accept;break;
            case mq::TalkAction::turnin:p.kind=Kind::turnin;break;
            case mq::TalkAction::complete:p.kind=Kind::complete;break;
            case mq::TalkAction::answer:p.kind=Kind::answer;break;
            default:block(decision.reason);return false;
            }
            if(p.kind==Kind::complete||p.kind==Kind::answer){
                if(!active||!mq::reward_capacity(t,world)||t.bound_coins!=0){
                    block("reward capacity/shape not verified");return false;
                }
                p.items=*mq::item_totals(world);p.gain=observed_.gained();p.silver=role.number(7);p.bound=role.number(41);
                if(t.target_type==5||t.target_type==2){auto item=mq::required_item(t);if(!item||mq::unequipped_count(world,*item)<t.target_num){block("transfer items absent");return false;}}
            }
            if(p.kind!=Kind::open){
                if(!menu){fail("dialog unexpectedly absent");return false;}
                auto choice=gameplay::npc::select(menu->dialog,view.session,code,actor,decision.choice);
                if(choice.kind!=gameplay::npc::Selection::Kind::choice){block(choice.reason);return false;}
                packet=world.dialog_reply(schema,{menu->dialog.conversation_id,actor,{}},choice.option,-1);
                if(!packet){block("core rejected dialog reply");return false;}
                observability::trace("dialog","reply id=",menu->dialog.conversation_id," actor=",actor," option=",choice.option);
            }
            p.request={view.session,std::string("main.quest.")+label(p.kind),intent(label(p.kind)),now+cfg.reply_ms,true};
        }
        auto before="task="+std::to_string(t.id)+";map="+std::to_string(map)+";db="+std::to_string(p.db)+
            ";actor="+std::to_string(actor)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(target->x))+";target-y="+std::to_string(int(target->y));
        if(p.gate)before+=";portal="+std::to_string(p.gate->gate.id)+";destination="+std::to_string(p.gate->gate.destination);
        if(p.buy)before+=";shop="+std::to_string(p.buy->rule.tab)+";offer="+std::to_string(p.buy->rule.offer)+";item="+std::to_string(p.buy->rule.item)+";before-count="+std::to_string(p.buy->before_count)+";before-bound-silver="+std::to_string(p.buy->before_balance)+";quantity="+std::to_string(p.buy->count)+";cost="+std::to_string(p.buy->count*p.buy->rule.price);
        if(p.use)before+=";item="+std::to_string(p.use->item)+";item-db="+std::to_string(p.use->item_db)+
            ";before-count="+std::to_string(p.use->before_count)+";progress="+std::to_string(p.use->progress);
        if(movement&&cfg.movement_policy){
            if(begin_movement(std::move(p),std::move(*movement),cfg,view,budget,schema,now,start,finish,send,"move"))
                std::cout<<"main-step=QUEUED task="<<t.id<<" kind=move npc="<<code<<"\n"<<std::flush;
            return false;
        }
        if(!start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return false;}
        pending_=std::move(p);
        bool ok=false;
        if(packet)ok=packet->command==160?send_item(cfg,now,packet->command,packet->body,send):send(packet->command,packet->body);
        else ok=ktmcore::session::perform(receiver,schema,{ktmcore::session::PlayAction::Kind::talk,actor},send)==ktmcore::session::ActionResult::sent;
        if(!ok){(void)unresolved(finish);fail("send failed; no replay");return false;}
        std::cout<<"main-step=QUEUED task="<<t.id<<" kind="<<label(pending_->kind)<<" npc="<<code<<"\n"<<std::flush;
        return false;
    }
};
}
