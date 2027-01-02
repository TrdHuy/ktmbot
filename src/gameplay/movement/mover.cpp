// make_mover: đi tới một điểm, qua cổng hoặc NPC dịch chuyển nếu khác map. Chép logic di chuyển của
// src/worker/main_quest.hpp (begin_movement, tick_movement, nhánh Kind::move/Kind::portal) và GridSet/gates_from của
// QuestResources. Đường giữa các map chọn bằng plan_route (đi đường an toàn, AGENTS.md). Lưới, cổng, NPC và cấp quái
// dựng từ GameData (architecture §7), không có danh sách duyệt tay.
#include "contract/movement.hpp"
#include "journey_policy.hpp"
#include "map_route.hpp"
#include "route.hpp"
#include <ktmcore/gameplay/combat_state.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <chrono>
#include <iostream>
#include <limits>
#include <mutex>
#include <set>

namespace ktmbot::gameplay::movement {
namespace {
namespace geo=ktmcore::gameplay;

std::int64_t server_ms(){
    const auto epoch=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return (epoch*10000+621355968000000000LL)/10000;   // như protocol::dotnet_ticks()/10000
}

// Lưới va chạm dựng lười theo map từ GameData (chép GridSet của main_quest.hpp, bỏ phần lưới đặt tay).
class Grids {
    std::shared_ptr<const contracts::GameData> data_;
    mutable std::mutex lock_;
    mutable std::map<int,std::shared_ptr<const Grid>> cache_;
public:
    explicit Grids(std::shared_ptr<const contracts::GameData> data):data_(std::move(data)){}
    const contracts::MapInfo* info(int map)const{return collision::info(data_.get(),map);}
    bool contains(int map)const{return info(map)!=nullptr;}
    std::shared_ptr<const Grid> at(int map)const{
        const auto* m=info(map);
        if(!m)throw std::out_of_range("map lacks collision metadata");
        std::lock_guard g(lock_);
        auto& grid=cache_[map];
        if(!grid)grid=std::make_shared<const Grid>(m->width,m->height,m->walkable);
        return grid;
    }
    std::vector<MapGate> gates(float tolerance)const{return collision::gates(data_.get(),tolerance);}
};

// Role đã chết theo snapshot server mới (thẻ 16 = sinh lực có mặt và <= 0). Thiếu thẻ thì không coi là chết.
constexpr std::uint64_t death_lock_ms=1001;   // KT_TCPHandler_Moving.cs:72, tính từ lúc bot thấy mình ngã nên không sớm hơn server
bool role_dead(const contracts::CoreStateView& view){
    if(!view.fresh_for(view.session))return false;
    for(const auto& [key,value]:view.server_state->character.role.fields)if(key==16){
        const auto* n=std::get_if<std::int64_t>(&value.data);
        return n&&*n<=0;
    }
    return false;
}

class GridMover final : public Mover {
    enum class Kind {move,portal};
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind=Kind::move;
        int map=0;
        geo::Position target{};
        std::optional<MapGate> gate;
        bool portal_reply=false,portal_entered=false,portal_invalid=false;
        // Cổng: mã lần thử gửi trong C123; server trả ErrorCode 5 kèm đúng mã này khi vị trí phía server còn ngoài bán
        // kính cổng (KT_TCPHandler_Map.cs:94-112, :298-303) và không đổi map.
        std::uint32_t attempt=0;
        bool out_of_range=false;
    };
    // Chặng đi bộ như client thật (AGENTS.md "Đi như client thật"): một C107 cho cả đường, vị trí dự tính theo thời
    // gian với vận tốc của client (Motion::velocity), tới nơi khi hết thời gian mà server không gửi 161.
    struct Walk {
        contracts::ProtocolRequest request;
        int map=0;
        std::vector<geo::Position> path;   // gốc ... đích của chặng
        geo::Position target{};
        std::uint64_t sent_at=0,duration=0;
        std::uint64_t rated_at=0;          // path, length, velocity tính từ lúc này: lúc gửi, hoặc lần tốc chạy đổi gần nhất
        double velocity=0,length=0;
        std::int64_t speed=0;
        bool slow=false;                   // lúc gửi đã cạn thể lực: đi bộ, vận tốc chia 2
        bool probe=false;                  // bước ngắn để server báo vị trí thật (AGENTS.md "Lệch vị trí ở cổng")
    };
    std::shared_ptr<const contracts::GameData> data_;
    Grids grids_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::vector<MapGate> gates_;   // cổng đã kiểm theo arrival_tolerance gates_tolerance_
    float gates_tolerance_=-1;
    std::optional<MoveGoal> goal_;
    bool arrived_=false;
    std::optional<Pending> pending_;
    std::optional<Walk> walk_;
    std::optional<MoveGoal> retarget_;                       // go() lúc đang đi bộ: đổi đích ở nhịp kế (như client đuổi)
    bool stop_=false;                                        // cancel() lúc đang đi bộ: C413 ở nhịp kế (như client dừng)
    std::optional<int> corrected_;                           // gói dời hoặc chặn chính role lúc đang đi: 161, 45016, 45020, 45021
    bool down_=false;                                        // đang nằm, để biết lúc vừa ngã
    std::uint64_t landing_at_=0;                             // đang xông/bay (45016, 45020): chưa gửi đường mới, như client
    std::uint32_t repaths_=0;                                // số lần đi lại sau khi bị kéo về, trong một mục tiêu
    std::uint64_t retry_at_=0;
    std::uint64_t sequence_=0,last_now_=0;
    int map_=0,level_=0;
    bool failed_=false;
    std::string reason_;
    // Map bot đã chết khi đi xuyên qua (không phải map đích) -> cấp lúc chết. Chặng sau tránh đi xuyên qua map đó khi
    // cấp chưa vượt cấp lúc chết, nếu còn đường khác (dữ liệu quan sát từ server, không phải danh sách tay).
    std::map<int,int> deaths_;
    // Thú cưỡi (AGENTS.md mục "Thú cưỡi"). beyond_: quãng ước lượng của các map sau chặng đang đi; mounting_: đang chờ Rider.
    Ports ports_;
    double beyond_=0;
    double rest_=0;       // phần sau điểm cuối của C107 đang đi: đoạn bị cắt theo move_wait_ms + beyond_
    bool mounting_=false;
    std::uint64_t ride_check_at_=0;
    static constexpr std::uint64_t ride_check_ms=500,ride_retry_ms=5000;
    std::map<int,std::vector<Grid::Zone>> forbidden_;   // vùng phải tránh do người gọi đưa (Mover::avoid)
    std::map<int,std::vector<Grid::Zone>> zones_;   // vùng quái tự đánh theo map, từ GameData
    std::string last_route_;
    std::uint64_t generation_=0;
    // Cạnh NPC vừa hỏng (main-travel=REJECTED): bỏ tới khi đổi cấp hoặc hết phiên.
    std::set<TravelBan> banned_;
    // Cổng đóng tạm -> hết hạn. Còn đi tới đúng map đích đó thì gia hạn (tick), nên một lần đi không quay lại cổng hỏng.
    struct Closed { int goal=0;std::uint64_t until=0; };
    std::map<GateBan,Closed> closed_;
    std::string closed_why_;
    // Cổng đang từ chối "ngoài tầm": số lần, số bước đồng bộ đã làm. Giữ qua go() để cha giao lại cùng đích không đếm lại từ đầu.
    struct Refusal { GateBan gate;std::uint32_t times=0,probes=0; };
    std::optional<Refusal> refusal_;
    bool probe_=false;                   // nhịp lập đường kế: đi bước đồng bộ trước
    // Trạng thái server đang chặn chính nhân vật đi (45021) -> hết hạn; stopped_at_: lúc nó cắt chặng đang đi.
    std::map<int,std::uint64_t> held_;
    std::uint64_t stopped_at_=0;
    int banned_level_=0;
    std::uint64_t banned_generation_=0;
    // Server không mở hội thoại khi NPC xa hơn 5400 (KT_TCPHandler_NPCAndItem.cs:88-99); bot đứng gần như build/economy.
    static constexpr float npc_reach=400;
    static constexpr const char* no_config="chưa nhận config hành vi (set_behavior_config)";
    // Hai lần trả lời hội thoại cách nhau dưới KTGlobal.DialogClickDelay = 500 ms thì server bỏ qua (KTGlobal.cs:300);
    // chừa 100 ms cho độ trễ mạng.
    static constexpr std::uint64_t dialog_gap_ms=600;
    // Hộp thoại NPC server vừa mở (50005). Lựa chọn trên dây là -AddSelection (Lua_NPCDialog.cs:52-59).
    struct Menu {
        std::int64_t conversation=-1,actor=-1;
        std::set<std::int64_t> choices;
        std::uint64_t serial=0;
        contracts::SessionIdentity session;
    };
    std::optional<Menu> menu_;
    std::uint64_t serial_=0;
    // Chặng NPC dịch chuyển đang làm: một ý định movement.travel từ lúc bấm NPC tới khi server xác nhận map mới.
    struct Travel {
        RouteLeg leg;
        contracts::ProtocolRequest request;
        std::int64_t actor=-1;
        std::size_t next=0;                     // số lựa chọn đã trả lời
        std::uint64_t answered=0,last_send=0,deadline=0;
        std::optional<ktmcore::serialization::Object> forced;   // gói 162 server gửi sau ChangeScene
        int forced_map=0;
        std::int64_t forced_x=-1,forced_y=-1;
        bool forced_sent=false,transfer=false,invalid=false,entered=false;
    };
    std::optional<Travel> travel_;
    std::optional<std::pair<TravelBan,std::uint64_t>> waiting_npc_;   // chặng NPC đang chờ thấy NPC: cạnh, từ lúc

    std::uint64_t move_wait_ms()const{return std::uint64_t(config_->integer("move_wait_ms"));}
    // Hết reply_ms mà cổng/Xa Phu chưa có 123: chờ thêm chừng này trong phiên rồi bỏ chặng (contract luôn ở trong game).
    std::uint64_t map_change_grace_ms()const{return std::uint64_t(config_->integer("stuck_reload_timeout_ms"));}
    std::uint64_t reply_ms()const{return std::uint64_t(config_->integer("reply_ms"));}
    int search_limit()const{return int(config_->integer("search_limit"));}
    MoveLimits limits()const{
        MoveLimits l;l.max_waypoints=std::size_t(config_->integer("max_waypoints"));
        l.origin_tolerance=float(config_->number("origin_tolerance"));l.arrival_tolerance=float(config_->integer("arrival_tolerance"));
        return l;
    }
    // Hành trình tự gỡ kẹt (khóa stuck_*): nullopt khi stuck_recovery tắt (đi như trước, không tìm lại đường).
    std::optional<MovementPolicy> recovery()const{
        if(!config_->flag("stuck_recovery"))return {};
        return MovementPolicy{std::uint32_t(config_->integer("stuck_max_repaths")),
            std::uint64_t(config_->integer("stuck_reload_timeout_ms")),std::uint64_t(config_->integer("stuck_retry_ms"))};
    }
    // Đi đường an toàn: khóa route_*; cấp và map tránh điền lúc lập đường.
    RouteRules rules(int level)const{
        return RouteRules{.level=level,.danger_margin=int(config_->integer("route_danger_margin")),
                          .travel=config_->flag("route_travel"),.max_travel_price=config_->integer("route_travel_max_price"),
                          .avoid=avoided(level)};
    }
    const std::vector<MapGate>& gates(){
        const float t=limits().arrival_tolerance;
        if(t!=gates_tolerance_){gates_=grids_.gates(t);gates_tolerance_=t;}
        return gates_;
    }
    float tolerance()const{return goal_&&goal_->tolerance>0?float(goal_->tolerance):limits().arrival_tolerance;}
    // MoveGoal.why: "task=<id> <phần còn lại>" giữ dòng log cũ "main-step=QUEUED task=<id> kind=move <phần còn lại>".
    std::string head()const{
        const auto& why=goal_?goal_->why:std::string{};
        if(why.starts_with("task=")){const auto sp=why.find(' ');return why.substr(0,sp);}
        return "task=0";
    }
    std::string tail()const{
        const auto& why=goal_?goal_->why:std::string{};
        if(why.starts_with("task=")){const auto sp=why.find(' ');return sp==std::string::npos?"":why.substr(sp+1);}
        return why;
    }
    std::string label(const char* kind)const{
        auto t=tail();return head()+" kind="+kind+(t.empty()?"":" "+t);
    }
    std::string purpose()const{return goal_?goal_->why:std::string{};}
    void fail(std::string why){
        if(failed_)return;
        failed_=true;reason_=std::move(why);std::cout<<"main-quest=FAIL reason="<<reason_<<"\n"<<std::flush;
    }
    bool unresolved(const contracts::FinishIntent& finish,std::string reason="mainline lost receipt; no replay"){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},pending_->request.session,reason,false);
    }
    std::string intent(const GameIo& io,const char* op){
        return "main-"+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;
    }
    void leg_done(const GameIo& io){
        walk_.reset();pending_.reset();travel_.reset();reason_.clear();retry_at_=0;
        if(!goal_)return;
        const auto& role=io.view.server_state->character.role;
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        if(int(role.number(12))==goal_->map&&(here-geo::Position{float(goal_->at.x),float(goal_->at.y)}).length()<=tolerance()){
            arrived_=true;goal_.reset();
        }
    }
    // Vận tốc của client và server: tốc chạy × 15 px/s, đi bộ (thể lực <= 5 %) chia 2 (Client GSprite_Moving.cs:94-96,
    // KTLeaderMovingManager.cs:223-228; server KTStoryBoardLogic.cs:129). Thẻ 20, 21: thể lực, 50: tốc chạy.
    static double walk_velocity(const ktmcore::state::Entity& role){
        geo::Motion motion;motion.walking=geo::Motion::should_walk(int(role.number(20)),int(role.number(21)));
        return motion.velocity(int(role.number(50)));
    }
    static std::optional<std::uint64_t> walk_ms(double length,double velocity){
        if(!std::isfinite(length)||length<=0||!(velocity>0))return {};
        const double ms=std::ceil(length*1000.0/velocity);
        if(!std::isfinite(ms)||ms>double(UINT32_MAX))return {};
        return std::uint64_t(ms);
    }
    // Tốc chạy đổi giữa đường (server gỡ ngựa hết hạn, bùa): server và client đi phần còn lại với tốc mới mà không cần C107 mới
    // (KTStoryBoardLogic.cs:129, Motion::integrate), nên tính lại phần còn lại từ vị trí dự tính lúc này.
    void rerate(const GameIo& io){
        auto& w=*walk_;const auto now=io.now_ms;const auto speed=io.view.server_state->character.role.number(50);
        if(speed==w.speed||speed<=0||now<w.rated_at||now-w.sent_at>=w.duration)return;
        geo::Motion motion;motion.walking=w.slow;
        const double velocity=motion.velocity(int(speed)),gone=w.velocity*double(now-w.rated_at)/1000;
        const double left=std::max(0.0,w.length-gone);
        const auto wait=walk_ms(left,velocity);
        if(!wait)return;
        const auto at=along(w,now-w.rated_at).first;
        std::size_t next=1;
        for(double sum=0;next+1<w.path.size();++next){sum+=(w.path[next]-w.path[next-1]).length();if(sum>gone)break;}
        w.path.erase(w.path.begin(),w.path.begin()+std::ptrdiff_t(next));w.path.insert(w.path.begin(),at);
        std::cout<<"main-move-speed "<<head()<<" speed="<<w.speed<<">"<<speed<<" left="<<int(left)<<" wait-ms="<<*wait<<"\n"<<std::flush;
        w.speed=speed;w.velocity=velocity;w.length=left;w.rated_at=now;w.duration=now-w.sent_at+*wait;
    }
    // Vị trí trên đường sau ms mili giây kể từ rated_at, như client nội suy từng đoạn (GSprite_Moving.cs:41-69, 111-145).
    static std::pair<geo::Position,int> along(const Walk& w,std::uint64_t ms){
        double left=w.velocity*double(ms)/1000.0;int heading=-1;
        for(std::size_t i=1;i<w.path.size();++i){
            const auto step=w.path[i]-w.path[i-1];const double len=step.length();
            if(len>0)heading=geo::Motion::heading(step);
            if(left<len){const float t=float(left/len);return {w.path[i-1]+step*t,heading};}
            left-=len;
        }
        return {w.path.back(),heading};
    }
    // Ghi vị trí dự tính vào role như client đặt Coordinate (contract GameIo::receiver).
    static void place(const GameIo& io,geo::Position at,int heading){
        auto& role=io.receiver.world.character.role;
        role.set(13,std::int64_t(at.x));role.set(14,std::int64_t(at.y));
        if(heading>=0&&heading<=7)role.set(15,heading);
    }
    std::string spot(const GameIo& io)const{
        const auto& role=io.view.server_state->character.role;
        return ";map="+std::to_string(role.number(12))+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14));
    }
    // Đóng chặng theo dự tính (Evidence::client_prediction, protocol.hpp): confirmed khi tới nơi, superseded khi bị thay.
    bool predicted(GameIo& io,contracts::RequestPhase phase,const std::string& why,std::uint64_t elapsed){
        const auto& w=*walk_;
        contracts::ProtocolOutcome out{w.request,phase,false,true,contracts::Evidence::client_prediction};
        const auto receipt=std::string("client-prediction-")+why+spot(io)+";speed="+std::to_string(w.speed)+
            ";velocity="+std::to_string(int(w.velocity))+";elapsed-ms="+std::to_string(elapsed)+
            ";duration-ms="+std::to_string(w.duration)+";no-161 purpose="+purpose();
        return io.finish(out,io.view.session,receipt,false);
    }
    // Sau khi server kéo về (161) hoặc đối chiếu chưa tới: đi lại từ vị trí server nếu stuck_recovery cho phép.
    TickResult walk_again(GameIo& io,const std::string& why){
        const auto r=recovery();
        if(r&&goal_&&repaths_<r->max_repaths){
            ++repaths_;retry_at_=io.now_ms+r->retry_delay_ms;reason_=why+"; đi lại lần "+std::to_string(repaths_);
            return TickResult::working;
        }
        goal_.reset();retarget_.reset();reason_=why;return TickResult::idle;
    }
    TickResult tick_walk(GameIo& io){
        auto& w=*walk_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& s=w.request.session;
        const auto& role=view.server_state->character.role;
        // Bị khống chế giữa đường: server dừng nhân vật tại chỗ lúc đó, nên vị trí dự tính cũng dừng ở đó.
        if(corrected_==45021&&stopped_at_){const auto [pos,heading]=along(w,stopped_at_>w.rated_at?stopped_at_-w.rated_at:0);place(io,pos,heading);}
        stopped_at_=0;
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const bool at=int(role.number(12))==w.map&&(here-w.target).length()<=limits().arrival_tolerance;
        if(!contracts::same_authority(s,view.session)){fail("walk authority changed; no replay");return TickResult::failed;}
        if(int(role.number(12))!=w.map){fail("map changed during walk; no replay");return TickResult::failed;}
        if(corrected_){
            // Server kéo về (161, GScene_Network.cs:871-916) hoặc dời role bằng xông, khinh công (45016, 45020,
            // KTTCPSkilManager.cs:758-917): dừng như client, không C413; đóng bằng bằng chứng server.
            const int by=*corrected_;const bool stopping=stop_,probe=w.probe;
            corrected_.reset();stop_=false;
            const auto receipt="server-"+std::to_string(by)+"-"+(at?"arrival":"correction")+spot(io)+" purpose="+purpose();
            if(!io.finish({w.request,at?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected,true,true},
                          view.session,receipt,false)){fail("walk correction journal rejected");return TickResult::failed;}
            std::cout<<"main-step=CORRECTED "<<head()<<" kind=move"<<spot(io).substr(0)<<" generation="
                     <<view.session.connection_generation<<"\n"<<std::flush;
            walk_.reset();
            if(by!=161&&(stopping||retarget_)){
                // Lệnh dừng hoặc đích mới đang chờ vẫn có hiệu lực; server đã bỏ đường cũ nên không cần C413.
                if(stopping)goal_.reset();else goal_=*retarget_;
                retarget_.reset();arrived_=false;reason_.clear();
                return stopping?TickResult::idle:TickResult::working;
            }
            if(at){leg_done(io);return arrived_?TickResult::done:TickResult::idle;}
            retarget_.reset();
            // Không phải kẹt: giữ mục tiêu, lập lại đường từ chỗ mới khi đáp xuống, không tính vào stuck_max_repaths.
            if(by!=161){reason_.clear();return TickResult::working;}
            if(probe){
                std::cout<<"main-position=SYNCED "<<head()<<spot(io)<<"\n"<<std::flush;
                reason_.clear();return TickResult::working;   // đã biết chỗ thật: lập lại đường từ đó, không tính là kẹt
            }
            return walk_again(io,"server kéo về vị trí "+std::to_string(role.number(13))+","+std::to_string(role.number(14))+" (161)");
        }
        rerate(io);
        const auto elapsed=now>w.sent_at?now-w.sent_at:0,rated=now>w.rated_at?now-w.rated_at:0;
        const bool done=elapsed>=w.duration;
        if(!done&&!stop_&&!retarget_&&ports_.rider&&now>=ride_check_at_&&io.budget.can_dispatch(view)){
            // Vừa hết khóa 15 giây mà quãng còn lại vẫn đáng cưỡi: dừng như client (C413), nhịp sau lên ngựa rồi đi tiếp.
            ride_check_at_=now+ride_check_ms;
            if(ports_.rider->worth_mounting(io,std::max(0.0,w.length-w.velocity*double(rated)/1000)+rest_)){
                auto [pos,heading]=along(w,rated);place(io,pos,heading);
                auto stop=ktmcore::session::Outgoing{io.schema,view.session.role_id,true}.stop(
                    role.number(13),role.number(14),role.number(15),server_ms());
                if(!stop){fail("core stop schema unavailable");return TickResult::failed;}
                if(!predicted(io,contracts::RequestPhase::superseded,"superseded;by=mount",elapsed)){
                    fail("walk mount journal rejected");return TickResult::failed;
                }
                if(!io.send(stop->command,stop->body)){fail("stop send failed; no replay");return TickResult::failed;}
                std::cout<<"main-step=SUPERSEDED "<<head()<<" kind=move by=mount"<<spot(io)<<"\n"<<std::flush;
                walk_.reset();mounting_=true;ride_check_at_=now+ride_retry_ms;
                return TickResult::working;
            }
        }
        if(!done&&(stop_||retarget_)){
            if(!io.budget.can_dispatch(view))return TickResult::working;
            auto [pos,heading]=along(w,rated);
            place(io,pos,heading);
            if(stop_){
                // Dừng tay như client: C413 tại vị trí đang tin (KTLeaderMovingManager.cs:384-419, TCPGame.cs:495-516).
                auto stop=ktmcore::session::Outgoing{io.schema,view.session.role_id,true}.stop(
                    role.number(13),role.number(14),role.number(15),server_ms());
                if(!stop){fail("core stop schema unavailable");return TickResult::failed;}
                if(!predicted(io,contracts::RequestPhase::superseded,"superseded;by=stop",elapsed)){
                    fail("walk stop journal rejected");return TickResult::failed;
                }
                if(!io.send(stop->command,stop->body)){fail("stop send failed; no replay");return TickResult::failed;}
                std::cout<<"main-step=SUPERSEDED "<<head()<<" kind=move by=stop"<<spot(io)<<"\n"<<std::flush;
                walk_.reset();stop_=false;retarget_.reset();goal_.reset();arrived_=false;reason_.clear();
                return TickResult::idle;
            }
            // Đổi đích như client đuổi mục tiêu: C107 mới từ vị trí đang tin (KTLeaderMovingManager.cs:50-107).
            if(!predicted(io,contracts::RequestPhase::superseded,"superseded;by=retarget",elapsed)){
                fail("walk retarget journal rejected");return TickResult::failed;
            }
            std::cout<<"main-step=SUPERSEDED "<<head()<<" kind=move by=retarget"<<spot(io)<<"\n"<<std::flush;
            walk_.reset();goal_=*retarget_;retarget_.reset();arrived_=false;reason_.clear();
            return plan_leg(io);
        }
        if(!done){auto [pos,heading]=along(w,rated);place(io,pos,heading);return TickResult::working;}
        // Hết thời gian đi dự tính, không có 161: tới nơi theo cách client tin vị trí.
        place(io,w.path.back(),along(w,w.duration).second);
        if(!predicted(io,contracts::RequestPhase::confirmed,"arrival",elapsed)){fail("walk arrival journal rejected");return TickResult::failed;}
        std::cout<<"main-step=CONFIRMED "<<head()<<" kind=move generation="<<view.session.connection_generation<<"\n"<<std::flush;
        walk_.reset();stop_=false;repaths_=0;
        if(retarget_){goal_=*retarget_;retarget_.reset();arrived_=false;reason_.clear();return TickResult::working;}
        leg_done(io);
        return arrived_?TickResult::done:TickResult::idle;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        if(!contracts::same_authority(p.request.session,view.session)){fail("pending task authority changed");return TickResult::failed;}
        if(!io.budget.can_dispatch(view))return TickResult::working;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        bool proof=false;
        if(p.kind==Kind::move){
            if(now<p.request.deadline_monotonic_ms)return TickResult::working;
            // Quá hạn: đóng theo vị trí đang tin (server sửa bằng 161 nếu lệch), như client; không đăng nhập lại.
            proof=map==p.map&&(here-p.target).length()<=limits().arrival_tolerance;
            if(!proof){
                const auto receipt="server move not-arrived purpose="+purpose()+spot(io);
                if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,receipt,false)){
                    fail("movement journal update rejected");return TickResult::failed;
                }
                pending_.reset();
                return walk_again(io,"chặng đi quá hạn mà chưa tới nơi");
            }
        }else{
            if(p.out_of_range&&!p.portal_reply&&p.gate)return portal_out_of_range(io);
            if(p.portal_invalid||!p.gate){(void)unresolved(io.finish);fail("invalid portal reply; no replay");return TickResult::failed;}
            if(p.portal_entered){
                // region_entered đã đối chiếu map và cửa ra theo 123 trên cùng phiên.
                proof=map==p.gate->gate.destination;
                if(!proof){fail("role snapshot does not prove portal exit; no replay");return TickResult::failed;}
            }else if(now>=p.request.deadline_monotonic_ms){
                if(now<p.request.deadline_monotonic_ms+map_change_grace_ms())return TickResult::working;
                return portal_no_map_change(io);
            }
        }
        if(!proof)return TickResult::working;
        const char* kind=p.kind==Kind::move?"move":"portal";
        std::string evidence=std::string("server ")+kind+" purpose="+purpose()+";map="+std::to_string(map)+
            ";xp="+std::to_string(role.number(9))+";level="+std::to_string(role.number(5));
        if(p.kind==Kind::move)evidence+=";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14));
        else evidence+=";from="+std::to_string(p.map)+";gate="+std::to_string(p.gate->gate.id)+";x="+std::to_string(role.number(13))+
            ";y="+std::to_string(role.number(14))+";same-socket="+std::to_string(p.portal_entered);
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED "<<head()<<" kind="<<kind<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        if(p.kind==Kind::portal)std::cout<<"main-portal=PASS "<<head()<<" from="<<p.map<<" to="<<map
            <<" entry="<<role.number(13)<<","<<role.number(14)<<" same-socket="<<p.portal_entered
            <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        leg_done(io);
        return arrived_?TickResult::done:TickResult::idle;
    }
    // Server từ chối cổng vì vị trí phía server chưa tới bán kính (vị trí server đi theo nhịp 200 ms của
    // KTPlayerStoryBoardEx_Timer.cs:26 nên có thể chậm hơn vị trí dự tính khi vừa tới tâm cổng). Server trả lời rõ và
    // không đổi map, nên đóng ý định rejected bằng chính phản hồi đó rồi thử lại như sau 161 (walk_again: stuck_recovery,
    // stuck_max_repaths, stuck_retry_ms); hết lượt thì bỏ mục tiêu với lý do rõ, không failed.
    // Hết reply_ms + stuck_reload_timeout_ms mà server không gửi 123: server không đổi map (ChangeMap luôn gửi 123,
    // ClientManager.cs:2100). Đóng indeterminate rồi đối chiếu ngay bằng snapshot (role vẫn ở map cũ) thành rejected,
    // để nhật ký không giữ ý định treo; bỏ chặng và đi lại như sau 161. Không đăng nhập lại, không failed.
    TickResult portal_no_map_change(GameIo& io){
        const auto p=*pending_;const auto& view=io.view;
        (void)unresolved(io.finish,"no 123 after reply_ms+stuck_reload_timeout_ms; no replay");
        const auto receipt="server portal no-map-change purpose="+purpose()+";from="+std::to_string(p.map)+
            ";gate="+std::to_string(p.gate->gate.id)+";to="+std::to_string(p.gate->gate.destination)+
            ";attempt="+std::to_string(p.attempt)+spot(io);
        if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,receipt,false)){
            fail("portal journal update rejected");return TickResult::failed;
        }
        std::cout<<"main-portal=REJECTED "<<head()<<" reason=no-map-change from="<<p.map<<" gate="<<p.gate->gate.id
                 <<" to="<<p.gate->gate.destination<<" attempt="<<p.attempt<<spot(io)<<"\n"<<std::flush;
        pending_.reset();
        const auto r=walk_again(io,"cổng "+std::to_string(p.gate->gate.id)+" không đổi map (map "+std::to_string(p.map)+" -> "+
                          std::to_string(p.gate->gate.destination)+")");
        if(r==TickResult::idle&&recovery())close_gate(io,gate_key(p.map,p.gate->gate),0,"no-map-change");
        return r;
    }
    TickResult portal_out_of_range(GameIo& io){
        const auto p=*pending_;const auto& view=io.view;
        const auto receipt="server portal out-of-range purpose="+purpose()+";from="+std::to_string(p.map)+
            ";gate="+std::to_string(p.gate->gate.id)+";to="+std::to_string(p.gate->gate.destination)+
            ";attempt="+std::to_string(p.attempt)+spot(io);
        if(!io.finish({p.request,contracts::RequestPhase::rejected,true,true},view.session,receipt,false)){
            fail("portal journal update rejected");return TickResult::failed;
        }
        std::cout<<"main-portal=REJECTED "<<head()<<" reason=out-of-range from="<<p.map<<" gate="<<p.gate->gate.id
                 <<" to="<<p.gate->gate.destination<<" attempt="<<p.attempt<<spot(io)<<"\n"<<std::flush;
        pending_.reset();
        const auto why="server báo đứng ngoài tầm cổng "+std::to_string(p.gate->gate.id)+" (map "+
                          std::to_string(p.map)+" -> "+std::to_string(p.gate->gate.destination)+")";
        const auto r=recovery();
        if(!r||!goal_)return walk_again(io,why);
        // AGENTS.md "Lệch vị trí ở cổng": thử lại vài lần, rồi bước đồng bộ, hết lượt thì đóng cổng và đi đường khác.
        const auto key=gate_key(p.map,p.gate->gate);
        if(!refusal_||refusal_->gate!=key)refusal_=Refusal{key};
        auto& f=*refusal_;
        retry_at_=io.now_ms+(r->retry_delay_ms<<std::min(f.times,6u));reason_=why;
        if(++f.times%(r->max_repaths+1)==0){
            if(f.probes>=r->max_repaths){retry_at_=0;close_gate(io,key,goal_->map,"out-of-range");return TickResult::working;}
            ++f.probes;probe_=true;
        }
        return TickResult::working;
    }
    static GateBan gate_key(int map,const decltype(MapGate::gate)& gate){return {map,int(gate.id),int(gate.destination)};}
    // Đóng tạm một cổng; đường kế tiếp lập không có nó (Xa Phu, cổng khác). Hết hạn sau move_wait_ms kể từ lần cuối còn đi tới goal.
    void close_gate(const GameIo& io,const GateBan& key,int goal,const std::string& why){
        closed_[key]={goal,io.now_ms+move_wait_ms()};refusal_.reset();probe_=false;
        const auto [from,gate,to]=key;
        closed_why_="cổng "+std::to_string(gate)+" (map "+std::to_string(from)+" -> "+std::to_string(to)+") đóng tạm: "+why;
        std::cout<<"main-gate=CLOSED "<<head()<<" from="<<from<<" gate="<<gate<<" to="<<to<<" reason="<<why<<"\n"<<std::flush;
    }
    // Đi bộ tới đầu chặng (cổng hoặc NPC). Đang đứng ở ô đi được mà lưới không có đường tới đó thì bỏ riêng chặng này và lập đường
    // khác, không bỏ mục tiêu.
    TickResult walk_leg(GameIo& io,const RouteLeg& leg,int map,geo::Position here,geo::Position target){
        const auto goal=goal_;
        const auto r=start_move(io,map,here,target);
        if(r!=TickResult::idle||goal_||!grids_.at(map)->walkable(here)||io.view.server_state->character.role.number(50)<=0)return r;
        goal_=goal;const auto why="no-walk-route ("+reason_+")";
        if(leg.kind==LegKind::npc_travel)return skip_edge(leg,why);
        close_gate(io,{leg.from_map,leg.gate,leg.to_map},goal->map,why);
        reason_.clear();return TickResult::working;
    }
    // Bước ngắn ra khỏi chỗ đang tin là tâm cổng. Server so gốc của C107 với vị trí thật và trả 161 nếu lệch xa
    // (SpeedCheatDetector.Validate); không trả 161 nghĩa là hai bên khớp.
    std::optional<geo::Position> aside(int map,geo::Position here){
        const auto grid=grids_.at(map);const float near=limits().arrival_tolerance;
        for(const float far:{near*3,near*2,near*1.5f})for(const auto& [x,y]:{std::pair{1.f,0.f},{0.f,1.f},{-1.f,0.f},{0.f,-1.f}}){
            const auto p=here+geo::Position{x,y}*far;
            if(grid->clear(here,p))return p;
        }
        return {};
    }
    std::set<int> avoided(int level)const{
        std::set<int> out;
        for(const auto& [map,at]:deaths_)if(level<=at)out.insert(map);
        return out;
    }
    // Lập đường từ map đang đứng: cổng đã kiểm (gates_) và NPC dịch chuyển, tránh map vừa chết và cạnh NPC vừa hỏng.
    RoutePlan route_for(int map,geo::Position here,int level,std::uint64_t generation,int goal){
        if(level!=banned_level_||generation!=banned_generation_){banned_.clear();banned_level_=level;banned_generation_=generation;}
        const auto rules=this->rules(level);
        const std::vector<int> goals{goal};
        std::set<GateBan> closed;
        for(const auto& [key,c]:closed_)if(last_now_<c.until)closed.insert(key);
        return plan_route_on(*data_,gates(),map,{int(here.x),int(here.y)},goals,rules,banned_,closed);
    }
    // main-route=PLAN maps=6>1>38 legs=npc,gate; còn phải qua map nguy hiểm thì UNSAFE và vẫn đi (owner chưa chốt từ chối).
    // Map vừa chết đang tránh (route_for) in thêm " avoid=50,..." để thấy đường vòng.
    void note_plan(const RoutePlan& route,int level){
        std::string maps,legs,unsafe,avoid;
        for(auto m:avoided(level))avoid+=(avoid.empty()?" avoid=":",")+std::to_string(m);
        int strongest=0;
        for(auto m:route.maps)maps+=(maps.empty()?"":">")+std::to_string(m);
        for(const auto& l:route.legs)legs+=std::string(legs.empty()?"":",")+(l.kind==LegKind::gate?"gate":"npc");
        for(auto m:route.unsafe_maps){
            unsafe+=(unsafe.empty()?"":",")+std::to_string(m);
            strongest=std::max(strongest,strongest_ordinary(*data_,m));
        }
        const auto line=unsafe.empty()?"main-route=PLAN maps="+maps+" legs="+legs+avoid+" "+head():
            "main-route=UNSAFE maps="+maps+" legs="+legs+" unsafe="+unsafe+" reason=strongest="+std::to_string(strongest)+avoid+" "+head();
        if(line!=last_route_){std::cout<<line<<"\n"<<std::flush;last_route_=line;}
    }
    std::string edge(const RouteLeg& leg)const{
        return "npc="+std::to_string(leg.npc)+" from="+std::to_string(leg.from_map)+" to="+std::to_string(leg.to_map);
    }
    void ban(const RouteLeg& leg){banned_.insert({leg.from_map,leg.npc,leg.to_map});}
    // Cạnh NPC hỏng khi chưa gửi gì (NPC không hiện): log, bỏ cạnh, nhịp sau lập lại đường.
    TickResult skip_edge(const RouteLeg& leg,const std::string& why){
        std::cout<<"main-travel=REJECTED "<<edge(leg)<<" reason="<<why<<" "<<head()<<"\n"<<std::flush;
        ban(leg);reason_.clear();return TickResult::working;
    }
    bool unresolved_travel(const contracts::FinishIntent& finish){
        if(!travel_||!finish)return false;
        return finish({travel_->request,contracts::RequestPhase::indeterminate,false,false},travel_->request.session,
                      "travel lost receipt; no replay",false);
    }
    std::string where(const contracts::CoreStateView& view)const{
        const auto& role=view.server_state->character.role;
        return ";map="+std::to_string(role.number(12))+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";level="+std::to_string(role.number(5));
    }
    // Server trả lời nhưng không đổi map (hộp thoại nhiệm vụ, thiếu lựa chọn, không có 162...): đóng rejected theo
    // snapshot, bỏ cạnh, giữ mục tiêu để nhịp sau lập đường khác. Không failed vì một cạnh NPC hỏng.
    TickResult reject_travel(GameIo& io,const std::string& why,bool reconciled=false){
        auto& t=*travel_;
        const auto receipt="server travel rejected purpose="+purpose()+";reason="+why+";npc="+std::to_string(t.leg.npc)+
            ";from="+std::to_string(t.leg.from_map)+";to="+std::to_string(t.leg.to_map)+";answered="+std::to_string(t.next)+where(io.view);
        if(!io.finish({t.request,contracts::RequestPhase::rejected,true,true},io.view.session,receipt,reconciled)){
            fail("travel journal update rejected");return TickResult::failed;
        }
        const auto leg=t.leg;travel_.reset();
        return skip_edge(leg,why);
    }
    // Đi tới NPC dịch chuyển rồi bấm (50004). Server chỉ kiểm khoảng cách ở bước bấm.
    TickResult npc_leg(GameIo& io,const RouteLeg& leg){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const geo::Position spot{float(leg.at.x),float(leg.at.y)};
        const TravelBan key{leg.from_map,leg.npc,leg.to_map};
        if((here-spot).length()>npc_reach){
            waiting_npc_.reset();
            const auto target=approach(map,spot);
            if(!target)return skip_edge(leg,"npc-unreachable");
            return walk_leg(io,leg,map,here,*target);
        }
        std::int64_t actor=-1;float best=npc_reach;
        for(const auto& [id,npc]:world.population.residents)if(npc&&npc->number(2)==leg.npc){
            const geo::Position p{float(npc->number(5)),float(npc->number(6))};
            if(const auto d=(p-here).length();d<=best){best=d;actor=id;}
        }
        if(actor<0){
            if(!waiting_npc_||waiting_npc_->first!=key)waiting_npc_={key,now};
            if(now-waiting_npc_->second>=reply_ms()){waiting_npc_.reset();return skip_edge(leg,"npc-not-visible");}
            reason_="waiting for travel NPC "+std::to_string(leg.npc)+" to be visible";
            return TickResult::working;
        }
        waiting_npc_.reset();
        Travel t;t.leg=leg;t.actor=actor;
        t.request={view.session,"movement.travel",intent(io,"travel"),now+reply_ms()*(leg.selections.size()+3),true};
        if(!t.request.valid()){fail("invalid travel authority");return TickResult::failed;}
        std::string selections;
        for(int s:leg.selections)selections+=(selections.empty()?"":",")+std::to_string(s);
        const auto before=purpose()+where(view)+";npc="+std::to_string(leg.npc)+";actor="+std::to_string(actor)+
            ";selections="+selections+";to-map="+std::to_string(leg.to_map)+";arrive-x="+std::to_string(leg.arrive.x)+
            ";arrive-y="+std::to_string(leg.arrive.y)+";price="+std::to_string(leg.price)+";currency="+leg.currency;
        if(!io.start(t.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        t.answered=serial_;t.last_send=now;t.deadline=now+reply_ms();
        travel_=std::move(t);
        if(ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,actor},io.send)!=
           ktmcore::session::ActionResult::sent){
            (void)unresolved_travel(io.finish);fail("send failed; no replay");return TickResult::failed;
        }
        std::cout<<"main-step=QUEUED "<<label("travel")<<" "<<edge(leg)<<"\n"<<std::flush;
        return TickResult::working;
    }
    // Điểm đứng để bấm NPC: chính vị trí NPC nếu đi được, không thì ô đi được gần nhất trong tầm bấm.
    std::optional<geo::Position> approach(int map,geo::Position spot)const{
        const auto* info=grids_.info(map);
        if(!info)return {};
        if(collision::walkable(*info,spot))return spot;
        std::optional<geo::Position> best;float distance=std::numeric_limits<float>::max();
        const int reach=int(npc_reach)-40;
        for(int dx=-reach;dx<=reach;dx+=20)for(int dy=-reach;dy<=reach;dy+=20){
            const geo::Position p{spot.x+float(dx),spot.y+float(dy)};
            const auto d=(p-spot).length();
            if(d<=float(reach)&&d<distance&&collision::walkable(*info,p)){best=p;distance=d;}
        }
        return best;
    }
    // Đã vào map mới trên cùng phiên (region_entered): xác nhận bằng map và tọa độ server đặt qua 123.
    TickResult confirm_travel(GameIo& io){
        auto& t=*travel_;const auto& view=io.view;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        if(t.forced&&map==t.forced_map&&(t.forced_x<0||t.forced_y<0||(role.number(13)==t.forced_x&&role.number(14)==t.forced_y))){
            const auto receipt="server travel purpose="+purpose()+";npc="+std::to_string(t.leg.npc)+";from="+
                std::to_string(t.leg.from_map)+";to="+std::to_string(map)+";entered="+std::to_string(t.entered)+where(view);
            if(!io.finish({t.request,contracts::RequestPhase::confirmed,true,true},view.session,receipt,false)){
                fail("travel journal receipt rejected");return TickResult::failed;
            }
            std::cout<<"main-step=CONFIRMED "<<head()<<" kind=travel generation="<<view.session.connection_generation<<"\n"<<std::flush;
            std::cout<<"main-travel=PASS npc="<<t.leg.npc<<" from="<<t.leg.from_map<<" to="<<map<<" entry="<<role.number(13)<<","
                     <<role.number(14)<<" "<<head()<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
            if(map!=t.leg.to_map){
                std::cout<<"main-travel=REJECTED "<<edge(t.leg)<<" reason=destination-differs actual="<<map<<" "<<head()<<"\n"<<std::flush;
                ban(t.leg);
            }
            leg_done(io);
            return arrived_?TickResult::done:TickResult::idle;
        }
        if(map==t.leg.from_map)return reject_travel(io,"map-change-not-completed");
        fail("role snapshot does not prove travel destination; no replay");
        return TickResult::failed;
    }
    // Chặng NPC: trả lời lần lượt selections (50006), rồi trả lời gói đổi map 162 của server bằng 123 như hồi sinh.
    TickResult tick_travel(GameIo& io){
        auto& t=*travel_;const auto& view=io.view;const auto now=io.now_ms;
        if(!contracts::same_authority(t.request.session,view.session)){fail("travel authority changed");return TickResult::failed;}
        if(!view.fresh_for(view.session))return TickResult::working;
        if(t.entered)return confirm_travel(io);
        if(t.invalid)return reject_travel(io,"map-change-rejected");
        const auto& world=*view.server_state;
        if(t.forced){
            if(!t.forced_sent){
                if(!world.transition.waiting()){fail("travel map change state lost before response");return TickResult::failed;}
                auto body=ktmcore::serialization::encode_message(io.schema,"scmap_change",*t.forced);
                if(!body){(void)unresolved_travel(io.finish);fail("ktmcore map change layout unavailable");return TickResult::failed;}
                if(!io.send(123,*body)){(void)unresolved_travel(io.finish);fail("send failed; no replay");return TickResult::failed;}
                t.forced_sent=true;t.deadline=now+reply_ms();
                std::cout<<"main-travel-map=QUEUED "<<edge(t.leg)<<" map="<<t.forced_map<<" "<<head()<<"\n"<<std::flush;
                return TickResult::working;
            }
            if(t.transfer)return TickResult::working;   // đang vào map mới trên cùng socket (106/124)
            if(now<t.deadline+map_change_grace_ms())return TickResult::working;
            // Không có 123: server không đổi map. Đóng indeterminate rồi đối chiếu ngay bằng snapshot, bỏ cạnh.
            (void)unresolved_travel(io.finish);
            return reject_travel(io,"no-map-change");
        }
        if(t.next<t.leg.selections.size()){
            const bool fresh=menu_&&menu_->serial>t.answered&&menu_->actor==t.actor&&contracts::same_authority(menu_->session,view.session);
            if(!fresh)return now>=t.deadline?reject_travel(io,t.next==0?"no-dialog":"no-next-dialog"):TickResult::working;
            if(now<t.last_send+dialog_gap_ms)return TickResult::working;
            const auto choice=-std::int64_t(t.leg.selections[t.next]);
            // Hộp thoại không có lựa chọn của Lua: NPC đang mở hộp thoại nhiệm vụ (KT_TCPHandler_NPCAndItem.cs:139-142).
            if(!menu_->choices.contains(choice))return reject_travel(io,t.next==0?"dialog-not-lua":"selection-missing");
            auto packet=world.dialog_reply(io.schema,{menu_->conversation,menu_->actor,{}},choice,-1);
            if(!packet)return reject_travel(io,"core-rejected-selection");
            if(!io.send(packet->command,packet->body)){(void)unresolved_travel(io.finish);fail("send failed; no replay");return TickResult::failed;}
            t.answered=menu_->serial;t.last_send=now;t.deadline=now+reply_ms();++t.next;
            return TickResult::working;
        }
        return now>=t.deadline?reject_travel(io,"no-map-change"):TickResult::working;
    }
    // Role chết giữa lúc đi: server bỏ đường đi khi chết (KPlayer_Events: KTPlayerStoryBoardEx.Remove) và bỏ gói di
    // chuyển của role chết (KT_TCPHandler_Moving). Đóng ý định đang chờ bằng snapshot server (rejected, hoặc confirmed
    // nếu cổng đã đưa sang map đích), bỏ mục tiêu, trả idle để Survival nắm quyền hồi sinh. Không phải lỗi của bộ não.
    TickResult on_death(GameIo& io){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        const auto where=";map="+std::to_string(map)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";hp="+std::to_string(role.number(16))+";level="+std::to_string(role.number(5));
        if(travel_){
            auto& t=*travel_;
            const auto& s=t.request.session;
            const bool same=contracts::same_authority(s,view.session);
            const bool newer=s.bot_id==view.session.bot_id&&s.world_id==view.session.world_id&&s.role_id==view.session.role_id&&
                s.lease_epoch==view.session.lease_epoch&&view.session.connection_generation>s.connection_generation;
            if(!same&&!newer){fail("travel authority changed");return TickResult::failed;}
            const bool reached=t.forced&&map==t.forced_map;
            const auto evidence="server travel role-dead purpose="+purpose()+where+";npc="+std::to_string(t.leg.npc)+
                (reached?";reached=1":";reached=0;ChangeScene ignores dead role");
            if(!io.finish({t.request,reached?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected,true,true},
                          view.session,evidence,newer)){
                fail("movement death journal update rejected");return TickResult::failed;
            }
            travel_.reset();
        }else if(walk_){
            // Server bỏ đường đi của role chết (KTPlayerStoryBoardEx.Remove): đóng chặng bằng snapshot chết.
            auto& w=*walk_;const auto& s=w.request.session;
            const bool same=contracts::same_authority(s,view.session);
            const bool newer=s.bot_id==view.session.bot_id&&s.world_id==view.session.world_id&&s.role_id==view.session.role_id&&
                s.lease_epoch==view.session.lease_epoch&&view.session.connection_generation>s.connection_generation;
            if(!same&&!newer){fail("walk authority changed");return TickResult::failed;}
            const bool reached=map==w.map&&(geo::Position{float(role.number(13)),float(role.number(14))}-w.target).length()<=
                limits().arrival_tolerance;
            const auto evidence="server move role-dead purpose="+purpose()+where+
                (reached?";reached=1":";reached=0;server drops route and movement of dead role");
            if(!io.finish({w.request,reached?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected,true,true},
                          view.session,evidence,newer)){
                fail("movement death journal update rejected");return TickResult::failed;
            }
            (void)now;
        }else if(pending_){
            auto& p=*pending_;
            const bool same=contracts::same_authority(p.request.session,view.session);
            const auto& s=p.request.session;
            const bool newer=s.bot_id==view.session.bot_id&&s.world_id==view.session.world_id&&s.role_id==view.session.role_id&&
                s.lease_epoch==view.session.lease_epoch&&view.session.connection_generation>s.connection_generation;
            if(!same&&!newer){fail("pending task authority changed");return TickResult::failed;}
            bool reached=false;
            if(p.kind==Kind::portal)reached=p.gate&&map==p.gate->gate.destination;
            else reached=map==p.map&&(geo::Position{float(role.number(13)),float(role.number(14))}-p.target).length()<=limits().arrival_tolerance;
            const char* kind=p.kind==Kind::move?"move":"portal";
            const auto evidence=std::string("server ")+kind+" role-dead purpose="+purpose()+where+
                (reached?";reached=1":";reached=0;server drops route and movement of dead role");
            if(!io.finish({p.request,reached?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected,true,true},
                          view.session,evidence,newer)){
                fail("movement death journal update rejected");return TickResult::failed;
            }
        }
        if(goal_&&map!=goal_->map&&map>0){
            auto& at=deaths_[map];at=std::max(at,int(role.number(5)));
        }
        const auto task=head();
        walk_.reset();retarget_.reset();corrected_.reset();stop_=false;retry_at_=0;repaths_=0;
        pending_.reset();goal_.reset();arrived_=false;
        reason_="role died during movement; survival owns revival";
        std::cout<<"main-move=DEAD "<<task<<" "<<where.substr(1)<<" reason="<<reason_<<"\n"<<std::flush;
        return TickResult::idle;
    }
    // Lưới map với đường tránh quái tự đánh (AGENTS mục "Đi vòng quái tự đánh").
    Terrain ground(int map){
        const auto grid=grids_.at(map);auto t=terrain(grid,search_limit());
        auto [zones,fresh]=zones_.try_emplace(map);
        // Vùng quái không phải loại thường: tầm tự tìm người của nó (GameData::seek_range) cộng độ lệch
        // khi sinh trong hình vuông nửa cạnh radius.
        if(fresh){
            const auto spawns=data_->map_spawns(map);int longest=0;
            for(const auto& s:spawns)longest=std::max(longest,data_->seek_range(s.monster).value_or(0));
            for(const auto& s:spawns)if(!s.ordinary)if(const int seek=data_->seek_range(s.monster).value_or(longest);seek>0)for(const auto& a:s.areas)
                zones->second.push_back({{float(a.at.x),float(a.at.y)},float(seek)+float(a.radius)*1.41421356f});
        }
        const auto hard=forbidden_.find(map);
        if(hard!=forbidden_.end()||!zones->second.empty())
            t.navigation.journey=[grid,&z=zones->second,banned=hard==forbidden_.end()?std::vector<Grid::Zone>{}:hard->second,
                                  limit=search_limit(),most=limits().max_waypoints](auto from,auto to,auto){
                auto walls=banned;
                std::erase_if(walls,[&](const auto& w){return (from-w.at).length()<=w.radius||(to-w.at).length()<=w.radius;});
                return safer_journey(walls.empty()?*grid:grid->without(walls),z,from,to,limit,most);};
        return t;
    }
    // Đi trên lưới map hiện tại tới target (chép nhánh Kind::move của đường cũ).
    TickResult start_move(GameIo& io,int map,geo::Position here,geo::Position target){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;
        auto plan=plan_move(view,io.budget,ground(map),target,limits(),
                            io.schema,now,now+move_wait_ms(),intent(io,"move"));
        if(!plan.command){reason_=plan.result.reason;goal_.reset();return TickResult::idle;}
        const double whole=plan.command->route_distance+beyond_;
        if(ports_.rider){
            mounting_=ports_.rider->footing(io)==Footing::changing||
                (ports_.rider->worth_mounting(io,whole)&&ports_.rider->mount(io));
            if(mounting_){reason_="đang lên ngựa";return TickResult::working;}
        }
        const double velocity=walk_velocity(role);
        auto wait=walk_ms(plan.command->route_distance,velocity);
        if(!wait||*wait>move_wait_ms()){
            // Đường dài hơn một chặng được phép: đi tới điểm xa nhất còn kịp trên chính đường đó, nhịp sau đi tiếp.
            const auto leg=route_leg(plan.command->path,velocity*double(move_wait_ms())/1000.0);
            if(leg&&(*leg-here).length()>limits().arrival_tolerance){
                auto part=plan_move(view,io.budget,ground(map),*leg,limits(),
                                    io.schema,now,now+move_wait_ms(),intent(io,"move"));
                if(part.command){
                    if(const auto w=walk_ms(part.command->route_distance,velocity);w&&*w<=move_wait_ms()){
                        std::cout<<"main-move-leg "<<head()<<" total="<<plan.command->route_distance
                                 <<" leg="<<part.command->route_distance<<"\n"<<std::flush;
                        target=*leg;plan=std::move(part);wait=w;
                    }
                }
            }
        }
        if(!wait||*wait>move_wait_ms()){reason_="route duration exceeds move_wait_ms or speed unknown";goal_.reset();return TickResult::idle;}
        std::cout<<"main-move-budget "<<head()<<" distance="<<plan.command->route_distance
                 <<" speed="<<role.number(50)<<" wait-ms="<<*wait<<"\n"<<std::flush;
        Walk w;w.request=plan.command->request;w.map=map;w.target=target;w.sent_at=w.rated_at=now;w.duration=*wait;
        w.velocity=velocity;w.speed=role.number(50);w.slow=geo::Motion::should_walk(int(role.number(20)),int(role.number(21)));w.length=plan.command->route_distance;
        rest_=std::max(0.0,whole-w.length);
        w.path=plan.command->path;
        if(w.path.empty()||(w.path.front()-here).length()>0)w.path.insert(w.path.begin(),here);
        auto before=purpose()+";map="+std::to_string(map)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(target.x))+";target-y="+std::to_string(int(target.y))+
            ";speed="+std::to_string(w.speed)+";walk-ms="+std::to_string(*wait)+";evidence=client-prediction";
        if(!io.start(w.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        const auto packet=plan.command->packet;
        walk_=std::move(w);corrected_.reset();
        if(!io.send(packet.command,packet.body)){
            (void)io.finish({walk_->request,contracts::RequestPhase::indeterminate,false,false},walk_->request.session,
                            "walk send failed; no replay",false);
            fail("send failed; no replay");return TickResult::failed;
        }
        std::cout<<"main-step=QUEUED "<<label("move")<<"\n"<<std::flush;
        return TickResult::working;
    }
    // Quãng đường thẳng từ cửa ra của chặng đầu tới đích, qua các map sau (đường thật chỉ dài hơn).
    static double beyond(const RoutePlan& route,geo::Position goal){
        double sum=0;
        auto at=[](contracts::Point p){return geo::Position{float(p.x),float(p.y)};};
        for(std::size_t i=0;i<route.legs.size();++i)
            sum+=((i+1<route.legs.size()?at(route.legs[i+1].at):goal)-at(route.legs[i].arrive)).length();
        return sum;
    }
    TickResult plan_leg(GameIo& io){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const geo::Position goal{float(goal_->at.x),float(goal_->at.y)};
        if(map==goal_->map&&(here-goal).length()<=tolerance()){arrived_=true;goal_.reset();reason_.clear();return TickResult::done;}
        if(!grids_.contains(map)){reason_="current map lacks verified collision metadata";goal_.reset();return TickResult::idle;}
        geo::Position target=goal;
        const MapGate* travel=nullptr;
        std::optional<RouteLeg> first;
        beyond_=0;mounting_=false;
        if(map!=goal_->map){
            const auto route=route_for(map,here,int(role.number(5)),view.session.connection_generation,goal_->map);
            if(route.legs.empty()){
                reason_="target not reachable through verified level-eligible gates or travel NPCs";
                if(!closed_why_.empty())reason_+="; "+closed_why_;
                goal_.reset();return TickResult::idle;
            }
            note_plan(route,int(role.number(5)));
            const auto& leg=route.legs.front();
            beyond_=beyond(route,goal);
            if(leg.kind==LegKind::npc_travel)return npc_leg(io,leg);
            for(const auto& g:gates())if(g.from==map&&g.gate.id==leg.gate&&g.gate.destination==leg.to_map){travel=&g;break;}
            if(!travel){reason_="planned gate missing from verified gate list";goal_.reset();return TickResult::idle;}
            target=travel->approach;first=leg;
        }
        waiting_npc_.reset();
        if((here-target).length()>limits().arrival_tolerance)
            return first?walk_leg(io,*first,map,here,target):start_move(io,map,here,target);
        if(travel&&probe_){
            const auto step=aside(map,here);
            if(!step){close_gate(io,gate_key(map,travel->gate),goal_->map,"out-of-range");return TickResult::working;}
            beyond_=0;
            const auto r=start_move(io,map,here,*step);
            if(walk_){walk_->probe=true;probe_=false;}
            return r;
        }
        if(!travel){arrived_=true;goal_.reset();return TickResult::done;}
        Pending p;p.map=map;p.target=target;
        const auto attempt=std::uint32_t(sequence_%UINT32_MAX)+1;
        auto plan=plan_portal(view,io.budget,travel->gate,map,io.schema,attempt,now,now+reply_ms(),intent(io,"portal"));
        if(!plan.command){reason_=plan.result.reason;goal_.reset();return TickResult::idle;}
        p.kind=Kind::portal;p.request=plan.command->request;p.gate=*travel;p.attempt=attempt;
        auto before=purpose()+";map="+std::to_string(map)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(target.x))+";target-y="+std::to_string(int(target.y))+
            ";portal="+std::to_string(travel->gate.id)+";destination="+std::to_string(travel->gate.destination);
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        const auto packet=std::move(plan.command->packet);
        pending_=std::move(p);
        if(!io.send(packet.command,packet.body)){(void)unresolved(io.finish);fail("send failed; no replay");return TickResult::failed;}
        std::cout<<"main-step=QUEUED "<<label("portal")<<"\n"<<std::flush;
        return TickResult::working;
    }
    void remember_place(const GameIo& io){
        const auto& role=io.view.server_state->character.role;
        map_=int(role.number(12));level_=int(role.number(5));generation_=io.view.session.connection_generation;
    }
public:
    GridMover(std::shared_ptr<const contracts::GameData> data,Ports ports):data_(data),grids_(data),ports_(ports){
        if(!data){reason_="main quest requires loaded game data";failed_=true;}
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{config_=std::move(config);}
    bool go(const MoveGoal& goal)override{
        if(!config_){reason_=no_config;return false;}
        const bool same=goal_&&goal_->map==goal.map&&goal_->at.x==goal.at.x&&goal_->at.y==goal.at.y&&goal_->tolerance==goal.tolerance;
        if(same&&!failed_){goal_->why=goal.why;retarget_.reset();return true;}
        if(failed_)return false;
        mounting_=false;   // đang chờ lên ngựa cho đích cũ: Rider tự đóng ý định của nó
        // Đang đi bộ trong cùng map: đổi đích ở nhịp kế, như client đuổi mục tiêu (contract ports.hpp).
        if(walking()&&!pending_&&!travel_){
            if(goal.map!=walk_->map||!grids_.contains(goal.map))return false;
            retarget_=goal;stop_=false;return true;
        }
        if(status().busy&&!only_held())return false;
        if(goal.map<=0||!grids_.contains(goal.map))return false;
        if(map_>0&&goal.map!=map_&&level_>0&&route_for(map_,{},level_,generation_,goal.map).legs.empty())return false;
        goal_=goal;arrived_=false;reason_.clear();repaths_=0;retry_at_=0;probe_=false;
        return true;
    }
    void cancel()override{
        if(walking()){stop_=true;retarget_.reset();return;}   // C413 ở nhịp kế, như client dừng
        mounting_=false;
        if(!status().busy){goal_.reset();arrived_=false;retry_at_=0;}
    }
    void avoid(int map,std::vector<contracts::SpawnArea> areas)override{
        if(areas.empty()){forbidden_.erase(map);return;}
        auto& walls=forbidden_[map];walls.clear();
        for(const auto& a:areas)walls.push_back({{float(a.at.x),float(a.at.y)},float(a.radius)});
    }
    // Chỉ chờ hết bị khống chế, không có gói nào đang chờ server: vẫn nhận mục tiêu mới.
    bool only_held()const{
        return !held_.empty()&&!pending_&&!travel_&&!walk_&&!mounting_&&std::max(retry_at_,landing_at_)<=last_now_;
    }
    [[nodiscard]] bool walking()const override{return walk_&&!failed_;}
    [[nodiscard]] bool arrived()const override{return arrived_;}
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail(no_config);return TickResult::failed;}
        last_now_=io.now_ms;
        std::erase_if(closed_,[&](auto& c){
            if(goal_&&goal_->map==c.second.goal)c.second.until=io.now_ms+move_wait_ms();
            return io.now_ms>=c.second.until;});
        if(closed_.empty())closed_why_.clear();
        std::erase_if(held_,[&](const auto& h){return io.now_ms>=h.second;});
        if(io.view.fresh_for(io.view.session))remember_place(io);
        if((walk_||pending_||goal_||travel_)&&role_dead(io.view))return on_death(io);
        if(travel_)return tick_travel(io);
        if(walk_)return tick_walk(io);
        if(pending_)return tick_pending(io);
        if(!goal_)return TickResult::idle;
        if(retry_at_&&io.now_ms<retry_at_)return TickResult::working;
        retry_at_=0;
        if(io.now_ms<landing_at_)return TickResult::working;
        if(!held_.empty()){reason_="đang bị khống chế, chưa đi được";return TickResult::working;}
        if(!io.budget.can_dispatch(io.view)||!io.start||!io.finish){reason_="authority/policy unavailable";return TickResult::idle;}
        return plan_leg(io);
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const int cmd=frame.command;
        // Server vừa chuyển bot sang map khác, kể cả khi không phải Mover đang đi (hoạt động đưa vào phụ bản): nhớ ngay. Chờ tới nhịp
        // tick thì go() trong map mới còn so với map cũ, từ chối, và không ai tick nữa (KiemTheMobile#387, #389).
        if(cmd==123&&ev.map_reply&&ev.map_reply->transfer&&io.view.server_state)remember_place(io);
        // Server kéo về giữa đường (161 của chính role, ForceChangePosNotifySelfOnly): ktmcore đã ghi vị trí vào role.
        if(cmd==161&&ev.relocation&&walk_&&ev.relocation->id==io.view.session.role_id&&
           contracts::same_authority(walk_->request.session,io.view.session))corrected_=cmd;
        // Server cho sống lại hoặc dồn về khu an toàn (119 của chính role, cả khi chưa ngã: hết trận Tống Kim): đường đang đi hết đúng.
        // Chỉ gói 119: close_revival còn bật ở mỗi gói máu 166 của chính role.
        if(cmd==119&&ev.close_revival&&walk_&&contracts::same_authority(walk_->request.session,io.view.session)){corrected_=cmd;stopped_at_=0;}
        // Server bỏ im lặng mọi C107 trong 1 giây kể từ lúc ngã, kể cả khi đã sống lại (KT_TCPHandler_Moving.cs:72).
        if(io.view.server_state){
            const bool down=role_dead(io.view);
            if(down&&!down_)landing_at_=std::max(landing_at_,io.now_ms+death_lock_ms);
            down_=down;
        }
        // Xông, khinh công của chính role: phiên đã ghi điểm đến vào role (WorldProjection::displace), đường đang đi hết đúng.
        if(ev.posture&&ev.posture->flight&&!ev.posture->monster&&ev.posture->id==io.view.session.role_id&&io.view.server_state&&config_){
            const double ms=std::clamp(ev.posture->duration*1000.0,0.0,double(move_wait_ms()));
            landing_at_=io.now_ms+std::uint64_t(ms);
            if(walk_&&contracts::same_authority(walk_->request.session,io.view.session))corrected_=cmd;
        }
        if(cmd==45021&&ev.combat.steering&&ev.combat.steering->actor==ktmcore::session::CombatUpdate::Actor::local&&config_)
            controlled(ev.combat.steering->fields,io);
        if(cmd==50033)menu_.reset();
        if(cmd==50005&&ev.dialog_row){
            Menu m;m.serial=++serial_;m.session=io.view.session;
            for(const auto& [key,value]:*ev.dialog_row){
                const auto* n=std::get_if<std::int64_t>(&value.data);
                if(key==1&&n)m.conversation=*n;
                if(key==2&&n)m.actor=*n;
                if(key==4)if(const auto* o=std::get_if<ktmcore::serialization::Object>(&value.data))
                    for(const auto& [choice,label]:*o)m.choices.insert(choice);
            }
            menu_=std::move(m);
        }
        if(travel_&&!travel_->entered&&io.view.server_state&&contracts::same_authority(travel_->request.session,io.view.session)){
            auto& t=*travel_;
            // ChangeScene của Lua: server gửi 162 (ClientManager.NotifyChangeMap) như khi hồi sinh về thành.
            if(cmd==162&&ev.forced&&!t.forced){
                std::optional<std::int64_t> to,x,y;
                for(const auto& [key,value]:*ev.forced)if(const auto* n=std::get_if<std::int64_t>(&value.data)){
                    if(key==3)to=*n;
                    if(key==4)x=*n;
                    if(key==5)y=*n;
                }
                if(!to||*to<=0||*to>INT32_MAX){t.invalid=true;return;}
                t.forced=*ev.forced;t.forced_map=int(*to);t.forced_x=x.value_or(-1);t.forced_y=y.value_or(-1);
            }
            if(cmd==123&&ev.map_reply&&t.forced_sent&&!t.transfer){
                if(ev.map_reply->error||ev.map_reply->rejection||ev.map_reply->malformed)t.invalid=true;
                else if(ev.map_reply->transfer){
                    t.transfer=io.view.server_state->character.role.number(12)==t.forced_map;
                    t.invalid=!t.transfer;
                }
            }
            return;
        }
        if(!pending_||pending_->kind!=Kind::portal||!pending_->gate||!ev.map_reply||
           !contracts::same_authority(pending_->request.session,io.view.session)||!io.view.server_state)return;
        const auto& gate=pending_->gate->gate;const auto& role=io.view.server_state->character.role;
        if(const auto& r=ev.map_reply->rejection){
            // ErrorCode 5 của đúng lần thử này: ngoài tầm cổng, server không đổi map. Mã khác là phản hồi lạ.
            if(pending_->attempt!=0&&r->first==std::int64_t(pending_->attempt)&&r->second==gate.destination)
                pending_->out_of_range=true;
            else pending_->portal_invalid=true;
        }
        if(ev.map_reply->error||ev.map_reply->malformed)pending_->portal_invalid=true;
        if(ev.map_reply->transfer){
            pending_->portal_reply=role.number(12)==gate.destination&&role.number(13)==gate.exit.x&&role.number(14)==gate.exit.y;
            pending_->portal_invalid=!pending_->portal_reply;
        }
    }
    // Trạng thái khống chế của chính nhân vật (45021). Loại nào chặn đi là luật của ktmcore (Conditions::move_allowed), khớp IsCanMove của
    // server. Server gỡ đường đang đi và chỉ báo 413 cho người khác (GameObject_FightProperties.cs:537-541), nên đây là tin duy nhất
    // chính nhân vật nhận được là mình đã dừng; C107 gửi lúc đó cũng bị bỏ im lặng.
    void controlled(const ktmcore::serialization::Object& fields,const GameIo& io){
        int state=-1,op=0;double seconds=0;std::int64_t x=0,y=0;
        for(const auto& [tag,value]:fields){
            const auto* n=std::get_if<std::int64_t>(&value.data);
            if(tag==2&&n)state=int(*n);
            else if(tag==4&&n)op=int(*n);
            else if(tag==5&&n)x=*n;
            else if(tag==6&&n)y=*n;
            else if(tag==3){if(const auto* f=std::get_if<double>(&value.data))seconds=*f;else if(n)seconds=double(*n);}
        }
        if(op==0){held_.erase(state);return;}
        geo::Conditions one;geo::Motion motion;
        (void)one.change(state,op,seconds,{},{},motion);
        if(one.move_allowed())return;
        held_[state]=io.now_ms+std::uint64_t(std::clamp(seconds*1000.0,0.0,double(move_wait_ms())));
        // Kéo, đẩy lui: server dời nhân vật tới điểm trong gói, như client (KTTCPSkilManager: SpriteBlinkToPosition).
        const bool dragged=(state==geo::Conditions::pull||state==geo::Conditions::shove)&&x>0&&y>0;
        if(walk_&&!corrected_&&contracts::same_authority(walk_->request.session,io.view.session)){
            corrected_=45021;stopped_at_=dragged?0:std::max<std::uint64_t>(io.now_ms,1);
        }
        if(dragged)place(io,{float(x),float(y)},-1);
    }
    // Đổi map trong phiên (contract luôn ở trong game): kết nối làm 106/124 trên cùng socket; Mover chỉ báo lần đổi map
    // này có phải chặng nó đang chờ, rồi xác nhận chặng ở nhịp kế bằng map và tọa độ server đặt qua 123.
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{
        if(!failed_&&travel_&&travel_->transfer&&!travel_->invalid&&!travel_->entered)
            return contracts::RegionEntry{travel_->request.session,travel_->forced_map,"travel"};
        if(failed_||!pending_||pending_->kind!=Kind::portal||!pending_->gate||pending_->portal_entered||
           pending_->portal_invalid||!pending_->portal_reply)return {};
        return contracts::RegionEntry{pending_->request.session,pending_->gate->gate.destination,"portal"};
    }
    bool region_entered(const GameIo& io)override{
        const auto entry=region_entry();
        const bool fresh=entry&&io.view.fresh_for(entry->session)&&
            int(io.view.server_state->character.role.number(12))==entry->destination_map;
        if(fresh&&travel_){travel_->entered=true;return true;}
        if(fresh&&pending_){pending_->portal_entered=true;refusal_.reset();return true;}
        moved_by_server(io);
        return false;
    }
    // Server tự chuyển map (không khớp chặng nào đang chờ): bỏ chặng dở bằng snapshot của map mới, giữ mục tiêu để nhịp
    // sau lập lại đường từ map mới. Không failed, không đăng nhập lại.
    void moved_by_server(const GameIo& io){
        if(failed_||!io.view.server_state||!io.finish)return;
        const auto& role=io.view.server_state->character.role;
        const auto receipt="server moved role purpose="+purpose()+";map="+std::to_string(role.number(12))+
            ";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14));
        auto close=[&](const contracts::ProtocolRequest& request){
            (void)io.finish({request,contracts::RequestPhase::rejected,true,true},io.view.session,receipt,false);
        };
        if(travel_)close(travel_->request);
        if(pending_)close(pending_->request);
        if(walk_)close(walk_->request);
        if(travel_||pending_||walk_)
            std::cout<<"main-move=MOVED-BY-SERVER "<<head()<<" map="<<role.number(12)<<" x="<<role.number(13)
                     <<" y="<<role.number(14)<<"\n"<<std::flush;
        travel_.reset();pending_.reset();walk_.reset();stop_=false;retarget_.reset();corrected_.reset();
        menu_.reset();waiting_npc_.reset();retry_at_=0;
    }
    // Phiên kết thúc (mất kết nối hoặc người vận hành tắt): đóng ý định dở là indeterminate. Không có phiên sau cho bộ
    // não này, nên không giữ trạng thái chờ đối chiếu; bật lại bot là bộ não mới.
    void interrupted(const contracts::FinishIntent& finish)override{
        auto close=[&](const contracts::ProtocolRequest& request,const char* why){
            if(finish)(void)finish({request,contracts::RequestPhase::indeterminate,false,false},request.session,why,false);
        };
        if(travel_)close(travel_->request,"travel interrupted: session ended; no replay");
        if(walk_)close(walk_->request,"walk interrupted: session ended; no replay");
        if(pending_)close(pending_->request,"portal interrupted: session ended; no replay");
        travel_.reset();walk_.reset();pending_.reset();stop_=false;retarget_.reset();corrected_.reset();
        menu_.reset();waiting_npc_.reset();retry_at_=0;
        if(goal_){goal_.reset();reason_="phiên kết thúc giữa đường";}
    }
    [[nodiscard]] CapabilityStatus status()const override{
        return {bool(pending_)||bool(travel_)||bool(walk_)||(goal_&&mounting_)||(goal_&&(std::max(retry_at_,landing_at_)>last_now_||!held_.empty())),reason_};
    }
};
} // namespace

std::unique_ptr<Mover> make_mover(std::shared_ptr<const ktmbot::contracts::GameData> data){
    return make_mover(std::move(data),Ports{});
}
std::unique_ptr<Mover> make_mover(std::shared_ptr<const ktmbot::contracts::GameData> data,Ports ports){
    return std::make_unique<GridMover>(std::move(data),ports);
}
} // namespace ktmbot::gameplay::movement
