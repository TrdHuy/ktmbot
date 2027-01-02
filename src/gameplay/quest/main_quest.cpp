// make_main_quest: hoạt động chính tuyến theo dữ liệu. Chép MainQuest::tick của src/worker/main_quest.hpp:
// chọn nhiệm vụ (main_goal), nhận/trả qua hội thoại NPC, dùng vật phẩm theo dịch vụ consume của GameData, dò quanh
// NPC chưa thấy, và giao phần đi lại cho Mover, săn quái cho Hunter, mua cho Buyer, vào phái cho Builder (B3),
// chế đồ cho Crafter (B4). Không gửi gói của con khác.
#include "contract/quest.hpp"
#include "boss_trip.hpp"
#include "item_objective.hpp"
#include "npc_approach.hpp"
#include "too_strong.hpp"
#include <ktmcore/gameplay/graph.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <algorithm>
#include <climits>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace ktmbot::gameplay::quest {
namespace {
namespace geo=ktmcore::gameplay;

// Ghép số thành chuỗi cho vết (trace), như observability::trace của đường cũ.
template<class... A> void trace(const GameIo& io,std::string_view kind,const A&... parts){
    if(!io.trace||!io.trace->enabled())return;
    std::ostringstream out;(out<<...<<parts);io.trace->add(kind,out.str());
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
// QuestDef (GameData tra từ config server lúc chạy) -> Task của engine chính tuyến: cùng ý nghĩa với các
// attribute SystemTasks.xml mà Catalog::load của đường cũ đọc.
Task task_from(const contracts::QuestDef& q){
    Task t;t.id=q.id;t.category=q.kind;t.prev=q.prev>0?q.prev:-1;t.next=q.next>0?q.next:-1;
    t.min_level=q.min_level;t.max_level=q.max_level>0?q.max_level:INT_MAX;t.sex=q.sex;t.faction=q.faction;
    t.source_npc=q.accept_npc;t.destination_npc=q.finish_npc;t.target_type=int(q.target);
    t.target_npc=q.target_id;t.target_num=q.target_count;
    t.source_map=q.accept_map;t.destination_map=q.finish_map;t.target_map=q.target_map;
    // Engine chỉ nhận đúng một vật phẩm mục tiêu (required_item); nhiều món thì để chuỗi ghép để bị chặn rõ.
    if((q.target==contracts::QuestTarget::monster_drop||(q.target==contracts::QuestTarget::crafting&&q.target_items.empty()))&&
       q.target_item>0)t.props=std::to_string(q.target_item);
    else for(std::size_t i=0;i<q.target_items.size();++i)t.props+=(i?",":"")+std::to_string(q.target_items[i].item);
    t.target_position=q.target_pos?std::to_string(q.target_pos->x)+"|"+std::to_string(q.target_pos->y):"-1|-1";
    t.question=q.question;
    t.experience=q.reward.exp;t.silver=q.reward.silver;t.bound_silver=q.reward.bound_silver;t.bound_coins=q.reward.bound_coins;
    for(std::size_t i=0;i<q.reward.items.size();++i)
        t.reward_items+=(i?"#":"")+std::to_string(q.reward.items[i].item)+","+std::to_string(q.reward.items[i].count);
    if(q.reward.other)t.other_rewards="1";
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
    std::uint64_t decision_ms()const{return std::uint64_t(config_->integer("decision_ms"));}
    std::uint64_t reply_ms()const{return std::uint64_t(config_->integer("reply_ms"));}
    float arrival_tolerance()const{return float(config_->integer("arrival_tolerance"));}
    // Dò quanh vị trí NPC trong config khi không thấy NPC (thay file npc-probe.txt): 0 điểm là không dò.
    unsigned npc_probes()const{return unsigned(config_->integer("npc_probe_attempts"));}
    float npc_probe_radius()const{return float(config_->number("npc_probe_radius"));}
    std::string id_="main_quest";
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    Catalog tasks_;
    int current_task_=0,joining_task_=0;   // nhiệm vụ đã giao Builder việc vào phái
    std::uint64_t traced_menu_=0;
    Observed observed_;
    std::optional<Pending> pending_;
    bool active_=true,moving_=false,hunting_=false,buying_=false,crafting_=false;
    bool refused_=false;   // đã nhận câu "quá sức" của Hunter; tới lần giao săn kế, câu đó là chuyện cũ
    int crafting_task_=0;   // nhiệm vụ đã giao Crafter (mỗi nhiệm vụ một lần)
    // Contract hái vật: nhiệm vụ thu thập (TaskType 7) đang giao Gatherer; gather_stopped_: đã stop(), chờ lần bấm dở đóng.
    bool gathering_=false,gather_stopped_=false;
    int gathering_task_=0;
    PowerWall wall_;   // con quái quá sức đang phải dừng (KiemTheMobile#298)
    BossTrip trip_;    // đi hạ trùm cùng đội (KiemTheMobile#318)
    std::uint64_t next_=0,sequence_=0;
    unsigned completed_=0;
    // Bước hết giờ liên tiếp, và số thứ tự hội thoại cuối trước đó: hội thoại cũ có thể server đã đóng, phải mở lại.
    unsigned misses_=0;std::uint64_t stale_menu_=0;
    bool failed_=false,done_=false;
    std::string last_reason_;
    // Đứng chờ quá reply_ms mà không làm được gì (AGENTS.md "Nhường chỗ khi chưa có việc"): tạm thôi, ready trả false.
    std::uint64_t idle_since_=0,pause_until_=0;
    unsigned pauses_=0;int paused_task_=0;std::int64_t paused_level_=0;
    std::string pause_reason_;
    bool settling_=false;                // nhịp này chỉ chờ một khoảng có hạn (túi, nhịp bấm, quyền gửi): không phải đứng im
    int probe_task_=0,probe_map_=0,probe_npc_=0;
    std::size_t probe_next_=0;
    std::uint64_t probe_after_=0;
    std::optional<geo::Position> probe_point_;
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000,bag_rewrite_click_lock_ms=500;
    std::uint64_t bag_bound_at_=0,bag_rewritten_at_=0;
    bool bag_rewritten_=false;

    bool click_lock_over(std::uint64_t now)const{
        return !bag_rewritten_||(now>=bag_rewritten_at_&&now-bag_rewritten_at_>=bag_rewrite_click_lock_ms);
    }
    bool bag_settled(std::uint64_t now)const{
        return bag_rewritten_||!bag_bound_at_||now<bag_bound_at_||now-bag_bound_at_<bag_rewrite_guard_ms||
            now-bag_bound_at_>=bag_rewrite_overdue_ms;
    }
    // Click vật phẩm (gói 160) theo nhịp chung với sống sót; click NPC chỉ chờ khóa sau khi server ghi lại túi.
    bool item_click_ready(std::uint64_t now)const{return ports_.clicks.ready(now);}
    bool note_item_click(std::uint64_t now){if(!now)return false;ports_.clicks.note(now);return true;}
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
    // Nhiệm vụ server báo (đang làm, đã xong) mà catalog dựng từ main_line() chưa có thì thêm từ GameData.
    void ensure_known(){
        if(!data_)return;
        auto add=[&](int id){if(!tasks_.find(id))if(const auto* q=data_->quest(id))(void)tasks_.add(task_from(*q));};
        for(const auto& [id,a]:observed_.active_tasks())add(id);
        for(int id:observed_.completed_tasks())add(id);
    }
    void bind(GameIo& io){
        if(!io.view.server_state||observed_.valid_for(io.view.session))return;
        auto& world=io.receiver.world;
        for(const auto& s:data_->services(contracts::NpcServiceKind::consume))world.items.insert(s.item);
        observed_.bind(world,io.view.session);stale_menu_=0;
        bag_bound_at_=0;bag_rewritten_=false;bag_rewritten_at_=0;joining_task_=0;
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
    // Số chặng cổng từ map tới từng chỗ đặt NPC, chỉ qua cổng tới map không phải phụ bản và đủ cấp.
    // Mover vẫn tự kiểm đường đi thật; đây chỉ là thứ tự thử.
    std::vector<contracts::NpcSpot> nearest_first(std::vector<contracts::NpcSpot> all,int map,int level)const{
        ktmcore::gameplay::MapGraph graph;
        for(const auto& g:data_->gates()){
            const auto* to=data_->map(g.to_map);
            if(to&&!to->copy_scene&&g.from_map!=g.to_map&&to->level<=level)graph.add(g.from_map,g.to_map,1);
        }
        auto hops=[&](int goal)->std::size_t{
            if(goal==map)return 0;
            const ktmcore::gameplay::MapId goals[]{goal};
            const auto path=graph.path(map,goals);
            return path.size()<2?SIZE_MAX:path.size()-1;
        };
        std::vector<std::pair<std::size_t,contracts::NpcSpot>> ranked;
        for(auto& n:all)ranked.emplace_back(hops(n.map),n);
        std::stable_sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        std::vector<contracts::NpcSpot> out;
        for(auto& [h,n]:ranked)out.push_back(n);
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
    MainGoal goal_for(const ktmcore::state::Entity& role,int faction)const{
        return main_goal(tasks_,observed_,int(role.number(5)),int(role.number(3)),faction);
    }
    // Đang tạm thôi nhiệm vụ này; đổi nhiệm vụ hoặc lên cấp thì hết ngay.
    bool paused(std::uint64_t now,int task,std::int64_t level)const{
        return now<pause_until_&&task==paused_task_&&level==paused_level_;
    }
    // Vì sao chưa có việc, để dashboard hiện khi không hoạt động nào chạy.
    std::string waiting_reason(const GameIo& io)const{
        if(!config_->flag("activity_main_quest"))return "activity switched off";
        const auto& role=io.view.server_state->character.role;
        const auto goal=goal_for(role,io.view.joined_faction());
        if(!goal.task)return goal.reason;
        return paused(io.now_ms,goal.task->id,role.number(5))?pause_reason_:"activity switched off";
    }
    void note_idle(const GameIo& io){
        const auto* world=io.view.server_state;
        if(!active_||failed_||done_||wall_.stopped()||status().busy||settling_||last_reason_.empty()||!world||world->character.role.number(16)<=0){idle_since_=0;return;}
        if(!idle_since_){idle_since_=io.now_ms;return;}
        if(io.now_ms-idle_since_<reply_ms())return;
        const auto& role=world->character.role;
        const auto goal=goal_for(role,io.view.joined_faction());
        idle_since_=0;
        if(!goal.task)return;   // ready đã trả false
        if(paused_task_!=goal.task->id||paused_level_!=role.number(5))pauses_=0;
        paused_task_=goal.task->id;paused_level_=role.number(5);pause_reason_=last_reason_;
        pauses_=std::min(pauses_+1,4u);pause_until_=io.now_ms+(reply_ms()<<pauses_);
        std::cout<<"main-quest=PAUSE task="<<paused_task_<<" reason="<<pause_reason_<<" until="<<pause_until_<<"\n"<<std::flush;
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
    // Cách dùng vật phẩm item ở map (B4, thay file luật dùng vật phẩm duyệt tay): dịch vụ consume có đúng một lựa chọn gọi RemoveItem,
    // hoặc không lựa chọn nào (contract dùng vật phẩm tại chỗ: :OnUse xóa thẳng, choice 0), map cho dùng vật phẩm và không
    // cấm món đó (MapSetting).
    std::optional<ItemUseRule> use_rule(int map,int item,std::string& why)const{
        const auto* m=data_->map(map);
        if(!m||!m->allow_use_item||std::find(m->banned_items.begin(),m->banned_items.end(),item)!=m->banned_items.end()){
            why="item "+std::to_string(item)+" not usable on map "+std::to_string(map);return {};
        }
        for(const auto& s:data_->services(contracts::NpcServiceKind::consume)){
            if(s.item!=item)continue;
            if(s.selections.size()>1||(s.selections.size()==1&&s.selections[0]<=0)){
                why="item "+std::to_string(item)+" dialog needs "+std::to_string(s.selections.size())+" selections";return {};
            }
            const auto* def=data_->item(item);
            const std::int64_t choice=s.selections.empty()?0:-std::int64_t(s.selections[0]);
            ItemUseRule rule{map,item,std::max(s.min_level,def?def->req_level:0),choice,data_->source_sha(),""};
            if(!rule.valid()){why="consume service for item "+std::to_string(item)+" malformed";return {};}
            return rule;
        }
        why="no consume service for item "+std::to_string(item);return {};
    }
    TickResult drive_crafter(GameIo& io){
        const auto r=ports_.crafter->tick(io);
        if(r==TickResult::failed)return port_result(r,ports_.crafter->status(),"craft");
        if(r==TickResult::done||r==TickResult::idle){crafting_=false;next_=io.now_ms+decision_ms();}
        return TickResult::working;
    }
    // Nhiệm vụ đang hái đã đủ tiến độ server báo (139), hoặc không còn trong danh sách đang làm.
    bool gather_complete()const{
        const auto* a=observed_.active(gathering_task_);const auto* t=tasks_.find(gathering_task_);
        return !a||!t||quest::ready(*t,*a);
    }
    TickResult drive_gatherer(GameIo& io){
        const auto r=ports_.gatherer->tick(io);
        if(r==TickResult::failed)return port_result(r,ports_.gatherer->status(),"gather");
        if(r==TickResult::done||r==TickResult::idle){
            if(r==TickResult::idle&&!ports_.gatherer->status().reason.empty())block(ports_.gatherer->status().reason);
            gathering_=false;gather_stopped_=false;next_=io.now_ms+decision_ms();
        }
        return TickResult::working;
    }
    std::string intent(const GameIo& io,const char* op){
        return std::string("main-")+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;
    }
    TickResult port_result(TickResult r,const CapabilityStatus& status,const char* what){
        if(r==TickResult::failed){fail(std::string(what)+": "+status.reason);return TickResult::failed;}
        return TickResult::working;
    }
    TickResult drive_mover(GameIo& io){
        const auto r=ports_.mover.tick(io);
        if(r==TickResult::failed)return port_result(r,ports_.mover.status(),"movement");
        if(ports_.mover.status().busy)return TickResult::working;
        moving_=false;
        if(ports_.mover.arrived())next_=io.now_ms;
        else if(!ports_.mover.status().reason.empty())block(ports_.mover.status().reason);
        return TickResult::working;
    }
    TickResult drive_hunter(GameIo& io){
        const auto r=ports_.hunter.tick(io);
        if(r==TickResult::failed)return port_result(r,ports_.hunter.status(),"hunt");
        if(trip_.fighting())return TickResult::working;
        if(refused_)hunting_=ports_.hunter.status().busy;   // thua giữa lúc đòn còn chờ: đóng xong đòn đó là thôi săn
        else if(ports_.hunter.too_strong())return give_way(current_task_);
        return TickResult::working;
    }
    static HuntGoal hunt_goal(const Task& t){
        const auto item=t.target_type==2?required_item(t):std::nullopt;
        return {t.target_map>0?t.target_map:0,t.target_npc,t.target_type==1?t.target_num:0,item.value_or(0),
                t.target_type==2?t.target_num:0,std::to_string(t.id)};
    }
    MyQuest my_quest(const GameIo& io)const{
        MyQuest out;const auto& role=io.view.server_state->character.role;
        const auto goal=goal_for(role,io.view.joined_faction());
        if(!goal.task)return out;
        const auto& t=*goal.task;const auto* a=observed_.active(t.id);
        out.task=t.id;out.paused=paused(io.now_ms,t.id,role.number(5));out.finish_npc=t.destination_npc;out.drops=t.target_type==2;
        if(!a)return out;
        out.active=true;out.progress=a->progress;out.complete=quest::ready(t,*a);
        if((t.target_type==1||t.target_type==2)&&!out.complete)out.hunt=hunt_goal(t);
        return out;
    }
    // Con quái quá sức: thôi săn, báo bộ não nâng sức mạnh.
    TickResult give_way(int task){
        wall_.refuse(task,*data_,*ports_.hunter.too_strong());
        ports_.hunter.stop();hunting_=ports_.hunter.status().busy;refused_=true;
        return TickResult::idle;
    }
    TickResult drive_buyer(GameIo& io){
        const auto r=ports_.buyer.tick(io);
        if(r==TickResult::failed)return port_result(r,ports_.buyer.status(),"purchase");
        if(r==TickResult::done||r==TickResult::idle){buying_=false;next_=io.now_ms+decision_ms();}
        return TickResult::working;
    }
    // Hết hạn chờ mà phiên còn sống (KiemTheMobile#283): đóng chưa rõ, bộ não đối chiếu (judge_live: danh sách nhiệm vụ, túi đồ),
    // rồi làm lại từ mở hội thoại theo danh sách nhiệm vụ server đang báo. Lần đầu làm lại ở nhịp quyết định kế tiếp, vẫn im lặng
    // thì mỗi lần nghỉ thêm một reply_ms. Tới muộn: danh sách nhiệm vụ đổi nên không nhận hay trả hai lần.
    TickResult expire(GameIo& io){
        const auto kind=pending_->kind;const auto task=pending_->task;
        if(!unresolved(io.finish,"server postcondition timed out; no replay")){fail("journal update rejected");return TickResult::failed;}
        std::cout<<"main-step=TIMEOUT task="<<task<<" kind="<<label(kind)<<"\n"<<std::flush;
        pending_.reset();stale_menu_=observed_.serial();
        next_=io.now_ms+decision_ms()+misses_++*reply_ms();
        block(std::string("server did not answer ")+label(kind));return TickResult::working;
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
                std::string why;auto rule=use_rule(map,p.use->item,why);
                if(im&&im->serial>p.use->menu_serial&&rule){
                    if(!p.confirm_after)p.confirm_after=now+decision_ms();
                    if(now>=p.confirm_after){
                        auto packet=confirm_use(*p.use,*rule,*im,view.session,world,io.schema);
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
            // Server báo xong, nhiệm vụ không còn đang làm, và thưởng (exp, bạc, vật phẩm) về đúng như QuestDef.
            proof=observed_.completed(p.task)&&!active&&rewards_observed(*task,p.items,world,
                 observed_.gained()-p.gain,p.silver,p.bound);
            turned=proof;break;
        }
        const bool expired=now>=p.request.deadline_monotonic_ms;
        // Server đã báo xong nhiệm vụ nhưng thưởng không khớp QuestDef tới hết hạn: vẫn là đã trả, biên nhận ghi rõ.
        const bool mismatch=!proof&&expired&&(p.kind==Kind::complete||p.kind==Kind::answer)&&observed_.completed(p.task)&&!active;
        if(mismatch)proof=turned=true;
        if(!proof){
            if(!expired)return TickResult::working;
            return expire(io);
        }
        if(p.kind==Kind::use_item&&!note_item_click(now)){
            (void)unresolved(io.finish,"item-click confirmation clock unavailable");fail("item-click confirmation clock unavailable");return TickResult::failed;
        }
        std::string evidence=std::string("server ")+label(p.kind)+" task="+std::to_string(p.task)+
            ";map="+std::to_string(map)+";xp="+std::to_string(role.number(9))+";level="+std::to_string(role.number(5));
        if(mismatch)evidence+=";rewards=not-as-configured";
        if(p.use)evidence+=";item="+std::to_string(p.use->item)+";db="+std::to_string(p.use->item_db)+
            ";consumed=1;progress="+std::to_string(active->progress);
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED task="<<p.task<<" kind="<<label(p.kind)<<" generation="
                 <<view.session.connection_generation<<"\n"<<std::flush;
        const auto task_id=p.task;pending_.reset();misses_=pauses_=0;next_=now+decision_ms();last_reason_.clear();
        if(turned){
            ++completed_;
            std::cout<<"main-task=COMPLETE task="<<task_id<<" count="<<completed_<<" level="<<role.number(5)
                     <<" xp="<<role.number(9)<<"\n"<<std::flush;
            // quest_max_completed: 0 là không giới hạn.
            // Đủ số nhiệm vụ: xong ngay trong phiên bằng bằng chứng server của lần trả nhiệm vụ này (contract luôn ở
            // trong game: không đăng nhập lại để kiểm đã lưu; QA kiểm GameDB bằng oracle riêng).
            if(const auto max=std::uint64_t(config_->integer("quest_max_completed"));max&&completed_>=max){
                done_=true;
                std::cout<<"main-quest=PASS count="<<completed_<<" last="<<task_id<<" level="<<role.number(5)
                         <<" xp="<<role.number(9)<<" role="<<view.session.role_id<<" generation="
                         <<view.session.connection_generation<<" evidence=server-turn-in config_sha="<<tasks_.source_sha()
                         <<"\n"<<std::flush;
                return TickResult::done;
            }
        }
        return TickResult::working;
    }
public:
    MainQuest(std::shared_ptr<const contracts::GameData> data,Ports ports):ports_(ports),data_(std::move(data)),
        trip_(ports_,data_,wall_,{&moving_,&hunting_,[this](GameIo& io){return drive_mover(io);},[this](GameIo& io){return drive_hunter(io);}}){
        if(!data_){fail("main quest requires loaded game data");return;}
        tasks_=Catalog(data_->source_sha());
        for(int id:data_->main_line())if(const auto* q=data_->quest(id))(void)tasks_.add(task_from(*q));
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        config_=std::move(config);if(!config_)return;
        wall_.configure(*config_);trip_.configure(config_);
    }
    [[nodiscard]] const std::string& id()const override{return id_;}
    [[nodiscard]] std::string memory()const override{
        Saver out(1);wall_.save(out);trip_.save(out);
        auto text=out.text();return text=="1 0 0 ."?std::string{}:text;
    }
    [[nodiscard]] bool recall(const std::string& saved,const GameIo&)override{
        Loader in(saved);int version=0;in>>version;if(version!=1||!data_)return false;
        auto wall=wall_;std::map<int,TeamLoss> losses;
        if(!wall.restore(in,*data_)||!BossTrip::load(in,losses)||!in.done())return false;
        wall_=std::move(wall);trip_.restore(std::move(losses));return true;
    }
    // Trong chuyến đi cùng đội: con đang để lại giữ nguyên, không mở lượt đi mua đồ (KiemTheMobile#318).
    void set_power(const PowerState& power)override{trip_.set_power(power);if(!trip_.active()&&wall_.set_power(power))pause_until_=0;}
    [[nodiscard]] std::optional<TooStrong> power_need()const override{return trip_.active()?std::nullopt:wall_.need();}
    [[nodiscard]] bool meeting(const GameIo& io)const override{
        return !failed_&&!done_&&(!pending_||trip_.active())&&observed_.valid_for(io.view.session)&&trip_.meeting(io);
    }
    [[nodiscard]] bool helping(const GameIo& io)const override{return meeting(io)&&trip_.helping();}
    // Có nhiệm vụ làm được ngay (đang làm dở, hoặc nhiệm vụ kế đủ cấp, phái, giới tính) và không đang tạm thôi. Tính lại từ trạng thái
    // server mỗi lần hỏi, nên lên cấp là quay lại. Chưa có danh sách nhiệm vụ của phiên thì coi như có việc.
    [[nodiscard]] bool ready(const GameIo& io)const override{
        if(meeting(io))return true;
        if(failed_||done_||wall_.stopped())return false;   // quái quá sức: chờ mạnh lên (KiemTheMobile#298)
        if(!config_||!io.view.server_state||!observed_.valid_for(io.view.session)||status().busy)return true;
        const auto& role=io.view.server_state->character.role;
        const auto goal=goal_for(role,io.view.joined_faction());
        return goal.task&&!paused(io.now_ms,goal.task->id,role.number(5));
    }
    void set_active(bool active)override{active_=active;}
    [[nodiscard]] std::optional<ActivityFocus> focus()const override{
        const auto own=own_focus();
        // Trong chuyến hạ trùm cùng đội là đang đi săn, kể cả bot đi giúp không giữ nhiệm vụ săn nào: Sống sót mới cho ăn và mua thức ăn, bình
        // (KiemTheMobile#318, chạy thật 28/12: ba bot giúp hết hiệu ứng thức ăn, cạn nội lực, chỉ còn đánh thường).
        const bool hunts=own&&!own->ready&&(own->target==contracts::QuestTarget::kill_monster||own->target==contracts::QuestTarget::monster_drop);
        if(!failed_&&trip_.active()&&!hunts)return ActivityFocus{0,contracts::QuestTarget::kill_monster,0,false,0};
        return own;
    }
    // Nhiệm vụ chính tuyến đang giữ.
    [[nodiscard]] std::optional<ActivityFocus> own_focus()const{
        if(failed_||done_||!current_task_)return {};
        const auto* t=tasks_.find(current_task_);const auto* a=observed_.active(current_task_);
        if(!t||!a)return {};
        return ActivityFocus{t->id,contracts::QuestTarget(t->target_type),a->progress,quest::ready(*t,*a),int(a->db_id)};
    }
    TickResult tick(GameIo& io)override{
        settling_=false;
        const auto r=step(io);
        note_idle(io);
        return r;
    }
    TickResult step(GameIo& io){
        if(failed_)return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        if(done_)return TickResult::done;
        bind(io);
        const auto& view=io.view;const auto now=io.now_ms;
        if(!bag_bound_at_)bag_bound_at_=now;
        if(moving_)return drive_mover(io);
        if(buying_)return drive_buyer(io);
        if(crafting_&&ports_.crafter)return drive_crafter(io);
        if(gathering_&&ports_.gatherer){
            // Đủ tiến độ hoặc tắt hoạt động: dừng Gatherer, vẫn tick tới khi lần bấm dở đóng ý định.
            const bool over=!active_||gather_complete();
            if(over&&!gather_stopped_){ports_.gatherer->stop();gather_stopped_=true;}
            if(!over||ports_.gatherer->status().busy)return drive_gatherer(io);
            gathering_=false;gather_stopped_=false;
        }
        if(hunting_&&ports_.hunter.status().busy)return drive_hunter(io);
        if(!io.budget.can_dispatch(view)||!observed_.valid_for(view.session)||!io.start||!io.finish){
            settling_=true;block("authority/policy unavailable");return TickResult::idle;
        }
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        if(pending_)return tick_pending(io);
        if(role.number(16)>0){
            ensure_known();
            if(const auto r=trip_.step(io,my_quest(io),active_)){settling_=true;return *r;}
        }
        if(now<next_)return hunting_?drive_hunter(io):TickResult::idle;
        next_=now+decision_ms();
        if(role.number(16)<=0){block("role dead; survival owns revival");return TickResult::idle;}
        if(!active_){
            if(hunting_){ports_.hunter.stop();hunting_=false;}
            block(waiting_reason(io));return TickResult::idle;
        }
        ensure_known();
        const auto goal=goal_for(role,io.view.joined_faction());
        if(!goal.task){block(goal.reason);return TickResult::idle;}
        const auto& t=*goal.task;
        const auto told=focus();   // điều bộ não vừa báo cho Sống sót ở nhịp này
        current_task_=t.id;
        if(!supported_main_target(t.target_type)){block("target type "+std::to_string(t.target_type)+" not yet dispatched");return TickResult::idle;}
        const auto* active=observed_.active(t.id);
        // Nhiệm vụ thu thập đã đủ tiến độ: dừng Gatherer (không hái thêm) rồi về trả.
        if(t.target_type==7&&gathering_task_==t.id&&ports_.gatherer&&(!active||quest::ready(t,*active))){
            ports_.gatherer->stop();gathering_task_=0;
        }
        if(!active&&(t.target_type==1||t.target_type==2)&&!can_hunt(map,t)){
            block("hunt capability not enabled for this map/monster");return TickResult::idle;
        }
        const bool hunt=active&&(t.target_type==1||t.target_type==2)&&!quest::ready(t,*active);
        if(!hunt&&hunting_){ports_.hunter.stop();hunting_=false;}
        if(hunt){
            if(wall_.stopped()){hunting_=false;return TickResult::idle;}
            if(hunting_&&!refused_&&ports_.hunter.too_strong())return give_way(t.id);
            // Nhịp đầu của bộ não (vào game, người trả nhân vật): Sống sót chưa biết đang săn nên chưa xét mua thức ăn, mà bãi ở map khác
            // thì Hunter đi luôn một chặng dài. Nghỉ tới nhịp quyết định kế tiếp, lúc đó Sống sót được hỏi trước.
            if((!told||told->task!=t.id)&&!spawns_on(*data_,map,t.target_npc))return TickResult::idle;
            HuntGoal h=hunt_goal(t);
            h.trial=wall_.trial(t.id);
            if(!ports_.hunter.hunt(h)){
                if(ports_.hunter.too_strong())return give_way(t.id);
                const auto why=ports_.hunter.status().reason;
                block(why.empty()?"hunt capability not enabled for this map/monster":why);return TickResult::idle;
            }
            if(refused_){last_reason_.clear();idle_since_=0;}   // lý do và lúc rảnh từ trước khi thua: để lại thì vừa quay lại đã bị tạm thôi
            hunting_=true;refused_=false;
            return drive_hunter(io);
        }
        const bool use=active&&t.target_type==4&&!quest::ready(t,*active);
        const bool buy=active&&t.target_type==3&&!quest::ready(t,*active);
        if(active&&t.target_type==5&&!quest::ready(t,*active)){block("waiting for server-observed transfer progress");return TickResult::idle;}
        if(active&&t.target_type==9&&!quest::ready(t,*active)){
            // Vào phái: chỉ giao việc một lần. Bộ não tick Builder, quest không gửi gói trong lúc chờ.
            // Đã có phái thì server tự tính tiến độ (139), chỉ chờ.
            if(ports_.builder.faction()!=0){block("waiting for server-observed faction progress");return TickResult::idle;}
            if(joining_task_!=t.id){
                if(!ports_.builder.join_faction({0,0,"nhiệm vụ "+std::to_string(t.id)})){
                    block(ports_.builder.status().reason);return TickResult::idle;
                }
                joining_task_=t.id;last_reason_.clear();
                std::cout<<"main-step=DELEGATED task="<<t.id<<" kind=join-faction\n"<<std::flush;
            }
            return TickResult::working;
        }
        if(active&&t.target_type==10&&!quest::ready(t,*active)){
            // Nhiệm vụ chế: server đếm vật phẩm trong túi khi tạo xong (ProseccTaskBeforeDoTask, gói 139).
            if(!ports_.crafter){block("chưa có Crafter");return TickResult::idle;}
            auto item=required_item(t);
            if(!item){block("crafting task needs exactly one target item");return TickResult::idle;}
            if(crafting_task_!=t.id){
                // Còn món đang chế, đang mua hay đang uống bình từ lúc rảnh (KiemTheMobile#331): làm nốt đã.
                if(ports_.crafter->status().busy){crafting_=true;return drive_crafter(io);}
                if(!ports_.crafter->craft({*item,t.target_num,"nhiệm vụ "+std::to_string(t.id)})){
                    block("craft refused: "+ports_.crafter->status().reason);return TickResult::idle;
                }
                crafting_task_=t.id;crafting_=true;
                std::cout<<"main-step=QUEUED task="<<t.id<<" kind=craft item="<<*item<<" count="<<t.target_num<<"\n"<<std::flush;
                return drive_crafter(io);
            }
            block("waiting for server-observed crafting progress");return TickResult::idle;
        }
        if(active&&t.target_type==7&&!quest::ready(t,*active)){
            // Nhiệm vụ thu thập: Gatherer hái điểm Code = TargetNPC ở TargetMapCode tới khi túi đủ PropsName; server tính
            // tiến độ theo số món trong túi (ProcessTask.cs:827-918), quest chờ 139 rồi về trả như nhiệm vụ giao đồ.
            if(!ports_.gatherer){block("chưa có Gatherer");return TickResult::idle;}
            auto item=required_item(t);
            if(!item){block("collect task needs exactly one target item");return TickResult::idle;}
            if(!ports_.gatherer->gather({t.target_map>0?t.target_map:0,t.target_npc,*item,t.target_num,"nhiệm vụ "+std::to_string(t.id)})){
                block("gather refused: "+ports_.gatherer->status().reason);return TickResult::idle;
            }
            if(gathering_task_!=t.id)
                std::cout<<"main-step=DELEGATED task="<<t.id<<" kind=gather code="<<t.target_npc<<" item="<<*item
                         <<" count="<<t.target_num<<"\n"<<std::flush;
            gathering_task_=t.id;gathering_=true;gather_stopped_=false;
            return drive_gatherer(io);
        }
        if(buy){
            auto item=required_item(t);
            if(!item){block("buy task needs exactly one target item");return TickResult::idle;}
            // B4: Buyer chọn món trong offers(item) (contract: điền item, currency); NPC đích của nhiệm vụ (nếu có) để lọc.
            contracts::ShopOffer offer;offer.npc=t.target_npc>0?t.target_npc:0;offer.item=*item;offer.currency="bound_silver";
            if(!ports_.buyer.buy({offer,t.target_num,0,false,"task="+std::to_string(t.id)})){
                block("purchase refused: "+ports_.buyer.status().reason);return TickResult::idle;
            }
            buying_=true;return drive_buyer(io);
        }
        const int code=active?(use||quest::ready(t,*active)?t.destination_npc:t.target_npc):t.source_npc;
        if(!data_->map(map)||!Walk::usable(*data_->map(map))){block("current map lacks verified collision metadata");return TickResult::idle;}
        // Contract dùng vật phẩm tại chỗ: nhiệm vụ có TargetPos thì dùng ở điểm đó trên target_map (như client); không có
        // thì dùng ở chỗ đặt NPC trả, theo cùng luật tìm NPC bên dưới.
        const auto* def=use?data_->quest(t.id):nullptr;
        const auto use_pos=def?def->target_pos:std::nullopt;
        std::optional<geo::Position> target;
        std::int64_t actor=-1;
        if(use_pos){
            if(t.target_map<=0){block("use position needs a map");return TickResult::idle;}
            const geo::Position at{float(use_pos->x),float(use_pos->y)};
            if(map!=t.target_map||(here-at).length()>arrival_tolerance()){
                if(!ports_.mover.go({t.target_map,*use_pos,0,"task="+std::to_string(t.id)+" use="+std::to_string(use_pos->x)+","+
                                     std::to_string(use_pos->y)})){
                    block("use position not reachable through verified level-eligible gates");return TickResult::idle;
                }
                moving_=true;return drive_mover(io);
            }
            target=at;
        }else{
            target=landmark(map,code,here);
            if(!target){
                // NPC ở map khác: Mover tìm cổng đủ cấp và đi từng chặng.
                // Cùng mã NPC có thể đặt ở nhiều map (DestMapCode âm: server nhận NPC đúng mã ở bất kỳ đâu).
                // Thử chỗ ít chặng cổng nhất trước, như người chơi đi tới NPC gần nhất.
                for(const auto& spot:nearest_first(spots(code),map,int(role.number(5))))
                    if(ports_.mover.go({spot.map,spot.at,0,"task="+std::to_string(t.id)+" npc="+std::to_string(code)})){
                        moving_=true;probe_point_.reset();probe_after_=0;return drive_mover(io);
                    }
                block("target NPC not reachable through verified level-eligible gates");return TickResult::idle;
            }
            float best=std::numeric_limits<float>::max();
            for(const auto& [id,npc]:world.population.residents)
                if(npc&&npc->number(2)==code){
                    geo::Position p{float(npc->number(5)),float(npc->number(6))};
                    auto d=(here-p).length();if(d<best&&(*target-p).length()<=arrival_tolerance()){best=d;actor=id;}
                }
            if(probe_task_!=t.id||probe_map_!=map||probe_npc_!=code){
                probe_task_=t.id;probe_map_=map;probe_npc_=code;probe_next_=0;probe_after_=0;probe_point_.reset();
            }
            if(actor>=0||use){
                if(actor>=0&&probe_point_&&(here-*probe_point_).length()<=arrival_tolerance()&&
                   (here-*target).length()<=npc_probe_radius()+arrival_tolerance())target=here;
                probe_point_.reset();probe_after_=0;
            }else if(npc_probes()){
                if(probe_point_)target=probe_point_;
                if((here-*target).length()<=arrival_tolerance()){
                    if(!probe_after_)probe_after_=now+reply_ms();
                    if(now>=probe_after_){
                        auto mark=landmark(map,code,here);
                        const Walk walk{data_->map(map)};
                        auto next=npc_probe(walk,*mark,here,npc_probe_radius(),arrival_tolerance(),probe_next_,npc_probes());
                        if(next){probe_point_=next;target=next;probe_after_=0;
                            std::cout<<"main-npc-probe=QUEUED task="<<t.id<<" npc="<<code<<" attempt="<<probe_next_<<"\n"<<std::flush;}
                    }
                }
            }
            if((here-*target).length()>arrival_tolerance()){
                if(!ports_.mover.go({map,{int(target->x),int(target->y)},0,"task="+std::to_string(t.id)+" npc="+std::to_string(code)})){
                    block("target NPC not reachable through verified level-eligible gates");return TickResult::idle;
                }
                stale_menu_=observed_.serial();   // hội thoại mở trước khi rời đi (ví dụ đi bán đồ rồi quay lại) không còn dùng được
                moving_=true;return drive_mover(io);
            }
        }
        if(!bag_settled(now)||!click_lock_over(now)){settling_=true;block("waiting for post-login bag rewrite before click");return TickResult::idle;}
        Pending p;
        p.task=t.id;p.map=map;p.npc=code;p.actor=actor;p.serial=observed_.serial();
        p.progress=active?active->progress:0;p.db=active?active->db_id:0;
        std::optional<ktmcore::serialization::Frame> packet;
        if(use){
            if(!item_click_ready(now)){settling_=true;block("waiting for shared source item-click gap before quest item");return TickResult::idle;}
            auto item=required_item(t);
            if(!item){block("item use task needs exactly one target item");return TickResult::idle;}
            std::string why;auto rule=use_rule(map,*item,why);
            if(!rule){block(why);return TickResult::idle;}
            p.use=plan_use(t,*active,*rule,world,observed_.serial());
            if(!p.use){block("item use preconditions not verified");return TickResult::idle;}
            // Dùng thẳng (choice 0): server không mở hộp thoại vật phẩm, chờ ngay tiến độ và túi.
            p.use->selected=rule->choice==0;
            const ktmcore::session::Outgoing out{io.schema,view.session.role_id,true};
            packet=out.use({p.use->item_db});
            if(!packet){block("core refused item use packet");return TickResult::idle;}
            p.kind=Kind::use_item;p.request={view.session,"main.quest.use-item",intent(io,"use-item"),now+reply_ms()*2,true};
        }else{
            if(actor<0){
                std::string why="waiting for observed NPC actor code="+std::to_string(code)+" map="+std::to_string(map)+
                    " here="+std::to_string(int(here.x))+","+std::to_string(int(here.y))+" residents=";
                unsigned n=0;for(const auto& [id,npc]:world.population.residents)if(npc&&n++<24)why+=std::to_string(npc->number(2))+"@"+std::to_string(npc->number(5))+","+std::to_string(npc->number(6))+";";
                block(std::move(why));return TickResult::idle;
            }
            const auto& last=observed_.menu();
            const auto menu=last&&last->serial>stale_menu_?last:std::nullopt;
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
                if(!active||!reward_capacity(t,world)||!item_totals(world)||t.bound_coins!=0){
                    block("reward capacity/shape not verified active="+std::to_string(active!=nullptr)+
                          " rewards="+std::to_string(fixed_items(t).has_value())+" bag="+std::to_string(item_totals(world).has_value())+
                          " free="+std::to_string(free_slots(world))+" need="+std::to_string(reward_slots(t))+" slots="+std::to_string(world.character.role.number(25))+
                          " award="+t.reward_items+" other="+t.other_rewards);return TickResult::idle;
                }
                p.items=*item_totals(world);p.gain=observed_.gained();p.silver=role.number(7);p.bound=role.number(41);
                if(t.target_type==5||t.target_type==2||t.target_type==7){auto item=required_item(t);if(!item||unequipped_count(world,*item)<t.target_num){block("transfer items absent");return TickResult::idle;}}
            }
            if(p.kind!=Kind::open){
                if(!menu){fail("dialog unexpectedly absent");return TickResult::failed;}
                auto choice=npc::select(menu->dialog,view.session,code,actor,decision.choice);
                if(choice.kind!=npc::Selection::Kind::choice){block(choice.reason);return TickResult::idle;}
                packet=world.dialog_reply(io.schema,{menu->dialog.conversation_id,actor,{}},choice.option,-1);
                if(!packet){block("core rejected dialog reply");return TickResult::idle;}
                trace(io,"dialog","reply id=",menu->dialog.conversation_id," actor=",actor," option=",choice.option);
            }
            p.request={view.session,std::string("main.quest.")+label(p.kind),intent(io,label(p.kind)),now+reply_ms(),true};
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
        trip_.heart(frame,io.now_ms);
        if(!observed_.valid_for(io.view.session)){
            if(data_)for(const auto& s:data_->services(contracts::NpcServiceKind::consume))io.receiver.world.items.insert(s.item);
            observed_.bind(io.receiver.world,io.view.session);stale_menu_=0;
            bag_bound_at_=0;bag_rewritten_=false;bag_rewritten_at_=0;joining_task_=0;
        }
        observed_.observe(frame.command,ev,*io.view.server_state,io.view.session,io.now_ms);
        ensure_known();
        if(const int id=wall_.task()){
            const auto* t=tasks_.find(id);const auto* a=observed_.active(id);
            wall_.follow(a?id:0,t&&a&&quest::ready(*t,*a));
        }
        // Bot chết lúc đang săn là thua (KiemTheMobile#308): dừng ngay ở đây. Chờ tới lượt tick thì Sống sót đã mua bình xong, quên mất lúc chết
        // đang thiếu gì.
        if(const auto strong=ports_.hunter.too_strong();strong&&strong->why==PowerWhy::defeat&&hunting_&&!refused_&&!trip_.fighting()&&!wall_.stopped()){
            const auto* t=tasks_.find(current_task_);const auto* a=observed_.active(current_task_);
            if(t&&a&&!quest::ready(*t,*a))(void)give_way(current_task_);
        }
        if(trip_.active()||trip_.leaving())trip_.observe(ev,io,my_quest(io));
        if(const auto& menu=observed_.menu();menu&&menu->serial!=traced_menu_){
            traced_menu_=menu->serial;
            trace(io,"dialog","open id=",menu->dialog.conversation_id," actor=",menu->dialog.actor_id," choices=",menu->dialog.choices.size());
        }
        if(frame.command==237&&ev.goods.reload){bag_rewritten_=true;bag_rewritten_at_=io.now_ms;}
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        joining_task_=0;trip_.interrupted();
        if(pending_){(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
    }
    [[nodiscard]] CapabilityStatus status()const override{
        const bool busy=bool(pending_)||(moving_&&ports_.mover.status().busy)||
            (buying_&&ports_.buyer.status().busy)||(hunting_&&ports_.hunter.status().busy)||
            (crafting_&&ports_.crafter&&ports_.crafter->status().busy)||
            (gathering_&&ports_.gatherer&&ports_.gatherer->status().busy)||trip_.busy();
        if(trip_.active())return {busy,trip_.reason()};
        return {busy,wall_.stopped()?wall_.reason()+trip_.waiting():last_reason_};
    }
};
} // namespace

std::unique_ptr<Activity> make_main_quest(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<MainQuest>(std::move(data),ports);
}
bool supported(ktmbot::contracts::QuestTarget target){return supported_main_target(int(target));}
} // namespace ktmbot::gameplay::quest
