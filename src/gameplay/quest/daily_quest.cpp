// Khung chung của nhiệm vụ lặp trong ngày; xem daily_quest.hpp và AGENTS.md (mục "Nghĩa Quân", "Hải Tặc").
#include "daily_quest.hpp"
#include <ktmcore/gameplay/graph.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <algorithm>
#include <bit>
#include <climits>
#include <cmath>
#include <iostream>
#include <limits>

namespace ktmbot::gameplay::quest {
namespace geo=ktmcore::gameplay;
namespace {
// Server bỏ qua lựa chọn hội thoại gửi trong vòng KTGlobal.DialogClickDelay = 500 ms kể từ lần chọn trước hoặc lần báo
// EXP (KTGlobal.cs:300, KT_TCPHandler_NPCAndItem.cs:345-350, PlayerManager.cs:282: trả nhiệm vụ cộng EXP); chừa 100 ms
// cho độ trễ mạng như Mover (dialog_gap_ms).
constexpr std::uint64_t kDialogGapMs=600;

bool usable(const contracts::MapInfo& m){
    auto padded=[](int e){return int(std::bit_ceil(unsigned((e-1)/20+1)));};
    return m.cell==20&&m.width>0&&m.height>0&&m.width<=81920&&m.height<=81920&&
        m.cols==padded(m.width)&&m.rows==padded(m.height)&&m.walkable.size()==std::size_t(m.cols)*std::size_t(m.rows);
}
} // namespace

std::optional<int> number_after(const std::string& text,std::string_view label){
    const auto at=text.find(label);
    if(at==std::string::npos)return {};
    std::size_t i=at+label.size();int value=0;bool any=false;
    while(i<text.size()&&text[i]>='0'&&text[i]<='9'&&value<100000){value=value*10+(text[i]-'0');++i;any=true;}
    if(!any)return {};
    return value;
}
bool walkable(const contracts::MapInfo* m,geo::Position p){
    if(!m||!usable(*m)||!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.y<0||p.x>=m->width||p.y>=m->height)return false;
    const int x=int(p.x/20),y=int(p.y/20);
    return x<m->cols-1&&y<m->rows-1&&m->walkable[std::size_t(x)*m->rows+y]==1;
}

DailyQuest::DailyQuest(std::string id,std::string title,contracts::QuestKind kind,
                       std::shared_ptr<const contracts::GameData> data,Ports ports)
    :ports_(ports),data_(std::move(data)),id_(std::move(id)),title_(std::move(title)),kind_(kind){
    if(!data_){fail(title_+" cần GameData");return;}
    ids_=data_->quests_of_kind(int(kind_));
    min_level_=INT_MAX;
    bool unbounded=false;
    for(int id:ids_)if(const auto* q=quest_of(id)){
        if(q->accept_npc>0)accept_npcs_.insert(q->accept_npc);
        min_level_=std::min(min_level_,q->min_level);
        if(q->max_level<=0)unbounded=true;else max_level_=std::max(max_level_,q->max_level);
    }
    if(unbounded)max_level_=0;
}
void DailyQuest::block(std::string why){
    if(why!=last_reason_){std::cout<<id_<<"=BLOCKED reason="<<why<<"\n"<<std::flush;last_reason_=std::move(why);}
}
void DailyQuest::fail(const std::string& why){
    failed_=true;last_reason_=why;std::cout<<id_<<"=FAIL reason="<<why<<"\n"<<std::flush;
}
void DailyQuest::pause(std::uint64_t now,const std::string& why){
    pause_until_=now+recheck_ms();
    if(hunting_)release_hunter();
    last_reason_="tạm thôi "+title_+": "+why;
    std::cout<<id_<<"=PAUSE reason="<<why<<" until="<<pause_until_<<"\n"<<std::flush;
    paused(now);
}
const char* DailyQuest::label(Kind k){
    switch(k){case Kind::talk:return "talk";case Kind::accept:return "accept";case Kind::turnin:return "turnin";
        case Kind::cancel:return "cancel";}
    return "invalid";
}
std::string DailyQuest::intent(const GameIo& io,const char* op){
    return id_+"-"+std::to_string(io.view.session.lease_epoch)+"-"+
        std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;
}
const contracts::QuestDef* DailyQuest::quest_of(int id)const{
    const auto* q=data_?data_->quest(id):nullptr;
    return q&&q->kind==int(kind_)?q:nullptr;
}
const Active* DailyQuest::current()const{
    for(const auto& [id,a]:observed_.active_tasks())if(quest_of(id))return &a;
    return nullptr;
}
void DailyQuest::bind(const GameIo& io){
    if(!io.view.server_state||observed_.valid_for(io.view.session))return;
    observed_.bind(io.receiver.world,io.view.session);
    answered_serial_=asked_serial_=0;unanswered_=0;
}
// Không xét active_: bộ não tắt hoạt động khi chọn việc khác rồi hỏi lại ready để biết lúc nào quay về được.
bool DailyQuest::available(const GameIo& io)const{
    if(failed_||!config_||accept_npcs_.empty()||!io.view.server_state||io.now_ms<pause_until_)return false;
    const auto& role=io.view.server_state->character.role;
    const auto level=role.number(5);
    // Luật server: phải vào phái mới nhận (TaskDailyArmyManager.cs:185, :849; PirateTaskManager.cs:300).
    return level>=min_level_&&(max_level_<=0||level<=max_level_)&&io.view.joined_faction()!=0;
}
std::vector<contracts::NpcSpot> DailyQuest::spots(int npc)const{
    std::vector<contracts::NpcSpot> out;
    if(!data_||npc<=0)return out;
    for(const auto& n:data_->npcs(npc))
        if(n.npc==npc&&walkable(data_->map(n.map),{float(n.at.x),float(n.at.y)}))out.push_back(n);
    return out;
}
// Chỗ đặt NPC ít chặng cổng nhất, chỉ qua cổng tới map không phải phụ bản và đủ cấp (như chính tuyến).
std::vector<contracts::NpcSpot> DailyQuest::nearest_first(std::vector<contracts::NpcSpot> all,int map,int level)const{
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
TickResult DailyQuest::port_result(TickResult r,const CapabilityStatus& status,const char* what){
    if(r==TickResult::failed){fail(std::string(what)+": "+status.reason);return TickResult::failed;}
    return TickResult::working;
}
TickResult DailyQuest::drive_mover(GameIo& io){
    const auto r=ports_.mover.tick(io);
    if(r==TickResult::failed)return port_result(r,ports_.mover.status(),"movement");
    if(ports_.mover.status().busy)return TickResult::working;
    moving_=false;
    const auto why=ports_.mover.status().reason;
    if(ports_.mover.arrived()){next_=io.now_ms;give_ups_=0;}
    else if(!why.empty()){
        block(why);
        // Mover đã tự thử hết cách. Bỏ cuộc liền mấy lần thì tạm thôi, không đứng giao lại mãi cùng một đường. Chết giữa đường không tính.
        const auto* world=io.view.server_state;
        if(world&&world->character.role.number(16)>0&&++give_ups_>unsigned(config_->integer("stuck_max_repaths"))){
            give_ups_=0;pause(io.now_ms,why);return TickResult::idle;
        }
    }
    return TickResult::working;
}
TickResult DailyQuest::drive_hunter(GameIo& io){
    const auto r=ports_.hunter.tick(io);
    if(r==TickResult::failed)return port_result(r,ports_.hunter.status(),"hunt");
    if(releasing_)release_hunter();
    else if(ports_.hunter.too_strong())next_=io.now_ms;   // quá sức (#298): lớp con xét ngay
    return TickResult::working;
}
void DailyQuest::release_hunter(){
    ports_.hunter.stop();
    hunting_=releasing_=ports_.hunter.status().busy;
}
TickResult DailyQuest::unconfirmed(GameIo& io,Kind kind){
    if(kind==Kind::talk||kind==Kind::turnin){
        next_=io.now_ms+decision_ms();
        block(kind==Kind::talk?"NPC không mở hội thoại":"server chưa nhận trả nhiệm vụ, mở lại hội thoại");
    }else if(++unanswered_<2){
        // Trạng thái server cho thấy lệnh chưa được làm (thường do bấm quá nhanh, server bỏ qua): bấm lại NPC một lần (KiemTheMobile#316).
        next_=io.now_ms+decision_ms();
        block(std::string("server chưa nhận ")+label(kind)+", mở lại hội thoại");
    }else{unanswered_=0;pause(io.now_ms,std::string("server không xác nhận ")+label(kind));}
    return TickResult::idle;
}
TickResult DailyQuest::tick_pending(GameIo& io,bool give_up){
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
        if(!give_up&&now<p.request.deadline_monotonic_ms)return TickResult::working;
        // Không gửi lại: hết reply_ms mà trạng thái server (danh sách nhiệm vụ, hội thoại) chưa đổi thì đóng ý định
        // rejected bằng chính trạng thái đó (AGENTS.md: trả nhiệm vụ hết reply_ms thì rejected rồi mở lại hội thoại).
        // Store chỉ nhận confirmed/rejected/indeterminate (store.hpp finish_gameplay_intent), không nhận timed_out.
        const auto& r=io.view.server_state->character.role;
        const auto receipt=std::string(give_up?"server state when leaving: ":"server state after reply_ms: ")+label(p.kind)+" not applied task="+
            std::to_string(p.task)+";active="+std::to_string(current()?current()->task_id:0)+";map="+std::to_string(r.number(12));
        if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},io.view.session,receipt,false)){
            fail("journal update rejected");return TickResult::failed;
        }
        const auto kind=p.kind;pending_.reset();
        return unconfirmed(io,kind);
    }
    const auto& role=io.view.server_state->character.role;
    std::string evidence=std::string("server "+id_+" ")+label(p.kind)+" task="+std::to_string(p.task)+
        ";map="+std::to_string(role.number(12))+";xp="+std::to_string(role.number(9))+";level="+std::to_string(role.number(5));
    if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},io.view.session,evidence,false)){
        fail("journal receipt rejected");return TickResult::failed;
    }
    if(p.kind==Kind::talk)asked_serial_=menu->serial;
    // Server tính 500 ms từ lúc nó nhận lần bấm trước. Lúc gửi thì chưa biết khi nào tới nơi; lúc thấy kết quả thì chắc chắn đã nhận.
    else{last_click_ms_=now;unanswered_=0;}
    const auto kind=p.kind;const auto task=p.task;const auto gain=observed_.gained()-p.gain;const auto why=p.why;
    pending_.reset();next_=now;last_reason_.clear();
    confirmed(kind,task,gain,why);
    return TickResult::working;
}
// Gửi một gói có ý định ghi trước (io.start) và chờ server xác nhận ở tick_pending.
TickResult DailyQuest::send(GameIo& io,Pending p,const std::optional<ktmcore::serialization::Frame>& packet,const std::string& before){
    const auto kind=p.kind;
    // Mọi gói kể cả bấm NPC đều ghi ý định (AGENTS.md: <id>.talk qua io.start); Store chỉ nhận ý định có tác dụng
    // phụ (store.hpp start_gameplay_intent), như main.quest.talk của chính tuyến.
    p.request={io.view.session,id_+"."+label(kind),intent(io,label(kind)),io.now_ms+reply_ms(),true};
    p.gain=observed_.gained();
    if(!io.start(p.request,before)){pause(io.now_ms,"nhật ký không nhận ý định mới");return TickResult::idle;}
    const auto actor=p.actor;
    pending_=std::move(p);
    bool ok=false;
    if(packet)ok=io.send(packet->command,packet->body);
    else ok=ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,actor},io.send)==
            ktmcore::session::ActionResult::sent;
    if(packet)last_click_ms_=io.now_ms;
    if(!ok){
        (void)io.finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},io.view.session,"send failed; no replay",false);
        pending_.reset();fail("send failed; no replay");return TickResult::failed;
    }
    std::cout<<id_<<"-step=QUEUED kind="<<label(kind)<<" npc="<<pending_->npc<<"\n"<<std::flush;
    return TickResult::working;
}
TickResult DailyQuest::visit(GameIo& io,const std::vector<int>& codes,Want want,const Active* a,const std::string& unfit){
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
            if(ports_.mover.go({spot.map,spot.at,0,id_+" npc="+std::to_string(spot.npc)})){
                moving_=true;return drive_mover(io);
            }
        pause(now,"không tới được NPC "+title_);return TickResult::idle;
    }
    if((here-*target).length()>talk_range()){
        if(!ports_.mover.go({map,{int(target->x),int(target->y)},0,id_+" npc="+std::to_string(code)})){
            pause(now,"không tới được NPC "+title_);return TickResult::idle;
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
    // Chỉ tin hội thoại mở ra vì chính bot vừa bấm NPC. Hủy hay trả xong server cũng mở một hội thoại báo tin không có lựa chọn ("Hủy nhiệm vụ
    // thành công"); coi nó là menu thì bot tưởng NPC hết nhiệm vụ rồi tạm thôi cả giờ (KiemTheMobile#316).
    const bool fresh=menu&&menu->serial==asked_serial_&&menu->serial>answered_serial_&&menu->dialog.actor_id==actor&&
        menu->dialog.template_id==code&&contracts::same_authority(menu->dialog.session,io.view.session);
    const auto before="npc="+std::to_string(code)+";actor="+std::to_string(actor)+";map="+std::to_string(map)+
        ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14));
    if(!fresh){
        Pending p;p.kind=Kind::talk;p.npc=code;p.actor=actor;p.serial=observed_.serial();p.task=a?a->task_id:0;
        return send(io,std::move(p),std::nullopt,before);
    }
    if(last_click_ms_&&now<last_click_ms_+kDialogGapMs){next_=last_click_ms_+kDialogGapMs;return TickResult::working;}
    answered_serial_=menu->serial;
    read_menu(*menu);
    trace(io,"dialog",id_," id=",menu->dialog.conversation_id," actor=",actor," choices=",menu->dialog.choices.size());
    const auto picked=choose(want,*menu,a,unfit);
    if(!picked.refuse.empty()){pause(now,picked.refuse);return TickResult::idle;}
    if(want==Want::look)return TickResult::working;
    const auto kind=want==Want::accept?Kind::accept:want==Want::turnin?Kind::turnin:Kind::cancel;
    auto packet=world.dialog_reply(io.schema,{menu->dialog.conversation_id,actor,{}},picked.option,-1);
    if(!packet){block("core rejected dialog reply");return TickResult::idle;}
    trace(io,"dialog","reply id=",menu->dialog.conversation_id," actor=",actor," option=",picked.option);
    Pending p;p.kind=kind;p.npc=code;p.actor=actor;p.serial=observed_.serial();
    p.task=a?a->task_id:0;p.why=unfit;
    return send(io,std::move(p),packet,before+";choice="+std::to_string(picked.option)+";task="+std::to_string(p.task));
}
std::optional<ActivityFocus> DailyQuest::focus()const{
    if(failed_)return {};
    const auto* a=current();if(!a)return {};
    const auto* q=quest_of(a->task_id);if(!q)return {};
    return ActivityFocus{q->id,q->target,a->progress,complete(*q,*a),int(a->db_id)};
}
TickResult DailyQuest::tick(GameIo& io){
    if(failed_)return TickResult::failed;
    if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
    bind(io);
    if(moving_)return drive_mover(io);
    if(auto r=own_work(io))return *r;
    if(hunting_&&ports_.hunter.status().busy)return drive_hunter(io);
    const auto& view=io.view;const auto now=io.now_ms;
    if(!io.budget.can_dispatch(view)||!observed_.valid_for(view.session)||!io.start||!io.finish){
        block("authority/policy unavailable");return TickResult::idle;
    }
    if(pending_)return tick_pending(io);
    if(now<next_)return hunting_?drive_hunter(io):TickResult::idle;
    next_=now+decision_ms();
    if(view.server_state->character.role.number(16)<=0){block("role dead; survival owns revival");return TickResult::idle;}
    if(!active_){
        if(hunting_)release_hunter();
        switched_off(io);
        block("activity switched off");return TickResult::idle;
    }
    if(now<pause_until_)return TickResult::idle;
    // Như chính tuyến: việc săn chưa kịp báo cho Sống sót thì nghỉ một nhịp quyết định, để nó xét mua thức ăn trước khi sang map săn.
    if(const auto f=focus();f&&!f->ready&&f->db_id!=told_&&(f->target==contracts::QuestTarget::kill_monster||f->target==contracts::QuestTarget::monster_drop)){
        told_=f->db_id;
        if(!spawns_on(*data_,int(view.server_state->character.role.number(12)),quest_of(f->task)->target_id))return TickResult::idle;
    }
    return decide(io);
}
void DailyQuest::observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io){
    if(!io.view.server_state)return;
    bind(io);
    const auto gained=observed_.gained();
    observed_.observe(frame.command,ev,*io.view.server_state,io.view.session,io.now_ms);
    // Server cũng đặt mốc 500 ms của hội thoại khi báo EXP (PlayerManager.cs:282).
    if(observed_.gained()!=gained)last_click_ms_=io.now_ms;
}
void DailyQuest::interrupted(const contracts::FinishIntent& finish){
    if(pending_&&finish)(void)finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},
                                     pending_->request.session,id_+" lost receipt; no replay",false);
    // Không gửi lại: phiên sau xét lại từ RoleData mới (nhiệm vụ đang làm có trong thẻ 26).
    pending_.reset();moving_=hunting_=releasing_=false;
    dropped();
}
CapabilityStatus DailyQuest::status()const{
    const bool busy=bool(pending_)||(moving_&&ports_.mover.status().busy)||(hunting_&&ports_.hunter.status().busy)||own_busy();
    return {busy,last_reason_};
}
} // namespace ktmbot::gameplay::quest
