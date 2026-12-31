// make_crafter (B4, KiemTheMobile#331): chế đồ bằng kỹ năng sống tới khi túi có đủ vật phẩm, và làm chủ tinh lực, hoạt lực. Công thức tra
// GameData::recipes() qua plan_craft với cấp kỹ năng sống server báo (RoleData 56, cập nhật theo 50057); nguyên liệu thiếu mua qua Buyer. Mỗi bước
// gửi 50058 "<recipe>" (ktmcore PlayAction::craft), chờ 50059 rồi lập lại kế hoạch. Không cần NPC (KT_TCPHandler_Crafting.cs:34).
// army_craft và craft_allow_cost cùng bật thì thêm: uống bình tinh lực, hoạt lực, mở rương (gói 160), chế sẵn và luyện nghề lúc rảnh (spare_work),
// kiểm điểm, nghề, tiền trước khi nhận việc. Tắt một trong hai thì chỉ còn phần chế như trước.
// use_rewards bật thì lúc rảnh còn dùng lệnh bài danh vọng và mở rương ngẫu nhiên (KiemTheMobile#438).
#include "session.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <algorithm>
#include <iostream>

namespace ktmbot::gameplay::economy {
namespace {
using namespace detail;
namespace c=ktmbot::contracts;

constexpr int kGatherPoint=22,kMakePoint=23,kSilver=7,kBoundSilver=41;   // RoleData: tinh lực, hoạt lực, bạc thường, bạc khóa
constexpr int kHeart=23;                 // gói nhịp tim, SCClientHeart {1 RoleID, 2 RandToken, 3 Ticks, 4 ClientTicks}
constexpr std::int64_t kDayMs=86400000;

class SkillCrafter final : public Crafter {
    enum class Kind {craft,drink,open,reward};
    struct Pending {
        c::ProtocolRequest request;
        Kind kind=Kind::craft;
        int recipe=0,skill=0;
        std::optional<bool> accepted;   // 50059: "-1" từ chối, còn lại là kết quả
        // drink, open: vật phẩm đang dùng, số món trước khi dùng; open: món nhận được, các lựa chọn hội thoại còn phải bấm.
        int item=0,got=0;
        std::int64_t db=0,before=0,got_before=0;
        std::vector<int> selections;
        std::size_t next=0;
    };
    // Hội thoại vật phẩm server vừa mở (50030).
    struct ItemMenu { ktmcore::protocol::DialogIdentity identity; std::set<std::int64_t> choices; };
    // Buyer đang mua: đứng không quá lâu thì bỏ (như Outfitter).
    struct Purchase { std::uint64_t seen=0,stalled=0,patience=0; };
    Buyer& buyer_;
    ClickClock* clicks_;
    std::shared_ptr<const c::GameData> data_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const c::BehaviorConfig> config_;
    std::uint64_t ms(std::string_view k)const{return std::uint64_t(config_->integer(k));}
    std::optional<CraftGoal> goal_;
    bool idle_=false,made_=false;                 // goal_ là việc lúc rảnh; đã chế ra món của việc đó
    bool drinking_=false;                         // spare_work đã báo có bình để uống
    bool rewarding_=false;                        // spare_work đã báo có lệnh bài, rương để dùng
    std::optional<Pending> pending_;
    std::optional<ItemMenu> menu_;
    Purchase purchase_;
    std::map<int,std::int64_t> bag_;
    std::map<int,int> skills_;
    std::int64_t gather_=0,make_=0,silver_=0,bound_silver_=0,free_=0;
    int level_=0;
    BagGuard guard_;
    std::uint64_t sequence_=0,next_=0,rest_until_=0;
    c::SessionIdentity bound_;
    bool buying_=false,failed_=false;
    unsigned misses_=0;                           // số bước liên tiếp server im lặng
    int open_tries_=0;
    std::int64_t silver_need_=0;                  // bạc thường phải có để làm tiếp việc lúc rảnh; 0 là không vướng tiền
    // Số bình đã uống trong ngày của máy chủ và các mã thôi uống tới ngày hôm sau.
    std::int64_t day_=-1;
    std::map<int,int> drunk_;
    std::set<int> done_today_;
    std::map<int,int> used_today_,used_week_;     // lệnh bài, rương đã dùng
    std::map<int,std::string> skipped_;           // lý do đã ghi cho từng món
    std::string reason_,last_block_,points_note_,wait_note_;

    // ----- Trạng thái -----
    bool points_on()const{return config_&&config_->flag("army_craft")&&config_->flag("craft_allow_cost");}
    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-craft=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-craft=FAIL reason="<<why<<"\n"<<std::flush;}
    // Việc lúc rảnh không làm được: nghỉ army_recheck_ms rồi mới thử lại, không báo lỗi lên hoạt động đang gọi.
    TickResult give_up(const GameIo& io,const std::string& why){
        block(why);goal_.reset();open_tries_=0;
        if(!idle_)return TickResult::failed;
        rest_until_=io.now_ms+ms("army_recheck_ms");
        return TickResult::idle;
    }
    // Server im lặng (KiemTheMobile#283): giữ mục tiêu, nhịp sau lập lại kế hoạch từ túi server báo. Lần đầu làm lại ngay, vẫn im lặng thì
    // mỗi lần nghỉ thêm một reply_ms.
    TickResult try_later(const GameIo& io,const std::string& why){
        block(why);next_=io.now_ms+ms("decision_ms")+misses_++*ms("reply_ms");
        return TickResult::working;
    }
    bool close(const c::FinishIntent& finish,c::RequestPhase phase,const std::string& why){
        if(!pending_||!finish)return false;
        const bool known=phase!=c::RequestPhase::indeterminate;   // Store chỉ đóng rejected khi ghi là đã đối chiếu với server
        return finish({pending_->request,phase,known,known},pending_->request.session,why,false);
    }
    void refresh(const GameIo& io){
        if(!io.view.fresh_for(io.view.session))return;
        if(!c::same_authority(bound_,io.view.session)){bound_=io.view.session;guard_.bind(io.now_ms);menu_.reset();points_note_.clear();wait_note_.clear();}
        const auto& w=*io.view.server_state;const auto& role=w.character.role;
        bag_=counts(bag(w));skills_=life_skills(w);
        gather_=role.number(kGatherPoint);make_=role.number(kMakePoint);silver_=role.number(kSilver);bound_silver_=role.number(kBoundSilver);
        level_=int(role.number(5));free_=purchase_detail::free_slots(w);
        if(points_on())note_points();
    }
    void note_points(){
        std::ostringstream m;m<<"gather="<<gather_<<" make="<<make_<<" skills=";
        bool first=true;
        for(const auto& [id,lv]:skills_){m<<(first?"":",")<<id<<':'<<lv;first=false;}
        if(m.str()==points_note_)return;
        points_note_=m.str();std::cout<<"craft=POINTS "<<points_note_<<"\n"<<std::flush;
    }
    // Vì sao đang không chế được, chỉ ghi khi lý do hoặc mức cần đổi.
    void wait(const char* reason,std::int64_t need,std::int64_t have){
        auto note=std::string(reason)+" need="+std::to_string(need);
        if(note==wait_note_)return;
        wait_note_=std::move(note);
        std::cout<<"craft=WAIT reason="<<wait_note_<<" have="<<have<<"\n"<<std::flush;
    }
    // Ngày của máy chủ từ gói nhịp tim. Chưa có gói đó thì chưa sang ngày.
    void heart(const ktmcore::serialization::Frame& frame){
        static const ktmcore::serialization::Schema schema{{"heart",{{"int","int","long","long"},{}}}};
        const auto reply=ktmcore::serialization::decode_message(schema,"heart",frame.body,{1,3});
        if(!reply)return;
        const auto ticks=number(*reply,3);
        if(ticks<=0)return;
        const auto day=ticks/kDayMs;
        if(day_>=0&&day!=day_){drunk_.clear();done_today_.clear();used_today_.clear();skipped_.clear();}
        if(day_>=0&&day/7!=day_/7)used_week_.clear();   // ngày 0 là thứ Hai 1/1/0001
        day_=day;
    }

    // ----- Kế hoạch, tiền -----
    CraftPlan plan(const CraftGoal& goal)const{
        return points_on()?plan_craft(*data_,goal.item,goal.count,skills_,bag_,true):
                           plan_without_boxes(*data_,goal.item,goal.count,skills_,bag_,config_->flag("craft_allow_cost"));
    }
    std::string skill_name(int id)const{
        for(const auto& s:data_->life_skills())if(s.id==id&&!s.name.empty())return s.name;
        return std::to_string(id);
    }
    int skill_level(int id)const{auto it=skills_.find(id);return it==skills_.end()?1:it->second;}
    // trade_money: bound chỉ mua nguyên liệu bằng bạc khóa; bound_then_silver cho cả bạc thường. Không bao giờ dùng đồng (cheapest_offer).
    bool trade_silver()const{return config_->choice("trade_money")=="bound_then_silver";}
    std::int64_t reserve(bool idle)const{return config_->integer(idle?"buy_gear_reserve":"buy_gear_basic_reserve");}
    // Tiền mua mọi nguyên liệu còn thiếu, theo loại tiền.
    std::map<std::string,std::int64_t> cost(const CraftPlan& p)const{
        std::map<std::string,std::int64_t> out;
        for(const auto& m:p.missing)if(auto o=cheapest_offer(*data_,m.item,trade_silver()))out[o->currency]+=shop_cost(o->price,o->discount,m.count);
        return out;
    }
    // Số tiền còn thiếu của một loại tiền sau khi giữ lại phần của bước này.
    std::int64_t short_of(const std::map<std::string,std::int64_t>& cost,const std::string& currency,bool idle)const{
        const auto it=cost.find(currency);
        if(it==cost.end())return 0;
        return std::max<std::int64_t>(0,it->second+reserve(idle)-(currency=="silver"?silver_:bound_silver_));
    }
    // Món cần mua trước: món thiếu đầu tiên có trong offers().
    std::optional<PurchaseGoal> purchase(const CraftPlan& plan)const{
        for(const auto& m:plan.missing){
            auto o=cheapest_offer(*data_,m.item,trade_silver());
            if(!o)return std::nullopt;
            const auto have=bag_.contains(m.item)?bag_.at(m.item):0;
            return PurchaseGoal{*o,int(std::min<std::int64_t>(have+m.count,INT32_MAX)),0,trade_silver(),
                                "craft item="+std::to_string(goal_?goal_->item:0)+" material="+std::to_string(m.item)};
        }
        return std::nullopt;
    }
    // Vì sao chưa làm được kế hoạch này; rỗng là làm được (đủ nghề, nguyên liệu mua được, đủ điểm kể cả bình trong túi, đủ tiền, còn ô túi).
    // Ghi craft=WAIT cho lý do bot sẽ chờ được: điểm, tiền, ô túi, cấp nghề.
    std::string refusal(const CraftGoal& goal,const CraftPlan& p,bool idle){
        if(p.need_skill){
            wait("skill",p.need_level,skill_level(p.need_skill));
            return "cần nghề "+skill_name(p.need_skill)+" cấp "+std::to_string(p.need_level)+", đang "+std::to_string(skill_level(p.need_skill));
        }
        if(!p.feasible&&p.missing.empty())return "không có công thức nào ra món "+std::to_string(goal.item);
        for(const auto& m:p.missing)if(!cheapest_offer(*data_,m.item,trade_silver()))
            return "nguyên liệu "+std::to_string(m.item)+" không chế được, không cửa hàng nào bán";
        if(p.feasible&&p.steps.empty())return {};
        const auto [more_gather,more_make]=bottled();
        const auto lack=[&](const char* name,std::int64_t need,std::int64_t have)->std::string{
            if(need<=have)return {};
            wait("points",need,have);
            return std::string("thiếu ")+name+": cần "+std::to_string(need)+", có "+std::to_string(have);
        };
        if(auto why=lack("tinh lực",p.gather,gather_+more_gather);!why.empty())return why;
        if(auto why=lack("hoạt lực",p.make,make_+more_make);!why.empty())return why;
        const auto money=cost(p);
        if(const auto n=short_of(money,"bound_silver",idle)){
            wait("silver",money.at("bound_silver")+reserve(idle),bound_silver_);
            return "thiếu "+std::to_string(n)+" bạc khóa";
        }
        if(const auto n=short_of(money,"silver",idle)){
            if(idle)silver_need_=money.at("silver")+reserve(idle);
            wait("silver",money.at("silver")+reserve(idle),silver_);
            return "thiếu "+std::to_string(n)+" bạc thường";
        }
        if(free_<1){wait("slots",1,free_);return "túi không còn ô trống";}
        return {};
    }

    // ----- Bình tinh lực, hoạt lực -----
    bool drinkable(const c::ItemDef& d)const{
        if(!clicks_||d.energy.gather+d.energy.make<=0||done_today_.contains(d.id))return false;
        const auto it=drunk_.find(d.id);
        return !d.energy.per_day||it==drunk_.end()||it->second<d.energy.per_day;
    }
    // Bình kế tiếp nên uống (mã nhỏ trước). gather, make: chỉ lấy bình cho loại điểm đang cần; cả hai sai là bình nào cũng được.
    std::optional<int> next_bottle(bool gather=false,bool make=false)const{
        for(const auto& [id,n]:bag_)if(const auto* d=n>0?data_->item(id):nullptr;d&&drinkable(*d))
            if((!gather&&!make)||(gather&&d->energy.gather>0)||(make&&d->energy.make>0))return id;
        return std::nullopt;
    }
    // Điểm uống được từ các bình đang có trong túi.
    std::pair<std::int64_t,std::int64_t> bottled()const{
        std::pair<std::int64_t,std::int64_t> out{0,0};
        for(const auto& [id,n]:bag_)if(const auto* d=data_->item(id);d&&drinkable(*d)){
            auto k=n;
            if(d->energy.per_day){const auto it=drunk_.find(id);k=std::min<std::int64_t>(k,d->energy.per_day-(it==drunk_.end()?0:it->second));}
            out.first+=k*d->energy.gather;out.second+=k*d->energy.make;
        }
        return out;
    }

    // ----- Lệnh bài, rương ngẫu nhiên (KiemTheMobile#438) -----
    // Vì sao chưa dùng món này; rỗng là dùng được.
    const char* reward_block(const c::ItemDef& d,bool joined)const{
        const auto spent=[&](const std::map<int,int>& used,int limit){const auto it=used.find(d.id);return limit>0&&it!=used.end()&&it->second>=limit;};
        if(done_today_.contains(d.id))return "refused";
        if(d.req_level>level_||(d.repute.points>0&&!joined))return "level";
        if(spent(used_today_,d.repute.points>0?d.repute.per_day:d.random_box.per_day)||spent(used_week_,d.random_box.per_week))return "limit";
        return d.repute.points<=0&&free_<d.random_box.free_slots?"slots":"";
    }
    // Món kế tiếp: lệnh bài trước vì chỉ làm túi trống thêm, rồi tới rương; mã nhỏ trước.
    std::optional<int> next_reward(const GameIo& io){
        if(!clicks_||!config_->flag("use_rewards"))return std::nullopt;
        const bool joined=wearer(*io.view.server_state,*data_).faction>0;
        const auto kept=config_->flag("activity_firm")?firm_reserve(*data_,int(level_)):std::map<int,int>{};   // để nộp Thương Hội (KiemTheMobile#388)
        for(const bool token:{true,false})for(const auto& [id,n]:bag_){
            const auto* d=n>0?data_->item(id):nullptr;
            if(!d||(token?d->repute.points<=0:d->repute.points>0||d->random_box.free_slots<=0))continue;
            const auto held=kept.find(id);
            const std::string why=held!=kept.end()&&n<=held->second?"firm":reward_block(*d,joined);
            if(why.empty()){skipped_.erase(id);return id;}
            if(skipped_[id]!=why){
                skipped_[id]=why;
                std::cout<<"reward=SKIP item="<<id<<" reason="<<why<<" left="<<n<<" free="<<free_<<"\n"<<std::flush;
            }
        }
        return std::nullopt;
    }
    TickResult use_reward(GameIo& io,int item){
        Pending p;p.kind=Kind::reward;p.item=item;
        if(const auto* d=data_->item(item);d&&d->repute.points<=0){
            int services=0;
            for(const auto& s:data_->services(c::NpcServiceKind::consume))if(s.item==item&&!services++)p.selections=s.selections;
            if(services!=1){done_today_.insert(item);block("không biết cách mở rương "+std::to_string(item));return TickResult::working;}
        }
        return use_item(io,std::move(p));
    }

    // ----- Dùng vật phẩm (uống bình, mở rương, lệnh bài) -----
    TickResult use_item(GameIo& io,Pending p){
        const auto now=io.now_ms;
        if(!clicks_->ready(now)){block("chờ nhịp dùng vật phẩm chung");return TickResult::working;}
        for(const auto& row:bag(*io.view.server_state))if(row.item==p.item&&row.slot<0){p.db=row.db;break;}
        const auto packet=p.db>0?ktmcore::session::Outgoing{io.schema,io.view.session.role_id,true}.use({p.db}):std::nullopt;
        if(!packet)return give_up(io,"core từ chối gói dùng vật phẩm "+std::to_string(p.item));
        p.before=count_in_bag(p.item);p.got_before=p.got?count_in_bag(p.got):0;
        const char* op=p.kind==Kind::drink?"drink":p.kind==Kind::reward?"reward":"open";
        p.request={io.view.session,std::string("economy.")+op,intent(io,"craft",sequence_,op),now+ms("reply_ms")*(1+p.selections.size()),true};
        auto before="item="+std::to_string(p.item)+";before-count="+std::to_string(p.before);
        if(p.kind==Kind::drink)before+=";gather="+std::to_string(gather_)+";make="+std::to_string(make_);
        else if(p.kind==Kind::open)before+=";got="+std::to_string(p.got)+";got-before="+std::to_string(p.got_before);
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        pending_=std::move(p);menu_.reset();
        if(!io.send(packet->command,packet->body)){
            (void)close(io.finish,c::RequestPhase::indeterminate,"send failed; no replay");fail("send failed; no replay");return TickResult::failed;
        }
        clicks_->note(now);
        return TickResult::working;
    }
    TickResult drink(GameIo& io,int item){Pending p;p.kind=Kind::drink;p.item=item;return use_item(io,std::move(p));}
    TickResult open_box(GameIo& io,int box){
        const auto* d=data_->item(box);
        std::vector<int> selections;int services=0;
        for(const auto& s:data_->services(c::NpcServiceKind::consume))if(s.item==box&&!services++)selections=s.selections;
        if(!clicks_||!d||d->opens.item<=0||!services)return give_up(io,"không biết cách mở rương "+std::to_string(box));
        Pending p;p.kind=Kind::open;p.item=box;p.got=d->opens.item;p.selections=std::move(selections);
        return use_item(io,std::move(p));
    }
    // Bấm lựa chọn kế tiếp khi server đã mở đúng hội thoại của rương.
    TickResult choose(GameIo& io){
        auto& p=*pending_;
        if(!menu_||p.next>=p.selections.size()||!clicks_->ready(io.now_ms))return TickResult::working;
        const auto choice=lua_choice(p.selections[p.next]);
        const auto& item=menu_->identity.item;
        const auto packet=item&&item->id==p.item&&item->db==p.db&&menu_->choices.contains(choice)?
            io.view.server_state->dialog_reply(io.schema,menu_->identity,choice,-1):std::nullopt;
        menu_.reset();
        if(!packet){p.request.deadline_monotonic_ms=io.now_ms;return TickResult::working;}   // hội thoại lạ: coi như không mở được
        ++p.next;
        if(!io.send(packet->command,packet->body)){
            (void)close(io.finish,c::RequestPhase::indeterminate,"send failed; no replay");fail("send failed; no replay");return TickResult::failed;
        }
        clicks_->note(io.now_ms);
        return TickResult::working;
    }
    TickResult tick_use(GameIo& io){
        auto& p=*pending_;const auto now=io.now_ms;
        const auto* d=data_->item(p.item);
        const auto left=count_in_bag(p.item),got=p.got?count_in_bag(p.got):0;
        const bool proof=left<p.before&&(p.kind!=Kind::open||got>p.got_before);
        if(!proof){
            if(p.kind!=Kind::drink&&p.next<p.selections.size()&&now<p.request.deadline_monotonic_ms)return choose(io);
            if(now<p.request.deadline_monotonic_ms)return TickResult::working;
            // Túi nói rõ món còn hay mất. Còn nguyên: server không dùng.
            const bool untouched=left==p.before;
            if(!close(io.finish,untouched?c::RequestPhase::rejected:c::RequestPhase::indeterminate,
                      untouched?"server did not use the item":"item gone, result unknown; no replay")){
                fail("journal update rejected");return TickResult::failed;
            }
            const auto kind=p.kind;const int item=p.item;
            pending_.reset();next_=now+ms("decision_ms");
            if(kind==Kind::reward){done_today_.insert(item);block("dùng "+std::to_string(item)+" không được, thôi tới ngày hôm sau");return TickResult::working;}
            if(kind==Kind::drink){done_today_.insert(item);block("uống "+std::to_string(item)+" không được, thôi tới ngày hôm sau");return TickResult::working;}
            if(open_tries_++<1){block("mở rương "+std::to_string(item)+" không được, thử lại");return TickResult::working;}
            return give_up(io,"mở rương "+std::to_string(item)+" không được");
        }
        const auto evidence="server used item="+std::to_string(p.item)+";count="+std::to_string(left)+";config="+data_->source_sha();
        if(!io.finish({p.request,c::RequestPhase::confirmed,true,true},io.view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        if(p.kind==Kind::drink){
            const int today=++drunk_[p.item];
            std::cout<<"craft=DRINK item="<<p.item<<" gather="<<(d?d->energy.gather:0)<<" make="<<(d?d->energy.make:0)<<" today="<<today
                     <<" limit="<<(d?d->energy.per_day:0)<<"\n"<<std::flush;
        }else if(p.kind==Kind::reward){
            const int today=++used_today_[p.item];++used_week_[p.item];
            if(d&&d->repute.points>0)std::cout<<"reward=TOKEN item="<<p.item<<" points="<<d->repute.points<<" today="<<today<<" limit="<<d->repute.per_day<<"\n"<<std::flush;
            else std::cout<<"reward=OPEN item="<<p.item<<" left="<<left<<" free="<<free_<<"\n"<<std::flush;
        }else{
            std::cout<<"craft=OPEN item="<<p.item<<" got="<<p.got<<" count="<<got-p.got_before<<"\n"<<std::flush;
            open_tries_=0;
        }
        pending_.reset();last_block_.clear();next_=now+ms("decision_ms");
        return TickResult::working;
    }

    // ----- Mua, chế -----
    TickResult drive_buyer(GameIo& io){
        const bool watched=points_on();
        if(watched){
            if(!buyer_.status().busy&&io.now_ms>purchase_.seen)purchase_.stalled+=io.now_ms-purchase_.seen;
            purchase_.seen=io.now_ms;
        }
        const auto r=buyer_.tick(io);
        if(r==TickResult::failed){fail("purchase: "+buyer_.status().reason);return TickResult::failed;}
        if(r==TickResult::working||buyer_.status().busy){
            // Buyer thử lại mãi khi không có đường, không thấy NPC: quá hạn thì bỏ việc, không giữ bot đứng chờ.
            if(!watched||buyer_.status().busy||purchase_.stalled<=purchase_.patience)return TickResult::working;
            buying_=false;return give_up(io,"mua nguyên liệu không xong: "+buyer_.status().reason);
        }
        buying_=false;
        if(r!=TickResult::done)return try_later(io,"material purchase not completed: "+buyer_.status().reason);
        return TickResult::working;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto now=io.now_ms;
        if(io.view.session.connection_generation!=p.request.session.connection_generation){
            (void)close(io.finish,c::RequestPhase::indeterminate,"generation changed");pending_.reset();
            return give_up(io,"connection changed while crafting");
        }
        if(p.kind!=Kind::craft)return tick_use(io);
        if(!p.accepted){
            if(now<p.request.deadline_monotonic_ms)return TickResult::working;
            // Bộ não đối chiếu theo sản phẩm trong túi (judge_live). Chế xong mà mất 50059 thì túi đã đủ, không chế lại; muộn
            // hơn cả hạn chờ thì dư nhiều nhất một lượt chế.
            const auto recipe=p.recipe;
            if(!close(io.finish,c::RequestPhase::indeterminate,"craft result timed out; no replay")){fail("journal update rejected");return TickResult::failed;}
            pending_.reset();
            return try_later(io,"server did not finish recipe "+std::to_string(recipe));
        }
        if(!*p.accepted){
            (void)close(io.finish,c::RequestPhase::rejected,"server craft rejected recipe="+std::to_string(p.recipe));
            const auto recipe=p.recipe;pending_.reset();
            return give_up(io,"server rejected recipe "+std::to_string(recipe));
        }
        const auto evidence="server craft recipe="+std::to_string(p.recipe)+";skill="+std::to_string(p.skill)+
            ";config="+data_->source_sha();
        if(!io.finish({p.request,c::RequestPhase::confirmed,true,true},io.view.session,evidence,false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-craft=CRAFTED recipe="<<p.recipe<<" item="<<(goal_?goal_->item:0)<<"\n"<<std::flush;
        if(goal_&&idle_)for(const auto& r:data_->recipes())if(r.id==p.recipe)
            made_=made_||std::any_of(r.products.begin(),r.products.end(),[&](const auto& x){return x.item==goal_->item;});
        pending_.reset();misses_=0;
        // Vật phẩm tạo ra tới sau 50059 (130): chờ một nhịp quyết định rồi mới lập lại kế hoạch.
        next_=now+ms("decision_ms");
        return TickResult::working;
    }
    TickResult craft_step(GameIo& io,const CraftStep& first){
        const auto now=io.now_ms;
        int skill=0;std::int64_t make_ms=0;
        std::string materials;
        for(const auto& r:data_->recipes())if(r.id==first.recipe){
            skill=r.skill;make_ms=r.make_ms;
            for(const auto& m:r.materials)materials+=(materials.empty()?"":"|")+std::to_string(m.item)+"*"+std::to_string(count_in_bag(m.item));
        }
        Pending p;p.recipe=first.recipe;p.skill=skill;
        p.request={io.view.session,"economy.craft",intent(io,"craft",sequence_,"craft"),now+std::uint64_t(std::max<std::int64_t>(make_ms,0))+ms("reply_ms"),true};
        const auto before="recipe="+std::to_string(first.recipe)+";item="+std::to_string(goal_->item)+";have="+
            std::to_string(count_in_bag(goal_->item))+";want="+std::to_string(goal_->count)+
            ";materials="+materials;
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        pending_=std::move(p);
        ktmcore::session::PlayAction action{ktmcore::session::PlayAction::Kind::craft,first.recipe};
        if(skill>0)action.profession=skill;
        if(ktmcore::session::perform(io.receiver,io.schema,action,io.send)!=ktmcore::session::ActionResult::sent){
            (void)close(io.finish,c::RequestPhase::indeterminate,"send failed; no replay");fail("send failed; no replay");return TickResult::failed;
        }
        std::cout<<"main-craft=QUEUED recipe="<<first.recipe<<" item="<<goal_->item<<"\n"<<std::flush;
        return TickResult::working;
    }
    TickResult begin_purchase(GameIo& io,const CraftPlan& plan){
        auto goal=purchase(plan);
        if(!goal)return give_up(io,"material not sold by any shop");
        if(!buyer_.buy(*goal))return give_up(io,"buyer refused material "+std::to_string(goal->offer.item));
        buying_=true;
        purchase_={io.now_ms,0,ms("reply_ms")+ms("decision_ms")*std::uint64_t(goal->offer.selections.size()+std::size_t(goal->count)+3)};
        std::cout<<"main-craft=BUY item="<<goal->offer.item<<" count="<<goal->count<<"\n"<<std::flush;
        return drive_buyer(io);
    }
    void begin(const CraftGoal& goal,bool idle){
        goal_=goal;idle_=idle;made_=false;misses_=0;open_tries_=0;last_block_.clear();reason_.clear();wait_note_.clear();
    }
public:
    SkillCrafter(std::shared_ptr<const c::GameData> data,CrafterPorts ports)
        :buyer_(ports.buyer),clicks_(ports.clicks),data_(std::move(data)){
        if(!data_)fail("crafter requires loaded game data");
    }
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> config)override{
        config_=std::move(config);rest_until_=0;
        if(!points_on())silver_need_=0;
    }
    bool craft(const CraftGoal& goal)override{
        if(failed_||!config_||goal.item<=0||goal.count<=0)return false;
        if(goal_&&!idle_&&goal_->item==goal.item&&goal_->count==goal.count){goal_->why=goal.why;return true;}
        if(pending_||buying_){block("crafter busy");return false;}
        const auto p=plan(goal);
        if(points_on()){
            if(auto why=refusal(goal,p,false);!why.empty()){block(std::move(why));return false;}
        }else{
            if(!p.feasible&&p.missing.empty()){block("no recipe for item "+std::to_string(goal.item)+" at current life skill level");return false;}
            for(const auto& m:p.missing)if(!cheapest_offer(*data_,m.item,trade_silver())){
                block("material "+std::to_string(m.item)+" neither craftable nor sold");return false;
            }
        }
        begin(goal,false);
        return true;
    }
    [[nodiscard]] int count_in_bag(int item)const override{
        auto it=bag_.find(item);return it==bag_.end()?0:int(std::min<std::int64_t>(it->second,INT32_MAX));
    }
    bool spare_work(const GameIo& io)override{
        if(failed_||!config_||!io.view.fresh_for(io.view.session))return false;
        refresh(io);
        if(pending_||buying_||goal_)return true;
        if(points_on()){
            silver_need_=0;
            if(next_bottle())return drinking_=true;
        }
        if(next_reward(io))return rewarding_=true;
        if(!points_on())return false;
        if(io.now_ms<rest_until_)return false;
        const auto wanted=army_crafts(*data_,level_);
        CraftStock stock{gather_,make_,skills_,bag_};
        const auto goal=spare_craft(*data_,wanted,stock);
        if(!goal){
            // Đủ điểm thì có việc: đang chờ điểm. Không thì đã làm hết.
            stock.gather=stock.make=INT32_MAX;
            if(const auto later=spare_craft(*data_,wanted,stock)){
                const auto p=plan(*later);
                if(p.gather>gather_)wait("points",p.gather,gather_);else wait("points",p.make,make_);
            }else wait_note_.clear();
            return false;
        }
        const bool stocking=std::any_of(wanted.begin(),wanted.end(),[&](const auto& w){return w.item==goal->item;});
        const auto p=plan(*goal);
        if(auto why=refusal(*goal,p,true);!why.empty()){reason_=std::move(why);return false;}
        // Luyện nghề mỗi lần thêm một rương vào túi: chừa sell_free_slots ô.
        const auto keep=config_->integer("sell_free_slots");
        if(!stocking&&free_<=keep){wait("slots",keep+1,free_);reason_="túi còn "+std::to_string(free_)+" ô trống, chưa luyện nghề";return false;}
        begin(*goal,true);
        if(stocking)std::cout<<"craft=STOCK item="<<goal->item<<" count="<<goal->count<<"\n"<<std::flush;
        else for(const auto& r:data_->recipes())if(!p.steps.empty()?r.id==p.steps.back().recipe:
                std::any_of(r.products.begin(),r.products.end(),[&](const auto& x){return x.item==goal->item;})){
            std::cout<<"craft=PRACTICE skill="<<r.skill<<" level="<<skill_level(r.skill)<<" recipe="<<r.id<<"\n"<<std::flush;break;
        }
        return true;
    }
    [[nodiscard]] std::int64_t silver_short()const override{return std::max<std::int64_t>(0,silver_need_-silver_)*(silver_need_>0);}
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        refresh(io);
        if(pending_)return tick_pending(io);
        if(buying_)return drive_buyer(io);
        if(!goal_&&!drinking_&&!rewarding_)return TickResult::idle;
        const auto now=io.now_ms;
        if(now<next_)return TickResult::working;
        next_=now+ms("decision_ms");
        const bool can=io.budget.can_dispatch(io.view)&&io.start&&io.finish;
        if(!goal_){
            const auto bottle=points_on()?next_bottle():std::nullopt;
            const auto reward=bottle?std::nullopt:next_reward(io);
            if(!bottle&&!reward){drinking_=rewarding_=false;last_block_.clear();return TickResult::done;}
            if(!can){block("authority/policy unavailable");return TickResult::working;}
            if(!guard_.ready(now)){block("waiting for post-login bag rewrite before use");return TickResult::working;}
            return bottle?drink(io,*bottle):use_reward(io,*reward);
        }
        if(count_in_bag(goal_->item)>=goal_->count||made_){
            std::cout<<"main-craft=DONE item="<<goal_->item<<" count="<<count_in_bag(goal_->item)<<"\n"<<std::flush;
            goal_.reset();made_=false;last_block_.clear();return TickResult::done;
        }
        if(!can){block("authority/policy unavailable");return TickResult::working;}
        const auto p=plan(*goal_);
        if(points_on()){
            // Điểm, tiền, ô túi có thể đổi giữa chừng (người khác tiêu, server trừ): kiểm lại trước khi mua hay chế.
            if(auto why=refusal(*goal_,p,idle_);!why.empty())return give_up(io,why);
            const bool dry_gather=p.gather>gather_,dry_make=p.make>make_;
            if(const auto bottle=dry_gather||dry_make?next_bottle(dry_gather,dry_make):std::nullopt){
                if(!guard_.ready(now)){block("waiting for post-login bag rewrite before use");return TickResult::working;}
                return drink(io,*bottle);
            }
        }
        if(!p.missing.empty())return begin_purchase(io,p);
        if(!p.feasible||p.steps.empty())return give_up(io,"no recipe for item "+std::to_string(goal_->item));
        if(!guard_.ready(now)){block("waiting for post-login bag rewrite before craft");return TickResult::working;}
        const auto& first=p.steps.front();
        return first.open?open_box(io,first.open):craft_step(io,first);
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        if(frame.command==kHeart){heart(frame);return;}
        // Chính tuyến gọi craft() khi Crafter chưa được tick (ca chạy thật nhiệm vụ 144: phần thưởng 2384 của nhiệm vụ
        // 143 đã vào túi nhưng craft() xét túi cũ nên báo "material 2384 neither craftable nor sold" mãi). Cập nhật
        // túi và kỹ năng sống ở mọi gói để craft() quyết theo snapshot server mới nhất.
        refresh(io);
        guard_.observe(frame.command,ev,io.now_ms);
        if(frame.command==50030||frame.command==50033||frame.command==50005)menu_.reset();
        if(frame.command==50030&&ev.dialog_row){
            const auto& row=*ev.dialog_row;
            ItemMenu m;m.identity={number(row,1),0,ktmcore::protocol::ItemIdentity{number(row,2),number(row,3)}};
            for(const auto& [k,v]:row)if(k==5)if(const auto* options=std::get_if<Object>(&v.data))for(const auto& [id,label]:*options)m.choices.insert(id);
            menu_=std::move(m);
        }
        if(frame.command!=50059||!pending_||pending_->kind!=Kind::craft||!c::same_authority(pending_->request.session,io.view.session))return;
        const std::string text(frame.body.begin(),frame.body.end());
        pending_->accepted=text.rfind("-1",0)!=0;
    }
    void interrupted(const c::FinishIntent& finish)override{
        bound_={};menu_.reset();
        if(pending_){(void)close(finish,c::RequestPhase::indeterminate,"connection lost; no replay");pending_.reset();}
    }
    [[nodiscard]] CapabilityStatus status()const override{return {!failed_&&(pending_||buying_),reason_};}
};
} // namespace

std::unique_ptr<Crafter> make_crafter(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                      CrafterPorts ports){
    return std::make_unique<SkillCrafter>(std::move(data),ports);
}
} // namespace ktmbot::gameplay::economy
