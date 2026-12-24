// make_army: hoạt động Nghĩa Quân (contract B5, AGENTS.md mục "Nghĩa Quân (contract B5)"). Nhiệm vụ lặp TaskClass 2
// tra GameData::quests_of_kind lúc chạy; nhận, trả, hủy bằng hội thoại server mở ở NPC nhận nhiệm vụ
// (TaskDailyArmyManager.GetNpcDataQuest); đi giao Mover, săn giao Hunter, chế đồ giao Crafter. Không có code riêng cho
// từng nhiệm vụ, NPC hay map.
#include "contract/quest.hpp"
#include "observed.hpp"
#include <ktmcore/gameplay/graph.hpp>
#include <ktmcore/gameplay/motion.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <algorithm>
#include <bit>
#include <climits>
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>

namespace ktmbot::gameplay::quest {
namespace {
namespace geo=ktmcore::gameplay;
using contracts::QuestTarget;

// Lựa chọn hội thoại Nghĩa Quân là hằng của server (TaskDailyArmyManager.cs:309-331, xử lý :768-823). 31 (Hoàn Thành
// Nhanh, trừ 300 đồng) không bao giờ được chọn nên không có hằng ở đây.
constexpr std::int64_t kAccept=1,kTurnIn=2,kCancel=3;
// Chữ server ghi số lượt hôm nay trong hội thoại (TaskDailyArmyManager.cs:290).
constexpr std::string_view kDoneLabel="Tổng nhiệm vụ đã hoàn thành : ";
constexpr std::string_view kCancelLabel="Số lần hủy còn lại :";
// Server bỏ qua lựa chọn hội thoại gửi trong vòng KTGlobal.DialogClickDelay = 500 ms kể từ lần chọn trước hoặc lần báo
// EXP (KTGlobal.cs:300, KT_TCPHandler_NPCAndItem.cs:345-350, PlayerManager.cs:282: trả nhiệm vụ cộng EXP); chừa 100 ms
// cho độ trễ mạng như Mover (dialog_gap_ms).
constexpr std::uint64_t kDialogGapMs=600;

template<class... A> void trace(const GameIo& io,std::string_view kind,const A&... parts){
    if(!io.trace||!io.trace->enabled())return;
    std::ostringstream out;(out<<...<<parts);io.trace->add(kind,out.str());
}
std::optional<int> number_after(const std::string& text,std::string_view label){
    const auto at=text.find(label);
    if(at==std::string::npos)return {};
    std::size_t i=at+label.size();int value=0;bool any=false;
    while(i<text.size()&&text[i]>='0'&&text[i]<='9'&&value<100000){value=value*10+(text[i]-'0');++i;any=true;}
    if(!any)return {};
    return value;
}
// Ô đi được theo Obs.txt của MapInfo (cùng luật với chính tuyến).
bool usable(const contracts::MapInfo& m){
    auto padded=[](int e){return int(std::bit_ceil(unsigned((e-1)/20+1)));};
    return m.cell==20&&m.width>0&&m.height>0&&m.width<=81920&&m.height<=81920&&
        m.cols==padded(m.width)&&m.rows==padded(m.height)&&m.walkable.size()==std::size_t(m.cols)*std::size_t(m.rows);
}
bool walkable(const contracts::MapInfo* m,geo::Position p){
    if(!m||!usable(*m)||!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.y<0||p.x>=m->width||p.y>=m->height)return false;
    const int x=int(p.x/20),y=int(p.y/20);
    return x<m->cols-1&&y<m->rows-1&&m->walkable[std::size_t(x)*m->rows+y]==1;
}

class Army final : public Activity {
    enum class Want {accept,turnin,cancel};
    enum class Kind {talk,accept,turnin,cancel};
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind=Kind::talk;
        int task=0,npc=0;
        std::int64_t actor=-1,db=0,gain=0;
        std::uint64_t serial=0;
        std::string why;   // lý do hủy
    };
    Ports ports_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::string id_="army";
    std::vector<int> ids_;
    std::set<int> accept_npcs_;
    int min_level_=INT_MAX,max_level_=0;   // max_level_ 0: không giới hạn trên
    Observed observed_;
    std::optional<Pending> pending_;
    bool active_=true,failed_=false,moving_=false,hunting_=false,crafting_=false;
    int crafting_task_=0,current_task_=0;
    std::uint64_t next_=0,sequence_=0,pause_until_=0,answered_serial_=0,last_reply_ms_=0;
    std::optional<int> done_today_,cancels_today_;
    std::string last_reason_;

    std::uint64_t decision_ms()const{return std::uint64_t(config_->integer("decision_ms"));}
    std::uint64_t reply_ms()const{return std::uint64_t(config_->integer("reply_ms"));}
    float arrival_tolerance()const{return float(config_->integer("arrival_tolerance"));}

    void block(std::string why){
        if(why!=last_reason_){std::cout<<"army=BLOCKED reason="<<why<<"\n"<<std::flush;last_reason_=std::move(why);}
    }
    void fail(const std::string& why){failed_=true;last_reason_=why;std::cout<<"army=FAIL reason="<<why<<"\n"<<std::flush;}
    void pause(std::uint64_t now,const std::string& why){
        pause_until_=now+std::uint64_t(config_->integer("army_recheck_ms"));
        if(hunting_){ports_.hunter.stop();hunting_=false;}
        last_reason_="tạm thôi Nghĩa Quân: "+why;
        std::cout<<"army=PAUSE reason="<<why<<" until="<<pause_until_<<"\n"<<std::flush;
    }
    static const char* label(Kind k){
        switch(k){case Kind::talk:return "talk";case Kind::accept:return "accept";case Kind::turnin:return "turnin";
            case Kind::cancel:return "cancel";}
        return "invalid";
    }
    std::string intent(const GameIo& io,const char* op){
        return std::string("army-")+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;
    }
    const contracts::QuestDef* army_quest(int id)const{
        const auto* q=data_?data_->quest(id):nullptr;
        return q&&q->kind==int(contracts::QuestKind::army)?q:nullptr;
    }
    // Nhiệm vụ Nghĩa Quân đang làm theo gói server (125/139 hoặc RoleData 26). Server chỉ cho giữ một (:158-178).
    const Active* current()const{
        for(const auto& [id,a]:observed_.active_tasks())if(army_quest(id))return &a;
        return nullptr;
    }
    static bool complete(const contracts::QuestDef& q,const Active& a){return q.target_count>0&&a.progress>=q.target_count;}
    void bind(GameIo& io){
        if(!io.view.server_state||observed_.valid_for(io.view.session))return;
        observed_.bind(io.receiver.world,io.view.session);
        answered_serial_=0;
    }
    std::vector<contracts::NpcSpot> spots(int code)const{
        std::vector<contracts::NpcSpot> out;
        if(!data_||code<=0)return out;
        for(const auto& n:data_->npcs(code))
            if(n.npc==code&&walkable(data_->map(n.map),{float(n.at.x),float(n.at.y)}))out.push_back(n);
        return out;
    }
    // Chỗ đặt NPC ít chặng cổng nhất, chỉ qua cổng tới map không phải phụ bản và đủ cấp (như chính tuyến).
    std::vector<contracts::NpcSpot> nearest_first(std::vector<contracts::NpcSpot> all,int map,int level)const{
        geo::MapGraph graph;
        for(const auto& g:data_->gates()){
            const auto* to=data_->map(g.to_map);
            if(to&&!to->copy_scene&&g.from_map!=g.to_map&&to->level<=level)graph.add(g.from_map,g.to_map,1);
        }
        auto hops=[&](int goal)->std::size_t{
            if(goal==map)return 0;
            const geo::MapId goals[]{goal};
            const auto path=graph.path(map,goals);
            return path.size()<2?SIZE_MAX:path.size()-1;
        };
        std::vector<std::pair<std::size_t,contracts::NpcSpot>> ranked;
        for(auto& n:all)ranked.emplace_back(hops(n.map),n);
        std::stable_sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b){return a.first<b.first;});
        std::vector<contracts::NpcSpot> out;
        for(auto& [h,n]:ranked)if(h!=SIZE_MAX)out.push_back(n);
        return out;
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
    TickResult drive_crafter(GameIo& io){
        const auto r=ports_.crafter->tick(io);
        if(r==TickResult::reload||r==TickResult::failed)return port_result(r,ports_.crafter->status(),"craft");
        if(r==TickResult::done||r==TickResult::idle){crafting_=false;next_=io.now_ms+decision_ms();}
        return TickResult::working;
    }
    // Làm mục tiêu của nhiệm vụ đang dở. Trả lý do khi không làm được; rỗng khi đã giao việc hoặc đang chờ tiến độ.
    std::string work(GameIo& io,const contracts::QuestDef& q,const Active& a,TickResult& result){
        const auto why="army "+std::to_string(q.id);
        switch(q.target){
        case QuestTarget::kill_monster:case QuestTarget::monster_drop: {
            const bool drop=q.target==QuestTarget::monster_drop;
            if(drop&&q.target_item<=0)return "nhiệm vụ "+std::to_string(q.id)+" rơi đồ thiếu vật phẩm mục tiêu";
            HuntGoal h{q.target_map>0?q.target_map:0,q.target_id,drop?0:q.target_count,drop?q.target_item:0,
                       drop?q.target_count:0,why};
            if(!ports_.hunter.hunt(h)){
                const auto reason=ports_.hunter.status().reason;
                return "không săn được quái "+std::to_string(q.target_id)+(reason.empty()?"":": "+reason);
            }
            hunting_=true;result=drive_hunter(io);return {};
        }
        case QuestTarget::crafting: {
            if(!config_->flag("army_craft"))return "nhiệm vụ chế đồ, army_craft tắt";
            if(!ports_.crafter)return "chưa có Crafter";
            if(q.target_items.size()!=1)return "nhiệm vụ chế đồ cần đúng một vật phẩm mục tiêu";
            if(crafting_task_!=q.id){
                if(!ports_.crafter->craft({q.target_items[0].item,q.target_count,why}))
                    return "Crafter từ chối: "+ports_.crafter->status().reason;
                crafting_task_=q.id;crafting_=true;
                std::cout<<"army-step=QUEUED task="<<q.id<<" kind=craft item="<<q.target_items[0].item
                         <<" count="<<q.target_count<<"\n"<<std::flush;
                result=drive_crafter(io);return {};
            }
            (void)a;block("chờ server báo tiến độ chế đồ nhiệm vụ "+std::to_string(q.id));result=TickResult::idle;return {};
        }
        default:
            return "loại mục tiêu "+std::to_string(int(q.target))+" chưa hỗ trợ";
        }
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto now=io.now_ms;
        const auto& menu=observed_.menu();
        bool proof=false;
        switch(p.kind){
        case Kind::talk:
            proof=menu&&menu->serial>p.serial&&menu->dialog.actor_id==p.actor&&menu->dialog.template_id==p.npc;
            break;
        case Kind::accept:proof=current()!=nullptr;break;
        case Kind::turnin:case Kind::cancel:proof=!observed_.active(p.task);break;
        }
        if(!proof){
            if(now<p.request.deadline_monotonic_ms)return TickResult::working;
            // Không gửi lại: hết reply_ms mà trạng thái server (danh sách nhiệm vụ, hội thoại) chưa đổi thì đóng ý định
            // rejected bằng chính trạng thái đó (AGENTS.md: trả nhiệm vụ hết reply_ms thì rejected rồi mở lại hội thoại).
            // Store chỉ nhận confirmed/rejected/indeterminate (store.hpp finish_gameplay_intent), không nhận timed_out.
            const auto& r=io.view.server_state->character.role;
            const auto receipt=std::string("server state after reply_ms: ")+label(p.kind)+" not applied task="+
                std::to_string(p.task)+";active="+std::to_string(current()?current()->task_id:0)+";map="+std::to_string(r.number(12));
            if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},io.view.session,receipt,false)){
                fail("journal update rejected");return TickResult::failed;
            }
            const auto kind=p.kind;pending_.reset();
            if(kind==Kind::talk){next_=now+decision_ms();block("NPC không mở hội thoại");return TickResult::idle;}
            if(kind==Kind::turnin){next_=now+decision_ms();block("server chưa nhận trả nhiệm vụ, mở lại hội thoại");return TickResult::idle;}
            pause(now,std::string("server không xác nhận ")+label(kind));return TickResult::idle;
        }
        const auto& role=io.view.server_state->character.role;
        std::string evidence=std::string("server army ")+label(p.kind)+" task="+std::to_string(p.task)+
            ";map="+std::to_string(role.number(12))+";xp="+std::to_string(role.number(9))+";level="+std::to_string(role.number(5));
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},io.view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        const auto kind=p.kind;const auto task=p.task;const auto gain=observed_.gained()-p.gain;const auto why=p.why;
        pending_.reset();next_=now;last_reason_.clear();
        switch(kind){
        case Kind::talk:break;
        case Kind::accept:
            if(const auto* a=current()){current_task_=a->task_id;
                std::cout<<"army=ACCEPT task="<<a->task_id<<" db="<<a->db_id<<"\n"<<std::flush;}
            break;
        case Kind::turnin:
            if(done_today_)++*done_today_;
            std::cout<<"army=PASS task="<<task<<" today="<<(done_today_?std::to_string(*done_today_):"?")
                     <<" exp="<<gain<<"\n"<<std::flush;
            current_task_=0;crafting_task_=0;
            break;
        case Kind::cancel:
            if(cancels_today_)++*cancels_today_;
            std::cout<<"army=CANCEL task="<<task<<" cancels="<<(cancels_today_?std::to_string(*cancels_today_):"?")
                     <<" reason="<<why<<"\n"<<std::flush;
            current_task_=0;crafting_task_=0;
            break;
        }
        return TickResult::working;
    }
    // Gửi một gói có ý định ghi trước (io.start) và chờ server xác nhận ở tick_pending.
    TickResult send(GameIo& io,Pending p,const std::optional<ktmcore::serialization::Frame>& packet,const std::string& before){
        const auto kind=p.kind;
        // Mọi gói kể cả bấm NPC đều ghi ý định (AGENTS.md: army.talk qua io.start); Store chỉ nhận ý định có tác dụng
        // phụ (store.hpp start_gameplay_intent), như main.quest.talk của chính tuyến.
        p.request={io.view.session,std::string("army.")+label(kind),intent(io,label(kind)),io.now_ms+reply_ms(),true};
        p.gain=observed_.gained();
        if(!io.start(p.request,before)){pause(io.now_ms,"nhật ký không nhận ý định mới");return TickResult::idle;}
        const auto actor=p.actor;
        pending_=std::move(p);
        bool ok=false;
        if(packet)ok=io.send(packet->command,packet->body);
        else ok=ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,actor},io.send)==
                ktmcore::session::ActionResult::sent;
        if(packet)last_reply_ms_=io.now_ms;
        if(!ok){
            (void)io.finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},io.view.session,"send failed; no replay",false);
            pending_.reset();fail("send failed; no replay");return TickResult::failed;
        }
        std::cout<<"army-step=QUEUED kind="<<label(kind)<<" npc="<<pending_->npc<<"\n"<<std::flush;
        return TickResult::working;
    }
    // Về NPC code (đi qua Mover nếu cần), mở hội thoại, rồi chọn theo want. Trả kết quả của nhịp.
    TickResult visit(GameIo& io,const std::vector<int>& codes,Want want,const Active* a,const std::string& unfit){
        const auto& world=*io.view.server_state;const auto& role=world.character.role;const auto now=io.now_ms;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        std::optional<geo::Position> target;int code=0;float best=std::numeric_limits<float>::max();
        for(int c:codes)for(const auto& n:spots(c))if(n.map==map){
            const geo::Position p{float(n.at.x),float(n.at.y)};
            if(const auto d=(p-here).length();d<best){best=d;target=p;code=c;}
        }
        if(!target){
            std::vector<contracts::NpcSpot> all;
            for(int c:codes){auto s=spots(c);all.insert(all.end(),s.begin(),s.end());}
            for(const auto& spot:nearest_first(all,map,int(role.number(5))))
                if(ports_.mover.go({spot.map,spot.at,0,"army npc="+std::to_string(spot.npc)})){
                    moving_=true;return drive_mover(io);
                }
            pause(now,"không tới được NPC Nghĩa Quân");return TickResult::idle;
        }
        if((here-*target).length()>arrival_tolerance()){
            if(!ports_.mover.go({map,{int(target->x),int(target->y)},0,"army npc="+std::to_string(code)})){
                pause(now,"không tới được NPC Nghĩa Quân");return TickResult::idle;
            }
            moving_=true;return drive_mover(io);
        }
        std::int64_t actor=-1;best=std::numeric_limits<float>::max();
        for(const auto& [id,npc]:world.population.residents)
            if(npc&&npc->number(2)==code){
                const geo::Position p{float(npc->number(5)),float(npc->number(6))};
                const auto d=(here-p).length();
                if(d<best&&(*target-p).length()<=arrival_tolerance()){best=d;actor=id;}
            }
        if(actor<0){block("chờ thấy NPC "+std::to_string(code)+" trên map "+std::to_string(map));return TickResult::idle;}
        const auto& menu=observed_.menu();
        const bool fresh=menu&&menu->serial>answered_serial_&&menu->dialog.actor_id==actor&&
            menu->dialog.template_id==code&&contracts::same_authority(menu->dialog.session,io.view.session);
        const auto before="npc="+std::to_string(code)+";actor="+std::to_string(actor)+";map="+std::to_string(map)+
            ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14));
        if(!fresh){
            Pending p;p.kind=Kind::talk;p.npc=code;p.actor=actor;p.serial=observed_.serial();p.task=a?a->task_id:0;
            return send(io,std::move(p),std::nullopt,before);
        }
        if(last_reply_ms_&&now<last_reply_ms_+kDialogGapMs){next_=last_reply_ms_+kDialogGapMs;return TickResult::working;}
        answered_serial_=menu->serial;
        if(auto n=number_after(menu->text,kDoneLabel))done_today_=n;
        if(auto n=number_after(menu->text,kCancelLabel))cancels_today_=n;
        trace(io,"dialog","army id=",menu->dialog.conversation_id," actor=",actor," choices=",menu->dialog.choices.size(),
              " done=",done_today_.value_or(-1)," cancels=",cancels_today_.value_or(-1));
        std::int64_t choice=0;Kind kind=Kind::accept;
        switch(want){
        case Want::accept: {
            if(!menu->dialog.choices.contains(kAccept)){pause(now,"server không giao nhiệm vụ (hết lượt hôm nay hoặc chưa đủ điều kiện)");return TickResult::idle;}
            if(const auto max=config_->integer("army_max_per_day");max>0){
                if(!done_today_){pause(now,"không đọc được số nhiệm vụ đã làm hôm nay");return TickResult::idle;}
                if(*done_today_>=max){pause(now,"đã làm "+std::to_string(*done_today_)+"/"+std::to_string(max)+" nhiệm vụ hôm nay (army_max_per_day)");return TickResult::idle;}
            }
            choice=kAccept;kind=Kind::accept;break;
        }
        case Want::turnin:
            if(!menu->dialog.choices.contains(kTurnIn)){pause(now,"server chưa cho trả nhiệm vụ "+std::to_string(a?a->task_id:0));return TickResult::idle;}
            choice=kTurnIn;kind=Kind::turnin;break;
        case Want::cancel: {
            const auto max=config_->integer("army_cancel_max");
            if(!cancels_today_){pause(now,unfit+"; không đọc được số lần hủy hôm nay");return TickResult::idle;}
            if(*cancels_today_>=max){pause(now,unfit+"; đã hủy "+std::to_string(*cancels_today_)+"/"+std::to_string(max)+" lần hôm nay (army_cancel_max)");return TickResult::idle;}
            if(!menu->dialog.choices.contains(kCancel)){pause(now,unfit+"; server không cho hủy");return TickResult::idle;}
            choice=kCancel;kind=Kind::cancel;
            break;
        }
        }
        auto packet=world.dialog_reply(io.schema,{menu->dialog.conversation_id,actor,{}},choice,-1);
        if(!packet){block("core rejected dialog reply");return TickResult::idle;}
        trace(io,"dialog","reply id=",menu->dialog.conversation_id," actor=",actor," option=",choice);
        Pending p;p.kind=kind;p.npc=code;p.actor=actor;p.serial=observed_.serial();
        p.task=a?a->task_id:0;p.db=a?a->db_id:0;p.why=unfit;
        return send(io,std::move(p),packet,before+";choice="+std::to_string(choice)+";task="+std::to_string(p.task));
    }
public:
    Army(std::shared_ptr<const contracts::GameData> data,Ports ports):ports_(ports),data_(std::move(data)){
        if(!data_){fail("Nghĩa Quân cần GameData");return;}
        ids_=data_->quests_of_kind(int(contracts::QuestKind::army));
        bool unbounded=false;
        for(int id:ids_)if(const auto* q=army_quest(id)){
            if(q->accept_npc>0)accept_npcs_.insert(q->accept_npc);
            min_level_=std::min(min_level_,q->min_level);
            if(q->max_level<=0)unbounded=true;else max_level_=std::max(max_level_,q->max_level);
        }
        if(unbounded)max_level_=0;
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        config_=std::move(config);pause_until_=0;   // người vận hành đổi khóa: xét lại ngay
    }
    [[nodiscard]] const std::string& id()const override{return id_;}
    [[nodiscard]] bool ready(const GameIo& io)const override{
        if(failed_||!config_||!active_||accept_npcs_.empty()||!io.view.server_state)return false;
        if(io.now_ms<pause_until_)return false;
        const auto& role=io.view.server_state->character.role;
        const auto level=role.number(5);
        if(level<min_level_||(max_level_>0&&level>max_level_))return false;
        // Luật server: phải vào phái mới nhận (TaskDailyArmyManager.cs:185, :849).
        return role.number(4)!=0;
    }
    void set_active(bool active)override{active_=active;}
    [[nodiscard]] std::optional<ActivityFocus> focus()const override{
        if(failed_)return {};
        const auto* a=current();if(!a)return {};
        const auto* q=army_quest(a->task_id);if(!q)return {};
        return ActivityFocus{q->id,q->target,a->progress,complete(*q,*a),int(a->db_id)};
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        bind(io);
        if(moving_)return drive_mover(io);
        if(crafting_&&ports_.crafter)return drive_crafter(io);
        if(hunting_&&ports_.hunter.status().busy)return drive_hunter(io);
        const auto& view=io.view;const auto now=io.now_ms;
        if(!io.budget.can_dispatch(view)||!observed_.valid_for(view.session)||!io.start||!io.finish){
            block("authority/policy unavailable");return TickResult::idle;
        }
        if(pending_)return tick_pending(io);
        if(now<next_)return hunting_?drive_hunter(io):TickResult::idle;
        next_=now+decision_ms();
        const auto& role=view.server_state->character.role;
        if(role.number(16)<=0){block("role dead; survival owns revival");return TickResult::idle;}
        if(!active_){
            if(hunting_){ports_.hunter.stop();hunting_=false;}
            block("activity switched off");return TickResult::idle;
        }
        if(now<pause_until_)return TickResult::idle;
        const auto* a=current();
        if(!a)return visit(io,std::vector<int>(accept_npcs_.begin(),accept_npcs_.end()),Want::accept,nullptr,{});
        const auto* q=army_quest(a->task_id);
        current_task_=a->task_id;
        if(complete(*q,*a)){
            if(hunting_){ports_.hunter.stop();hunting_=false;}
            return visit(io,{q->finish_npc},Want::turnin,a,{});
        }
        TickResult result=TickResult::working;
        std::string unfit=army_supported(q->target)?work(io,*q,*a,result):
            "loại mục tiêu "+std::to_string(int(q->target))+" chưa hỗ trợ";
        if(unfit.empty())return result;
        if(hunting_){ports_.hunter.stop();hunting_=false;}
        const auto why="nhiệm vụ "+std::to_string(q->id)+" không làm được: "+unfit;
        if(config_->choice("army_unfit")=="skip"||config_->integer("army_cancel_max")==0){pause(now,why);return TickResult::idle;}
        return visit(io,{q->finish_npc},Want::cancel,a,why);
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        if(!io.view.server_state)return;
        if(!observed_.valid_for(io.view.session)){observed_.bind(io.receiver.world,io.view.session);answered_serial_=0;}
        observed_.observe(frame.command,ev,*io.view.server_state,io.view.session,io.now_ms);
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        if(pending_&&finish)(void)finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},
                                         pending_->request.session,"army lost receipt; no replay",false);
        // Không gửi lại: phiên sau xét lại từ RoleData mới (nhiệm vụ đang làm có trong thẻ 26).
        pending_.reset();moving_=hunting_=crafting_=false;crafting_task_=0;
    }
    [[nodiscard]] CapabilityStatus status()const override{
        const bool busy=bool(pending_)||(moving_&&ports_.mover.status().busy)||(hunting_&&ports_.hunter.status().busy)||
            (crafting_&&ports_.crafter&&ports_.crafter->status().busy);
        return {busy,last_reason_};
    }
};
} // namespace

std::unique_ptr<Activity> make_army(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<Army>(std::move(data),ports);
}
bool army_supported(ktmbot::contracts::QuestTarget target){
    return target==QuestTarget::kill_monster||target==QuestTarget::monster_drop||target==QuestTarget::crafting;
}
} // namespace ktmbot::gameplay::quest
