// make_outfitter (B4, trang-bi-theo-cap): lo đồ đạc giữa các hoạt động. Các bước theo gear_steps (mặc định: vũ khí đúng
// loại kỹ năng nhánh cần, mặc đồ tốt hơn trong túi, mua cho ô trống, mua bậc cao hơn, cường hóa), rồi bán đồ thừa khi
// túi gần đầy ở map cho bán. Mua và cường hóa chỉ vào dịp buy_gear_occasions, theo luật tiền của contract. Mọi vật phẩm, cửa hàng, NPC dã
// luyện tra GameData lúc chạy; gói 131, 129 (qua cửa hàng đang mở), 50047, 50048 do ktmcore dựng. Mọi lựa chọn đọc từ config
// hành vi ở mỗi quyết định (config/README.md). Luồng và khóa: AGENTS.md của module.
#include "session.hpp"
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/gameplay/graph.hpp>
#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>
#include <iostream>
#include <utility>

namespace ktmbot::gameplay::economy {
namespace {
using namespace detail;
namespace c=ktmbot::contracts;

constexpr int kHorse=10;   // KE_EQUIP_POSITION của Mã bài (slot_by_name("horse"))
// Hội thoại Chủ Thương Hội (FirmTaskManager.cs:533-556, 1058): 5 mở bảng đổi bạc, 100 × số phần là số tiền.
constexpr int kExchangeMenu=5,kExchangeChoice=100;

struct Job {
    enum class Kind {equip,buy,sell,enhance,unequip,exchange,compose} kind=Kind::equip;
    std::int64_t db=0;               // equip, enhance, unequip: món cần mặc/cường hóa/tháo
    int item=0,slot=-1,forge=0;
    PurchaseGoal goal;               // buy
    int map=0,npc=0,shop=0;          // sell, enhance: NPC dịch vụ; sell với npc = 0 là bán tại chỗ (sell_where = here)
    std::vector<int> selections;     // sell: lựa chọn mở cửa hàng; exchange: lựa chọn hội thoại C#, cái cuối là số tiền đổi
    std::vector<std::int64_t> dbs;   // sell: món cần bán; enhance, compose: Huyền Tinh
    int money=0;                     // enhance, compose: MoneyType
    std::int64_t amount=0;           // exchange: số bạc đổi; compose: tiền công
    // Khóa của lựa chọn thứ i trên dây: hội thoại Lua âm, hội thoại C# (Chủ Thương Hội) dương.
    [[nodiscard]] std::int64_t choice(std::size_t i)const{return kind==Kind::exchange?selections[i]:lua_choice(selections[i]);}
    bool travel=false;               // compose: lập kế hoạch từ map khác, tới nơi thì tính lại
    int repute_have=0;               // buy của bước repute: cấp danh vọng đang có (nhật ký)
};

class GearOutfitter final : public Outfitter {
    enum class Kind {open,select,equip,sell,enhance,unequip,exchange,compose};
    struct Pending {
        c::ProtocolRequest request;
        Kind kind=Kind::open;
        std::int64_t actor=-1,db=0,before=0,gain=0;
        int tag=0,slot=-1;
        std::uint64_t serial=0;
        std::size_t selection=0;
        bool tab=false;
        std::optional<int> ret;      // 50047, 50048
        std::vector<std::int64_t> dbs;   // compose: các viên đã gửi đi ghép
    };
    Mover& mover_;
    Buyer& buyer_;
    std::shared_ptr<const c::GameData> data_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const c::BehaviorConfig> config_;
    std::optional<Job> job_;
    std::optional<Pending> pending_;
    Dialogs dialogs_;
    std::optional<std::size_t> next_selection_;
    std::optional<std::uint64_t> verified_;
    BagGuard guard_;
    std::set<std::int64_t> skip_;    // món đã thử mà server không xác nhận, hoặc hết hạn: không thử lại trong phiên
    std::map<std::int64_t,std::int64_t> terms_;   // món có hạn đang mặc -> vị trí, lần nhìn gần nhất (note_expired)
    // Mặc, tháo, bán không được server xác nhận mà món vẫn y nguyên thì thử lại: gói bị bỏ không mất gì (#277), tối đa outfit_try_max.
    std::map<std::int64_t,int> tries_;
    std::set<int> skip_buy_,skip_npc_;
    // Tiệm (map, NPC) không có đường tới, ví dụ NPC đứng trong ô không đi được: bán ở tiệm khác. Dữ liệu map không đổi
    // giữa phiên nên nhớ hết phiên; quên thì bot đi qua lại cổng mãi vì lần nào cũng chọn đúng tiệm đó.
    std::set<std::pair<int,int>> far_shop_;
    int misses_=0;                   // số lần tới nơi mà chưa thấy NPC
    std::uint64_t sequence_=0,next_=0,last_equip_=0,last_sell_=0;
    c::SessionIdentity bound_;
    bool moving_=false,buying_=false,failed_=false;
    // Lượt đang liền mạch: việc vừa rồi đã ngã ngũ (server xác nhận, hoặc món/NPC đó vào danh sách bỏ), nên trong lúc chờ
    // decision_ms mà còn việc thì giữ lượt, bộ não không cho hoạt động khác đi chỗ khác. Việc bị chặn mà không có gì
    // thay đổi (không có đường tới NPC, nhật ký từ chối...) thì không: nhả lượt để không giữ mãi vì một việc làm không được.
    bool continuing_=false;
    std::uint64_t buyer_seen_=0,buyer_stalled_ms_=0;   // thời gian Buyer không chờ server, không đi, mà chưa mua xong
    std::string reason_,last_block_,enhance_off_;
    mutable std::string compose_off_;   // server từ chối hoặc im lặng khi ghép: không ghép nữa tới phiên sau (notice xóa)
    std::string exchange_off_;       // server từ chối, im lặng hoặc không có đường tới Chủ Thương Hội: không đổi bạc nữa trong phiên
    mutable std::string mount_note_; // dòng main-mount=NEED gần nhất; rỗng khi không thiếu
    // Kế hoạch tính lại tối đa mỗi decision_ms (wants_turn gọi mỗi nhịp).
    mutable std::optional<Job> cached_;
    mutable std::uint64_t cached_at_=0;
    mutable bool cached_valid_=false;
    mutable std::map<std::string,std::optional<c::ShopOffer>> weapon_offer_;
    // Tên thao tác (log main-outfit=QUEUED kind=..., mã ý định economy.<thao tác>).
    static constexpr const char* op_equip="equip";
    static constexpr const char* op_unequip="unequip";
    static constexpr const char* op_sell="sell";
    static constexpr const char* op_enhance="enhance";
    static constexpr const char* op_exchange="exchange";
    static constexpr const char* op_compose="compose";
    mutable std::optional<std::vector<c::ItemDef>> crystals_;
    mutable std::optional<std::set<int>> quest_items_;
    // gear_to_buy duyệt mọi ItemDef: chỉ tính lại khi đầu vào đổi (nhân vật, túi, tiền, map, config), mỗi bước một bản.
    struct GearMemo { std::string key,money; std::optional<GearPurchase> free,paid; };
    mutable std::map<std::pair<GearShopping::Need,bool>,GearMemo> gear_memo_;   // bool: lập kế hoạch thử
    mutable std::string mount_key_;
    mutable std::optional<GearPurchase> mount_offer_;
    mutable bool mount_far_=false;   // mount_offer_ chỉ bán ngoài tầm lần này
    struct WishMemo { std::string key; std::vector<GearPurchase> list; };
    mutable std::map<GearShopping::Need,WishMemo> wish_memo_;   // gear_wishlist khi coi như đủ tiền (mua gom, #243)
    // crystals_to_compose, compose_quote duyệt mọi ItemDef: chỉ tính lại khi các viên trong túi hoặc bước đang chờ đổi.
    struct ComposeMemo { std::vector<std::pair<std::int64_t,int>> bag; double cost=0; std::vector<std::int64_t> dbs; std::int64_t money=0; };
    mutable ComposeMemo compose_memo_;
    mutable GearMemo repute_memo_;   // bước repute (contract do-danh-vong)
    // Contract trang-bi-theo-cap: tín hiệu từ bộ não, dịp mua (lượt mua đang mở), các lần chết đếm cho dịp weak.
    OutfitSignals signals_{};
    mutable std::optional<c::SessionIdentity> seen_;
    mutable std::int64_t seen_level_=-1,seen_faction_=-1;
    mutable bool window_=false,weak_window_=false,hp_known_=false,dead_=false;
    mutable std::vector<std::uint64_t> deaths_;
    // Quái quá sức (KiemTheMobile#298): số lần cần nâng sức mạnh đã thấy; lập kế hoạch thử (coi như lượt mua đang mở, không làm gì).
    mutable int seen_need_=0;
    mutable bool probing_=false,probe_valid_=false,probe_work_=false;
    mutable std::uint64_t probe_at_=0;
    // NPC cường hóa không tới được: coi như hết việc tới khi lên cấp hoặc túi có món mới, nếu không lượt mua mở mãi.
    mutable std::set<int> far_npc_;
    mutable std::set<std::int64_t> far_bag_;
    // Cổng sẵn sàng (ready_gate): lượt đang mở, nhiệm vụ săn đã thấy gần nhất.
    mutable bool gate_=false;
    mutable int gate_task_=0,last_hunt_=0;
    // Nhiệm vụ đang làm theo server (RoleData 26 lúc vào game, rồi 125, 139, 156): để chừa đủ ô túi cho thưởng (#284).
    struct Quest{std::int64_t db=0,progress=0;};
    mutable std::map<int,Quest> quests_;
    mutable bool selling_=false;       // đã bắt đầu bán vì túi sắp đầy: bán hết đồ thừa ở map này rồi mới thôi
    mutable std::string space_note_;   // trạng thái thiếu ô đã ghi log
    // Nơi được mua, cường hóa ở lần lập kế hoạch này: lượt mua đang mở (buy_gear_max_hops chặng) hoặc dịp town (map
    // đang đứng). any false: không mua, không cường hóa.
    struct Reach { bool any=false; std::map<int,int> hops; };
    // Giá và ItemID của món bước weapon, empty_slot, upgrade đang chờ đủ tiền, theo loại tiền (luật tiền: spare_money).
    // step, reserve: bước đang chờ và khoản giữ của chính bước đó (ghi vào main-outfit=READY reason=money).
    struct Wait{std::int64_t price=0;int item=0;GearStep step=GearStep::weapon;std::int64_t reserve=0;};
    using Waiting=std::map<std::string,Wait>;

    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-outfit=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-outfit=FAIL reason="<<why<<"\n"<<std::flush;}
    // Việc bán, đổi bạc, cường hóa đang làm không tới được NPC: bỏ, để không giữ lượt mãi vì một việc không làm được.
    void drop_unreachable(const std::string& why){
        if(job_&&job_->kind==Job::Kind::exchange)exchange_off_=why;
        if(job_&&(job_->kind==Job::Kind::enhance||job_->kind==Job::Kind::compose))far_npc_.insert(job_->npc);
        if(job_&&job_->kind==Job::Kind::sell&&far_shop_.emplace(job_->map,job_->npc).second)
            std::cout<<"main-outfit=SHOP-UNREACHABLE map="<<job_->map<<" npc="<<job_->npc<<" reason="<<why<<"\n"<<std::flush;
    }
    void forget(){job_.reset();cached_valid_=false;misses_=0;continuing_=false;}
    void settle(){forget();continuing_=true;}
    bool close(const c::FinishIntent& finish,c::RequestPhase phase,const std::string& why){
        if(!pending_||!finish)return false;
        const bool known=phase!=c::RequestPhase::indeterminate;   // Store chỉ đóng rejected khi ghi là đã đối chiếu với server
        return finish({pending_->request,phase,known,known},pending_->request.session,why,false);
    }
    void rebind(const GameIo& io){
        if(!io.view.fresh_for(io.view.session)||c::same_authority(bound_,io.view.session))return;
        bound_=io.view.session;dialogs_.reset();verified_.reset();next_selection_.reset();guard_.bind(io.now_ms);
        terms_.clear();note_expired(*io.view.server_state);
    }
    // Đồ đang mặc hết hạn: server tháo vào túi rồi mới xóa (ItemManager.DestroyGoods). Món có hạn tự rời người, không phải do
    // gói mặc hay tháo của bot, là món sắp bị xóa: không mặc lại. Xóa hỏng thì server thử lại sau 30 giây.
    void note_expired(const ktmcore::session::World& w){
        std::map<std::int64_t,std::int64_t> worn;
        for(const auto& r:bag(w)){
            if(!expires(r))continue;
            if(r.slot>=0){worn[r.db]=r.slot;continue;}
            const auto it=terms_.find(r.db);
            if(it==terms_.end()||(pending_&&((pending_->kind==Kind::equip&&pending_->slot==it->second)||
                                            (pending_->kind==Kind::unequip&&pending_->db==r.db))))continue;
            skip_.insert(r.db);cached_valid_=false;
            std::cout<<"main-outfit=EXPIRED item="<<r.item<<" db="<<r.db<<" slot="<<it->second<<"\n"<<std::flush;
        }
        terms_=std::move(worn);
    }
    std::int64_t balance(const ktmcore::session::World& w,int money)const{return w.character.role.number(balance_tag(money));}
    std::int64_t key(std::string_view k)const{return config_->integer(k);}
    std::uint64_t ms(std::string_view k)const{return std::uint64_t(config_->integer(k));}
    float arrival()const{return float(config_->integer("arrival_tolerance"));}
    // trade_money: mua trang bị, Huyền Tinh và trả tiền cường hóa bằng bạc khóa, hết thì bạc thường.
    bool trade_silver()const{return config_->choice("trade_money")=="bound_then_silver";}
    bool listed(std::string_view list,const std::string& value)const{
        const auto& v=config_->list(list);return std::find(v.begin(),v.end(),value)!=v.end();
    }
    // Đồ thừa được bán theo sell_kinds (unwearable: không bao giờ mặc được theo phái, nhánh, giới tính; worse: không
    // hơn món đang mặc cùng vị trí) và sell_forged (tắt thì giữ món đã cường hóa).
    // Vũ khí nhánh cần thì không bán. Vừa vào phái mà server chưa báo nhánh (RoleData 45) thì chưa biết loại vũ khí nào
    // dùng được kỹ năng: giữ mọi vũ khí. Biết nhánh mà vũ khí đang mặc sai loại thì giữ vũ khí đúng loại (plan_equip mặc
    // nó), không so equip_value với món đang mặc. Ví dụ server tặng Phi đao và Tụ Lí Tiễn khi vào Đường Môn
    // (ItemManager.AddFactionItem), bot cũ bán ngay vì rẻ hơn kiếm đang mặc.
    std::set<int> branch_weapons(const std::vector<BagRow>& rows,const Wearer& who)const{
        std::set<int> keep;
        if(who.faction<=0)return keep;
        const auto factions=data_->factions();
        const auto* r=route(factions,who.faction,who.route);
        const auto cats=r?route_weapon_categories(*data_,*r):std::set<int>{};
        if(r&&cats.empty())return keep;
        for(const auto& row:rows)
            if(row.slot==3)if(const auto* d=data_->item(int(row.item));r&&d&&weapon_fits(d,cats))return keep;
        for(const auto& row:rows){
            const auto* d=row.slot<0?data_->item(int(row.item)):nullptr;
            if(d&&equip_slot(*d)==3&&(!r||weapon_fits(d,cats)))keep.insert(d->id);
        }
        return keep;
    }
    // Món là vật phẩm mục tiêu (PropsName) của một nhiệm vụ trong config thì không phải đồ thừa: nhiệm vụ chế (10),
    // mua (3), dùng (4), chuyển (5), thu thập (7), đánh rơi cần đúng món đó trong túi lúc trả. Ví dụ nhiệm vụ 145
    // "Chế tạo Huyễn Kiếm": bot vừa chế xong 3787, Outfitter bán ngay vì kiếm kém hơn món đang mặc, rồi không chế lại
    // được (nguyên liệu không cửa hàng nào bán) và bot bị cách ly.
    const std::set<int>& quest_items()const{
        if(quest_items_)return *quest_items_;
        std::set<int> ids,out;
        for(int id:data_->main_line())ids.insert(id);
        for(auto kind:{c::QuestKind::main,c::QuestKind::faction,c::QuestKind::army,c::QuestKind::firm,c::QuestKind::pirate,
                       c::QuestKind::world})
            for(int id:data_->quests_of_kind(int(kind)))ids.insert(id);
        for(int id:ids)if(const auto* q=data_->quest(id)){
            if(q->target_item>0)out.insert(q->target_item);
            for(const auto& t:q->target_items)if(t.item>0)out.insert(t.item);
        }
        return *(quest_items_=std::move(out));
    }
    std::vector<std::int64_t> surplus(const std::vector<BagRow>& rows,const Wearer& who)const{
        Wearer any_level=who;any_level.level=INT_MAX;
        const auto& kinds=config_->list("sell_kinds");
        const bool unwearable=std::ranges::find(kinds,"unwearable")!=kinds.end(),worse=std::ranges::find(kinds,"worse")!=kinds.end();
        std::vector<std::int64_t> out;
        for(auto db:surplus_equipment(*data_,who,gear(rows),branch_weapons(rows,who))){
            const auto* row=find(rows,db);
            if(!row||expires(*row)||skip_.contains(db)||quest_items().contains(int(row->item)))continue;
            if(row->forge>0&&!config_->flag("sell_forged"))continue;
            const auto* d=data_->item(int(row->item));
            const bool never=d&&!can_wear(*d,any_level);
            if(never?unwearable:worse)out.push_back(db);
        }
        // Rương luyện nghề thừa (KiemTheMobile#331): không phải trang bị nên không theo sell_kinds.
        if(crafting())for(const auto& extra:surplus_boxes(*data_,army_crafts(*data_,who.level),counts(rows))){
            auto left=extra.count;
            for(const auto& r:rows){
                if(r.item!=extra.item||r.slot>=0||r.count>left||expires(r)||skip_.contains(r.db)||quest_items().contains(int(r.item)))continue;
                out.push_back(r.db);left-=int(r.count);
            }
        }
        return out;
    }
    // Đang luyện nghề, chế đồ Nghĩa Quân (cùng điều kiện với Crafter::spare_work).
    bool crafting()const{return config_->flag("army_craft")&&config_->flag("craft_allow_cost");}

    // ----- Dịp mua (contract trang-bi-theo-cap) -----
    bool occasion(std::string_view name)const{
        const auto& v=config_->list("buy_gear_occasions");return std::find(v.begin(),v.end(),name)!=v.end();
    }
    static std::optional<std::int64_t> hp(const ktmcore::session::World& w){
        for(const auto& [k,v]:w.character.role.fields)if(k==16){
            if(const auto* n=std::get_if<std::int64_t>(&v.data))return *n;
            return std::nullopt;
        }
        return std::nullopt;
    }
    void open_window(std::string_view why)const{
        if(window_||!occasion(why))return;
        window_=true;weak_window_=why=="weak";cached_valid_=false;
        std::cout<<"main-outfit=OCCASION kind="<<why<<"\n"<<std::flush;
    }
    bool gate_has(std::string_view check)const{
        const auto& v=config_->list("ready_gate_checks");return std::find(v.begin(),v.end(),check)!=v.end();
    }
    void open_gate(int task)const{
        if(!gate_)std::cout<<"main-outfit=READY-CHECK task="<<task<<"\n"<<std::flush;
        gate_=true;gate_task_=task;cached_valid_=false;
    }
    void close_window()const{
        if(!window_)return;
        window_=false;
        if(weak_window_){deaths_.clear();weak_window_=false;}
        std::cout<<"main-outfit=OCCASION-DONE\n"<<std::flush;
    }
    // Đọc dịp từ trạng thái server: phiên mới (login), cấp tăng (level_up), phái từ 0 sang khác 0 (faction_join), chết nhiều hoặc
    // gặp quái quá sức (weak). Gọi ở wants_turn, tick, observe, maxed.
    void load_quests(const ktmcore::session::World& w)const{
        quests_.clear();
        for(const auto& [tag,value]:w.character.role.fields)if(tag==26)
            if(const auto* rows=std::get_if<purchase_detail::List>(&value.data))for(const auto& v:*rows)
                if(const auto* row=std::get_if<Object>(&v.data))quests_[int(number(*row,2))]={number(*row,1),number(*row,3)};
    }
    void track_quests(int cmd,const ktmcore::session::WorldEvent& ev){
        if(!ev.task)return;
        if(const auto* row=std::get_if<Object>(&*ev.task)){
            const int id=int(number(*row,2));const auto db=number(*row,1);
            if(cmd==125&&id>0)quests_[id]={db,number(*row,3)};
            if(cmd==156)if(auto it=quests_.find(id);it!=quests_.end()&&it->second.db==db)quests_.erase(it);
        }else if(const auto* v=std::get_if<std::vector<std::int32_t>>(&*ev.task);v&&cmd==139&&v->size()==5){
            auto it=quests_.find((*v)[1]);
            if(it==quests_.end()||it->second.db!=(*v)[0])return;
            if((*v)[2]<0)quests_.erase(it);else it->second.progress=(*v)[2];   // -2 đã trả, -1 đã hủy
        }
    }
    // Uy danh giữ lại khi đổi bạc; bật Thương Hội thì giữ thêm mức vào của nó (KiemTheMobile#388).
    std::int64_t prestige_keep(const ktmcore::session::World& w)const{
        const auto keep=key("mount_exchange_prestige_keep");
        return config_->flag("activity_firm")?firm_prestige_keep(*data_,int(w.character.role.number(5)),keep):keep;
    }
    // Số ô túi server đòi để trả nhiệm vụ đã đủ tiến độ: mỗi món thưởng một ô (MainTaskManager.CountAward). 0: không cần.
    std::int64_t reward_slots()const{
        std::int64_t need=signals_.bag_slots;   // hoạt động đang chờ dọn túi (KiemTheMobile#388)
        for(const auto& [id,state]:quests_)if(const auto* q=data_->quest(id);q&&state.progress>=q->target_count)
            need=std::max(need,std::int64_t(q->reward.items.size()));
        return need;
    }
    void notice(const GameIo& io)const{
        if(!config_||!io.view.fresh_for(io.view.session))return;
        const auto& w=*io.view.server_state;const auto now=io.now_ms;
        if(!seen_||!c::same_authority(*seen_,io.view.session)){seen_=io.view.session;load_quests(w);space_note_.clear();compose_off_.clear();open_window("login");}
        const auto level=w.character.role.number(5);const int faction=io.view.joined_faction();
        const bool ready=config_->flag("ready_gate");
        const bool levelled=seen_level_>=0&&level>seen_level_;
        if(levelled){open_window("level_up");if(ready)open_gate(signals_.hunt_task);}
        // Cổng sẵn sàng: hoạt động bắt đầu một nhiệm vụ săn, giết quái chưa thấy.
        if(signals_.hunt_task!=0&&signals_.hunt_task!=last_hunt_){if(ready)open_gate(signals_.hunt_task);last_hunt_=signals_.hunt_task;}
        if(seen_faction_==0&&faction>0)open_window("faction_join");
        seen_level_=level;seen_faction_=faction;
        if(const auto h=hp(w)){
            const bool dead=*h<=0;
            if(hp_known_&&!dead_&&dead)deaths_.push_back(now);
            dead_=dead;hp_known_=true;
        }
        if(bot_weak(deaths_,now,0,{int(key("weak_deaths")),ms("weak_deaths_window_ms"),0}))open_window("weak");
        // Mỗi lần Hunter từ chối con quái quá sức là một lượt mua; đang để con đó lại mà có việc nâng đồ làm được cũng vậy.
        if(signals_.power_need>seen_need_){seen_need_=signals_.power_need;open_window("weak");}
        if(!far_npc_.empty()){
            std::set<std::int64_t> now_bag;for(const auto& r:bag(w))now_bag.insert(r.db);
            if(far_bag_.empty())far_bag_=now_bag;
            if(levelled||!std::ranges::includes(far_bag_,now_bag)){far_npc_.clear();far_bag_.clear();}
        }
        if(signals_.power_wanted&&!window_&&occasion("weak")&&!pending_&&!moving_&&!buying_&&!job_&&can_upgrade(io))open_window("weak");
    }
    // with_gate: tính cả lượt sẵn sàng (cho bước có trong ready_gate_checks).
    Reach reach(const ktmcore::session::World& w,const Wearer& who,bool with_gate)const{
        Reach r;const int map=int(w.character.role.number(12));
        if(window_||(probing_&&occasion("weak"))||(with_gate&&gate_)){r.any=true;r.hops=map_hops(map,who.level,int(key("buy_gear_max_hops")));return r;}
        const auto* info=data_->map(map);
        if(occasion("town")&&info&&listed("buy_gear_town_map_types",info->type)){r.any=true;r.hops={{map,0}};}
        return r;
    }
    // Số dư loại tiền currency ("bound_silver" RoleData 41, "silver" RoleData 7).
    std::int64_t money_of(const ktmcore::session::World& w,const std::string& currency)const{
        return currency=="bound_silver"?balance(w,0):currency=="silver"?balance(w,1):0;
    }
    // Khoản giữ của một bước (contract "Luật tiền"): các bước mua ở cửa hàng thường giữ ít, cường hóa và đồ danh vọng
    // giữ nhiều.
    std::int64_t reserve_of(GearStep step)const{
        return key(step==GearStep::enhance||step==GearStep::repute?"buy_gear_reserve":"buy_gear_basic_reserve");
    }
    // hungry: đang giữ tiền cho thức ăn, bình (hoặc có hẹn).
    std::int64_t spare(const ktmcore::session::World& w,const std::string& currency,const Waiting& waiting)const{
        return spare(w,currency,waiting,signals_.supplies_short);
    }
    std::int64_t spare(const ktmcore::session::World& w,const std::string& currency,const Waiting& waiting,bool hungry)const{
        const auto it=waiting.find(currency);
        return spare_money(money_of(w,currency),reserve_of(GearStep::enhance),it==waiting.end()?0:it->second.price,hungry);
    }

    // ----- Lập kế hoạch -----
    // Vũ khí rẻ nhất weapon_fits mặc được có bán ở map trong hops (không xét tiền; người gọi kiểm tiền).
    std::optional<c::ShopOffer> weapon_to_buy(const Wearer& who,const std::set<int>& cats,const std::map<int,int>& hops)const{
        std::ostringstream k;k<<who.level<<','<<who.faction<<','<<who.route<<','<<who.sex<<','<<trade_silver()<<'|';
        for(const auto& [m,h]:hops)k<<m<<',';
        if(auto it=weapon_offer_.find(k.str());it!=weapon_offer_.end())return it->second;
        std::optional<c::ShopOffer> best;std::int64_t best_cost=0;
        for(const auto& d:data_->items()){
            if(equip_slot(d)!=3||!weapon_fits(&d,cats)||!can_wear(d,who))continue;
            for(const auto& o:data_->offers(d.id)){
                if(o.restricted||o.barter_item!=0||o.item!=d.id||!hops.contains(o.map))continue;
                if(o.currency!="bound_silver"&&!(o.currency=="silver"&&trade_silver()))continue;
                const auto cost=shop_cost(o.price,o.discount,1);
                const auto rank=[](const c::ShopOffer& x){return std::make_tuple(x.currency=="bound_silver"?0:1,x.map,x.npc,x.shop,x.offer);};
                if(!best||cost<best_cost||(cost==best_cost&&rank(o)<rank(*best))){best=o;best_cost=cost;}
            }
        }
        weapon_offer_[k.str()]=best;
        return best;
    }
    const std::vector<c::ItemDef>& crystal_items()const{
        if(!crystals_){crystals_.emplace();for(const auto& d:data_->items())if(is_crystal(d))crystals_->push_back(d);}
        return *crystals_;
    }
    // Map tới được trong max_hops chặng cổng (cổng tới map không phải phụ bản và đủ cấp, như travel_to_shop).
    std::map<int,int> map_hops(int from,int level,int max_hops)const{
        std::map<int,int> out{{from,0}};std::vector<int> frontier{from};
        for(int hop=1;hop<=max_hops&&!frontier.empty();++hop){
            std::vector<int> next;
            for(int m:frontier)for(const auto& g:data_->gates()){
                if(g.from_map!=m||g.from_map==g.to_map||out.contains(g.to_map))continue;
                const auto* to=data_->map(g.to_map);
                if(!to||to->copy_scene||to->level>level)continue;
                out[g.to_map]=hop;next.push_back(g.to_map);
            }
            frontier=std::move(next);
        }
        return out;
    }
    // Điều kiện mua của bước empty_slot, upgrade (buy_gear); slots rỗng thì bước không mua gì.
    GearShopping gear_shopping(const ktmcore::session::World& w,const Reach& where,GearShopping::Need need)const{
        GearShopping shop;shop.need=need;
        if(!config_->flag("buy_gear")||!where.any||purchase_detail::free_slots(w)<1)return shop;
        for(const auto& name:config_->list("gear_slot_priority")){
            const int slot=slot_by_name(name);
            if(slot<0||(slot==3&&!config_->flag("buy_weapon"))||(probing_&&slot==kHorse))continue;
            shop.slots.push_back(slot);
        }
        shop.map_hops=where.hops;
        shop.money={{"bound_silver",balance(w,0)},{"silver",balance(w,1)}};
        shop.allow_silver=trade_silver();shop.max_spend=key("buy_max_spend");
        shop.reserve=reserve_of(need==GearShopping::Need::empty_slot?GearStep::empty_slot:GearStep::upgrade);
        return shop;
    }
    static GearShopping rich(GearShopping shop){
        for(auto& [cur,v]:shop.money)v=std::numeric_limits<std::int64_t>::max()/4;
        return shop;
    }
    // Mọi đầu vào của gear_to_buy trừ số dư.
    std::string gear_key(const GearShopping& shop,const Wearer& who,const std::vector<Gear>& owned)const{
        std::ostringstream k;
        k<<int(shop.need)<<'|'<<who.level<<','<<who.faction<<','<<who.route<<','<<who.sex<<'|'<<config_->sha()<<'|'<<shop.allow_silver<<','
         <<shop.max_spend<<','<<shop.reserve<<'|';
        for(int x:shop.slots)k<<x<<',';
        k<<'|';for(const auto& [m,h]:shop.map_hops)k<<m<<':'<<h<<',';
        k<<'|';for(const auto& g:owned){k<<g.db<<':'<<g.item<<':'<<g.forge<<':'<<g.slot<<':'<<g.bound;for(int x:g.rolled)k<<'.'<<x;k<<',';}
        k<<'|';for(int x:skip_buy_)k<<x<<',';
        return k.str();
    }
    Job gear_job(const GearPurchase& chosen,const std::vector<BagRow>& rows,bool allow_silver)const{
        Job j;j.kind=Job::Kind::buy;j.item=chosen.offer.item;j.slot=chosen.slot;
        j.goal={chosen.offer,int(std::min<std::int64_t>(counts(rows)[j.item]+1,INT_MAX)),0,allow_silver,
                "outfit gear slot "+std::string(slot_name(j.slot))};
        return j;
    }
    // Đang đứng cạnh NPC của món bán này (cùng khoảng cách Buyer cần để mua).
    bool standing_at(const ktmcore::session::World& w,const c::ShopOffer& o)const{
        if(int(w.character.role.number(12))!=o.map)return false;
        const auto at=spot(*data_,o.npc,o.map,here(w));
        return at&&(here(w)-*at).length()<=arrival();
    }
    // Mua gom ở cửa hàng đang đứng (contract gear_wishlist, KiemTheMobile#243): next là món bước empty_slot hoặc upgrade
    // định mua ở NPC khác. Đi lần lượt các món thứ tự cũ sẽ mua, trừ dần tiền và ô túi, lấy món đầu tiên bán ở đây.
    std::optional<Job> buy_here(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Wearer& who,
                                const std::set<int>& cats,const Reach& where_empty,const Reach& where_upgrade,
                                const std::optional<Job>& weapon,const Job& next)const{
        if(standing_at(w,next.goal.offer))return std::nullopt;
        const auto& spots=data_->services(c::NpcServiceKind::shop);
        if(std::none_of(spots.begin(),spots.end(),[&](const auto& s){c::ShopOffer o;o.map=s.map;o.npc=s.npc;return s.npc>0&&standing_at(w,o);}))
            return std::nullopt;
        const auto owned=gear(rows);
        auto wishes=[&](const Reach& where,GearShopping::Need need)->const std::vector<GearPurchase>&{
            const auto shop=gear_shopping(w,where,need);
            auto& memo=wish_memo_[need];
            if(auto k=gear_key(shop,who,owned);k!=memo.key){
                memo.key=std::move(k);memo.list=gear_wishlist(*data_,who,cats,owned,rich(shop));
                std::erase_if(memo.list,[&](const auto& p){return skip_buy_.contains(p.offer.item);});
            }
            return memo.list;
        };
        auto empties=wishes(where_empty,GearShopping::Need::empty_slot);
        const auto& upgrades=wishes(where_upgrade,GearShopping::Need::upgrade);
        auto cost=[](const c::ShopOffer& o){return shop_cost(o.price,o.discount,1);};
        std::map<std::string,std::int64_t> budget;
        for(const char* cur:{"bound_silver","silver"})budget[cur]=money_of(w,cur)-reserve_of(GearStep::empty_slot);
        for(const auto& p:empties)budget[p.offer.currency]-=cost(p.offer);
        if(weapon&&weapon->kind==Job::Kind::buy)budget[weapon->goal.offer.currency]-=cost(weapon->goal.offer);
        // Ngựa chưa đủ tiền thì chưa mua, nên không chiếm tiền và ô túi của món khác (AGENTS.md "Không cản việc khác").
        std::erase_if(empties,[&](const auto& p){
            auto& left=budget[p.offer.currency];
            if(p.slot!=kHorse||left>=0)return false;
            left+=cost(p.offer);return true;
        });
        auto room=purchase_detail::free_slots(w)-(empties.empty()?0:1);
        for(auto step:gear_steps(config_->list("gear_steps"))){
            if(step==GearStep::empty_slot){
                for(const auto& p:empties)
                    if(budget[p.offer.currency]>=0&&standing_at(w,p.offer))return gear_job(p,rows,trade_silver());
            }else if(step==GearStep::upgrade){
                for(const auto& p:upgrades){
                    auto& left=budget[p.offer.currency];
                    if(room<1||cost(p.offer)>left)continue;
                    if(standing_at(w,p.offer))return gear_job(p,rows,trade_silver());
                    left-=cost(p.offer);--room;
                }
            }
        }
        return std::nullopt;
    }
    // Bước empty_slot, upgrade (buy_gear): một món mỗi lần, theo gear_slot_priority, trong tầm tiền, ở NPC trong where.
    // Món đứng đầu khi coi như đủ tiền mà chưa đủ tiền thì ghi giá vào waiting.
    std::optional<Job> plan_gear(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Wearer& who,
                                 const std::set<int>& cats,const Reach& where,GearShopping::Need need,Waiting& waiting)const{
        const auto shop=gear_shopping(w,where,need);
        if(shop.slots.empty())return std::nullopt;
        const auto step=need==GearShopping::Need::empty_slot?GearStep::empty_slot:GearStep::upgrade;
        const auto owned=gear(rows);
        // gear_to_buy duyệt mọi ItemDef nên chỉ tính lại khi đầu vào đổi. Tiền đổi sau mỗi lần nhặt đồ, nên trước hết tính
        // như không giới hạn tiền (khóa không có số dư) rồi kiểm món đó có đủ tiền; chỉ khi không đủ mới tính lại theo số dư.
        const auto k=gear_key(shop,who,owned);
        auto pick=[&](const GearShopping& base){
            std::optional<GearPurchase> out;
            // Món bị bỏ trong phiên (lần mua hỏng) thì bỏ vị trí đó, thử vị trí kế tiếp.
            for(auto slots=base.slots;!slots.empty();){
                auto s2=base;s2.slots=slots;
                auto p=gear_to_buy(*data_,who,cats,owned,s2);
                if(!p)break;
                if(!skip_buy_.contains(p->offer.item)){out=p;break;}
                std::erase(slots,p->slot);
            }
            return out;
        };
        auto& memo=gear_memo_[{need,probing_}];
        if(k!=memo.key){
            memo.key=k;
            memo.free=pick(rich(shop));memo.money.clear();
        }
        auto chosen=memo.free;
        if(chosen){
            const auto& o=chosen->offer;
            const auto it=shop.money.find(o.currency);
            const auto price=shop_cost(o.price,o.discount,1);
            if(it==shop.money.end()||price+shop.reserve>it->second){
                // Ngựa chỉ để đi nhanh: chưa đủ tiền thì không bắt việc khác để dành cho nó (AGENTS.md "Bạc thường để mua ngựa").
                if(chosen->slot!=kHorse)waiting.try_emplace(o.currency,Wait{price,o.item,step,shop.reserve});
                std::ostringstream m;m<<k<<'|';for(const auto& [cur,v]:shop.money)m<<cur<<':'<<v<<',';
                if(m.str()!=memo.money){memo.money=m.str();memo.paid=pick(shop);}
                chosen=memo.paid;
            }
        }
        if(!chosen)return std::nullopt;
        return gear_job(*chosen,rows,shop.allow_silver);
    }
    // Ô ngựa trống mà thiếu bạc thường: đổi bạc khóa ở Chủ Thương Hội (AGENTS.md "Bạc thường để mua ngựa"). Không đổi được thì chỉ
    // ghi còn thiếu gì.
    std::optional<Job> plan_exchange(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Wearer& who,
                                     const Reach& where,const Waiting& waiting)const{
        const auto& order=config_->list("gear_slot_priority");
        if(!config_->flag("equip")||!config_->flag("buy_gear")||!where.any||purchase_detail::free_slots(w)<1||
           std::ranges::find(order,slot_name(kHorse))==order.end())return std::nullopt;
        GearShopping shop;shop.allow_silver=true;shop.max_spend=key("buy_max_spend");shop.map_hops=where.hops;
        const auto owned=gear(rows);
        std::ostringstream k;k<<who.level<<','<<who.faction<<','<<who.route<<','<<who.sex<<'|'<<config_->sha()<<'|';
        for(const auto& [m,h]:shop.map_hops)k<<m<<':'<<h<<',';
        k<<'|';for(const auto& g:owned)k<<g.item<<':'<<g.slot<<',';
        if(k.str()!=mount_key_){
            mount_key_=k.str();mount_far_=false;mount_offer_=cheapest_mount(*data_,who,owned,shop);
            if(!mount_offer_){
                shop.map_hops.clear();
                for(const auto& s:data_->services(c::NpcServiceKind::shop))shop.map_hops.emplace(s.map,0);
                mount_offer_=cheapest_mount(*data_,who,owned,shop);mount_far_=mount_offer_.has_value();
            }
        }
        if(!mount_offer_||mount_offer_->offer.currency!="silver"||skip_buy_.contains(mount_offer_->offer.item)){note_mount({});return std::nullopt;}
        const auto price=shop_cost(mount_offer_->offer.price,mount_offer_->offer.discount,1);
        const auto silver=balance(w,1),prestige=w.character.role.number(47),keep=prestige_keep(w);
        const auto missing=price+reserve_of(GearStep::empty_slot)-silver;
        const auto spare_bound=spare(w,"bound_silver",waiting);
        const auto parts=std::max<std::int64_t>(0,(missing+kExchangeUnit-1)/kExchangeUnit);
        const int units=exchange_units(missing,spare_bound,prestige,keep);
        const auto npc=units>0&&!mount_far_?exchange_npc(w,where):std::nullopt;
        std::string reason;
        if(!trade_silver()||(missing>0&&!config_->flag("mount_exchange")))reason="off";
        else if(missing>0&&!exchange_off_.empty())reason="refused";
        else if(missing>0&&prestige-parts<keep)reason="prestige";
        else if(missing>0&&signals_.supplies_short)return std::nullopt;   // đang giữ tiền: chưa kết luận là thiếu bạc khóa
        else if(missing>0&&units<=0)reason="bound_silver";
        else if(mount_far_||(missing>0&&!npc))reason="far";
        if(!reason.empty()){
            std::ostringstream m;
            m<<"item="<<mount_offer_->offer.item<<" price="<<price<<" have="<<silver<<" short="<<std::max<std::int64_t>(0,missing)
             <<" prestige="<<prestige<<" prestige-need="<<keep+parts;
            // Bạc khóa đổi liên tục khi nhặt đồ nên không tính là đổi, trừ khi đang thiếu chính nó.
            std::ostringstream full;
            full<<m.str()<<" bound="<<balance(w,0)<<" bound-need="<<balance(w,0)-spare_bound+parts*kExchangeUnit<<" reason="<<reason;
            note_mount(m.str()+" reason="+reason,full.str());
            return std::nullopt;
        }
        if(missing<=0)return std::nullopt;   // đủ tiền: bước empty_slot tự mua
        Job j;j.kind=Job::Kind::exchange;j.item=mount_offer_->offer.item;j.slot=kHorse;j.map=npc->map;j.npc=npc->npc;
        j.amount=units*kExchangeUnit;j.selections={kExchangeMenu,kExchangeChoice*units};
        return j;
    }
    // Thiếu bạc thường mua nguyên liệu chế (KiemTheMobile#331): cùng cách đổi với ngựa, làm sau ngựa.
    std::optional<Job> plan_craft_exchange(const ktmcore::session::World& w,const Reach& where,const Waiting& waiting)const{
        if(signals_.craft_silver<=0||!crafting()||!where.any||!trade_silver()||!config_->flag("mount_exchange")||!exchange_off_.empty())
            return std::nullopt;
        const int units=exchange_units(signals_.craft_silver,spare(w,"bound_silver",waiting),w.character.role.number(47),prestige_keep(w));
        const auto npc=units>0?exchange_npc(w,where):std::nullopt;
        if(!npc)return std::nullopt;
        Job j;j.kind=Job::Kind::exchange;j.map=npc->map;j.npc=npc->npc;
        j.amount=units*kExchangeUnit;j.selections={kExchangeMenu,kExchangeChoice*units};
        return j;
    }
    // Chủ Thương Hội gần nhất trong tầm: NPC giao nhiệm vụ Thương Hội.
    std::optional<c::NpcSpot> exchange_npc(const ktmcore::session::World& w,const Reach& where)const{
        std::set<int> codes;
        for(int id:data_->quests_of_kind(int(c::QuestKind::firm)))if(const auto* q=data_->quest(id);q&&q->accept_npc>0)codes.insert(q->accept_npc);
        std::optional<c::NpcSpot> best;std::pair<int,float> best_key{};
        for(int code:codes)if(!skip_npc_.contains(code))for(const auto& n:data_->npcs(code)){
            const auto hop=where.hops.find(n.map);
            if(hop==where.hops.end())continue;
            const std::pair<int,float> k{hop->second,hop->second==0?(geo::Position{float(n.at.x),float(n.at.y)}-here(w)).length():0.f};
            if(!best||k<best_key){best=n;best_key=k;}
        }
        return best;
    }
    // Ghi main-mount khi nội dung đổi; rỗng là không còn thiếu.
    void note_mount(const std::string& what,const std::string& full={})const{
        if(what==mount_note_)return;
        mount_note_=what;
        std::cout<<(what.empty()?"main-mount=READY":"main-mount=NEED "+full)<<"\n"<<std::flush;
    }
    // Bước repute (contract do-danh-vong): món cần danh vọng đã đủ mức, tốt nhất mặc được, theo gear_slot_priority, ở NPC
    // trong where, trả bằng tiền dư (spare_money: giữ buy_gear_reserve, trừ món bước 1–4 đang chờ, 0 khi thiếu thức ăn).
    std::optional<Job> plan_repute(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Wearer& who,
                                   const std::set<int>& cats,const Reach& where,const Waiting& waiting)const{
        if(!config_->flag("repute_gear")||!where.any||purchase_detail::free_slots(w)<1)return std::nullopt;
        GearShopping shop;
        for(const auto& name:config_->list("gear_slot_priority")){
            const int slot=slot_by_name(name);
            if(slot<0||(slot==3&&!config_->flag("buy_weapon")))continue;
            shop.slots.push_back(slot);
        }
        shop.repute=repute_levels(w);
        if(shop.slots.empty()||shop.repute.empty())return std::nullopt;
        shop.repute_kinds=repute_kinds(config_->list("repute_gear_kinds"));
        shop.map_hops=where.hops;shop.need=GearShopping::Need::repute;
        shop.money={{"bound_silver",spare(w,"bound_silver",waiting)},{"silver",spare(w,"silver",waiting)}};
        shop.allow_silver=trade_silver();shop.max_spend=key("buy_max_spend");shop.reserve=0;
        const auto owned=gear(rows);
        // gear_to_buy duyệt mọi ItemDef: chỉ tính lại khi đầu vào đổi.
        std::ostringstream k;
        k<<who.level<<','<<who.faction<<','<<who.route<<','<<who.sex<<'|'<<config_->sha()<<'|'<<shop.allow_silver<<','<<shop.max_spend<<'|';
        for(int x:shop.slots)k<<x<<',';
        k<<'|';for(const auto& [m,h]:shop.map_hops)k<<m<<':'<<h<<',';
        k<<'|';for(const auto& [id,lv]:shop.repute)k<<id<<':'<<lv<<',';
        k<<'|';for(const auto& [cur,v]:shop.money)k<<cur<<':'<<v<<',';
        k<<'|';for(const auto& g:owned){k<<g.db<<':'<<g.item<<':'<<g.forge<<':'<<g.slot;for(int x:g.rolled)k<<'.'<<x;k<<',';}
        k<<'|';for(int x:skip_buy_)k<<x<<',';
        if(k.str()!=repute_memo_.key){
            repute_memo_.key=k.str();repute_memo_.paid.reset();
            for(auto slots=shop.slots;!slots.empty();){
                auto s2=shop;s2.slots=slots;
                auto p=gear_to_buy(*data_,who,cats,owned,s2);
                if(!p)break;
                if(!skip_buy_.contains(p->offer.item)){repute_memo_.paid=p;break;}
                std::erase(slots,p->slot);
            }
        }
        const auto& chosen=repute_memo_.paid;
        if(!chosen)return std::nullopt;
        Job j;j.kind=Job::Kind::buy;j.item=chosen->offer.item;j.slot=chosen->slot;
        j.goal={chosen->offer,int(std::min<std::int64_t>(counts(rows)[j.item]+1,INT_MAX)),0,shop.allow_silver,
                "outfit repute gear slot "+std::string(slot_name(j.slot))};
        j.repute_have=shop.repute[chosen->offer.repute];
        return j;
    }
    // Bước weapon: mặc vũ khí hợp trong túi; thiếu thì mua (buy_weapon, có dịp, đủ tiền sau buy_gear_basic_reserve); không
    // mua được mà kỹ năng cho tay không thì tháo vũ khí sai loại.
    std::optional<Job> step_weapon(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Wearer& who,
                                   const std::set<int>& cats,const std::vector<Gear>& owned,
                                   const std::vector<std::pair<std::int64_t,int>>& picks,const Reach& where,
                                   Waiting& waiting)const{
        auto equip=[&](const std::pair<std::int64_t,int>& p){
            Job j;j.kind=Job::Kind::equip;j.db=p.first;j.slot=p.second;
            if(const auto* row=find(rows,j.db))j.item=int(row->item);
            return j;
        };
        for(const auto& p:picks)if(p.second==3)return equip(p);
        bool fitted=false;
        for(const auto& row:rows)if(row.slot==3)if(const auto* d=data_->item(int(row.item));d&&weapon_fits(d,cats))fitted=true;
        if(!cats.empty()&&!fitted&&config_->flag("buy_weapon")&&where.any&&purchase_detail::free_slots(w)>=1){
            auto offer=weapon_to_buy(who,cats,where.hops);
            if(offer&&!skip_buy_.contains(offer->item)){
                const auto price=shop_cost(offer->price,offer->discount,1);
                const auto reserve=reserve_of(GearStep::weapon);
                if(price+reserve<=money_of(w,offer->currency)){
                    Job j;j.kind=Job::Kind::buy;j.item=offer->item;j.slot=3;
                    j.goal={*offer,int(std::min<std::int64_t>(counts(rows)[offer->item]+1,INT_MAX)),0,trade_silver(),
                            "outfit weapon category for route "+std::to_string(who.route)};
                    return j;
                }
                waiting.try_emplace(offer->currency,Wait{price,offer->item,GearStep::weapon,reserve});
            }
        }
        // Kỹ năng cho tay không (WeaponLimit 11) mà đang cầm vũ khí sai loại, không có và không mua được món hợp: tháo.
        if(auto db=weapon_to_remove(*data_,who,cats,owned);db&&!skip_.contains(*db)){
            Job j;j.kind=Job::Kind::unequip;j.db=*db;j.slot=3;
            if(const auto* row=find(rows,*db))j.item=int(row->item);
            return j;
        }
        return std::nullopt;
    }
    // Bán đồ thừa khi túi còn ít hơn sell_free_slots ô trống. sell_where: here bán ngay tại chỗ (server chỉ kiểm loại
    // map, không kiểm NPC hay khoảng cách: KT_TCPHandler_Shop.cs:298-318); npc_same_map tới NPC cửa hàng gần nhất cùng
    // map rồi bán; travel_to_shop như npc_same_map, và khi map đang đứng không bán được thì đi tới NPC cửa hàng ở map
    // loại sell_map_types ít chặng cổng nhất. here và npc_same_map chỉ bán khi đang ở map loại sell_map_types.
    // Đã bắt đầu thì bán hết đồ thừa, không dừng ngay khi vừa đủ ô: dừng sớm thì nhặt thêm một món lại phải đi bán.
    // Đi sang map khác để bán thì chờ số món thừa không ít hơn số ô còn trống (#490).
    // Nhiệm vụ đã xong mà thiếu ô nhận thưởng (#284): bán dù còn trên sell_free_slots ô, và đứng ở map không bán được thì đi
    // như travel_to_shop, vì không bán thì không trả được nhiệm vụ. Vẫn chỉ bán đồ thừa theo sell_kinds, sell_forged.
    std::optional<Job> plan_sell(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Wearer& who)const{
        const int map=int(w.character.role.number(12));
        const auto* info=data_->map(map);
        const auto& where=config_->choice("sell_where");
        const bool here_ok=info&&listed("sell_map_types",info->type);
        const auto free=purchase_detail::free_slots(w);
        const auto need=reward_slots();
        const bool blocked=free<need,travel=where=="travel_to_shop"||blocked;
        // Thiếu ô nhận thưởng: ghi bot đang đi bán hay vì sao không bán được, mỗi khi đổi (dashboard đọc dòng này).
        auto space=[&](const char* action){
            std::string note;
            if(blocked)note="free="+std::to_string(free)+" need="+std::to_string(need)+" action="+action;
            if(!note.empty()&&note!=space_note_)std::cout<<"main-outfit=BAG-FULL "<<note<<"\n"<<std::flush;
            if(note.empty()&&!space_note_.empty())std::cout<<"main-outfit=BAG-OK\n"<<std::flush;
            space_note_=std::move(note);
        };
        if(!blocked)space("");
        if(!config_->flag("sell")){space("off");return std::nullopt;}
        const bool low=free<key("sell_free_slots");
        selling_=here_ok&&(selling_||low);
        if(!here_ok&&!travel)return std::nullopt;
        if(!low&&!selling_&&!blocked)return std::nullopt;
        const auto dbs=surplus(rows,who);
        if(!here_ok&&!blocked&&std::int64_t(dbs.size())<free)return std::nullopt;
        if(dbs.empty()){selling_=false;space("no-junk");return std::nullopt;}
        if(where=="here"&&here_ok){space("selling");Job j;j.kind=Job::Kind::sell;j.map=map;j.dbs=dbs;return j;}
        std::optional<Job> best;float distance=std::numeric_limits<float>::max();
        if(here_ok)for(const auto& s:data_->services(c::NpcServiceKind::shop)){
            if(s.map!=map||s.npc<=0||skip_npc_.contains(s.npc)||far_shop_.contains({map,s.npc}))continue;
            auto at=spot(*data_,s.npc,map,here(w));
            if(!at)continue;
            if(auto d=(*at-here(w)).length();d<distance){
                distance=d;Job j;j.kind=Job::Kind::sell;j.map=map;j.npc=s.npc;j.shop=s.shop;j.selections=s.selections;j.dbs=dbs;best=j;
            }
        }
        if(best||!travel){if(best)space("selling");return best;}
        // Map được bán ít chặng cổng nhất (qua cổng tới map không phải phụ bản và đủ cấp); Mover tự kiểm đường thật.
        ktmcore::gameplay::MapGraph graph;
        for(const auto& g:data_->gates()){
            const auto* to=data_->map(g.to_map);
            if(to&&!to->copy_scene&&g.from_map!=g.to_map&&to->level<=who.level)graph.add(g.from_map,g.to_map,1);
        }
        std::size_t hops=SIZE_MAX;
        for(const auto& s:data_->services(c::NpcServiceKind::shop)){
            const auto* to=data_->map(s.map);
            if(s.map==map||s.npc<=0||!to||!listed("sell_map_types",to->type)||skip_npc_.contains(s.npc)||
               far_shop_.contains({s.map,s.npc}))continue;
            if(!spot(*data_,s.npc,s.map,{}))continue;
            const ktmcore::gameplay::MapId goals[]{s.map};
            const auto path=graph.path(map,goals);
            if(path.size()<2||path.size()-1>=hops)continue;
            hops=path.size()-1;
            Job j;j.kind=Job::Kind::sell;j.map=s.map;j.npc=s.npc;j.shop=s.shop;j.selections=s.selections;j.dbs=dbs;best=j;
        }
        space(best?"selling":"no-shop");
        return best;
    }
    // Đủ Huyền Tinh trong túi cho cost: ít viên nhất để floor(tổng / cost * 100) trong [min_prob, 120].
    std::optional<std::vector<std::int64_t>> pick_crystals(const std::vector<BagRow>& rows,double cost)const{
        struct Kind {std::int64_t value;std::vector<std::int64_t> dbs;};
        std::map<std::int64_t,Kind,std::greater<>> by_value;
        for(const auto& r:rows){
            if(r.slot>=0||r.count!=1)continue;   // DoEnhItem bỏ cả chồng: chỉ dùng ô một viên
            const auto* d=data_->item(int(r.item));
            if(!d||!is_crystal(*d))continue;
            auto& k=by_value[d->value];k.value=d->value;k.dbs.push_back(r.db);
        }
        std::vector<Kind> kinds;for(auto& [v,k]:by_value)kinds.push_back(k);
        const auto min_prob=key("enhance_min_prob");
        auto ok=[&](std::int64_t sum){const double p=std::floor(double(sum)/cost*100);return p>=double(min_prob)&&p>=10&&p<=120;};
        std::vector<int> take(kinds.size(),0),best;int best_n=INT_MAX;unsigned budget=20000;
        std::function<void(std::size_t,std::int64_t,int)> dfs=[&](std::size_t i,std::int64_t sum,int n){
            if(!budget--||n>=best_n)return;
            if(ok(sum)){best=take;best_n=n;return;}
            if(i==kinds.size()||std::floor(double(sum)/cost*100)>120)return;
            for(int k=int(kinds[i].dbs.size());k>=0;--k){take[i]=k;dfs(i+1,sum+k*kinds[i].value,n+k);}
            take[i]=0;
        };
        dfs(0,0,0);
        if(best.empty())return std::nullopt;
        std::vector<std::int64_t> out;
        for(std::size_t i=0;i<kinds.size();++i)for(int k=0;k<best[i];++k)out.push_back(kinds[i].dbs[std::size_t(k)]);
        return out;
    }
    // Dã Luyện Đại Sư trong where: cùng map trước, rồi (map, npc) nhỏ nhất.
    std::optional<c::NpcService> forge_npc(int map,const Reach& where)const{
        std::optional<c::NpcService> npc;
        for(const auto& s:data_->services(c::NpcServiceKind::enhance)){
            const auto* info=data_->map(s.map);
            if(s.npc<=0||!info||!listed("enhance_map_types",info->type)||!where.hops.contains(s.map))continue;
            if(skip_npc_.contains(s.npc)||far_npc_.contains(s.npc))continue;
            if(!npc||(s.map==map&&npc->map!=map)||((s.map==map)==(npc->map==map)&&std::pair{s.map,s.npc}<std::pair{npc->map,npc->npc}))npc=s;
        }
        return npc;
    }
    // Giá trị Huyền Tinh cần để lên forge + 1, cùng công thức GetEnhItem: sau khi trừ tiền công (ItemEnhance.cs:600-615). 0: không lên được.
    double step_cost(const c::ItemDef& d,int forge,const c::EquipValueTable& table)const{
        const auto quote=enhance_quote(*data_,d.id,forge,{});
        if(!quote)return 0;
        int rate=100;if(auto it=table.type_rate.find(d.detail);it!=table.type_rate.end())rate=it->second;
        const auto it=table.enhance_value.find(forge+1);
        return it==table.enhance_value.end()?0:double(rate/100)*double(it->second)-double(quote->money);
    }
    // Ghép Huyền Tinh khi túi sắp đầy (AGENTS.md "Ghép Huyền Tinh"). Gọi khi bước enhance không còn gì cường hóa được.
    std::optional<Job> plan_compose(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Reach& where,const Waiting& waiting)const{
        if(!where.any||!compose_off_.empty())return std::nullopt;
        const auto npc=forge_npc(int(w.character.role.number(12)),where);
        if(!npc)return std::nullopt;
        const bool weapon_only=config_->choice("enhance_targets")=="weapon_only";
        std::vector<CrystalSlot> stones;
        std::vector<std::pair<std::int64_t,int>> held;
        for(const auto& r:rows)if(r.slot<0&&r.count==1&&!expires(r))if(const auto* d=data_->item(int(r.item));d&&is_crystal(*d)){
            stones.push_back({r.db,d->id});held.emplace_back(r.db,d->id);
        }
        if(stones.size()<2)return std::nullopt;
        const auto table=data_->equip_values();
        double cheapest=0;
        for(const auto& r:rows)if(r.slot>=0&&(!weapon_only||r.slot==3))if(const auto* d=data_->item(int(r.item))){
            const int limit=std::min(int(key("enhance_max")),max_forge(*d));
            if(limit<=0)continue;
            const double cost=step_cost(*d,std::min(int(r.forge),limit-1),table);
            if(cost>0&&(cheapest<=0||cost<cheapest))cheapest=cost;
        }
        auto& memo=compose_memo_;
        if(memo.bag!=held||memo.cost!=cheapest){
            memo={std::move(held),cheapest,crystals_to_compose(*data_,stones,cheapest),0};
            std::vector<int> ids;for(auto db:memo.dbs)ids.push_back(int(find(rows,db)->item));
            if(const auto quote=compose_quote(*data_,ids))memo.money=quote->money;
        }
        if(memo.dbs.empty()||memo.money<=0)return std::nullopt;
        Job j;j.kind=Job::Kind::compose;j.map=npc->map;j.npc=npc->npc;j.dbs=memo.dbs;j.amount=memo.money;
        // Túi hết sạch ô thì thiếu thức ăn không khóa tiền công: không ghép thì không có ô để mua. Có hẹn với đội thì vẫn khóa.
        const bool hungry=signals_.supplies_short&&(signals_.appointment||purchase_detail::free_slots(w)>=1);
        j.money=spare(w,"bound_silver",waiting,hungry)>=j.amount?0:1;
        if(j.money==1&&(!trade_silver()||spare(w,"silver",waiting,hungry)<j.amount))return std::nullopt;
        j.travel=j.map!=int(w.character.role.number(12));
        return j;
    }
    // Bước enhance: NPC trong where, tiền công và Huyền Tinh chỉ tiêu tiền dư (spare_money) của loại tiền trả.
    std::optional<Job> plan_enhance(const ktmcore::session::World& w,const std::vector<BagRow>& rows,const Reach& where,
                                    const Waiting& waiting)const{
        if(!where.any)return std::nullopt;
        const auto npc=forge_npc(int(w.character.role.number(12)),where);
        if(!npc)return std::nullopt;
        std::vector<const BagRow*> worn;
        // enhance_targets: weapon_only chỉ cường hóa vũ khí; weapon_then_others vũ khí trước rồi các món khác.
        const bool weapon_only=config_->choice("enhance_targets")=="weapon_only";
        for(const auto& r:rows)if(r.slot>=0&&(!weapon_only||r.slot==3))worn.push_back(&r);
        const auto min_prob=key("enhance_min_prob");
        const auto table=data_->equip_values();
        std::stable_sort(worn.begin(),worn.end(),[](auto a,auto b){return std::pair{a->slot!=3,a->slot}<std::pair{b->slot!=3,b->slot};});
        for(const auto* r:worn){
            const auto* d=data_->item(int(r->item));
            if(!d||skip_.contains(r->db))continue;
            const int limit=std::min(int(key("enhance_max")),max_forge(*d));
            if(r->forge>=limit)continue;
            const auto quote=enhance_quote(*data_,d->id,int(r->forge),{});
            if(!quote)continue;
            const double cost=step_cost(*d,int(r->forge),table);
            if(cost<=0)continue;
            // Bạc khóa trước, hết thì bạc thường (trade_money); chỉ phần dư sau tiền giữ lại và món đang chờ đủ tiền.
            const int money=spare(w,"bound_silver",waiting)>=quote->money?0:1;
            if(money==1&&(!trade_silver()||spare(w,"silver",waiting)<quote->money))continue;
            if(auto stones=pick_crystals(rows,cost)){
                std::vector<int> ids;for(auto db:*stones)if(const auto* x=find(rows,db))ids.push_back(int(x->item));
                const auto q=enhance_quote(*data_,d->id,int(r->forge),ids);
                if(!q||q->true_prob<min_prob||q->true_prob>120)continue;
                Job j;j.kind=Job::Kind::enhance;j.db=r->db;j.item=d->id;j.forge=int(r->forge);j.map=npc->map;j.npc=npc->npc;
                j.dbs=*stones;j.money=money;return j;
            }
            // Thiếu Huyền Tinh: mua đủ một loại, rẻ nhất.
            const auto low=std::int64_t(std::ceil(double(min_prob)*cost/100));
            std::optional<Job> buy;std::int64_t buy_cost=0;
            for(const auto& x:crystal_items()){
                if(x.value<=0||skip_buy_.contains(x.id))continue;
                auto o=cheapest_offer(*data_,x.id,trade_silver());
                if(!o||!where.hops.contains(o->map))continue;
                std::int64_t n=(low+x.value-1)/x.value;
                while(n>0&&std::floor(double(n*x.value)/cost*100)<double(min_prob))++n;
                if(n<=0||n>64||std::floor(double(n*x.value)/cost*100)>120)continue;
                const auto price=shop_cost(o->price,o->discount,n);
                if(price>spare(w,o->currency,waiting))continue;
                if(!buy||price<buy_cost){
                    Job j;j.kind=Job::Kind::buy;j.item=x.id;
                    j.goal={*o,int(counts(rows)[x.id]+n),0,trade_silver(),"outfit enhance crystal for "+std::to_string(d->id)};
                    buy=j;buy_cost=price;
                }
            }
            if(buy)return buy;
        }
        return std::nullopt;
    }
    // Thứ tự bước theo gear_steps (contract trang-bi-theo-cap), mỗi lần một việc, rồi bán. Bước enhance chỉ khi các bước
    // weapon, empty_slot, upgrade không có món mua được, dù đứng ở đâu trong danh sách. Lượt mua đang mở mà mọi bước
    // không còn việc thì đóng lượt.
    std::optional<Job> plan(const GameIo& io)const{
        if(!io.view.fresh_for(io.view.session)||!data_||!config_)return std::nullopt;
        const auto& w=*io.view.server_state;
        const auto rows=bag(w);
        const auto who=wearer(w,*data_,io.view.joined_faction());
        const auto factions=data_->factions();
        const auto* r=route(factions,who.faction,who.route);
        const auto cats=r?route_weapon_categories(*data_,*r):std::set<int>{};
        const auto owned=gear(rows);
        // Lượt mua của dịp, dịp town (occ) cho mọi bước; lượt sẵn sàng chỉ cho bước có trong ready_gate_checks.
        const auto occ=reach(w,who,false),gated=reach(w,who,true);
        auto where_for=[&](GearStep st)->const Reach&{return gate_&&gate_has(gear_step_name(st))?gated:occ;};
        const auto& where=occ;
        const bool equip=config_->flag("equip");
        std::vector<std::pair<std::int64_t,int>> picks;
        if(equip){
            // Bỏ món không thử nữa trước khi so, để vị trí đó còn chọn được món tốt nhì.
            auto usable=owned;
            std::erase_if(usable,[&](const Gear& g){return g.slot<0&&skip_.contains(g.db);});
            picks=better_equipment(*data_,who,cats,usable);
        }
        Waiting waiting;
        // Kết quả các bước mua tính một lần (bước enhance cần biết trước khi tới lượt chúng).
        std::map<GearStep,std::optional<Job>> done;
        auto run=[&](GearStep step)->std::optional<Job>{
            if(auto it=done.find(step);it!=done.end())return it->second;
            std::optional<Job> j;
            switch(step){
            case GearStep::weapon: if(equip)j=step_weapon(w,rows,who,cats,owned,picks,where_for(step),waiting);break;
            case GearStep::bag:
                for(const auto& p:picks)if(p.second!=3){
                    Job e;e.kind=Job::Kind::equip;e.db=p.first;e.slot=p.second;
                    if(const auto* row=find(rows,e.db))e.item=int(row->item);
                    j=e;break;
                }
                break;
            case GearStep::empty_slot: if(equip)j=plan_gear(w,rows,who,cats,where_for(step),GearShopping::Need::empty_slot,waiting);break;
            case GearStep::upgrade: if(equip)j=plan_gear(w,rows,who,cats,where_for(step),GearShopping::Need::upgrade,waiting);break;
            case GearStep::enhance: break;   // xử lý riêng bên dưới
            case GearStep::repute: break;    // xử lý riêng bên dưới
            }
            return done[step]=j;
        };
        // Đổi bạc mua ngựa, rồi mua nguyên liệu chế: một lần, sau mọi bước mua cho sức mạnh, trước đồ danh vọng và cường hóa.
        bool exchanged=false;
        auto exchange=[&]()->std::optional<Job>{
            if(probing_||std::exchange(exchanged,true))return std::nullopt;
            for(auto buy:{GearStep::weapon,GearStep::empty_slot,GearStep::upgrade})
                if(auto b=run(buy);b&&b->kind==Job::Kind::buy)return std::nullopt;
            const auto& reach=where_for(GearStep::empty_slot);
            if(auto x=plan_exchange(w,rows,who,reach,waiting))return x;
            return plan_craft_exchange(w,reach,waiting);
        };
        for(auto step:gear_steps(config_->list("gear_steps"))){
            std::optional<Job> j;
            if(step==GearStep::enhance||step==GearStep::repute)if(auto x=exchange())return x;
            if(step==GearStep::enhance){
                bool buying=false;
                for(auto buy:{GearStep::weapon,GearStep::empty_slot,GearStep::upgrade}){
                    auto b=run(buy);
                    if(b&&b->kind==Job::Kind::buy){buying=true;break;}
                }
                if(!buying&&config_->flag("enhance")&&enhance_off_.empty())j=plan_enhance(w,rows,where,waiting);
                const auto free=purchase_detail::free_slots(w);
                if(!j&&!buying&&!probing_&&config_->flag("enhance")&&free<std::max(key("sell_free_slots"),std::int64_t(signals_.bag_slots))){
                    // Túi hết sạch ô, hoặc có hoạt động đang đòi ô (KiemTheMobile#490): không cần dịp, đi tới dã luyện trong buy_gear_max_hops chặng.
                    auto to=where;if(free<1||free<signals_.bag_slots){to.any=true;to.hops=map_hops(int(w.character.role.number(12)),who.level,int(key("buy_gear_max_hops")));}
                    j=plan_compose(w,rows,to,waiting);
                }
            }else if(step==GearStep::repute){
                // Tiền dư tính sau khi biết món bước weapon, empty_slot, upgrade đang chờ (luật tiền).
                for(auto buy:{GearStep::weapon,GearStep::empty_slot,GearStep::upgrade})(void)run(buy);
                if(equip)j=plan_repute(w,rows,who,cats,where_for(step),waiting);
            }else j=run(step);
            if(j&&!probing_&&j->kind==Job::Kind::buy&&(step==GearStep::empty_slot||step==GearStep::upgrade))
                if(auto here=buy_here(w,rows,who,cats,where_for(GearStep::empty_slot),where_for(GearStep::upgrade),run(GearStep::weapon),*j))
                    return here;
            if(j)return j;
        }
        if(auto x=exchange())return x;
        if(probing_)return std::nullopt;
        close_window();
        if(gate_)close_gate(w,who,cats,owned,waiting);
        if(auto j=plan_sell(w,rows,who))return j;
        return std::nullopt;
    }
    // Đóng lượt sẵn sàng và ghi kết quả vào nhật ký (contract: main-outfit=READY ...). money: món tốt hơn có bán trong
    // tầm nhưng chưa đủ tiền; no_shop: vị trí còn trống (vũ khí: sai loại) mà món mặc được chỉ bán ở cửa hàng ngoài
    // buy_gear_max_hops chặng. Vị trí không cửa hàng nào bán món mặc được thì bot không làm gì thêm được: không ghi.
    void close_gate(const ktmcore::session::World& w,const Wearer& who,const std::set<int>& cats,
                    const std::vector<Gear>& owned,const Waiting& waiting)const{
        gate_=false;
        std::ostringstream out;out<<"main-outfit=READY task="<<gate_task_;
        if(!waiting.empty()){
            const auto& wait=waiting.begin()->second;
            out<<" result=limited reason=money item="<<wait.item<<" price="<<wait.price<<" step="<<gear_step_name(wait.step)<<" reserve="<<wait.reserve;
        }else{
            std::map<int,int> anywhere;
            for(const auto& sv:data_->services(c::NpcServiceKind::shop))anywhere.emplace(sv.map,0);
            std::vector<std::string> slots;
            const bool equip=config_->flag("equip");
            bool fitted=cats.empty();
            for(const auto& g:owned)if(g.slot==3)if(const auto* d=data_->item(g.item);d&&weapon_fits(d,cats))fitted=true;
            if(equip&&gate_has("weapon")&&config_->flag("buy_weapon")&&!fitted&&weapon_to_buy(who,cats,anywhere))slots.emplace_back("weapon");
            if(equip&&gate_has("empty_slot")&&config_->flag("buy_gear")){
                GearShopping all;all.map_hops=anywhere;all.need=GearShopping::Need::empty_slot;all.allow_silver=trade_silver();
                all.max_spend=std::numeric_limits<std::int64_t>::max()/4;
                all.money={{"bound_silver",all.max_spend},{"silver",all.max_spend}};
                for(const auto& name:config_->list("gear_slot_priority")){
                    const int slot=slot_by_name(name);
                    if(slot<0||slot==3||slot==kHorse)continue;   // ngựa không thuộc sức mạnh, có dòng main-mount riêng
                    all.slots={slot};
                    if(gear_to_buy(*data_,who,cats,owned,all))slots.push_back(name);
                }
            }
            if(slots.empty())out<<" result=ready";
            else{out<<" result=limited reason=no_shop slots=";for(std::size_t i=0;i<slots.size();++i)out<<(i?",":"")<<slots[i];}
        }
        std::cout<<out.str()<<"\n"<<std::flush;
    }
    std::optional<Job> cached_plan(const GameIo& io)const{
        if(!cached_valid_||io.now_ms<cached_at_||io.now_ms-cached_at_>=ms("decision_ms")){
            cached_=plan(io);cached_at_=io.now_ms;cached_valid_=true;
        }
        return cached_;
    }

    // Với tiền dư lúc này còn bước nào của gear_steps làm được không, nếu mở một lượt mua. Cùng phép tính với lượt mua thật.
    bool can_upgrade(const GameIo& io)const{
        if(!probe_valid_||io.now_ms<probe_at_||io.now_ms-probe_at_>=ms("decision_ms")){
            probing_=true;probe_work_=plan(io).has_value();probing_=false;
            probe_at_=io.now_ms;probe_valid_=true;
        }
        return probe_work_;
    }

    // ----- Thực hiện -----
    TickResult drive_mover(GameIo& io){
        const auto r=mover_.tick(io);
        if(r==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
        if(mover_.status().busy)return TickResult::working;
        moving_=false;
        if(!mover_.arrived()&&!mover_.status().reason.empty()){block(mover_.status().reason);drop_unreachable("no route");forget();}
        return TickResult::working;
    }
    // Thời gian tối đa Buyer được đứng không: các nhịp decision_ms bình thường của lần mua (tới nơi, mở, từng lựa chọn,
    // từng lượt mua) cộng một lần chờ server.
    std::uint64_t buyer_patience()const{
        const auto& goal=job_->goal;
        return ms("reply_ms")+ms("decision_ms")*std::uint64_t(goal.offer.selections.size()+std::size_t(std::max(goal.count,1))+3);
    }
    TickResult drive_buyer(GameIo& io){
        if(!buyer_.status().busy&&io.now_ms>buyer_seen_)buyer_stalled_ms_+=io.now_ms-buyer_seen_;
        buyer_seen_=io.now_ms;
        const auto r=buyer_.tick(io);
        if(r==TickResult::failed){fail("purchase: "+buyer_.status().reason);return TickResult::failed;}
        if(buyer_.status().busy)return TickResult::working;
        if(r==TickResult::working){
            // Buyer thử lại mãi khi hết tiền, túi đầy, không thấy NPC, không có đường: quá hạn thì bỏ lần mua này. Kế hoạch
            // mới vẫn đòi đúng món đó thì bỏ món trong phiên; không còn đòi (hết tiền, túi đầy, hết cần) thì để mua lại sau.
            if(!job_||buyer_stalled_ms_<=buyer_patience())return TickResult::working;
            const int item=job_->item;
            buying_=false;block("purchase stalled item "+std::to_string(item)+": "+buyer_.status().reason);
            settle();
            if(const auto again=cached_plan(io);again&&again->kind==Job::Kind::buy&&again->item==item){skip_buy_.insert(item);cached_valid_=false;}
            return TickResult::working;
        }
        buying_=false;
        if(r!=TickResult::done&&job_)skip_buy_.insert(job_->item);
        settle();
        return TickResult::working;
    }
    // Đi tới NPC của job; true khi đã đứng gần và thấy NPC (actor ở out).
    std::optional<TickResult> approach(GameIo& io,std::int64_t& out){
        const auto& w=*io.view.server_state;
        const auto me=here(w);
        auto at=spot(*data_,job_->npc,job_->map,me);
        if(!at){block("NPC "+std::to_string(job_->npc)+" missing on map "+std::to_string(job_->map));drop_unreachable("no NPC");forget();return TickResult::working;}
        if(int(w.character.role.number(12))!=job_->map||(me-*at).length()>arrival()){
            if(!mover_.go({job_->map,{int(at->x),int(at->y)},0,"outfit npc="+std::to_string(job_->npc)})){
                block("target NPC not reachable through verified level-eligible gates");drop_unreachable("no route");forget();return TickResult::working;
            }
            moving_=true;return drive_mover(io);
        }
        out=actor(w,job_->npc,*at,arrival());
        if(out<0){
            block("NPC "+std::to_string(job_->npc)+" not observed near its config spot");
            if(++misses_>=5){skip_npc_.insert(job_->npc);settle();}
            return TickResult::working;
        }
        return std::nullopt;
    }
    TickResult send(GameIo& io,Pending p,const std::string& op,const std::string& before,
                    std::optional<ktmcore::serialization::Frame> packet){
        const auto& view=io.view;
        p.request={view.session,"economy."+op,intent(io,"outfit",sequence_,op.c_str()),io.now_ms+p.request.deadline_monotonic_ms,true};
        if(!io.start(p.request,before)){block("journal admission rejected (possibly prior unresolved intent)");forget();return TickResult::working;}
        pending_=std::move(p);
        bool ok=false;
        if(packet)ok=io.send(packet->command,packet->body);
        else ok=ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,pending_->actor},io.send)==
                ktmcore::session::ActionResult::sent;
        if(!ok){(void)close(io.finish,c::RequestPhase::indeterminate,"send failed; no replay");fail("send failed; no replay");return TickResult::failed;}
        std::cout<<"main-outfit=QUEUED kind="<<op<<"\n"<<std::flush;
        return TickResult::working;
    }
    // Mở hội thoại và chọn lựa chọn tới khi server mở đúng cửa hàng (sell) hoặc NPC đã nhận hội thoại (enhance).
    TickResult converse(GameIo& io,std::int64_t who){
        const auto& w=*io.view.server_state;
        const auto& sel=job_->selections;
        const auto* m=dialogs_.menu?&*dialogs_.menu:nullptr;
        Pending p;p.actor=who;p.serial=dialogs_.serial;p.request.deadline_monotonic_ms=ms("reply_ms");
        const auto before="npc="+std::to_string(job_->npc)+";map="+std::to_string(job_->map)+";actor="+std::to_string(who);
        if(next_selection_&&*next_selection_<sel.size()&&m&&m->actor==who&&m->npc==job_->npc&&!m->select_reward&&
           c::same_authority(m->session,io.view.session)&&m->labels.contains(job_->choice(*next_selection_))){
            auto packet=w.dialog_reply(io.schema,{m->conversation,who,{}},job_->choice(*next_selection_),-1);
            if(!packet){skip_npc_.insert(job_->npc);block("core rejected shop selection");settle();return TickResult::working;}
            if(job_->kind==Job::Kind::exchange&&*next_selection_+1==sel.size()){
                p.kind=Kind::exchange;p.tag=balance_tag(1);p.before=balance(w,1);p.gain=job_->amount;next_selection_.reset();
                return send(io,std::move(p),op_exchange,before+";amount="+std::to_string(job_->amount)+";before-silver="+
                            std::to_string(balance(w,1))+";before-bound="+std::to_string(balance(w,0))+";before-prestige="+
                            std::to_string(w.character.role.number(47)),std::move(packet));
            }
            p.kind=Kind::select;p.selection=*next_selection_;
            return send(io,std::move(p),"shop-select",before,std::move(packet));
        }
        io.receiver.world.shop.close();verified_.reset();next_selection_.reset();
        p.kind=Kind::open;
        return send(io,std::move(p),"npc-open",before,std::nullopt);
    }
    TickResult step(GameIo& io){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& w=*view.server_state;const auto& role=w.character.role;
        const auto rows=bag(w);
        switch(job_->kind){
        case Job::Kind::buy:
            if(!buyer_.buy(job_->goal)){skip_buy_.insert(job_->item);block("buyer refused item "+std::to_string(job_->item));settle();return TickResult::working;}
            buying_=true;buyer_seen_=now;buyer_stalled_ms_=0;
            if(job_->goal.offer.repute!=-1)
                std::cout<<"main-outfit=REPUTE item="<<job_->item<<" repute="<<job_->goal.offer.repute<<" need="
                         <<job_->goal.offer.repute_level<<" have="<<job_->repute_have<<" offer="<<job_->goal.offer.offer
                         <<" shop="<<job_->goal.offer.shop<<"\n"<<std::flush;
            std::cout<<"main-outfit=BUY item="<<job_->item<<" count="<<job_->goal.count<<" slot="<<slot_name(job_->slot)
                     <<" offer="<<job_->goal.offer.offer<<" shop="<<job_->goal.offer.shop<<"\n"<<std::flush;
            return drive_buyer(io);
        case Job::Kind::equip: {
            const auto* row=find(rows,job_->db);
            if(!row||row->slot>=0||skip_.contains(row->db)){forget();return TickResult::working;}
            if(last_equip_&&now-last_equip_<ms("equip_gap_ms"))return TickResult::working;
            ktmcore::protocol::ItemCheck check{row->db,row->item,row->count,row->binding,row->index,std::nullopt,job_->slot};
            auto text=ktmcore::protocol::modify(view.session.role_id,view.session.role_id,row->core(),check,
                                                ktmcore::protocol::Action::equip,true);
            auto packet=text.empty()?std::nullopt:ascii_packet(131,text);
            if(!packet){skip_.insert(job_->db);block("core rejected equip");settle();return TickResult::working;}
            Pending p;p.kind=Kind::equip;p.db=row->db;p.slot=job_->slot;p.request.deadline_monotonic_ms=ms("reply_ms");
            last_equip_=now;
            return send(io,std::move(p),op_equip,"db="+std::to_string(row->db)+";item="+std::to_string(row->item)+
                        ";slot="+std::to_string(job_->slot),ktmcore::serialization::Frame{packet->opcode,packet->body});
        }
        case Job::Kind::unequip: {
            const auto* row=find(rows,job_->db);
            if(!row||row->slot!=job_->slot){forget();return TickResult::working;}
            if(last_equip_&&now-last_equip_<ms("equip_gap_ms"))return TickResult::working;
            ktmcore::protocol::ItemCheck check{row->db,row->item,row->count,row->binding,row->index,
                                               ktmcore::protocol::Worn{view.session.role_id,row->slot,row->site},std::nullopt};
            auto text=ktmcore::protocol::modify(view.session.role_id,view.session.role_id,row->core(),check,
                                                ktmcore::protocol::Action::unequip,true);
            auto packet=text.empty()?std::nullopt:ascii_packet(131,text);
            if(!packet){skip_.insert(job_->db);block("core rejected unequip");settle();return TickResult::working;}
            Pending p;p.kind=Kind::unequip;p.db=row->db;p.slot=-1;p.request.deadline_monotonic_ms=ms("reply_ms");
            last_equip_=now;
            return send(io,std::move(p),op_unequip,"db="+std::to_string(row->db)+";item="+std::to_string(row->item)+
                        ";slot="+std::to_string(row->slot),ktmcore::serialization::Frame{packet->opcode,packet->body});
        }
        case Job::Kind::sell: {
            std::erase_if(job_->dbs,[&](auto db){const auto* r=find(rows,db);return !r||r->slot>=0||skip_.contains(db);});
            if(job_->dbs.empty()){io.receiver.world.shop.close();verified_.reset();settle();return TickResult::working;}
            const bool at_npc=job_->npc>0;   // npc = 0: bán tại chỗ (sell_where = here)
            if(at_npc){
                std::int64_t who=-1;
                if(auto r=approach(io,who))return *r;
                const auto& tab=w.shop.tab();
                if(!(verified_&&*verified_==view.session.connection_generation&&!tab.empty()&&number(tab,2)==job_->shop))
                    return converse(io,who);
            }else if(int(role.number(12))!=job_->map){forget();return TickResult::working;}
            if(last_sell_&&now-last_sell_<ms("sell_gap_ms"))return TickResult::working;
            const auto* row=find(rows,job_->dbs.front());
            const auto* def=data_->item(int(row->item));
            ktmcore::protocol::SaleKey key{view.session.role_id,row->item,row->index,row->count,row->binding,row->forge};
            // Có cửa hàng đang mở thì ktmcore dựng "<role>:<db>"; bán tại chỗ không có cửa hàng nên dựng đúng chuỗi đó
            // theo KT_TCPHandler_Shop.cs:282-290 (hai trường roleID, dbID), cùng điều kiện món trong túi như ktmcore.
            auto text=at_npc?w.shop.sell(view.session.role_id,row->db,row->core(),key):
                (row->slot<0&&row->site==0&&row->count>0?std::optional<std::string>(
                    std::to_string(view.session.role_id)+":"+std::to_string(row->db)):std::nullopt);
            auto packet=text?ascii_packet(129,*text):std::nullopt;
            if(!packet||!def){skip_.insert(row->db);block("core rejected sale");return TickResult::working;}
            Pending p;p.kind=Kind::sell;p.db=row->db;p.tag=row->binding==1?41:7;p.before=role.number(p.tag);
            p.gain=std::max(def->price/2,0);p.request.deadline_monotonic_ms=ms("reply_ms");
            last_sell_=now;
            return send(io,std::move(p),op_sell,"db="+std::to_string(row->db)+";item="+std::to_string(row->item)+
                        ";npc="+std::to_string(job_->npc)+";before-balance="+std::to_string(p.before)+
                        ";money-type="+(row->binding==1?"0":"1")+";gain="+std::to_string(p.gain),
                        ktmcore::serialization::Frame{packet->opcode,packet->body});
        }
        case Job::Kind::exchange: {
            std::int64_t who=-1;
            if(auto r=approach(io,who))return *r;
            return converse(io,who);
        }
        case Job::Kind::compose: {
            for(auto db:job_->dbs)if(const auto* r=find(rows,db);!r||r->slot>=0){forget();return TickResult::working;}
            // Từ bãi về tới nơi: tính lại, vì ở đây có thể cường hóa được luôn, mà cường hóa đứng trước ghép.
            if(job_->travel&&int(role.number(12))==job_->map){settle();return TickResult::working;}
            std::int64_t who=-1;
            if(auto r=approach(io,who))return *r;
            const auto* m=dialogs_.menu?&*dialogs_.menu:nullptr;
            if(!(next_selection_&&m&&m->actor==who&&m->npc==job_->npc&&c::same_authority(m->session,view.session)))
                return converse(io,who);
            ktmcore::protocol::ForgeOrder order{0,job_->money,0,0,0,job_->dbs};
            auto packet=ktmcore::session::Outgoing{io.schema,view.session.role_id,true}.forge(50048,order);
            if(!packet){compose_off_="core rejected compose packet";block(compose_off_);settle();return TickResult::working;}
            Pending p;p.kind=Kind::compose;p.gain=job_->amount;p.dbs=job_->dbs;p.request.deadline_monotonic_ms=ms("reply_ms");
            next_selection_.reset();
            std::string stones;
            for(auto db:job_->dbs)stones+=(stones.empty()?"":"|")+std::to_string(db);
            return send(io,std::move(p),op_compose,"stones="+std::to_string(job_->dbs.size())+";money-type="+std::to_string(job_->money)+
                        ";before-balance="+std::to_string(balance(w,job_->money))+";stone-dbs="+stones,std::move(packet));
        }
        case Job::Kind::enhance: {
            const auto* row=find(rows,job_->db);
            if(!row||row->slot<0||row->forge!=job_->forge){forget();return TickResult::working;}
            for(auto db:job_->dbs)if(!find(rows,db)){forget();return TickResult::working;}
            std::int64_t who=-1;
            if(auto r=approach(io,who))return *r;
            const auto* m=dialogs_.menu?&*dialogs_.menu:nullptr;
            if(!(next_selection_&&m&&m->actor==who&&m->npc==job_->npc&&c::same_authority(m->session,view.session)))
                return converse(io,who);
            ktmcore::protocol::ForgeOrder order{job_->db,job_->money,0,0,0,{}};
            for(auto db:job_->dbs)order.stones.push_back(db);
            auto packet=ktmcore::session::Outgoing{io.schema,view.session.role_id,true}.forge(50047,order);
            if(!packet){enhance_off_="core rejected enhance packet";block(enhance_off_);settle();return TickResult::working;}
            Pending p;p.kind=Kind::enhance;p.db=job_->db;p.request.deadline_monotonic_ms=ms("reply_ms");
            next_selection_.reset();
            std::string stones;
            for(auto db:job_->dbs)stones+=(stones.empty()?"":"|")+std::to_string(db);
            return send(io,std::move(p),op_enhance,"db="+std::to_string(job_->db)+";item="+std::to_string(job_->item)+
                        ";forge="+std::to_string(job_->forge)+";stones="+std::to_string(job_->dbs.size())+
                        ";money-type="+std::to_string(job_->money)+
                        ";before-balance="+std::to_string(balance(w,job_->money))+";stone-dbs="+stones,std::move(packet));
        }
        }
        return TickResult::working;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        if(view.session.connection_generation!=p.request.session.connection_generation){
            (void)close(io.finish,c::RequestPhase::indeterminate,"generation changed");pending_.reset();forget();return TickResult::working;
        }
        const auto& w=*view.server_state;
        const auto rows=bag(w);
        bool proof=false;
        std::string evidence;
        switch(p.kind){
        case Kind::open:
        case Kind::select: {
            const std::size_t next=p.kind==Kind::open?0:p.selection+1;
            if(job_&&(job_->kind==Job::Kind::enhance||job_->kind==Job::Kind::compose)){
                const auto* m=dialogs_.fresh(p.serial,p.actor,view.session);
                proof=m&&m->npc==job_->npc;
                if(proof)next_selection_=0;
            }else if(job_&&next<job_->selections.size()){
                const auto* m=dialogs_.fresh(p.serial,p.actor,view.session);
                proof=m&&m->npc==job_->npc&&m->labels.contains(job_->choice(next));
                if(proof)next_selection_=next;
            }else if(job_){
                proof=p.tab&&number(w.shop.tab(),2)==job_->shop;
                if(proof){verified_=view.session.connection_generation;next_selection_.reset();}
            }
            evidence="server dialog npc="+std::to_string(job_?job_->npc:0);
            break;
        }
        case Kind::equip: {
            const auto* r=find(rows,p.db);
            proof=r&&r->slot==p.slot;
            if(proof){
                evidence="server equip db="+std::to_string(p.db)+";item="+std::to_string(r->item)+";slot="+std::to_string(p.slot);
                std::cout<<"main-outfit=EQUIPPED item="<<r->item<<" db="<<p.db<<" slot="<<p.slot<<"\n"<<std::flush;
            }
            break;
        }
        case Kind::unequip: {
            const auto* r=find(rows,p.db);
            proof=r&&r->slot<0;
            if(proof){
                evidence="server unequip db="+std::to_string(p.db)+";item="+std::to_string(r->item);
                std::cout<<"main-outfit=UNEQUIPPED db="<<p.db<<" item="<<r->item<<"\n"<<std::flush;
            }
            break;
        }
        case Kind::sell: {
            const auto after=w.character.role.number(p.tag);
            proof=!find(rows,p.db)&&(p.gain<=0||after>=p.before+p.gain);
            if(proof){
                evidence="server sell db="+std::to_string(p.db)+";gain="+std::to_string(after-p.before);
                std::cout<<"main-outfit=SOLD db="<<p.db<<" gain="<<after-p.before<<"\n"<<std::flush;
                if(job_)std::erase(job_->dbs,p.db);
            }
            break;
        }
        case Kind::exchange: {
            const auto after=w.character.role.number(p.tag);
            proof=after>=p.before+p.gain;
            if(proof){
                evidence="server exchange amount="+std::to_string(p.gain)+";silver="+std::to_string(after);
                std::cout<<(job_&&job_->slot==kHorse?"main-mount":"main-outfit")<<"=EXCHANGED amount="<<p.gain<<" silver="<<after<<" prestige="<<w.character.role.number(47)<<"\n"<<std::flush;
            }else if(dialogs_.fresh(p.serial,p.actor,view.session)){
                // Đổi được thì server đóng hội thoại; mở hội thoại khác là lời từ chối (FirmTaskManager.cs:565-596).
                (void)close(io.finish,c::RequestPhase::rejected,"server refused exchange");
                exchange_off_="server từ chối đổi bạc";block(exchange_off_);
                pending_.reset();settle();next_=now+ms("decision_ms");return TickResult::working;
            }
            break;
        }
        case Kind::compose:
            if(p.ret&&*p.ret!=1){
                (void)close(io.finish,c::RequestPhase::rejected,"server compose rejected ret="+std::to_string(*p.ret));
                compose_off_="server từ chối ghép Huyền Tinh";block(compose_off_);
                pending_.reset();settle();next_=now+ms("decision_ms");return TickResult::working;
            }
            // Server xóa đá rồi mới trả lời; còn thấy viên nào trong túi thì chưa coi là xong, để không đem chính viên đó đi ghép lại.
            proof=p.ret&&std::none_of(p.dbs.begin(),p.dbs.end(),[&](auto db){return find(rows,db);});
            if(proof){
                evidence="server compose stones="+std::to_string(p.dbs.size())+";money="+std::to_string(p.gain);
                std::cout<<"main-outfit=COMPOSED stones="<<p.dbs.size()<<" money="<<p.gain<<"\n"<<std::flush;
            }
            break;
        case Kind::enhance:
            if(p.ret&&*p.ret==-1){
                (void)close(io.finish,c::RequestPhase::rejected,"server enhance rejected ret=-1");
                enhance_off_="server từ chối cường hóa (ret -1)";block(enhance_off_);
                pending_.reset();settle();next_=now+ms("decision_ms");return TickResult::working;
            }
            proof=p.ret.has_value();
            if(proof){
                evidence="server enhance db="+std::to_string(p.db)+";ret="+std::to_string(*p.ret);
                std::cout<<"main-outfit=ENHANCED db="<<p.db<<" result="<<(*p.ret==1?"success":"fail")<<"\n"<<std::flush;
            }
            break;
        }
        if(!proof){
            if(now<p.request.deadline_monotonic_ms)return TickResult::working;
            (void)close(io.finish,c::RequestPhase::indeterminate,"server postcondition timed out; no replay");
            if(p.db&&(p.kind==Kind::enhance||!find(rows,p.db)||++tries_[p.db]>=key("outfit_try_max")))skip_.insert(p.db);
            if((p.kind==Kind::open||p.kind==Kind::select)&&job_)skip_npc_.insert(job_->npc);
            if(p.kind==Kind::exchange)exchange_off_="exchange not confirmed by server";
            if(p.kind==Kind::compose){compose_off_="compose not confirmed by server";block(compose_off_);}
            else if(p.kind==Kind::enhance){enhance_off_="enhance not confirmed by server";block(enhance_off_);}
            else block("server did not confirm "+std::string(p.kind==Kind::equip?"equip":p.kind==Kind::unequip?"unequip":
                                                              p.kind==Kind::sell?"sale":p.kind==Kind::exchange?"exchange":"dialog"));
            pending_.reset();settle();next_=now+ms("decision_ms");return TickResult::working;
        }
        if(!io.finish({p.request,c::RequestPhase::confirmed,true,true},view.session,evidence+";config="+data_->source_sha(),false)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        const bool terminal=p.kind==Kind::equip||p.kind==Kind::unequip||p.kind==Kind::enhance||p.kind==Kind::exchange||p.kind==Kind::compose;
        tries_.erase(p.db);
        pending_.reset();last_block_.clear();next_=now+ms("decision_ms");
        if(terminal)settle();
        return TickResult::working;
    }
public:
    GearOutfitter(std::shared_ptr<const c::GameData> data,OutfitterPorts ports)
        :mover_(ports.mover),buyer_(ports.buyer),data_(std::move(data)){
        if(!data_)fail("outfitter requires loaded game data");
    }
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> config)override{
        config_=std::move(config);cached_valid_=false;weapon_offer_.clear();gear_memo_.clear();repute_memo_={};
        probe_valid_=false;
    }
    // Thiếu thức ăn, bình (luật tiền), nhiệm vụ săn, quái quá sức (dịp weak): bộ não điền mỗi nhịp.
    void set_signals(const OutfitSignals& signals)override{
        if(signals.supplies_short!=signals_.supplies_short||signals.appointment!=signals_.appointment||signals.craft_silver!=signals_.craft_silver)cached_valid_=probe_valid_=false;
        signals_=signals;
    }
    [[nodiscard]] bool wants_turn(const GameIo& io)const override{
        if(failed_||!config_)return false;
        notice(io);
        if(pending_||moving_||buying_||job_)return true;
        if(gate_&&gate_has("points")&&signals_.points_pending)return true;
        return cached_plan(io).has_value();
    }
    [[nodiscard]] bool maxed(const GameIo& io)const override{
        if(failed_)return true;   // không nâng được gì nữa trong phiên
        if(!config_||!io.view.fresh_for(io.view.session))return false;
        notice(io);
        if(pending_||moving_||buying_||job_)return false;
        if(window_||gate_)(void)cached_plan(io);   // hết việc thì tự đóng lượt
        return !window_&&!gate_&&!can_upgrade(io);
    }
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        rebind(io);
        notice(io);
        // Cổng sẵn sàng: còn điểm Builder sẽ cộng thì giữ lượt, chưa làm gì (Builder đứng trước Outfitter mỗi nhịp).
        if(!pending_&&!buying_&&!moving_&&!job_&&gate_&&gate_has("points")&&signals_.points_pending){
            block("ready gate: chờ cộng hết điểm tiềm năng, kỹ năng");return TickResult::working;
        }
        if(pending_)return tick_pending(io);
        if(buying_)return drive_buyer(io);
        if(moving_)return drive_mover(io);
        if(!io.view.fresh_for(io.view.session))return job_?TickResult::working:TickResult::idle;
        const auto now=io.now_ms;
        if(now<next_)return job_||(continuing_&&cached_plan(io))?TickResult::working:TickResult::idle;
        continuing_=false;
        next_=now+ms("decision_ms");
        if(!job_){
            cached_valid_=false;
            job_=cached_plan(io);
            if(!job_){reason_.clear();return TickResult::idle;}
        }
        if(!io.budget.can_dispatch(io.view)||!io.start||!io.finish){block("authority/policy unavailable");return TickResult::working;}
        if(job_->kind!=Job::Kind::buy&&!guard_.ready(now)){block("waiting for post-login bag rewrite before click");return TickResult::working;}
        return step(io);
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const int cmd=frame.command;
        guard_.observe(cmd,ev,io.now_ms);
        dialogs_.observe(cmd,ev,io);
        if(config_)notice(io);
        track_quests(cmd,ev);
        if(cmd==237||cmd==130||cmd==131||cmd==174)cached_valid_=false;
        if((cmd==237||cmd==130||cmd==131||cmd==174)&&io.view.server_state)note_expired(*io.view.server_state);
        if(!pending_||!c::same_authority(pending_->request.session,io.view.session))return;
        if(cmd==50032&&io.view.server_state&&!io.view.server_state->shop.tab().empty())pending_->tab=true;
        if((cmd==50047&&pending_->kind==Kind::enhance)||(cmd==50048&&pending_->kind==Kind::compose)){
            std::string text(frame.body.begin(),frame.body.end());
            try{pending_->ret=std::stoi(text);}catch(const std::exception&){}
        }
    }
    void interrupted(const c::FinishIntent& finish)override{
        bound_={};
        // Mất kết nối đóng lượt mua đang mở; phiên mới là dịp login.
        window_=false;weak_window_=false;
        // Mover còn chặng dở (cổng chờ đăng nhập lại) chỉ đối chiếu khi được tick ở phiên mới, như MainQuest giữ moving_:
        // giữ lượt đi và việc đang làm, nếu không Mover bận mãi và mọi con khác đứng chờ.
        if(!pending_&&moving_&&mover_.status().busy)return;
        moving_=false;
        if(pending_){(void)close(finish,c::RequestPhase::indeterminate,"connection lost; no replay");pending_.reset();}
        forget();
    }
    [[nodiscard]] CapabilityStatus status()const override{return {bool(pending_)||moving_||buying_,reason_};}
};
} // namespace

std::unique_ptr<Outfitter> make_outfitter(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                          OutfitterPorts ports){
    return std::make_unique<GearOutfitter>(std::move(data),ports);
}
} // namespace ktmbot::gameplay::economy
