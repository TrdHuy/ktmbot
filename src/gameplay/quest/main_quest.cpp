// make_main_quest: hoạt động chính tuyến theo dữ liệu. Chép MainQuest::tick của src/worker/main_quest.hpp:
// chọn nhiệm vụ (main_goal), nhận/trả qua hội thoại NPC, dùng vật phẩm đã duyệt, dò quanh NPC chưa thấy,
// và giao phần đi lại cho Mover, săn quái cho Hunter, mua cho Buyer. Không gửi gói của con khác.
#include "contract/quest.hpp"
#include "item_objective.hpp"
#include "npc_approach.hpp"
#include "policy_values.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <openssl/sha.h>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace ktmbot::gameplay::quest {
namespace {
namespace geo=ktmcore::gameplay;

std::string sha256(std::string_view s){
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),digest);
    std::ostringstream out;out<<std::hex<<std::setfill('0');
    for(auto b:digest)out<<std::setw(2)<<unsigned(b);
    return out.str();
}
// Ô đi được theo Obs.txt của MapInfo (cùng luật với GridSet::walkable của đường cũ).
struct Walk {
    const contracts::MapInfo* map=nullptr;
    static bool usable(const contracts::MapInfo& m){
        auto padded=[](int e){return int(std::bit_ceil(unsigned((e-1)/20+1)));};
        return m.cell==20&&m.width>0&&m.height>0&&m.width<=81920&&m.height<=81920&&
            m.cols==padded(m.width)&&m.rows==padded(m.height)&&m.walkable.size()==std::size_t(m.cols)*std::size_t(m.rows);
    }
    bool walkable(geo::Position p)const{
        if(!map||!usable(*map)||!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.y<0||p.x>=map->width||p.y>=map->height)return false;
        const int x=int(p.x/20),y=int(p.y/20);
        return x<map->cols-1&&y<map->rows-1&&map->walkable[std::size_t(x)*map->rows+y]==1;
    }
};
// QuestDef -> Task. GameData chưa có phần thưởng, cấp tối đa, giới tính, phái, vị trí dùng vật phẩm:
// các trường đó để trống và rewards_known=false (xem AGENTS.md, mục thiếu contract).
Task task_from(const contracts::QuestDef& q,int prev){
    Task t;t.id=q.id;t.category=q.kind;t.prev=prev>0?prev:-1;t.next=q.next>0?q.next:-1;
    t.min_level=q.min_level;t.max_level=std::max(q.min_level,1000);
    t.source_npc=q.accept_npc;t.destination_npc=q.finish_npc;t.target_type=int(q.target);
    t.target_npc=q.target_id;t.target_num=q.target_count;
    t.source_map=q.accept_map;t.destination_map=q.finish_map;t.target_map=q.target_map;
    if(q.target_item>0)t.props=std::to_string(q.target_item);
    t.target_position="-1|-1";
    if(!q.answers.empty()&&q.answers.front()>0){
        t.question="?|";
        for(int i=1;i<=q.answers.front();++i){if(i>1)t.question+="\n";t.question+=i==q.answers.front()?"#":"-";}
    }
    return t;
}

class MainQuest final : public Activity {
    enum class Kind {open,offer,accept,turnin,complete,answer,use_item};
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind=Kind::open;
        int task=0,map=0,npc=0,progress=0;
        std::int64_t actor=-1,db=0;
        std::uint64_t serial=0;
        std::int64_t gain=0,silver=0,bound=0;
        std::map<int,std::int64_t> items;
        std::optional<UseObjective> use;
        std::uint64_t confirm_after=0;
    };
    Ports ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::string id_="main_quest";
    policy::Bounded limits_;
    Catalog tasks_;
    bool rewards_known_=false;
    std::map<std::pair<int,int>,ItemUseRule> item_rules_;
    unsigned npc_probes_=0;float npc_probe_radius_=0;
    std::uint64_t item_click_gap_=0;
    Observed observed_;
    std::optional<Pending> pending_;
    bool active_=true,moving_=false,hunting_=false,buying_=false;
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
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000,bag_rewrite_click_lock_ms=500;
    std::uint64_t bag_bound_at_=0,bag_rewritten_at_=0;
    bool bag_rewritten_=false;
    std::uint64_t item_click_at_=0,item_click_not_before_=0;

    bool click_lock_over(std::uint64_t now)const{
        return !bag_rewritten_||(now>=bag_rewritten_at_&&now-bag_rewritten_at_>=bag_rewrite_click_lock_ms);
    }
    bool bag_settled(std::uint64_t now)const{
        return bag_rewritten_||!bag_bound_at_||now<bag_bound_at_||now-bag_bound_at_<bag_rewrite_guard_ms||
            now-bag_bound_at_>=bag_rewrite_overdue_ms;
    }
    bool item_click_ready(std::uint64_t now)const{
        if(!click_lock_over(now))return false;
        return !item_click_gap_||(now&&now>=item_click_at_&&now>=item_click_not_before_&&now<=UINT64_MAX-item_click_gap_);
    }
    bool note_item_click(std::uint64_t now){
        if(!item_click_gap_)return true;
        if(!now||now<item_click_at_||now>UINT64_MAX-item_click_gap_)return false;
        item_click_at_=now;item_click_not_before_=std::max(item_click_not_before_,now+item_click_gap_);return true;
    }
    void block(std::string why){
        if(why!=last_reason_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_reason_=std::move(why);}
    }
    void fail(const std::string& why){failed_=true;last_reason_=why;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    static const char* label(Kind k){
        switch(k){case Kind::open:return "open";case Kind::offer:return "offer";case Kind::accept:return "accept";
            case Kind::turnin:return "turnin";case Kind::complete:return "complete";case Kind::answer:return "answer";case Kind::use_item:return "use-item";}
        return "invalid";
    }
    static bool same_role(const contracts::SessionIdentity& a,const contracts::SessionIdentity& b){
        return a.bot_id==b.bot_id&&a.world_id==b.world_id&&a.role_id==b.role_id&&a.lease_epoch==b.lease_epoch;
    }
    bool unresolved(const contracts::FinishIntent& finish,std::string reason="mainline lost receipt; no replay"){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},pending_->request.session,reason,false);
    }
    // Nhiệm vụ server báo (đang làm, đã xong) mà catalog dựng từ GameData chưa có thì thêm từ GameData.
    void ensure_known(){
        if(rewards_known_||!data_)return;
        auto add=[&](int id){if(!tasks_.find(id))if(const auto* q=data_->quest(id))(void)tasks_.add(task_from(*q,-1));};
        for(const auto& [id,a]:observed_.active_tasks())add(id);
        for(int id:observed_.completed_tasks())add(id);
    }
    void bind(GameIo& io){
        if(!io.view.server_state||observed_.valid_for(io.view.session))return;
        auto& world=io.receiver.world;
        for(const auto& [key,rule]:item_rules_)world.items.insert(rule.item);
        observed_.bind(world,io.view.session);
        bag_bound_at_=0;bag_rewritten_=false;bag_rewritten_at_=0;
        ensure_known();
    }
    std::vector<contracts::NpcSpot> spots(int code)const{
        std::vector<contracts::NpcSpot> out;
        if(!data_||code<=0)return out;
        for(const auto& n:data_->npcs(code)){
            const Walk w{data_->map(n.map)};
            if(n.npc==code&&w.walkable({float(n.at.x),float(n.at.y)}))out.push_back(n);
        }
        return out;
    }
    std::optional<geo::Position> landmark(int map,int code,geo::Position here)const{
        std::optional<geo::Position> best;float distance=std::numeric_limits<float>::max();
        for(const auto& n:spots(code))if(n.map==map){
            const geo::Position p{float(n.at.x),float(n.at.y)};
            auto d=(p-here).length();if(d<distance){best=p;distance=d;}
        }
        return best;
    }
    // Đường cũ chỉ nhận nhiệm vụ đánh quái khi có quái thường trên map cho đánh (map hiện tại hoặc map đích).
    bool can_hunt(int map,const Task& t)const{
        if(!data_||!data_->basic_attack())return false;
        for(const auto& s:data_->spawns(t.target_npc)){
            const auto* m=data_->map(s.map);
            if(!m||!s.ordinary||!m->allow_attack||!Walk::usable(*m))continue;
            if(t.target_map>0&&t.target_map!=s.map)continue;
            (void)map;return true;
        }
        return false;
    }
    std::string intent(const GameIo& io,const char* op){
        return std::string("main-")+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;
    }
    TickResult port_result(TickResult r,const CapabilityStatus& status,const char* what){
        if(r==TickResult::reload)return r;
        if(r==TickResult::failed){fail(std::string(what)+": "+status.reason);return TickResult::failed;}
        return TickResult::working;
    }
    TickResult drive_mover(GameIo& io){
        const auto r=ports_.mover.tick(io);
        if(r==TickResult::reload||r==TickResult::failed)return port_result(r,ports_.mover.status(),"movement");
        if(ports_.mover.status().busy)return TickResult::working;
        moving_=false;
        if(ports_.mover.arrived())next_=io.now_ms;
        else if(!ports_.mover.status().reason.empty())block(ports_.mover.status().reason);
        return TickResult::working;
    }
    TickResult drive_hunter(GameIo& io){
        const auto r=ports_.hunter.tick(io);
        if(r==TickResult::reload||r==TickResult::failed)return port_result(r,ports_.hunter.status(),"hunt");
        return TickResult::working;
    }
    TickResult drive_buyer(GameIo& io){
        const auto r=ports_.buyer.tick(io);
        if(r==TickResult::reload||r==TickResult::failed)return port_result(r,ports_.buyer.status(),"purchase");
        if(r==TickResult::done||r==TickResult::idle){buying_=false;next_=io.now_ms+limits_.decision_ms;}
        return TickResult::working;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const auto* task=tasks_.find(p.task);
        if(!task||!same_role(p.request.session,view.session)){fail("pending task authority changed");return TickResult::failed;}
        if(view.session.connection_generation>p.request.session.connection_generation){
            fail("unexpected generation change; no replay");return TickResult::failed;
        }
        const auto* active=observed_.active(p.task);
        const auto& menu=observed_.menu();
        const bool new_menu=menu&&menu->serial>p.serial&&menu->dialog.actor_id==p.actor&&
            menu->dialog.template_id==p.npc&&!menu->dialog.select_reward;
        auto param=[&]()->std::string{
            if(!new_menu)return {};
            auto it=menu->params.find(p.task);return it==menu->params.end()?std::string{}:it->second;
        };
        bool proof=false,turned=false;
        switch(p.kind){
        case Kind::open:
            if(active&&task->target_type!=8)proof=new_menu&&quest::ready(*task,*active)&&param()=="END|STEP1";
            else if(active&&task->target_type==8)
                proof=new_menu&&(param()=="END|STEP1"||(menu->dialog.choices.contains(100)&&quiz_answer(task->question).has_value()));
            else proof=new_menu&&menu->dialog.choices.contains(p.task)&&param()=="ACCPECT|STEP1";
            break;
        case Kind::offer:
            if(task->target_type==8)proof=active&&active->db_id>0&&new_menu&&menu->dialog.choices.contains(100);
            else proof=new_menu&&param()=="ACCPECT|STEP2"&&menu->dialog.choices.contains(p.task);
            break;
        case Kind::accept:proof=active&&active->db_id>0;break;
        case Kind::use_item: {
            if(!p.use||!active||active->db_id!=p.use->task_db||map!=p.map){
                (void)unresolved(io.finish);fail("use-item task authority changed");return TickResult::failed;
            }
            if(!p.use->selected){
                const auto& im=observed_.item_menu();
                auto rule=item_rules_.find({map,p.use->item});
                if(im&&im->serial>p.use->menu_serial&&rule!=item_rules_.end()){
                    if(!p.confirm_after)p.confirm_after=now+limits_.decision_ms;
                    if(now>=p.confirm_after){
                        auto packet=confirm_use(*p.use,rule->second,*im,view.session,world,io.schema);
                        if(!packet){(void)unresolved(io.finish);fail("unexpected item dialog; no selection sent");return TickResult::failed;}
                        p.use->selected=true;
                        if(!io.send(packet->command,packet->body)){(void)unresolved(io.finish);fail("item confirmation send failed; no replay");return TickResult::failed;}
                        std::cout<<"main-item-confirm=QUEUED task="<<p.task<<" item="<<p.use->item<<" db="<<p.use->item_db<<"\n"<<std::flush;
                    }
                }
            }else proof=used(*p.use,active,world);
            break;
        }
        case Kind::turnin:proof=new_menu&&menu->dialog.choices.size()==1&&menu->dialog.choices.contains(p.task)&&param().empty();break;
        case Kind::complete:case Kind::answer:
            // GameData chưa có phần thưởng: khi đó chỉ đòi server báo xong và nhiệm vụ không còn đang làm.
            proof=observed_.completed(p.task)&&!active&&(!rewards_known_||rewards_observed(*task,p.items,world,
                 observed_.gained()-p.gain,p.silver,p.bound));
            turned=proof;break;
        }
        if(!proof){
            if(now>=p.request.deadline_monotonic_ms){(void)unresolved(io.finish);fail("server postcondition timed out; no replay");return TickResult::failed;}
            return TickResult::working;
        }
        if(p.kind==Kind::use_item&&!note_item_click(now)){
            (void)unresolved(io.finish,"item-click confirmation clock unavailable");fail("item-click confirmation clock unavailable");return TickResult::failed;
        }
        std::string evidence=std::string("server ")+label(p.kind)+" task="+std::to_string(p.task)+
            ";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+";level="+std::to_string(role.number(5));
        if(p.use)evidence+=";item="+std::to_string(p.use->item)+";db="+std::to_string(p.use->item_db)+
            ";consumed=1;progress="+std::to_string(active->progress);
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<p.task<<" kind="<<label(p.kind)<<" generation="
                 <<view.session.connection_generation<<"\n"<<std::flush;
        const auto task_id=p.task;pending_.reset();next_=now+limits_.decision_ms;last_reason_.clear();
        if(turned){
            ++completed_;
            std::cout<<"main-task=COMPLETE task="<<task_id<<" count="<<completed_<<" level="<<role.number(5)
                     <<" xp="<<role.number(9)<<"\n"<<std::flush;
            if(limits_.max_completed&&completed_>=limits_.max_completed){
                final_task_=task_id;final_level_=role.number(5);final_xp_=role.number(9);
                final_generation_=view.session.connection_generation;final_reload_=true;return TickResult::reload;
            }
        }
        return TickResult::working;
    }
public:
    MainQuest(const PolicyValues& values,std::shared_ptr<const contracts::GameData> data,Ports ports)
        :ports_(ports),data_(std::move(data)){
        std::string error;
        auto v=policy::bounded_quest_policy(values,error);
        if(!v){fail(error);return;}
        limits_=*v;
        if(!data_){fail("main quest requires loaded game data");return;}
        if(const auto* xml=policy::text(values,"SystemTasks.xml")){
            // Cùng nguồn với đường cũ (Config/KT_Task/SystemTasks.xml của server): đủ phần thưởng và điều kiện.
            auto loaded=Catalog::load(*xml,sha256(*xml),error);
            if(!loaded){fail("invalid quest XML: "+error);return;}
            tasks_=std::move(*loaded);rewards_known_=true;
        }else{
            tasks_=Catalog(data_->source_sha());
            int prev=-1;
            for(int id:data_->main_line()){
                if(const auto* q=data_->quest(id))(void)tasks_.add(task_from(*q,prev));
                prev=id;
            }
        }
        if(const auto* text=policy::text(values,"item-use")){
            std::istringstream rules(*text);ItemUseRule rule;
            while(rules>>rule.map>>rule.item>>rule.min_level>>rule.choice>>rule.script_sha>>std::quoted(rule.choice_label)){
                const auto* m=data_->map(rule.map);
                if(!rule.valid()||!m||!Walk::usable(*m)||item_rules_.size()>=1024||
                   !item_rules_.emplace(std::pair{rule.map,rule.item},rule).second){fail("invalid item use rule");return;}
            }
            if(!rules.eof()||item_rules_.empty()){fail("invalid item use index");return;}
        }
        if(const auto* text=policy::text(values,"npc-probe")){
            std::istringstream probe(*text);std::string extra;
            if(!(probe>>npc_probes_>>npc_probe_radius_)||(probe>>extra)||npc_probes_==0||npc_probes_>8||
               !std::isfinite(npc_probe_radius_)||npc_probe_radius_<=limits_.arrival_tolerance*2||npc_probe_radius_>1000){
                fail("invalid NPC probe policy");return;
            }
        }
        // Khoảng cách click vật phẩm dùng chung của server (cột item_click_ms trong combat-potions.txt).
        if(const auto* text=policy::text(values,"combat-potions")){
            std::istringstream lines(*text);std::string line;
            while(std::getline(lines,line)){
                std::istringstream row(line);std::string kind;std::uint64_t f[7]{};
                if(row>>kind&&kind=="item"&&row>>f[0]>>f[1]>>f[2]>>f[3]>>f[4]>>f[5]>>f[6])item_click_gap_=std::max(item_click_gap_,f[6]);
            }
        }
    }
    [[nodiscard]] const std::string& id()const override{return id_;}
    [[nodiscard]] bool ready(const GameIo&)const override{return !failed_&&!done_;}
    void set_active(bool active)override{active_=active;}
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(done_)return TickResult::done;
        bind(io);
        const auto& view=io.view;const auto now=io.now_ms;
        if(!bag_bound_at_)bag_bound_at_=now;
        if(moving_)return drive_mover(io);
        if(buying_)return drive_buyer(io);
        if(hunting_&&ports_.hunter.status().busy)return drive_hunter(io);
        if(!io.budget.can_dispatch(view)||!observed_.valid_for(view.session)||!io.start||!io.finish){
            block("authority/policy unavailable");return TickResult::idle;
        }
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        if(final_reload_){
            if(view.session.connection_generation<=final_generation_)return TickResult::working;
            if(!observed_.loaded_completion(final_task_,final_level_,final_xp_)){fail("final quest state did not persist");return TickResult::failed;}
            done_=true;
            std::cout<<"main-quest=PASS count="<<completed_<<" last="<<final_task_<<" level="<<final_level_
                     <<" xp="<<final_xp_<<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation
                     <<" config_sha="<<tasks_.source_sha()<<"\n"<<std::flush;
            return TickResult::done;
        }
        if(pending_)return tick_pending(io);
        if(now<next_)return hunting_?drive_hunter(io):TickResult::idle;
        next_=now+limits_.decision_ms;
        if(role.number(16)<=0){block("role dead; revive capability unavailable");return TickResult::idle;}
        if(!active_){
            if(hunting_){ports_.hunter.stop();hunting_=false;}
            block("activity switched off");return TickResult::idle;
        }
        ensure_known();
        auto goal=main_goal(tasks_,observed_,int(role.number(5)),int(role.number(3)),int(role.number(4)));
        if(!goal.task){block(goal.reason);return TickResult::idle;}
        const auto& t=*goal.task;
        if(!supported_main_target(t.target_type)){block("target type "+std::to_string(t.target_type)+" not yet dispatched");return TickResult::idle;}
        const auto* active=observed_.active(t.id);
        if(!active&&(t.target_type==1||t.target_type==2)&&!can_hunt(map,t)){
            block("hunt capability not enabled for this map/monster");return TickResult::idle;
        }
        const bool hunt=active&&(t.target_type==1||t.target_type==2)&&!quest::ready(t,*active);
        if(!hunt&&hunting_){ports_.hunter.stop();hunting_=false;}
        if(hunt){
            const auto item=t.target_type==2?required_item(t):std::nullopt;
            HuntGoal h{t.target_map>0?t.target_map:0,t.target_npc,t.target_type==1?t.target_num:0,item.value_or(0),
                       t.target_type==2?t.target_num:0,std::to_string(t.id)};
            if(!ports_.hunter.hunt(h)){block("hunt capability not enabled for this map/monster");return TickResult::idle;}
            hunting_=true;
            return drive_hunter(io);
        }
        const bool use=active&&t.target_type==4&&!quest::ready(t,*active);
        const bool buy=active&&t.target_type==3&&!quest::ready(t,*active);
        if(active&&t.target_type==5&&!quest::ready(t,*active)){block("waiting for server-observed transfer progress");return TickResult::idle;}
        if(buy){
            auto item=required_item(t);
            if(!item){block("no reviewed shop rule or observed shop NPC");return TickResult::idle;}
            contracts::ShopOffer offer;offer.npc=t.target_npc;offer.item=*item;offer.currency="bound_silver";
            if(!ports_.buyer.buy({offer,t.target_num,0,false,"task="+std::to_string(t.id)})){
                block("no reviewed shop rule or observed shop NPC");return TickResult::idle;
            }
            buying_=true;return drive_buyer(io);
        }
        const int code=active?(use||quest::ready(t,*active)?t.destination_npc:t.target_npc):t.source_npc;
        if(!data_->map(map)||!Walk::usable(*data_->map(map))){block("current map lacks verified collision metadata");return TickResult::idle;}
        auto target=landmark(map,code,here);
        if(!target){
            // NPC ở map khác: Mover tìm cổng đủ cấp và đi từng chặng.
            for(const auto& spot:spots(code))
                if(ports_.mover.go({spot.map,spot.at,0,"task="+std::to_string(t.id)+" npc="+std::to_string(code)})){
                    moving_=true;probe_point_.reset();probe_after_=0;return drive_mover(io);
                }
            block("target NPC not reachable through verified level-eligible gates");return TickResult::idle;
        }
        std::int64_t actor=-1;float best=std::numeric_limits<float>::max();
        for(const auto& [id,npc]:world.population.residents)
            if(npc&&npc->number(2)==code){
                geo::Position p{float(npc->number(5)),float(npc->number(6))};
                auto d=(here-p).length();if(d<best&&(*target-p).length()<=limits_.arrival_tolerance){best=d;actor=id;}
            }
        if(probe_task_!=t.id||probe_map_!=map||probe_npc_!=code){
            probe_task_=t.id;probe_map_=map;probe_npc_=code;probe_next_=0;probe_after_=0;probe_point_.reset();
        }
        if(actor>=0||use){
            if(actor>=0&&probe_point_&&(here-*probe_point_).length()<=limits_.arrival_tolerance&&
               (here-*target).length()<=npc_probe_radius_+limits_.arrival_tolerance)target=here;
            probe_point_.reset();probe_after_=0;
        }else if(npc_probes_){
            if(probe_point_)target=probe_point_;
            if((here-*target).length()<=limits_.arrival_tolerance){
                if(!probe_after_)probe_after_=now+limits_.reply_ms;
                if(now>=probe_after_){
                    auto mark=landmark(map,code,here);
                    const Walk walk{data_->map(map)};
                    auto next=npc_probe(walk,*mark,here,npc_probe_radius_,limits_.arrival_tolerance,probe_next_,npc_probes_);
                    if(next){probe_point_=next;target=next;probe_after_=0;
                        std::cout<<"main-npc-probe=QUEUED task="<<t.id<<" npc="<<code<<" attempt="<<probe_next_<<"\n"<<std::flush;}
                }
            }
        }
        if((here-*target).length()>limits_.arrival_tolerance){
            if(!ports_.mover.go({map,{int(target->x),int(target->y)},0,"task="+std::to_string(t.id)+" npc="+std::to_string(code)})){
                block("target NPC not reachable through verified level-eligible gates");return TickResult::idle;
            }
            moving_=true;return drive_mover(io);
        }
        if(!bag_settled(now)||!click_lock_over(now)){block("waiting for post-login bag rewrite before click");return TickResult::idle;}
        Pending p;
        p.task=t.id;p.map=map;p.npc=code;p.actor=actor;p.serial=observed_.serial();
        p.progress=active?active->progress:0;p.db=active?active->db_id:0;
        std::optional<ktmcore::serialization::Frame> packet;
        if(use){
            if(!item_click_ready(now)){block("waiting for shared source item-click gap before quest item");return TickResult::idle;}
            auto item=required_item(t);auto rule=item?item_rules_.find({map,*item}):item_rules_.end();
            if(rule==item_rules_.end()){block("no reviewed item use policy");return TickResult::idle;}
            p.use=plan_use(t,*active,rule->second,world,observed_.serial());
            if(!p.use){block("item use preconditions not verified");return TickResult::idle;}
            const ktmcore::session::Outgoing out{io.schema,view.session.role_id,true};
            packet=out.use({p.use->item_db});
            if(!packet){block("core refused item use packet");return TickResult::idle;}
            p.kind=Kind::use_item;p.request={view.session,"main.quest.use-item",intent(io,"use-item"),now+limits_.reply_ms*2,true};
        }else{
            if(actor<0){
                std::string why="waiting for observed NPC actor code="+std::to_string(code)+" map="+std::to_string(map)+
                    " here="+std::to_string(int(here.x))+","+std::to_string(int(here.y))+" residents=";
                unsigned n=0;for(const auto& [id,npc]:world.population.residents)if(npc&&n++<24)why+=std::to_string(npc->number(2))+"@"+std::to_string(npc->number(5))+","+std::to_string(npc->number(6))+";";
                block(std::move(why));return TickResult::idle;
            }
            const auto& menu=observed_.menu();
            auto decision=talk_decision(t,active,menu?&*menu:nullptr,view.session,actor,code);
            switch(decision.action){
            case TalkAction::open:p.kind=Kind::open;break;
            case TalkAction::offer:p.kind=Kind::offer;break;
            case TalkAction::accept:p.kind=Kind::accept;break;
            case TalkAction::turnin:p.kind=Kind::turnin;break;
            case TalkAction::complete:p.kind=Kind::complete;break;
            case TalkAction::answer:p.kind=Kind::answer;break;
            default:block(decision.reason);return TickResult::idle;
            }
            if(p.kind==Kind::complete||p.kind==Kind::answer){
                if(!active||(rewards_known_&&!reward_capacity(t,world))||!item_totals(world)||t.bound_coins!=0){
                    block("reward capacity/shape not verified");return TickResult::idle;
                }
                p.items=*item_totals(world);p.gain=observed_.gained();p.silver=role.number(7);p.bound=role.number(41);
                if(t.target_type==5||t.target_type==2){auto item=required_item(t);if(!item||unequipped_count(world,*item)<t.target_num){block("transfer items absent");return TickResult::idle;}}
            }
            if(p.kind!=Kind::open){
                if(!menu){fail("dialog unexpectedly absent");return TickResult::failed;}
                auto choice=npc::select(menu->dialog,view.session,code,actor,decision.choice);
                if(choice.kind!=npc::Selection::Kind::choice){block(choice.reason);return TickResult::idle;}
                packet=world.dialog_reply(io.schema,{menu->dialog.conversation_id,actor,{}},choice.option,-1);
                if(!packet){block("core rejected dialog reply");return TickResult::idle;}
            }
            p.request={view.session,std::string("main.quest.")+label(p.kind),intent(io,label(p.kind)),now+limits_.reply_ms,true};
        }
        auto before="task="+std::to_string(t.id)+";map="+std::to_string(map)+";db="+std::to_string(p.db)+
            ";actor="+std::to_string(actor)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(target->x))+";target-y="+std::to_string(int(target->y));
        if(p.use)before+=";item="+std::to_string(p.use->item)+";item-db="+std::to_string(p.use->item_db)+
            ";before-count="+std::to_string(p.use->before_count)+";progress="+std::to_string(p.use->progress);
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        const auto kind=p.kind;
        pending_=std::move(p);
        bool ok=false;
        if(packet){
            if(packet->command==160)ok=item_click_ready(now)&&note_item_click(now)&&io.send(packet->command,packet->body);
            else ok=io.send(packet->command,packet->body);
        }else ok=ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,actor},io.send)==ktmcore::session::ActionResult::sent;
        if(!ok){(void)unresolved(io.finish);fail("send failed; no replay");return TickResult::failed;}
        std::cout<<"main-step=QUEUED task="<<t.id<<" kind="<<label(kind)<<" npc="<<code<<"\n"<<std::flush;
        return TickResult::working;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        if(!io.view.server_state)return;
        if(!observed_.valid_for(io.view.session)){
            for(const auto& [key,rule]:item_rules_)io.receiver.world.items.insert(rule.item);
            observed_.bind(io.receiver.world,io.view.session);
            bag_bound_at_=0;bag_rewritten_=false;bag_rewritten_at_=0;
        }
        observed_.observe(frame.command,ev,*io.view.server_state,io.view.session,io.now_ms);
        if(frame.command==237&&ev.goods.reload){bag_rewritten_=true;bag_rewritten_at_=io.now_ms;}
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        if(pending_){(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
    }
    [[nodiscard]] CapabilityStatus status()const override{
        const bool busy=bool(pending_)||final_reload_||(moving_&&ports_.mover.status().busy)||
            (buying_&&ports_.buyer.status().busy)||(hunting_&&ports_.hunter.status().busy);
        return {busy,last_reason_};
    }
};
} // namespace

std::unique_ptr<Activity> make_main_quest(const PolicyValues& policy,std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<MainQuest>(policy,std::move(data),ports);
}
bool supported(ktmbot::contracts::QuestTarget target){return supported_main_target(int(target));}
} // namespace ktmbot::gameplay::quest
