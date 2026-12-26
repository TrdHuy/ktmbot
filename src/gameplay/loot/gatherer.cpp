// make_gatherer: hái điểm thu thập (GrowPoint) cho nhiệm vụ thu thập (TaskType 7), như client tự làm nhiệm vụ thu thập
// (Client AutoQuest_CollectGrowPoint.cs:28-60, GScene_Actions.cs:28-148). Điểm, vị trí, thời gian thu thập và mọc lại
// tra GameData::grow_points(code) lúc chạy; không có danh sách viết tay. Hành vi: AGENTS.md mục "Hái vật".
#include "contract/loot.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>

namespace ktmbot::gameplay::loot {
namespace {
namespace c=ktmbot::contracts;
using ktmcore::serialization::Object;

std::int64_t field(const Object& o,int key){
    for(const auto& [k,v]:o)if(k==key)if(const auto* n=std::get_if<std::int64_t>(&v.data))return *n;
    return 0;
}
double distance(double ax,double ay,double bx,double by){return std::hypot(ax-bx,ay-by);}

class PlantGatherer final : public Gatherer {
    // Một lần bấm đang chờ server (AGENTS.md "Một lần bấm").
    struct Click {
        c::ProtocolRequest request;
        std::int64_t point=0;
        int code=0,item=0,want=0;              // chép từ mục tiêu lúc bấm: stop() bỏ mục tiêu nhưng lần bấm vẫn phải đóng
        std::int64_t before=0;
        std::uint64_t sent_at=0,stopped_at=0;
        bool started=false,stopped=false;
    };
    Mover& mover_;
    std::shared_ptr<const c::GameData> data_;
    std::shared_ptr<const c::BehaviorConfig> config_;
    std::optional<GatherGoal> goal_;
    std::vector<c::GrowPointDef> spots_;   // chỗ đặt trong config ở các map được phép
    std::optional<Click> click_;
    std::map<int,std::int64_t> bag_;
    std::set<std::size_t> visited_;        // chỗ config đã ghé ở vòng tìm hiện tại
    std::optional<std::size_t> heading_;   // chỗ config Mover đang đi tới
    std::uint64_t sequence_=0,next_click_=0,wait_until_=0;
    std::int64_t last_failed_=0;
    unsigned fails_=0;
    bool moving_=false,failed_=false;
    std::string reason_,last_block_;

    std::int64_t ms(std::string_view key)const{return config_->integer(key);}
    void block(std::string why){
        if(why!=last_block_){std::cout<<"gather=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    TickResult fail(std::string why){
        failed_=true;reason_=std::move(why);
        std::cout<<"gather=FAIL reason="<<reason_<<"\n"<<std::flush;
        return TickResult::failed;
    }
    void refresh(const GameIo& io){
        if(!io.view.server_state)return;
        bag_.clear();
        for(const auto& row:io.view.server_state->goods.storage.rows(0)){
            const auto id=field(row,2),n=field(row,9);
            if(id>0&&id<=INT32_MAX&&n>0)bag_[int(id)]+=n;
        }
    }
    void reset_search(){visited_.clear();heading_.reset();wait_until_=0;skipped_.clear();}
    // Túi nhận thêm item được không: còn ô trống, hoặc còn chồng item chưa đầy (ItemDef::stack).
    bool bag_accepts(const ktmcore::session::World& w,int item)const{
        const auto rows=w.goods.storage.rows(0);
        const auto slots=w.character.role.number(25);
        // Ô trống như server đếm (KTGlobal.IsHaveSpace): đồ đang mặc không chiếm ô túi (KiemTheMobile#284).
        const auto used=std::count_if(rows.begin(),rows.end(),[](const auto& row){return field(row,7)==0&&field(row,9)>0&&field(row,3)<0;});
        if(slots>0&&used<slots)return true;
        const auto* def=data_->item(item);
        if(!def)return false;
        const auto stack=std::max(def->stack,1);
        for(const auto& row:rows)if(field(row,2)==item&&field(row,9)<stack)return true;
        return false;
    }
    bool open(int map,double x,double y)const{
        const auto* m=data_->map(map);
        if(!m||m->cell<=0||x<0||y<0||x>=m->width||y>=m->height)return false;
        const auto at=std::size_t(x/m->cell)*std::size_t(m->rows)+std::size_t(y/m->cell);
        return at<m->walkable.size()&&m->walkable[at]==1;
    }
    // Đích như client (GScene_Actions.cs:129-146): trên đoạn role -> điểm, cách điểm gather_reach; không đi được thì
    // chính điểm; vẫn không thì không có đích.
    std::optional<c::Point> approach(int map,double rx,double ry,double px,double py)const{
        const double reach=double(ms("gather_reach")),d=distance(rx,ry,px,py);
        if(d>0){
            // Làm tròn về ô nguyên mà vẫn trong tầm: thử bốn cách làm tròn, lấy cách gần đích lý tưởng nhất.
            const double x=px+(rx-px)/d*reach,y=py+(ry-py)/d*reach;
            std::optional<c::Point> out;double out_d=0;
            for(const double cx:{std::floor(x),std::ceil(x)})for(const double cy:{std::floor(y),std::ceil(y)}){
                if(distance(cx,cy,px,py)>reach||!open(map,cx,cy))continue;
                const auto e=distance(cx,cy,x,y);
                if(!out||e<out_d){out=c::Point{int(cx),int(cy)};out_d=e;}
            }
            if(out)return out;
        }
        if(open(map,px,py))return c::Point{int(px),int(py)};
        return std::nullopt;
    }
    bool go(int map,c::Point at,const std::string& purpose){
        if(!mover_.go({map,at,0,"task=0 purpose="+purpose+" "+goal_->why})){
            block("Mover từ chối: "+mover_.status().reason);return false;
        }
        moving_=true;return true;
    }
    TickResult drive_mover(GameIo& io){
        const auto r=mover_.tick(io);
        if(r==TickResult::failed)return fail("movement: "+mover_.status().reason);
        if(mover_.status().busy)return TickResult::working;
        moving_=false;
        if(heading_){visited_.insert(*heading_);heading_.reset();wait_until_=io.now_ms+std::uint64_t(ms("decision_ms"));}
        return TickResult::working;
    }
    bool close(const c::FinishIntent& finish,c::RequestPhase phase,bool observed,const std::string& receipt){
        if(!click_||!finish)return false;
        return finish({click_->request,phase,observed,observed},click_->request.session,receipt,false);
    }
    std::string fields(const Click& k)const{
        return "point="+std::to_string(k.point)+";code="+std::to_string(k.code)+";item="+std::to_string(k.item)+
            ";before="+std::to_string(k.before)+";after="+std::to_string(count_in_bag(k.item));
    }
    TickResult rejected(GameIo& io,const std::string& why){
        const auto point=click_->point;
        if(!close(io.finish,c::RequestPhase::rejected,true,"server gather rejected "+why+";"+fields(*click_))){
            click_.reset();return fail("journal receipt rejected");
        }
        click_.reset();last_failed_=point;++fails_;
        std::cout<<"gather-step=REJECTED reason="<<why<<"\n"<<std::flush;
        if(fails_>=unsigned(ms("gather_fail_limit")))
            return fail("hái hỏng "+std::to_string(fails_)+" lần liên tiếp: "+why);
        return TickResult::working;
    }
    TickResult tick_click(GameIo& io){
        auto& k=*click_;const auto now=io.now_ms;const auto reply=std::uint64_t(ms("reply_ms"));
        if(!c::same_authority(k.request.session,io.view.session)){
            (void)close(io.finish,c::RequestPhase::indeterminate,false,"session changed while gathering; no replay");
            click_.reset();return fail("phiên đổi khi đang thu thập");
        }
        const int item=k.item;
        const bool expired=now>=k.request.deadline_monotonic_ms;
        if((k.stopped||expired)&&item>0&&count_in_bag(item)>k.before){
            const auto receipt="server gather "+fields(k)+";config="+data_->source_sha();
            if(!io.finish({k.request,c::RequestPhase::confirmed,true,true},io.view.session,receipt,false)){
                click_.reset();return fail("journal receipt rejected");
            }
            std::cout<<"gather-step=CONFIRMED item="<<item<<" count="<<count_in_bag(item)<<"/"<<k.want
                     <<"\n"<<std::flush;
            click_.reset();fails_=0;last_failed_=0;reason_.clear();last_block_.clear();
            return TickResult::working;
        }
        if(k.stopped){
            if(now-k.stopped_at>=reply)return rejected(io,"thanh thu thập dừng mà túi không tăng");
            return TickResult::working;
        }
        if(!k.started){
            if(now-k.sent_at>reply)return rejected(io,"server không chạy thanh thu thập");
            return TickResult::working;
        }
        // Mất gói báo dừng: túi không tăng nên tính là một lần hỏng (trần gather_fail_limit). Bấm lại thì server chạy thanh mới
        // từ đầu; lần cũ tới muộn chỉ có thêm món trong túi, Gatherer đếm lại túi trước mỗi lần bấm.
        if(expired)return rejected(io,"thanh thu thập quá hạn mà túi không tăng");
        return TickResult::working;
    }
    TickResult send_click(GameIo& io,const ktmcore::state::Entity& plant,const c::GrowPointDef* def){
        const auto now=io.now_ms;
        const auto id=plant.number(1);
        const auto collect=def?std::max<std::int64_t>(def->collect_ms,0):0;
        if(!io.budget.can_dispatch(io.view)||!io.start||!io.finish||!io.send){block("authority/policy unavailable");return TickResult::working;}
        Click k;k.point=id;k.code=goal_->code;k.item=goal_->item;k.want=goal_->count;k.before=count_in_bag(goal_->item);k.sent_at=now;
        k.request={io.view.session,"loot.gather","gather-"+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_),
            now+std::uint64_t(collect)+2*std::uint64_t(ms("reply_ms")),true};
        const auto& role=io.view.server_state->character.role;
        const auto before="point="+std::to_string(id)+";code="+std::to_string(goal_->code)+";item="+std::to_string(goal_->item)+
            ";have="+std::to_string(k.before)+";want="+std::to_string(goal_->count)+";x="+std::to_string(role.number(13))+
            ";y="+std::to_string(role.number(14))+";point-x="+std::to_string(plant.number(4))+";point-y="+
            std::to_string(plant.number(5))+";"+goal_->why;
        if(!io.start(k.request,before))return fail("journal admission rejected (possibly prior unresolved intent)");
        click_=std::move(k);next_click_=now+std::uint64_t(ms("decision_ms"));approached_.clear();
        const ktmcore::session::PlayAction action{ktmcore::session::PlayAction::Kind::collect,id};
        if(ktmcore::session::perform(io.receiver,io.schema,action,io.send)!=ktmcore::session::ActionResult::sent){
            (void)close(io.finish,c::RequestPhase::indeterminate,false,"send failed; no replay");
            click_.reset();return fail("send failed; no replay");
        }
        std::cout<<"gather-step=QUEUED point="<<id<<" code="<<goal_->code<<"\n"<<std::flush;
        return TickResult::working;
    }
    // Không thấy điểm: ghé lần lượt chỗ config của map (gần trước), hết thì chờ mọc lại rồi vòng mới.
    TickResult search(GameIo& io,int map,double rx,double ry){
        const auto now=io.now_ms;
        if(now<wait_until_)return TickResult::working;
        std::optional<std::size_t> best;double best_d=0;
        std::int64_t respawn=0;bool any=false,renews=false;
        for(std::size_t i=0;i<spots_.size();++i){
            const auto& s=spots_[i];
            if(s.map!=map)continue;
            any=true;respawn=std::max(respawn,s.respawn_ms);if(s.respawn_ms!=-100)renews=true;
            if(visited_.contains(i))continue;
            const auto d=distance(rx,ry,s.at.x,s.at.y);
            if(!best||d<best_d){best=i;best_d=d;}
        }
        if(!any){block("map "+std::to_string(map)+" không có chỗ đặt điểm "+std::to_string(goal_->code));return TickResult::idle;}
        if(!best){
            if(!renews)return fail("điểm thu thập "+std::to_string(goal_->code)+" ở map "+std::to_string(map)+
                                   " đã hết, không mọc lại");
            // Đã chờ đủ respawn_ms: vòng mới. Chưa chờ: chờ respawn_ms lớn nhất của map.
            if(respawn_wait_){respawn_wait_=false;reset_search();return TickResult::working;}
            respawn_wait_=true;wait_until_=now+std::uint64_t(std::max<std::int64_t>(respawn,0));
            block("chưa thấy điểm "+std::to_string(goal_->code)+", chờ mọc lại");
            return TickResult::working;
        }
        const auto& s=spots_[*best];
        const auto dest=approach(map,rx,ry,s.at.x,s.at.y);
        if(!dest){visited_.insert(*best);return TickResult::working;}
        if(!go(map,*dest,"gather-search"))return TickResult::idle;
        heading_=best;
        return drive_mover(io);
    }
    bool respawn_wait_=false;
    std::map<std::int64_t,int> approached_;   // số lần đã đi tới từng điểm từ lần bấm trước
    std::set<std::int64_t> skipped_;          // điểm không tới được trong tầm ở vòng này
public:
    PlantGatherer(Mover& mover,std::shared_ptr<const c::GameData> data):mover_(mover),data_(std::move(data)){}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> config)override{config_=std::move(config);}
    bool gather(const GatherGoal& goal)override{
        if(!data_){reason_="chưa có GameData";return false;}
        if(goal.code<=0||goal.item<=0||goal.count<=0){reason_="mục tiêu hái thiếu code, item hoặc count";return false;}
        if(goal_&&goal_->map==goal.map&&goal_->code==goal.code&&goal_->item==goal.item&&goal_->count==goal.count){
            goal_->why=goal.why;return !failed_;
        }
        if(goal_){reason_="đang hái mục tiêu khác";return false;}
        std::vector<c::GrowPointDef> spots;
        for(const auto& g:data_->grow_points(goal.code))
            if(goal.map>0?g.map==goal.map:data_->map(g.map)!=nullptr)spots.push_back(g);
        if(spots.empty()){
            reason_="không có điểm thu thập "+std::to_string(goal.code)+" ở map "+std::to_string(goal.map);return false;
        }
        goal_=goal;spots_=std::move(spots);reset_search();respawn_wait_=false;
        fails_=0;last_failed_=0;failed_=false;reason_.clear();last_block_.clear();
        return true;
    }
    void stop()override{
        if(moving_){mover_.cancel();moving_=false;}
        goal_.reset();spots_.clear();reset_search();respawn_wait_=false;failed_=false;approached_.clear();
    }
    [[nodiscard]] int count_in_bag(int item)const override{
        const auto it=bag_.find(item);return it==bag_.end()?0:int(std::min<std::int64_t>(it->second,INT32_MAX));
    }
    TickResult tick(GameIo& io)override{
        if(!config_){reason_="chưa nhận config hành vi (set_behavior_config)";return TickResult::failed;}
        refresh(io);
        if(click_)return tick_click(io);
        if(failed_)return TickResult::failed;
        if(moving_)return drive_mover(io);
        if(!goal_||!data_)return TickResult::idle;
        if(!io.view.server_state)return TickResult::working;
        const auto& w=*io.view.server_state;
        const auto& role=w.character.role;
        if(count_in_bag(goal_->item)>=goal_->count){
            std::cout<<"gather=DONE item="<<goal_->item<<" count="<<count_in_bag(goal_->item)<<"\n"<<std::flush;
            stop();return TickResult::done;
        }
        if(role.number(16)<=0){block("nhân vật đã chết");return TickResult::idle;}
        if(!bag_accepts(w,goal_->item)){block("túi đầy, không nhận thêm vật phẩm "+std::to_string(goal_->item));return TickResult::idle;}
        const int map=int(role.number(12));
        const double rx=double(role.number(13)),ry=double(role.number(14));
        const bool here=std::any_of(spots_.begin(),spots_.end(),[&](const auto& s){return s.map==map;});
        if(!here){
            // Sang map được phép: chỗ config gần nhất theo toạ độ role, map theo thứ tự grow_points.
            std::string why;
            for(const auto& s:spots_){
                if(mover_.go({s.map,s.at,0,"task=0 purpose=gather-travel "+goal_->why})){moving_=true;reset_search();return drive_mover(io);}
                why=mover_.status().reason;
            }
            block("Mover từ chối: "+why);return TickResult::idle;
        }
        // Điểm server đã gửi (50039) có ResID bằng code, chưa bị xóa (50040).
        const ktmcore::state::Entity* best=nullptr;double best_d=0;
        const ktmcore::state::Entity* failed_point=nullptr;
        auto consider=[&](const ktmcore::state::Record& r){
            if(!r||r->number(2)!=goal_->code||r->number(1)<=0||skipped_.contains(r->number(1)))return;
            if(r->number(1)==last_failed_){failed_point=r.get();return;}
            const auto d=distance(rx,ry,double(r->number(4)),double(r->number(5)));
            if(!best||d<best_d){best=r.get();best_d=d;}
        };
        for(const auto& [id,r]:w.population.plants.live)consider(r);
        for(const auto& r:w.population.plants.pending)if(r&&!w.population.plants.live.contains(r->number(1)))consider(r);
        if(!best&&failed_point){best=failed_point;best_d=distance(rx,ry,double(best->number(4)),double(best->number(5)));}
        if(!best)return search(io,map,rx,ry);
        respawn_wait_=false;wait_until_=0;
        const c::GrowPointDef* def=nullptr;double def_d=0;
        for(const auto& s:spots_)if(s.map==map){
            const auto d=distance(s.at.x,s.at.y,double(best->number(4)),double(best->number(5)));
            if(!def||d<def_d){def=&s;def_d=d;}
        }
        if(best_d>double(ms("gather_reach"))){
            // Lần đầu: đích cách điểm gather_reach; tới nơi mà vẫn ngoài tầm (server sửa vị trí): đi tới chính điểm;
            // vẫn không được thì bỏ điểm ở vòng này.
            const auto id=best->number(1);
            auto& tries=approached_[id];
            const double px=double(best->number(4)),py=double(best->number(5));
            std::optional<c::Point> dest;
            if(tries==0)dest=approach(map,rx,ry,px,py);
            else if(tries==1&&open(map,px,py))dest=c::Point{int(px),int(py)};
            if(!dest){
                skipped_.insert(id);block("không tới được trong tầm điểm "+std::to_string(id));return TickResult::working;
            }
            ++tries;
            if(!go(map,*dest,"gather-approach"))return TickResult::idle;
            return drive_mover(io);
        }
        if(io.now_ms<next_click_)return TickResult::working;
        return send_click(io,*best,def);
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        refresh(io);
        if(frame.command!=50042||!click_||!ev.scene.data||!c::same_authority(click_->request.session,io.view.session))return;
        const auto type=field(*ev.scene.data,1);
        if(type==1)click_->started=true;
        else if(type==2&&!click_->stopped){click_->stopped=true;click_->stopped_at=io.now_ms;}
    }
    void interrupted(const c::FinishIntent& finish)override{
        if(click_){(void)close(finish,c::RequestPhase::indeterminate,false,"connection lost while gathering; no replay");click_.reset();}
        moving_=false;heading_.reset();
    }
    [[nodiscard]] CapabilityStatus status()const override{return {bool(click_)||moving_,reason_};}
};
} // namespace

std::unique_ptr<Gatherer> make_gatherer(Ports ports){
    return std::make_unique<PlantGatherer>(ports.mover,std::move(ports.data));
}
} // namespace ktmbot::gameplay::loot
