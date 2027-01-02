// File lắp ráp của gameplay (architecture §8 quy tắc 8): dựng các module con qua contract của chúng,
// nối bằng giao diện trong ports.hpp, và cài make_brain. Bộ não: sống sót trước, rồi nhặt đồ,
// rồi tổ đội, gia tộc (B6), rồi đi theo đội trưởng (B6) thay cho Outfitter và hoạt động khi đang theo, không thì
// Outfitter (B4) khi có việc và hoạt động không bận, rồi hoạt động đứng đầu danh sách đang bật và sẵn sàng (chọn
// lại sau mỗi activity_check_ms của config hành vi).
#include "brain_impl.hpp"
#include "judge.hpp"
#include "town.hpp"
#include "activities/contract/activities.hpp"
#include "activities/contract/gifts.hpp"
#include "build/contract/build.hpp"
#include "combat/contract/combat.hpp"
#include "combat/contract/duel.hpp"
#include "economy/contract/economy.hpp"
#include "loot/contract/loot.hpp"
#include "mount/contract/mount.hpp"
#include "movement/contract/movement.hpp"
#include "quest/contract/quest.hpp"
#include "social/contract/social.hpp"
#include "survival/contract/survival.hpp"
#include "../../libs/gametypes/src/contract/activity.hpp"
#include <ktmcore/gameplay/combat_state.hpp>
#include <ktmcore/gameplay/motion.hpp>
#include <algorithm>
#include <array>
#include <iostream>
#include <memory>
#include <utility>
#include <variant>

namespace ktmbot::gameplay {
namespace brain_detail {

// Danh sách hoạt động đang bật, xếp theo activity_order rồi tới hoạt động không được nhắc (theo danh mục trong
// activity.hpp). Một hoạt động bật khi code chơi được (Activity::implemented) và khóa công tắc activity_<id> của schema
// là true; hoạt động chưa có công tắc trong schema thì chưa bật được.
std::vector<std::string> ranked_activities(const contracts::BehaviorConfig& config){
    std::vector<std::string> order=config.list("activity_order");
    for(const auto& a:contracts::activities)
        if(std::find(order.begin(),order.end(),a.id)==order.end())order.emplace_back(a.id);
    std::vector<std::string> out;
    for(auto& id:order){
        const auto known=std::find_if(contracts::activities.begin(),contracts::activities.end(),
            [&](const auto& a){return a.id==id;});
        if(known==contracts::activities.end()||!known->implemented)continue;
        const auto* toggle=config.schema().find("activity_"+id);
        if(toggle&&toggle->type==contracts::BehaviorType::boolean&&config.flag(toggle->key))out.push_back(std::move(id));
    }
    return out;
}

namespace {
// Nhịp click vật phẩm dùng chung của quest và survival (MainQuest::item_click_ready/note_item_click của đường cũ):
// khoảng cách = khóa item_click_ms của config hành vi, và chờ 500 ms sau khi server ghi lại cả túi (237; đồng bộ gói
// tin, ở lại code theo config/README.md mục "Ranh giới"). Chưa có config thì không click.
// Trạng thái khống chế của chính nhân vật (45021), như client giữ: luật "có thao tác được không" là của ktmcore
// (Conditions::action_allowed), khớp IsCanDoLogic của server (GameObject_FightProperties.cs:242-254: thọ thương, choáng, đóng
// băng, tê liệt, hỗn loạn, kéo, đẩy lui, phù không). Lúc đó server bỏ im lặng lệnh dùng vật phẩm (ItemManager.cs:2827, dòng
// thông báo đã bị comment) và mặc đồ (KT_TCPHandler_Equip.cs:532); đòn đánh thì trả ack 12 cho Hunter.
class OwnControl {
    ktmcore::gameplay::Conditions states_;
    ktmcore::gameplay::Motion motion_;
    std::uint64_t at_=0;
public:
    void tick(std::uint64_t now){
        if(at_&&now>at_)states_.advance(double(now-at_)/1000);
        at_=now;
    }
    void observe(int command,const ktmcore::session::WorldEvent& event,std::uint64_t now){
        using Cue=ktmcore::session::CombatUpdate;
        if(command!=45021||!event.combat.steering||event.combat.steering->actor!=Cue::Actor::local)return;
        int state=-1,op=0;double seconds=0;   // op: 0 xóa, 1 thêm (bỏ trống là 0)
        for(const auto& [tag,value]:event.combat.steering->fields){
            const auto* n=std::get_if<std::int64_t>(&value.data);
            if(tag==2&&n)state=int(*n);
            else if(tag==4&&n)op=int(*n);
            else if(tag==3){if(const auto* f=std::get_if<double>(&value.data))seconds=*f;else if(n)seconds=double(*n);}
        }
        tick(now);
        (void)states_.change(state,op,seconds,{},{},motion_);
    }
    [[nodiscard]] bool can_act()const{return states_.action_allowed();}
};

class SharedClicks final : public ClickClock {
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::uint64_t at_=0,not_before_=0,rewritten_at_=0;
    bool rewritten_=false;
    OwnControl control_;
    static constexpr std::uint64_t bag_rewrite_click_lock_ms=500;
    [[nodiscard]] std::uint64_t gap()const{return std::uint64_t(config_->integer("item_click_ms"));}
public:
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config){config_=std::move(config);}
    [[nodiscard]] bool ready(std::uint64_t now)const override{
        if(!config_)return false;
        if(!control_.can_act())return false;   // đang bị khống chế: server bỏ gói mà không báo (KiemTheMobile#283)
        if(rewritten_&&(now<rewritten_at_||now-rewritten_at_<bag_rewrite_click_lock_ms))return false;
        return now&&now>=at_&&now>=not_before_&&now<=UINT64_MAX-gap();
    }
    void note(std::uint64_t now)override{
        if(!config_)return;
        const auto g=gap();
        if(!now||now<at_||now>UINT64_MAX-g)return;
        at_=now;not_before_=std::max(not_before_,now+g);
    }
    void bag_rewritten(std::uint64_t now){rewritten_=true;rewritten_at_=now;}
    // Server giữ MỘT mốc click cho cả hội thoại và vật phẩm (KPlayer.LastClickDialog): trả lời hội thoại NPC
    // (50006, KT_TCPHandler_NPCAndItem.cs:345-350), hội thoại vật phẩm (50031, :505-510) và dùng vật phẩm (160, :660-668)
    // và sắp xếp túi (237, ProcessSpriteResetBagCmd) đều ghi mốc đó, và gói đến sớm hơn DialogClickDelay/ItemClickDelay (500 ms, KTGlobal.cs:300, 305) bị bỏ im lặng.
    // Ca 175 ngày 24/12/2026: nhận nhiệm vụ 137 (50006) rồi ăn 128 (160) sau 418 ms, server bỏ gói ăn, ý định
    // b4.food.use hết hạn và bot bị khóa. Vì vậy mọi gói đã gửi trong các loại này đều ghi nhịp chung.
    void sent(int command,std::uint64_t now){if(command==50006||command==50031||command==160||command==237){just_sent_=true;hold(now);}}
    // Đầu mỗi nhịp: gói gửi ở nhịp trước chắc chắn đã rời máy trước lúc này (xem GoodsGap::tick).
    void tick(std::uint64_t now){control_.tick(now);if(std::exchange(just_sent_,false))hold(now);}
    void session_bound(){rewritten_=false;rewritten_at_=0;control_={};}
    void observe(int command,const ktmcore::session::WorldEvent& event,std::uint64_t now){control_.observe(command,event,now);}
    [[nodiscard]] bool can_act()const{return control_.can_act();}
private:
    bool just_sent_=false;
    static constexpr std::uint64_t link_slack_ms=100;   // như dialog_gap_ms 600 của Mover cho cùng mốc 500 ms
    void hold(std::uint64_t now){if(config_)not_before_=std::max(not_before_,now+gap()+link_slack_ms);note(now);}
};

// Server chặn thao tác túi đồ dồn dập bằng một mốc chung (KPlayer.LastPickUpDropItemTicks): nhặt đồ (150) cần cách
// 700 ms (KT_TCPHandler_NPCAndItem.cs:1099-1106), sửa túi/mặc đồ (131) 1000 ms (:818-824, gửi "Thao tác quá nhanh!"),
// bán cho NPC (129) 500 ms (KT_TCPHandler_Shop.cs:322-329); cả ba đều ghi mốc đó, gói đến sớm bị bỏ.
// Ca 175 ngày 24/12/2026 (ktta9a584c): nhặt đồ rồi 784 ms sau mặc đồ, server bỏ gói 131, ý định economy.equip hết
// hạn, bot bị khóa. Đây là luật dây của server (như khóa 500 ms sau gói 237), không phải hành vi chỉnh được.
// Server đo lúc nó xử lý, bot chỉ biết giờ đầu nhịp (KiemTheMobile#277): gói trước rời máy muộn vì nhịp đó còn ghi kho (mặc
// cách 0,966 giây), hoặc tới server chậm hơn gói sau (nhặt rồi mặc cách 1,007 giây vẫn bị bỏ). Nên mốc lấy từ đầu nhịp KẾ TIẾP
// và cộng slack_ms. Server trả lời lệnh nhặt đó sau 117 ms; 300 ms chừa hơn hai lần như vậy.
class GoodsGap {
    std::uint64_t at_=0;bool seen_=false,just_sent_=false;
public:
    static constexpr std::uint64_t pickup_ms=700,modify_ms=1000,slack_ms=300;
    void sent(int command,std::uint64_t now){if(command==129||command==131||command==150){at_=now;seen_=just_sent_=true;}}
    // Đầu mỗi nhịp: gói gửi ở nhịp trước chắc chắn đã rời máy trước lúc này.
    void tick(std::uint64_t now){if(std::exchange(just_sent_,false))at_=now;}
    [[nodiscard]] bool ready(std::uint64_t now,std::uint64_t gap)const{return !seen_||now>=at_+gap+slack_ms;}
    void session_bound(){seen_=just_sent_=false;at_=0;}
};

// Buyer mà Sống sót thấy. Đang đi hạ trùm cùng đội mà còn no hoặc còn món để ăn thì từ chối mua dự trữ: bot rời đội giữa trận để chạy qua mấy
// map mua thêm thì đội thiếu người (KiemTheMobile#318, chuyến 13:50 ngày 28/12/2026). Sống sót xử lý như mọi lần Buyer từ chối: ăn món đang có,
// supply_retry_ms sau hỏi lại. Lần mua đã nhận trước khi vào đội thì vẫn làm nốt. Bộ não nuôi Buyer thật (all()), ở đây chỉ chuyển lời.
class SupplyBuyer final : public Buyer {
    Buyer& buyer_;
    bool refused_=false;
public:
    bool hold=false;                              // bộ não đặt trước mỗi nhịp của Sống sót
    explicit SupplyBuyer(Buyer& buyer):buyer_(buyer){}
    bool buy(const PurchaseGoal& goal)override{refused_=hold;return !hold&&buyer_.buy(goal);}
    [[nodiscard]] int count_in_bag(int item)const override{return buyer_.count_in_bag(item);}
    TickResult tick(GameIo& io)override{return buyer_.tick(io);}
    void observe(const ktmcore::serialization::Frame&,const ktmcore::session::WorldEvent&,const GameIo&)override{}
    void interrupted(const contracts::FinishIntent&)override{}
    [[nodiscard]] CapabilityStatus status()const override{
        return refused_?CapabilityStatus{false,"đang đi cùng đội, chưa đi mua"}:buyer_.status();
    }
};

// Looter mà Tống Kim thấy (KiemTheMobile#466): bộ não không tự cho nó lượt trong trận. Lần nhặt mới phải chờ GoodsGap như ngoài trận; đang đi hay đang
// chờ server thì nuôi tiếp ở mọi nhịp. Gói server và mất kết nối vẫn do bộ não chuyển cho Looter thật.
class BattleLooter final : public Looter {
    Looter& looter_;const GoodsGap& goods_;bool engaged_=false;
public:
    // Tống Kim đang nhặt dở: nó tự nuôi, bộ não đừng chen.
    [[nodiscard]] bool engaged()const{return engaged_&&(looter_.status().busy||looter_.has_pending_drop());}
    BattleLooter(Looter& looter,const GoodsGap& goods):looter_(looter),goods_(goods){}
    [[nodiscard]] bool has_pending_drop()const override{return looter_.has_pending_drop();}
    [[nodiscard]] int dropped(int item)const override{return looter_.dropped(item);}
    [[nodiscard]] std::vector<GroundDrop> ours(const GameIo& io)const override{return looter_.ours(io);}
    bool take(std::int64_t id)override{return engaged_=looter_.take(id);}
    void stop_take()override{looter_.stop_take();}
    TickResult tick(GameIo& io)override{
        if(!looter_.status().busy&&!goods_.ready(io.now_ms,GoodsGap::pickup_ms))return TickResult::working;
        return looter_.tick(io);
    }
    void observe(const ktmcore::serialization::Frame&,const ktmcore::session::WorldEvent&,const GameIo&)override{}
    void interrupted(const contracts::FinishIntent&)override{}
    [[nodiscard]] CapabilityStatus status()const override{return looter_.status();}
};

class FailedBrain final : public contracts::Brain {
    std::string reason_;
public:
    explicit FailedBrain(std::string reason):reason_(std::move(reason)){std::cout<<"main-quest=FAIL reason="<<reason_<<"\n"<<std::flush;}
    TickResult tick(GameIo&)override{return TickResult::failed;}
    void observe(const ktmcore::serialization::Frame&,const ktmcore::session::WorldEvent&,const GameIo&)override{}
    void interrupted(const contracts::FinishIntent&)override{}
    [[nodiscard]] CapabilityStatus status()const override{return {false,reason_};}
    [[nodiscard]] std::string activity()const override{return {};}
    [[nodiscard]] bool scene_pulse_allowed()const override{return false;}
    [[nodiscard]] bool role_loaded(const GameIo&)override{return false;}
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{return {};}
    [[nodiscard]] bool region_entered(const GameIo&)override{return false;}
    void socket_closed(const contracts::SessionIdentity&,std::uint64_t,const contracts::FinishIntent&)override{}
};

class GameBrain final : public contracts::Brain {
    SharedClicks clicks_;
    GoodsGap goods_;
    std::optional<contracts::OpenIntent> open_;   // ý định đang mở (nhật ký mỗi lúc nhận một), kèm trạng thái trước khi gửi
    std::uint64_t opened_=0;                      // lúc mở ý định đó
    bool timed_out_=false;                        // con vừa đóng nó vì hết giờ chờ, trong nhịp này
    std::unique_ptr<Rider> rider_;
    std::unique_ptr<Mover> mover_;
    std::unique_ptr<Buyer> buyer_;
    std::unique_ptr<SupplyBuyer> supply_buyer_;   // buyer_ nhìn từ Sống sót
    std::unique_ptr<Hunter> hunter_;
    std::unique_ptr<Duelist> duelist_;   // con duy nhất đánh được người, Tống Kim và Thi đấu môn phái dùng chung (KiemTheMobile#390, #391)
    std::unique_ptr<Builder> builder_;
    std::unique_ptr<Survival> survival_;
    std::unique_ptr<Looter> looter_;
    std::unique_ptr<BattleLooter> battle_looter_;   // looter_ nhìn từ Tống Kim
    std::unique_ptr<Outfitter> outfitter_;
    std::unique_ptr<Crafter> crafter_;
    std::unique_ptr<Gatherer> gatherer_;   // contract hái vật: quest giao việc và tick, bộ não không tick
    std::unique_ptr<Squad> squad_;         // đội tự lập: Hải Tặc giao việc và tick, bộ não không tick
    std::unique_ptr<Squad> main_squad_;    // như trên, của chính tuyến (KiemTheMobile#318)
    std::unique_ptr<Activity> main_quest_;
    std::unique_ptr<Activity> army_;
    std::unique_ptr<Activity> pirate_;
    std::unique_ptr<Squad> xoyo_squad_;    // như trên, của Tiêu Dao Cốc (KiemTheMobile#387)
    std::unique_ptr<Activity> xoyo_;
    std::unique_ptr<Squad> mi_jing_squad_; // như trên, của Bí Cảnh (KiemTheMobile#392)
    std::unique_ptr<Activity> mi_jing_;
    std::unique_ptr<Squad> bai_hu_squad_;  // như trên, của Bạch Hổ Đường (KiemTheMobile#394)
    std::unique_ptr<Activity> bai_hu_;
    std::unique_ptr<Activity> you_long_;      // Du Long Các (KiemTheMobile#389)
    std::unique_ptr<Activity> song_jin_;
    std::unique_ptr<Activity> faction_battle_;
    std::unique_ptr<Activity> lantern_;       // Đoán hoa đăng (KiemTheMobile#393)
    std::unique_ptr<Activity> firm_;          // Thương Hội (KiemTheMobile#388)
    std::unique_ptr<HelpDesk> desk_;          // nghe và nói chat nhờ giúp, Thương Hội và help_ dùng chung (KiemTheMobile#468)
    std::unique_ptr<Squad> firm_squad_,help_squad_;
    std::unique_ptr<Activity> help_;          // đi giúp người khác: xếp sau ranked_, trước train_
    std::unique_ptr<Activity> emperor_tomb_;  // Tần Lăng (KiemTheMobile#397)
    std::unique_ptr<Squad> family_squad_;     // Squad riêng của Vượt ải gia tộc (KiemTheMobile#395)
    std::unique_ptr<Activity> family_fuben_;
    std::unique_ptr<Squad> camp_squad_;       // Squad riêng của Quân doanh (KiemTheMobile#396)
    std::unique_ptr<Activity> military_camp_;
    std::unique_ptr<Activity> guild_war_;     // Tranh đoạt lãnh thổ (KiemTheMobile#398)
    std::unique_ptr<Activity> dojo_;          // Thiên Võ Đường (KiemTheMobile#517): không vào ranked_, trial() cho nó lượt
    std::unique_ptr<Activity> train_;      // farm khi hết việc: luôn xếp sau mọi hoạt động của ranked_
    std::unique_ptr<Capability> party_;
    std::unique_ptr<social::Follower> follower_;
    std::unique_ptr<Capability> clan_;
    std::unique_ptr<Capability> gifts_;    // quà hằng ngày (KiemTheMobile#386): việc nền, không phải hoạt động
    std::shared_ptr<const contracts::GameData> data_;
    std::vector<survival::Consumable> foods_;     // mọi món ăn có hiệu ứng trong GameData
    Children children_;
    // Người điều khiển bot (KiemTheMobile#294; AGENTS.md, mục cùng tên).
    bool yielding_=false,cutting_=false;          // đang nhường; đang tự cắt ý định ngồi trước hạn
    std::optional<std::map<std::string,std::string>> handed_;   // trí nhớ lúc bắt đầu nhường, giữ tới nhịp chơi kế tiếp
    unsigned turns_=0;                            // số lần người đã trả nhân vật trong phiên
    // World giữ danh sách nhiệm vụ của lúc vào game (thẻ 26, 61), các con tự cộng dồn 125/139/156. Bộ não giữ lại các gói đó để
    // con dựng lại giữa phiên thấy đúng danh sách hiện tại. Mỗi nhiệm vụ chỉ giữ tiến độ mới nhất.
    using Task=decltype(ktmcore::session::WorldEvent::task);
    std::vector<std::pair<int,Task>> tasks_;
    std::vector<ktmcore::serialization::Frame> event_states_;   // các gói 50063 gần nhất
    bool bag_reloaded_=false;                     // server đã ghi lại cả túi (237) trong phiên này
    bool follow_logged_=false;
    std::optional<contracts::RegionEntry> carried_;   // server đang đưa bot đi trong lượt Tiêu Dao Cốc, Du Long Các, không phải Mover hay hồi sinh
    int xoyo_wait_=0;                             // khu chờ của người đã ngã (XoyoDef::waiting_map), 0 khi server không có
    std::uint64_t carried_until_=0;               // quá lúc này mà server không trả lời 123 thì thôi nhường nhịp
    bool escorting_=false;                        // chính tuyến đã gọi Follower::escort ở nhịp trước
    std::shared_ptr<const contracts::BehaviorConfig> config_;   // bản hợp lệ mới nhất worker đưa vào
    std::vector<std::string> ranked_;
    std::string activity_;
    bool activity_known_=false;
    std::string invited_;                         // hoạt động có hẹn với đội ở nhịp trước
    std::uint64_t next_activity_=0;
    std::string reason_;
    bool failed_=false;
    bool outfit_turn_=false;   // lượt vừa rồi là của Outfitter và chưa hoạt động nào chen vào
    // Quái quá sức (KiemTheMobile#298; AGENTS.md, mục cùng tên).
    std::vector<int> needs_;                      // TooStrong::count từng hoạt động đang phải dừng, -1 là không
    int power_need_=0;                            // số lớn nhất từng thấy, không giảm
    bool maxed_=false;                            // đã nâng hết cỡ, tính lại mỗi nhịp khi có hoạt động đang dừng
    bool parked_=false,homing_=false;             // hết việc: đã tính chuyện về thành; đang đi
    std::vector<Capability*> all()const{
        return {desk_.get(),rider_.get(),mover_.get(),buyer_.get(),hunter_.get(),duelist_.get(),builder_.get(),survival_.get(),looter_.get(),outfitter_.get(),
                crafter_.get(),gatherer_.get(),squad_.get(),main_squad_.get(),xoyo_squad_.get(),mi_jing_squad_.get(),bai_hu_squad_.get(),family_squad_.get(),camp_squad_.get(),firm_squad_.get(),help_squad_.get(),main_quest_.get(),army_.get(),pirate_.get(),firm_.get(),xoyo_.get(),you_long_.get(),mi_jing_.get(),bai_hu_.get(),song_jin_.get(),faction_battle_.get(),lantern_.get(),emperor_tomb_.get(),family_fuben_.get(),military_camp_.get(),guild_war_.get(),party_.get(),follower_.get(),clan_.get(),
                gifts_.get(),help_.get(),dojo_.get(),train_.get()};   // sau Looter: đếm bình theo số Looter vừa cộng
    }
    // Mọi hoạt động bộ não chọn được. Thêm hoạt động mới thì thêm vào đây và all().
    std::array<Activity*,18> every_activity()const{return {dojo_.get(),main_quest_.get(),army_.get(),pirate_.get(),firm_.get(),xoyo_.get(),you_long_.get(),mi_jing_.get(),bai_hu_.get(),song_jin_.get(),faction_battle_.get(),lantern_.get(),emperor_tomb_.get(),family_fuben_.get(),military_camp_.get(),guild_war_.get(),help_.get(),train_.get()};}
    // Hoạt động đang ở giữa lượt trong map server đưa vào (Tiêu Dao Cốc, Bí Cảnh, Bạch Hổ Đường, Vượt ải gia tộc, Quân doanh, Du Long Các và Tần Lăng khi đã ở trong): giữ quyền tới hết lượt. nullptr: không có.
    Activity* touring()const{
        for(auto* a:{running(),xoyo_.get(),mi_jing_.get(),bai_hu_.get(),family_fuben_.get(),military_camp_.get()})if(a&&(a==xoyo_.get()||a==mi_jing_.get()||a==bai_hu_.get()||a==family_fuben_.get()||a==military_camp_.get())&&a->status().busy)return a;
        for(auto* a:{you_long_.get(),emperor_tomb_.get()})if(a->focus())return a;
        return nullptr;
    }
    // Ai trả lời lần đưa đi (162) vừa tới. Du Long Các, Tần Lăng: cả lúc đang xin vào, chưa ở trong. Sống sót đang hồi sinh thì 162 là của nó.
    Activity* carrier()const{
        if(faction_battle_->status().busy)return faction_battle_.get();
        if(song_jin_->status().busy)return song_jin_.get();
        if(xoyo_->status().busy)return xoyo_.get();
        if(open_&&open_->request.capability_id=="b1.revive.town")return nullptr;
        if(dojo_->status().busy)return dojo_.get();
        if(auto* a=touring())return a;
        for(auto* a:{you_long_.get(),emperor_tomb_.get()})if(a->status().busy)return a;
        return nullptr;
    }
    bool busy_except(const Capability* skip)const{
        // Train đang đánh nốt một con thì Sống sót, nhặt đồ vẫn chen được: việc chờ server của nó là của Hunter, Mover, Crafter, đã hỏi ở đây.
        // Lượt Tiêu Dao Cốc, Bí Cảnh dài cả chục phút cũng vậy, trừ lúc chính nó đang chờ server trả lời (NPC, đổi map).
        const auto asking=[&](const Activity* a){return open_&&open_->request.capability_id.starts_with(a->id()+".");};
        // Du Long Các, Tần Lăng: như vậy khi đã ở trong; đang đi tới NPC thì giữ lượt như hoạt động khác.
        const auto dueling=[&](const Capability* c){for(const auto* a:{you_long_.get(),emperor_tomb_.get()})if(c==a)return a->focus()&&!asking(a);return false;};
        for(const auto* c:all())if(c!=skip&&c!=train_.get()&&c!=help_.get()&&(c!=dojo_.get()||asking(dojo_.get()))&&(c!=xoyo_.get()||asking(xoyo_.get()))&&(c!=mi_jing_.get()||asking(mi_jing_.get()))&&(c!=bai_hu_.get()||asking(bai_hu_.get()))&&(c!=family_fuben_.get()||asking(family_fuben_.get()))&&(c!=military_camp_.get()||asking(military_camp_.get()))&&(c!=song_jin_.get()||asking(song_jin_.get()))&&(c!=guild_war_.get()||asking(guild_war_.get()))&&(c!=faction_battle_.get()||asking(faction_battle_.get()))&&!dueling(c)&&c->status().busy)return true;
        return false;
    }
    TickResult failed(const Capability& child){
        failed_=true;reason_=child.status().reason;return TickResult::failed;
    }
public:
    // Module con chỉ nhận GameData và cổng; mọi khóa hành vi tới qua set_behavior_config trước nhịp đầu.
    GameBrain(const BrainConfig&,std::shared_ptr<const contracts::GameData> data,const Children& children)
        :data_(std::move(data)),children_(children){
        if(data_)if(const auto valley=data_->xoyo())xoyo_wait_=valley->waiting_map;
        if(data_){foods_=survival::consumables(*data_);std::erase_if(foods_,[](const auto& c){return !c.food||c.buff<=0;});}
        build(nullptr);
    }
private:
    // Dựng mọi con. previous: Sống sót đang chạy mà bản mới thay (người điều khiển vừa trả nhân vật).
    void build(const Survival* previous){
        const auto& data=data_;const auto& children=children_;
        // Rider hỏi Hunter và trạng thái khống chế lúc cần, nên dựng trước Mover và Hunter.
        rider_=mount::make_rider(data,{[this](const GameIo& io){return hunter_->needs_foot(io);},
                                       [this]{return clicks_.can_act();}});
        mover_=movement::make_mover(data,{rider_.get()});
        buyer_=economy::make_buyer(data,{*mover_});
        supply_buyer_=std::make_unique<SupplyBuyer>(*buyer_);
        hunter_=combat::make_hunter(data,{*mover_,rider_.get()});
        duelist_=children.duelist?children.duelist(data,*mover_,rider_.get()):combat::make_duelist(data,{*mover_,rider_.get()});
        if(!duelist_)throw std::runtime_error("duelist unavailable");
        // pick để trống: Builder dùng nguồn ngẫu nhiên của hệ thống.
        builder_=build::make_builder(data,{*mover_,&clicks_,{}});
        survival_=survival::make_survival(data,{*mover_,*supply_buyer_,clicks_,rider_.get()},previous);
        looter_=loot::make_looter({*mover_,data});
        battle_looter_=std::make_unique<BattleLooter>(*looter_,goods_);
        outfitter_=children.outfitter(data,*mover_,*buyer_,&clicks_);
        crafter_=children.crafter(data,*buyer_,&clicks_);
        if(!outfitter_||!crafter_)throw std::runtime_error("outfitter or crafter unavailable");
        gatherer_=loot::make_gatherer({*mover_,data});
        main_squad_=children.main_squad?children.main_squad(data):social::make_squad(data);
        if(!main_squad_)throw std::runtime_error("main squad unavailable");
        const quest::Ports main{*mover_,*hunter_,*buyer_,*builder_,clicks_,crafter_.get(),gatherer_.get(),main_squad_.get(),
                                [this](GameIo& io){escorting_=true;return follower_->escort(io);}};   // follower_ dựng sau
        main_quest_=children.main_quest?children.main_quest(data,main):quest::make_main_quest(data,main);
        if(!main_quest_)throw std::runtime_error("main quest activity unavailable");
        if(children.army)army_=children.army(data,{*mover_,*hunter_,*buyer_,*builder_,clicks_,crafter_.get()});
        if(!army_)throw std::runtime_error("army activity unavailable");
        squad_=children.squad?children.squad(data):social::make_squad(data);
        if(!squad_)throw std::runtime_error("squad unavailable");
        const quest::Ports pirate{*mover_,*hunter_,*buyer_,*builder_,clicks_,crafter_.get(),nullptr,squad_.get(),{}};
        pirate_=children.pirate?children.pirate(data,pirate):quest::make_pirate(data,pirate);
        if(!pirate_)throw std::runtime_error("pirate activity unavailable");
        desk_=children.desk?children.desk(data):social::make_help_desk(data);
        firm_squad_=children.firm_squad?children.firm_squad(data):social::make_squad(data);
        help_squad_=children.help_squad?children.help_squad(data):social::make_squad(data);
        if(!desk_||!firm_squad_||!help_squad_)throw std::runtime_error("help desk or squad unavailable");
        activities::HelpPorts aid{*mover_,*hunter_,*help_squad_,*desk_,[this](const GameIo& io,int map){return hops_to(io,map);}};
        help_=children.help?children.help(data,std::move(aid)):activities::make_help(data,std::move(aid));
        if(!help_)throw std::runtime_error("help activity unavailable");
        quest::Ports firm{*mover_,*hunter_,*buyer_,*builder_,clicks_,crafter_.get(),gatherer_.get(),firm_squad_.get(),{}};
        firm.desk=desk_.get();
        firm.source=[this](int item,const GameIo& io){return source_of(item,io);};
        firm.battle=[this](const contracts::QuestDef& quest,const GameIo& io){return battle_for(quest,io);};
        firm_=children.firm?children.firm(data,firm):quest::make_firm(data,firm);
        if(!firm_)throw std::runtime_error("firm activity unavailable");
        xoyo_squad_=children.xoyo_squad?children.xoyo_squad(data):social::make_squad(data);
        if(!xoyo_squad_)throw std::runtime_error("xoyo squad unavailable");
        const activities::XoyoPorts valley{*mover_,*hunter_,*xoyo_squad_};
        xoyo_=children.xoyo?children.xoyo(data,valley):activities::make_xoyo(data,valley);
        if(!xoyo_)throw std::runtime_error("xoyo activity unavailable");
        mi_jing_squad_=children.mi_jing_squad?children.mi_jing_squad(data):social::make_squad(data);
        if(!mi_jing_squad_)throw std::runtime_error("mi_jing squad unavailable");
        const activities::MiJingPorts realm{*mover_,*hunter_,*mi_jing_squad_,*buyer_};
        mi_jing_=children.mi_jing?children.mi_jing(data,realm):activities::make_mi_jing(data,realm);
        if(!mi_jing_)throw std::runtime_error("mi_jing activity unavailable");
        bai_hu_squad_=children.bai_hu_squad?children.bai_hu_squad(data):social::make_squad(data);
        if(!bai_hu_squad_)throw std::runtime_error("bai_hu_tang squad unavailable");
        const activities::BaiHuPorts hall{*mover_,*hunter_,*bai_hu_squad_};
        bai_hu_=children.bai_hu?children.bai_hu(data,hall):activities::make_bai_hu_tang(data,hall);
        if(!bai_hu_)throw std::runtime_error("bai_hu_tang activity unavailable");
        const activities::YouLongPorts duel{*mover_,*hunter_};
        you_long_=children.you_long?children.you_long(data,duel):activities::make_you_long(data,duel);
        if(!you_long_)throw std::runtime_error("you_long activity unavailable");
        const activities::SongJinPorts battle{*mover_,*duelist_,battle_looter_.get(),firm_->errand()};
        song_jin_=children.song_jin?children.song_jin(data,battle):activities::make_song_jin(data,battle);
        if(!song_jin_)throw std::runtime_error("song jin activity unavailable");
        const activities::FactionBattlePorts arena{*mover_,*duelist_};
        faction_battle_=children.faction_battle?children.faction_battle(data,arena):activities::make_faction_battle(data,arena);
        if(!faction_battle_)throw std::runtime_error("faction battle activity unavailable");
        lantern_=children.lantern?children.lantern(data,{*mover_}):activities::make_lantern(data,{*mover_});
        if(!lantern_)throw std::runtime_error("lantern activity unavailable");
        const activities::EmperorTombPorts tomb{*mover_,*hunter_};
        emperor_tomb_=children.emperor_tomb?children.emperor_tomb(data,tomb):activities::make_emperor_tomb(data,tomb);
        if(!emperor_tomb_)throw std::runtime_error("emperor tomb activity unavailable");
        family_squad_=children.family_squad?children.family_squad(data):social::make_squad(data);
        if(!family_squad_)throw std::runtime_error("family squad unavailable");
        const activities::FamilyFubenPorts clan{*mover_,*hunter_,*family_squad_,*looter_};
        family_fuben_=children.family_fuben?children.family_fuben(data,clan):activities::make_family_fuben(data,clan);
        if(!family_fuben_)throw std::runtime_error("family fuben activity unavailable");
        camp_squad_=children.camp_squad?children.camp_squad(data):social::make_squad(data);
        if(!camp_squad_)throw std::runtime_error("military camp squad unavailable");
        const activities::MilitaryCampPorts camp{*mover_,*hunter_,*camp_squad_};
        military_camp_=children.military_camp?children.military_camp(data,camp):activities::make_military_camp(data,camp);
        if(!military_camp_)throw std::runtime_error("military camp activity unavailable");
        const activities::GuildWarPorts lands{*mover_,*duelist_};
        guild_war_=children.guild_war?children.guild_war(data,lands):activities::make_guild_war(data,lands);
        if(!guild_war_)throw std::runtime_error("guild war activity unavailable");
        const activities::DojoPorts trial{*mover_,*hunter_,*builder_};
        dojo_=children.dojo?children.dojo(data,trial):activities::make_dojo(data,trial);
        if(!dojo_)throw std::runtime_error("dojo activity unavailable");
        const activities::TrainPorts farm{*mover_,*hunter_,*looter_,crafter_.get()};
        train_=children.train?children.train(data,farm):activities::make_train(data,farm);
        if(!train_)throw std::runtime_error("train activity unavailable");
        party_=children.party?children.party(data,{""}):social::make_party(data,{""});
        social::FollowPorts follow{*mover_,[this](int from,contracts::Point here,int to,int level){
            return map_entry(from,here,to,level);}};
        follower_=children.follower?children.follower(data,std::move(follow)):social::make_follower(data,std::move(follow));
        clan_=children.clan?children.clan(data):social::make_clan(data);
        if(!party_||!follower_||!clan_)throw std::runtime_error("social unavailable");
        gifts_=children.gifts?children.gifts():activities::make_gifts(data);
        if(!gifts_)throw std::runtime_error("gifts unavailable");
    }
    void remember_task(int command,const Task& task){
        using Row=std::vector<std::int32_t>;
        const auto progress=[](int cmd,const Task& t)->const Row*{   // 139 báo tiến độ (không phải đã trả, đã hủy)
            const auto* row=cmd==139&&t?std::get_if<Row>(&*t):nullptr;
            return row&&row->size()==5&&(*row)[2]>=0?row:nullptr;
        };
        if(const auto* now=progress(command,task))
            std::erase_if(tasks_,[&](const auto& old){const auto* row=progress(old.first,old.second);
                return row&&(*row)[0]==(*now)[0]&&(*row)[1]==(*now)[1];});
        tasks_.emplace_back(command,task);
    }
    // Ý định, kết quả và gói của mọi con đi qua đây: bộ não biết ý định nào đang mở, nhịp click và túi đồ chung thấy mọi gói
    // (xem SharedClicks::sent). Các con dựng lại sau khi người trả nhân vật đếm mã từ đầu, nên mã có thêm số lần trả: kho không
    // nhận hai ý định trùng mã.
    class Hooks {
        GameBrain& brain_;
        const GameIo& outer_;
        contracts::StartIntent start_;contracts::FinishIntent finish_;contracts::Send send_;
        [[nodiscard]] contracts::ProtocolRequest named(contracts::ProtocolRequest request)const{
            if(brain_.turns_)request.intent_id+="-c"+std::to_string(brain_.turns_);
            return request;
        }
        bool start(const contracts::ProtocolRequest& asked,const std::string& before){
            if(brain_.yielding_)throw contracts::StoreBusy("đang nhường người điều khiển");
            const auto request=named(asked);
            if(!outer_.start(request,before))return false;
            brain_.open_.emplace();brain_.open_->request=request;brain_.open_->before_state=before;
            brain_.opened_=outer_.now_ms;brain_.timed_out_=false;
            return true;
        }
        bool send(int command,std::span<const std::uint8_t> body){
            const bool ok=outer_.send&&outer_.send(command,body);
            if(ok){brain_.clicks_.sent(command,outer_.now_ms);brain_.goods_.sent(command,outer_.now_ms);}
            return ok;
        }
    public:
        GameIo io;
        Hooks(GameBrain& brain,const GameIo& outer):brain_(brain),outer_(outer),
            io{outer.view,outer.budget,outer.receiver,outer.schema,outer.now_ms,start_,finish_,send_,outer.trace}{
            // để trống như của worker: các con hỏi !io.start
            if(outer.start)start_=[this](const contracts::ProtocolRequest& r,const std::string& before){return start(r,before);};
            if(outer.finish)finish_=[this](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& current,
                    const std::string& receipt,bool reconciled){
                return brain_.close(outer_.finish,outer_.now_ms,outcome,current,receipt,reconciled);};
            send_=[this](int command,std::span<const std::uint8_t> body){return send(command,body);};
        }
        Hooks(const Hooks&)=delete;
        Hooks& operator=(const Hooks&)=delete;
        friend class GameBrain;
    };
    bool close(const contracts::FinishIntent& finish,std::uint64_t now,contracts::ProtocolOutcome outcome,
               const contracts::SessionIdentity& current,const std::string& receipt,bool reconciled){
        if(turns_)outcome.request.intent_id+="-c"+std::to_string(turns_);
        if(!finish(outcome,current,receipt,reconciled))return false;
        if(open_&&open_->request.intent_id==outcome.request.intent_id){
            timed_out_=outcome.phase==contracts::RequestPhase::indeterminate&&(cutting_||now>=outcome.request.deadline_monotonic_ms);
            if(!timed_out_)open_.reset();
        }
        return true;
    }
    // Đang nhường: chỉ làm xong ý định đang mở, start chặn mọi ý định mới. Không còn ý định nào mở thì đứng yên.
    TickResult rest(GameIo& io){
        if(!open_)return TickResult::idle;
        if(mover_->walking()){
            mover_->cancel();
            return mover_->tick(io)==TickResult::failed?failed(*mover_):TickResult::working;
        }
        if(open_->request.capability_id=="b1.recover.sit"){
            cutting_=true;survival_->end_rest(io);cutting_=false;
            return TickResult::working;
        }
        const std::array<Capability*,28> owners{rider_.get(),dojo_.get(),gifts_.get(),duelist_.get(),song_jin_.get(),faction_battle_.get(),builder_.get(),survival_.get(),looter_.get(),party_.get(),clan_.get(),follower_.get(),
            outfitter_.get(),main_quest_.get(),army_.get(),pirate_.get(),firm_.get(),xoyo_.get(),you_long_.get(),mi_jing_.get(),bai_hu_.get(),lantern_.get(),emperor_tomb_.get(),family_fuben_.get(),military_camp_.get(),guild_war_.get(),help_.get(),train_.get()};
        for(auto* child:owners){
            if(!open_||timed_out_)break;
            if(!child->status().busy)continue;
            try{if(child->tick(io)==TickResult::failed)return failed(*child);}
            catch(const contracts::StoreBusy&){}   // con vừa định mở việc mới: chưa ghi nhận gì
        }
        return TickResult::working;
    }
public:
    [[nodiscard]] movement::RoutePlan route(int from,contracts::Point here,int to,int level)const{
        const int goals[]={to};
        const movement::RouteRules rules{level,int(config_->integer("route_danger_margin")),config_->flag("route_travel"),
            config_->integer("route_travel_max_price"),{}};
        return movement::plan_route(*data_,from,here,goals,rules);
    }
    // Số lần đổi map từ chỗ đang đứng tới map đó (activities::HelpRoute); nullopt là không có đường.
    [[nodiscard]] std::optional<int> hops_to(const GameIo& io,int map)const{
        if(!data_||!config_||!io.view.server_state)return {};
        const auto& role=io.view.server_state->character.role;
        if(role.number(12)==map)return 0;
        const auto plan=route(int(role.number(12)),{int(role.number(13)),int(role.number(14))},map,int(role.number(5)));
        return plan.legs.empty()?std::nullopt:std::optional(int(plan.legs.size()));
    }
    // Điểm vào map to_map theo đúng luật đường đi của Mover (plan_route, route_* của config hiện tại): nơi đến của
    // chặng cuối. Không có GameData, config hoặc đường thì nullopt.
    [[nodiscard]] std::optional<contracts::Point> map_entry(int from,contracts::Point here,int to,int level)const{
        if(!data_||!config_)return {};
        const auto plan=route(from,here,to,level);
        if(plan.legs.empty())return {};
        return plan.legs.back().arrive;
    }
    [[nodiscard]] bool in_own_team(const GameIo& io)const{return squad_->view(io).in_team||main_squad_->view(io).in_team||xoyo_squad_->view(io).in_team||mi_jing_squad_->view(io).in_team||bai_hu_squad_->view(io).in_team||family_squad_->view(io).in_team||camp_squad_->view(io).in_team||firm_squad_->view(io).in_team||help_squad_->view(io).in_team;}
    // Đang trong giờ hẹn Hải Tặc mà bot tới được, hoặc đang ở đội tự lập: đồng đội chờ có hạn.
    [[nodiscard]] bool appointment(const GameIo& io)const{
        if(in_own_team(io)||std::ranges::any_of(every_activity(),[&](const auto* a){return a->meeting(io);}))return true;
        if(!config_->flag("pirate_party")||std::ranges::find(ranked_,pirate_->id())==ranked_.end())return false;
        return io.now_ms%std::uint64_t(config_->integer("pirate_party_every_ms"))<std::uint64_t(config_->integer("pirate_party_wait_ms"))&&
               pirate_->ready(io);
    }
    // Còn hiệu ứng thức ăn, hoặc trong túi còn món ăn được ở map này.
    [[nodiscard]] bool fed(const GameIo& io)const{
        if(!io.view.fresh_for(io.view.session))return false;
        const auto& role=io.view.server_state->character.role;
        const auto buffs=ktmcore::state::effects(role,36);
        return std::ranges::any_of(foods_,[&](const auto& c){
            return (std::ranges::any_of(buffs,[&](const auto& b){return b.id==c.buff;})||
                (c.min_level<=role.number(5)&&buyer_->count_in_bag(c.item)>0&&survival::usable_here(*data_,int(role.number(12)),c.item)));});
    }
    // Một con tổ đội/gia tộc: chỉ khi nó bận hoặc không con nào khác bận. idle thì nhịp đi tiếp.
    std::optional<TickResult> social_turn(Capability& child,GameIo& io){
        if(!child.status().busy&&busy_except(&child))return {};
        const auto r=child.tick(io);
        if(r==TickResult::failed)return failed(child);
        if(r!=TickResult::idle)return TickResult::working;
        return {};
    }
    // Hoạt động có id đó, nullptr nếu không có.
    Activity* activity_by_id(const std::string& id)const{
        for(auto* a:every_activity())if(a->id()==id)return a;
        return nullptr;
    }
    // Hoạt động đang bật đầu tiên còn cho ra món đó hôm nay (KiemTheMobile#388); rỗng là không có.
    [[nodiscard]] std::string source_of(int item,const GameIo& io)const{
        for(const auto& id:ranked_)if(const auto* a=activity_by_id(id))if(auto name=a->gives(item,io);!name.empty())return name;
        return {};
    }
    // Trận còn đi được để làm nhiệm vụ này, của hoạt động đang bật (KiemTheMobile#466); rỗng là không có.
    [[nodiscard]] std::string battle_for(const contracts::QuestDef& quest,const GameIo& io)const{
        for(const auto& id:ranked_)if(const auto* a=activity_by_id(id))if(auto name=a->battles(quest,io);!name.empty())return name;
        return {};
    }
    [[nodiscard]] int slots_wanted()const{
        int out=0;
        for(const auto& id:ranked_)if(const auto* a=activity_by_id(id))out=std::max(out,a->bag_slots());
        return out;
    }
    // Hoạt động đang bật có hẹn với đội (KiemTheMobile#318), đi trước activity_order; cái đang chạy được giữ. Rỗng: không có hẹn.
    [[nodiscard]] std::string expected(const GameIo& io)const{
        std::string out,open;
        for(const auto& id:ranked_)if(const auto* a=activity_by_id(id);a&&a->unfinished(io)&&open.empty())open=id;
        if(open.empty()&&helpful()&&help_->unfinished(io))open=help_->id();   // đang đi giúp: việc khác chờ, hẹn của mình thì cắt ngang
        for(const auto& id:ranked_)if(const auto* a=activity_by_id(id);a&&a->meeting(io)&&(open.empty()||!a->helping(io))&&(out.empty()||id==activity_))out=id;
        return out.empty()?open:out;
    }
    [[nodiscard]] bool helpful()const{return children_.help_on;}
    // Đang có người giúp mình, hoặc mình đang đi giúp: không bỏ đi mua bán giữa chừng.
    [[nodiscard]] bool among_helpers(const GameIo& io)const{return help_->unfinished(io)||(firm_->unfinished(io)&&activity_==firm_->id());}
    // Nghe lời nhờ lúc đang farm hoặc đứng không: farm vẫn chạy trong lúc đợi lượt trả lời, tới lúc nhận lời xong thì expected() mới đổi việc.
    std::optional<TickResult> listen_for_help(GameIo& io){
        if(!helpful()||help_->unfinished(io))return {};
        const bool resting=(activity_.empty()||activity_==train_->id())&&invited_.empty()&&!homing_&&!appointment(io);
        help_->set_active(resting);
        if(!help_->ready(io))return {};   // đang bận thì chỉ ghi vào nhật ký là có người nhờ
        if(help_->tick(io)==TickResult::failed)return failed(*help_);
        // Vừa nhận lời: dừng nhịp này. Đi luôn thì việc farm đang chờ server trả lời còn giữ nhật ký, bước đi bị từ chối và bot dừng hẳn (KiemTheMobile#468).
        return help_->unfinished(io)?std::optional(TickResult::working):std::nullopt;
    }
    Activity* running()const{return activity_by_id(activity_);}
    // Hết việc thì farm: chỉ khi code đã bật và khóa activity_train bật.
    [[nodiscard]] bool can_train(const GameIo& io)const{
        return children_.train_on&&config_->flag("activity_train")&&train_->ready(io);
    }
    // Hoạt động đang bật, đứng đầu danh sách, phải dừng vì quái quá sức.
    [[nodiscard]] Activity* stuck()const{
        for(const auto& id:ranked_)if(auto* a=activity_by_id(id);a&&a->power_need())return a;
        return nullptr;
    }
    // Gom con quái quá sức của mọi hoạt động; đổi thì chọn lại việc ngay ở nhịp này. true: đang có hoạt động phải dừng.
    bool gather_needs(){
        std::vector<int> now;
        for(const auto* a:every_activity()){
            const auto need=a->power_need();now.push_back(need?need->count:-1);
            power_need_=std::max(power_need_,now.back());
        }
        if(now!=needs_){needs_=std::move(now);next_activity_=0;}
        return std::ranges::any_of(needs_,[](int n){return n>=0;});
    }
    // Tình trạng sức mạnh cho mọi hoạt động, trước khi hỏi ready. maxed chỉ để xét lại con đang dừng nên chỉ tính khi có.
    void share_power(const GameIo& io,bool wanted){
        const bool pending=builder_->points_pending(io),short_now=survival_->supplies_short(io);
        PowerState power;
        power.mark=hunter_->power_mark(io);power.lacking=short_now||pending;power.rate=hunter_->usual_rate();
        power.maxed=maxed_=wanted&&!pending&&!(short_now&&survival_->can_restock(io))&&outfitter_->maxed(io);
        std::vector<const Activity*> ready;
        for(const auto& id:ranked_)if(const auto* a=activity_by_id(id);a&&a->ready(io))ready.push_back(a);   // không kể help: nó không đo sức
        if(can_train(io))ready.push_back(train_.get());
        for(auto* a:every_activity()){
            power.can_measure=std::ranges::any_of(ready,[&](const auto* other){return other!=a;});
            a->set_power(power);
        }
    }
    // Tên quái trong config, bỏ thẻ màu; rỗng khi không có.
    [[nodiscard]] std::string monster_name(int map,int monster)const{
        if(data_)for(const auto& s:data_->spawns(monster))if(map<=0||s.map==map){
            std::string out;bool tag=false;
            for(char ch:s.name){if(ch=='<')tag=true;if(!tag&&ch!='\n'&&ch!='\r')out+=ch;if(ch=='>')tag=false;}
            return out;
        }
        return {};
    }
    // Không việc nào làm được và quái còn lại đều quá sức: về thành một lần rồi đứng đó. nullopt: không phải trường hợp này.
    std::optional<TickResult> wait_in_town(GameIo& io){
        if(homing_){
            if(running())mover_->cancel();   // có việc trở lại
            const auto r=mover_->tick(io);
            if(r==TickResult::failed)return failed(*mover_);
            homing_=r==TickResult::working||mover_->status().busy;   // giữa hai chặng Mover không bận mà vẫn còn đi tiếp
            return TickResult::working;
        }
        if(running()){parked_=false;return {};}
        const auto* a=stuck();
        if(!a||!maxed_||!io.view.fresh_for(io.view.session))return {};
        const auto& role=io.view.server_state->character.role;
        if(role.number(16)<=0||busy_except(nullptr))return {};
        if(parked_)return TickResult::idle;
        parked_=true;
        const auto need=*a->power_need();const auto focus=a->focus();
        std::cout<<"activity=none reason=too-strong task="<<(focus?focus->task:0)<<" monster="<<need.monster<<" map="<<need.map<<"\n"<<std::flush;
        const contracts::Point here{int(role.number(13)),int(role.number(14))};
        for(const auto& goal:town_spots(*data_,*config_,int(role.number(12)),here,int(role.number(5))))
            if(mover_->go(goal)){homing_=true;return TickResult::working;}
        return TickResult::idle;
    }
    // Bản mới chuyển cho mọi con và nhịp click; danh sách hoạt động dựng lại và chọn lại ở nhịp kế tiếp.
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{
        if(!config)return;
        config_=config;
        clicks_.set_behavior_config(config);
        for(auto* c:all())c->set_behavior_config(config);
        ranked_=ranked_activities(*config);
        next_activity_=0;
    }
    [[nodiscard]] std::string activity()const override{return activity_;}
    [[nodiscard]] bool scene_pulse_allowed()const override{
        // Như client gửi 112 mỗi 800 ms cả lúc đang đi (GScene.cs:37-42): đi bộ thì vẫn gửi, với vị trí dự tính.
        // Không gửi khi đang qua cổng/NPC, chờ server xác nhận đổi map, hoặc đang hồi phục.
        return (!mover_->status().busy||mover_->walking())&&!survival_->status().busy;
    }
    // Một con hết giờ chờ và đóng ý định là chưa rõ (AGENTS.md, "Hết giờ chờ trong phiên"): cuối nhịp, nếu con chưa tự đóng lại
    // bằng bằng chứng của nó (Mover), đối chiếu với trạng thái server đang có của chính phiên này (judge_live). Server
    // im từ lúc gửi thì trạng thái đó là cũ, không phải bằng chứng: trả false, nhịp sau hỏi lại; tới lúc đó nhật ký không nhận
    // ý định nào khác nên các con chưa ra quyết định. Chứng minh được thì đóng hẳn để không chặn việc sau.
    bool reconcile_timeout(const GameIo& outer){
        if(!timed_out_||!open_)return true;
        const auto& view=outer.view;
        if(contracts::same_authority(open_->request.session,view.session)&&
           (!view.fresh_for(view.session)||view.observed_at_monotonic_ms<=opened_))return false;
        const auto open=*std::exchange(open_,std::nullopt);timed_out_=false;
        const auto& request=open.request;
        if(!contracts::same_authority(request.session,view.session))return true;
        const auto verdict=judge_live(open,*view.server_state,view.joined_faction());
        const bool confirmed=verdict.phase==contracts::RequestPhase::confirmed;
        if(!confirmed&&verdict.phase!=contracts::RequestPhase::rejected)return true;
        if(!outer.finish({request,verdict.phase,true,true},view.session,"server state after timeout;"+verdict.evidence,false))return true;
        std::cout<<"intent-reconciled=CLOSED id="<<request.intent_id<<" kind="<<request.capability_id
                 <<" was=timeout result="<<(confirmed?"confirmed":"rejected")<<" "<<verdict.evidence<<" replay=0\n"<<std::flush;
        return true;
    }
    TickResult tick(GameIo& outer)override{
        if(!yielding_)handed_.reset();
        clicks_.tick(outer.now_ms);goods_.tick(outer.now_ms);
        if(!failed_&&!reconcile_timeout(outer))return TickResult::working;
        Hooks hooks(*this,outer);
        const auto result=yielding_&&!failed_?rest(hooks.io):decide(hooks.io);
        (void)reconcile_timeout(outer);
        return result;
    }
    // Ngoài trận mà server còn để chế độ chiến trường, và lúc đang trong trận Tống Kim, Thi đấu môn phái, Tranh đoạt lãnh thổ (AGENTS.md "Đánh người, Tống Kim").
    // nullopt: không phải hai trường hợp này, nhịp đi tiếp như thường.
    std::optional<TickResult> battle(GameIo& io){
        const auto survive=[&]()->std::optional<TickResult>{
            if(!survival_->status().busy&&busy_except(survival_.get()))return {};
            const auto r=survival_->tick(io);
            if(r==TickResult::failed)return failed(*survival_);
            return r==TickResult::idle?std::nullopt:std::optional(TickResult::working);
        };
        const auto finish=[&]()->std::optional<TickResult>{   // con đang dở việc chờ server thì làm nốt, để nhật ký rảnh
            for(auto* c:all()){
                if((c==looter_.get()&&battle_looter_->engaged())||c==song_jin_.get()||c==faction_battle_.get()||c==guild_war_.get()||c==duelist_.get()||c==mover_.get()||c==survival_.get()||!c->status().busy)continue;
                return c->tick(io)==TickResult::failed?failed(*c):TickResult::working;
            }
            return {};
        };
        if(duelist_->settle(io)){
            if(duelist_->status().busy)return duelist_->tick(io)==TickResult::failed?failed(*duelist_):TickResult::working;
            if(const auto r=survive())return r;
            if(const auto r=finish())return r;
            if(mover_->status().busy){mover_->cancel();if(mover_->tick(io)==TickResult::failed)return failed(*mover_);}
            return TickResult::working;
        }
        Activity* const fight=song_jin_->unfinished(io)?song_jin_.get():faction_battle_->unfinished(io)?faction_battle_.get():guild_war_->unfinished(io)?guild_war_.get():nullptr;   // các map khác nhau, mỗi lúc nhiều nhất một
        if(!fight||!io.view.server_state)return {};
        if(activity_!=fight->id()){
            activity_=fight->id();activity_known_=true;homing_=parked_=follow_logged_=false;
            std::cout<<"activity="<<activity_<<"\n"<<std::flush;
        }
        for(auto* a:every_activity())a->set_active(a==fight);
        survival_->set_focus(fight->focus());supply_buyer_->hold=true;   // trong trận không có đường ra tiệm
        if(const auto r=finish())return r;
        // Ngã trong trận: hoạt động tự bấm về khu của phe, Sống sót chỉ bấm ở map thường. Lãnh thổ là map thường.
        if(fight==guild_war_.get()||io.view.server_state->character.role.number(16)>0||survival_->status().busy)if(const auto r=survive())return r;
        if(fight->tick(io)==TickResult::failed)return failed(*fight);
        next_activity_=0;
        return TickResult::working;
    }
    // Đang ở Thiên Võ Đường (KiemTheMobile#517): chỉ Sống sót, hoạt động dojo và Hunter, Mover của nó chạy, kể cả khi khóa activity_dojo tắt. nullopt: không ở đó.
    std::optional<TickResult> trial(GameIo& io){
        if(!io.view.server_state||(!dojo_->unfinished(io)&&!dojo_->status().busy))return {};
        if(activity_!=dojo_->id()){
            activity_=dojo_->id();activity_known_=true;homing_=parked_=follow_logged_=outfit_turn_=false;
            std::cout<<"activity="<<activity_<<"\n"<<std::flush;
        }
        for(auto* a:every_activity())a->set_active(a==dojo_.get());
        survival_->set_focus(dojo_->focus());supply_buyer_->hold=true;
        // Con khác đang chờ server thì làm nốt, để nhật ký rảnh.
        for(auto* c:all()){
            if(c==dojo_.get()||c==hunter_.get()||c==mover_.get()||c==survival_.get()||!c->status().busy)continue;
            return c->tick(io)==TickResult::failed?failed(*c):TickResult::working;
        }
        // Ngã thì hoạt động tự đứng dậy ngay trong map; Sống sót chỉ biết về thành.
        if(survival_->status().busy||(io.view.server_state->character.role.number(16)>0&&!busy_except(survival_.get()))){
            const auto r=survival_->tick(io);
            if(r==TickResult::failed)return failed(*survival_);
            if(r!=TickResult::idle)return TickResult::working;
        }
        if(dojo_->tick(io)==TickResult::failed)return failed(*dojo_);
        next_activity_=0;
        return TickResult::working;
    }
    TickResult decide(GameIo& io){
        if(failed_)return TickResult::failed;
        // Không có giá trị dự phòng: chưa có config hành vi thì chưa ra quyết định nào.
        if(!config_)return TickResult::idle;
        (void)desk_->tick(io);   // chỉ nghe và nói, không có ý định nào: chạy cả lúc Sống sót hay con khác đang bận
        // Đang chờ server đổi trạng thái cưỡi (tối đa mount_reply_ms): nhật ký chỉ giữ một ý định, mọi con khác đợi. Nhịp đóng
        // ý định cũng dừng ở đây để reconcile_timeout đối chiếu xong trước.
        // Server đang đưa bot đi trong lượt Tiêu Dao Cốc, Du Long Các: trả lời ngay, trước mọi con khác. Cả đội vắng 10 giây là mất ải (KiemTheMobile#387).
        if(carried_&&io.now_ms<carried_until_&&io.view.server_state&&io.view.server_state->transition.waiting()){
            auto* a=activity_by_id(carried_->cause);
            if(a&&a->tick(io)==TickResult::failed)return failed(*a);
            return TickResult::working;
        }
        if(const auto r=battle(io))return *r;
        if(const auto r=trial(io))return *r;
        if(rider_->status().busy){(void)rider_->tick(io);return TickResult::working;}
        // Đang chờ trả lời một gói nhận quà (KiemTheMobile#386): cũng giữ ý định duy nhất, nên hỏi nó trước Builder. Nó tự nhả khi có trả lời,
        // hết hạn, chết, bị đánh hay đổi map; nhả rồi thì sống sót được hỏi ngay trong nhịp này.
        if(gifts_->status().busy&&gifts_->tick(io)==TickResult::working)return TickResult::working;
        // Builder tick đầu nhịp (vào phái, cộng điểm khi rảnh). Đang rảnh thì nhường sống sót và nhặt đồ đang dở,
        // để hai bên không cùng điều khiển Mover.
        if(builder_->status().busy||(!survival_->status().busy&&!looter_->status().busy)){
            const auto r=builder_->tick(io);
            if(r==TickResult::failed)return failed(*builder_);
            // Nhật ký chỉ nhận một ý định dở mỗi lúc: builder đang chờ server xác nhận (cộng điểm, hội thoại
            // vào phái) thì các con khác đợi, nếu không ý định của chúng bị từ chối và bot dừng hẳn.
            // Khi builder đang đi đường (Mover bận) thì để sống sót vẫn chạy.
            if(builder_->status().busy&&!mover_->status().busy)return TickResult::working;
        }
        {   // Sống sót biết việc của hoạt động đang chạy (không có thì của chính tuyến như trước).
            const auto* r=running();survival_->set_focus((r?r:main_quest_.get())->focus());
        }
        // Trong ải và khu chờ Tiêu Dao Cốc không có đường ra tiệm: từ chối luôn, kể cả khi hết sạch thức ăn (KiemTheMobile#387).
        // Khu chờ không phải phụ bản theo MapSetting.xml, nên phải so mã map.
        const auto* place=data_&&io.view.server_state?data_->map(int(io.view.server_state->character.role.number(12))):nullptr;
        supply_buyer_->hold=(in_own_team(io)&&fed(io))||(touring()&&place&&(place->copy_scene||place->id==xoyo_wait_||touring()==bai_hu_.get()||touring()==emperor_tomb_.get()));
        // Sống sót luôn trước, nhưng không cắt ngang một hành động đang chờ server của con khác.
        if(survival_->status().busy||!busy_except(survival_.get())){
            const auto r=survival_->tick(io);
            if(r==TickResult::failed)return failed(*survival_);
            if(r!=TickResult::idle)return TickResult::working;
        }
        // Lượt mới của Looter (nhặt, 150) và Outfitter (mặc 131, bán 129) chờ đủ khoảng của server sau gói túi đồ trước.
        if(looter_->status().busy||(!busy_except(looter_.get())&&goods_.ready(io.now_ms,GoodsGap::pickup_ms))){
            const auto r=looter_->tick(io);
            if(r==TickResult::failed)return failed(*looter_);
            if(r!=TickResult::idle)return TickResult::working;
        }
        for(auto* child:{party_.get(),clan_.get()})
            if(auto r=social_turn(*child,io))return *r;
        // Quà hằng ngày: chỉ lúc rảnh tay. Đang đánh dở một con thì Hunter không bận giữa hai đòn, nên hỏi thêm fight_ms. Quà không bao giờ
        // làm bộ não dừng: kết quả nào khác working cũng là đi tiếp.
        if(!outfit_turn_&&!hunter_->fight_ms(io.now_ms)&&!busy_except(nullptr)&&gifts_->tick(io)==TickResult::working)return TickResult::working;
        // Theo đội trưởng, trừ khi đang ở đội tự lập (hoạt động tự lo việc đi): hoạt động chỉ làm xong việc dở, không Outfitter, không chọn hoạt động. Follower còn bận
        // (vừa thôi theo, đang dừng Mover) thì tick cho nó dừng hẳn.
        if(!in_own_team(io)&&follower_->following(io)){
            if(!follow_logged_){
                std::cout<<"activity=follow_leader\n"<<std::flush;
                follow_logged_=true;activity_="follow_leader";homing_=parked_=outfit_turn_=false;
            }
            Capability* turn=nullptr;
            for(auto* a:every_activity()){a->set_active(false);if(!turn&&a->status().busy)turn=a;}
            if(!turn)turn=follower_.get();
            const auto r=turn->tick(io);
            if(r==TickResult::failed)return failed(*turn);
            return TickResult::working;
        }
        if(follow_logged_){
            // Thôi theo: chọn lại hoạt động ngay ở nhịp này.
            follow_logged_=false;activity_known_=false;next_activity_=0;
        }
        // Chính tuyến vừa gọi escort thì để nó gọi tiếp; thôi gọi thì Follower dừng Mover ở đây.
        if(const bool escorted=std::exchange(escorting_,false);follower_->status().busy&&!escorted){
            const auto r=follower_->tick(io);
            if(r==TickResult::failed)return failed(*follower_);
            if(r!=TickResult::idle)return TickResult::working;
        }
        const bool too_strong=gather_needs();
        // Contract trang-bi-theo-cap: Outfitter biết thiếu thức ăn, bình (luật tiền) và thời gian đánh một con (dịp weak).
        // Cổng sẵn sàng: nhiệm vụ săn, giết quái của hoạt động đang chạy (như focus của Sống sót) và điểm Builder chưa cộng.
        {
            const auto* r=running();const auto f=(r?r:main_quest_.get())->focus();
            const bool hunt=f&&(f->target==contracts::QuestTarget::kill_monster||f->target==contracts::QuestTarget::monster_drop);
            // Có hẹn với đội thì cũng giữ tiền như lúc thiếu thức ăn: không đi đổi bạc, mua đồ danh vọng hay cường hóa. Mặc, bán,
            // mua đồ cho sức mạnh vẫn làm.
            const bool meeting=appointment(io);
            outfitter_->set_signals({survival_->supplies_short(io)||meeting,hunter_->fight_ms(io.now_ms),hunt?f->task:0,
                                     builder_->points_pending(io),power_need_,too_strong,crafter_->silver_short(),meeting,slots_wanted()});
        }
        share_power(io,too_strong);
        // Đồ đạc (bán, mặc, cường hóa): chỉ khi có việc và không con nào khác đang chờ server (kể cả hoạt động).
        // Đang giữa lượt (nhịp trước của Outfitter) mà còn việc, chỉ chờ khoảng túi đồ của server, thì giữ lượt: hoạt động
        // không được bắt đầu một bước đi dài rồi quay lại đúng tiệm cũ (KiemTheMobile#243). Giữ không quá modify_ms + slack_ms mỗi
        // gói túi đồ; sống sót, nhặt đồ, tổ đội đã được hỏi ở trên nên vẫn chen được.
        const bool goods_ready=goods_.ready(io.now_ms,GoodsGap::modify_ms)&&clicks_.can_act();
        if(outfitter_->status().busy||(!busy_except(outfitter_.get())&&!touring()&&!you_long_->status().busy&&!emperor_tomb_->status().busy&&!among_helpers(io)&&(goods_ready||outfit_turn_)&&outfitter_->wants_turn(io))){
            if(!outfitter_->status().busy&&!goods_ready)return TickResult::working;
            const auto r=outfitter_->tick(io);
            if(r==TickResult::failed)return failed(*outfitter_);
            outfit_turn_=r!=TickResult::idle;
            if(outfit_turn_)return TickResult::working;
        }
        outfit_turn_=false;
        const auto invited=expected(io);
        if(invited!=invited_){invited_=invited;next_activity_=0;}   // vừa có hẹn, vừa hết hẹn: chọn lại ngay
        if(io.now_ms>=next_activity_){
            next_activity_=io.now_ms+std::uint64_t(config_->integer("activity_check_ms"));
            const auto* current=running();
            // Rời train, rời chuyến đi giúp vì hẹn của mình thì không chờ: set_active(false) để nó đánh nốt con đang đánh, việc mới bắt đầu khi nó xong (vòng "còn bận" ở dưới).
            const bool free=!current||current==train_.get()||(current==help_.get()&&!invited.empty()&&invited!=help_->id())||!current->status().busy;
            auto chosen=free&&!invited.empty()?invited:activities::choose_activity(ranked_,activity_,free,
                [&](const std::string& id){const auto* a=activity_by_id(id);return a&&a->ready(io);});
            if(chosen.empty()&&can_train(io))chosen=train_->id();
            if(chosen!=activity_||!activity_known_){
                std::cout<<"activity="<<(chosen.empty()?"none":chosen)<<"\n"<<std::flush;
                activity_=chosen;activity_known_=true;
            }
            // Hoạt động khác có hẹn: Du Long Các đánh nốt trận, nhận thưởng rồi ra (KiemTheMobile#389); Tần Lăng đi ra, giờ còn lại để sau (#397).
            for(auto* a:every_activity())if(a!=help_.get()||help_->unfinished(io))a->set_active(activity_==a->id()&&((a!=you_long_.get()&&a!=emperor_tomb_.get())||invited.empty()));
        }
        if(const auto r=listen_for_help(io))return *r;
        if(homing_)return *wait_in_town(io);
        // Hoạt động không được chọn mà còn bận (hành động đang chờ server) thì làm cho xong.
        for(auto* a:every_activity()){
            if(a==running()||!a->status().busy)continue;
            const auto r=a->tick(io);
            if(r==TickResult::failed)return failed(*a);
            return TickResult::working;
        }
        if(const auto r=wait_in_town(io))return *r;
        Activity* a=running();
        // Chính tuyến, Tiêu Dao Cốc đã giải tán mà map lúc đó không cho rời đội: việc khác đang chạy (cả farm) thì không ai xin rời lại, nên hỏi ở đây.
        // Gói rời đội đã gửi thì Squad bận, hoạt động đó lo nốt ở vòng trên.
        const std::pair<Activity*,Squad*> teams[]={{main_quest_.get(),main_squad_.get()},{xoyo_.get(),xoyo_squad_.get()},{mi_jing_.get(),mi_jing_squad_.get()},{bai_hu_.get(),bai_hu_squad_.get()},{family_fuben_.get(),family_squad_.get()},{military_camp_.get(),camp_squad_.get()},{firm_.get(),firm_squad_.get()},{help_.get(),help_squad_.get()}};
        for(const auto& [owner,squad]:teams)if(a&&a!=owner&&squad->view(io).in_team&&!owner->meeting(io)&&!busy_except(nullptr)){
            (void)squad->tick(io);
            if(squad->status().busy)return TickResult::working;
        }
        // Chưa có hoạt động nào được chọn: chính tuyến vẫn tick ở trạng thái tắt (báo lý do, như trước B5).
        if(!a)a=main_quest_.get();
        const auto r=a->tick(io);
        if(r==TickResult::failed)return failed(*a);
        return r;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& event,const GameIo& io)override{
        if(frame.command==237&&event.goods.reload)clicks_.bag_rewritten(io.now_ms);
        clicks_.observe(frame.command,event,io.now_ms);
        if(frame.command==237&&event.goods.reload)bag_reloaded_=true;
        if(event.task)remember_task(frame.command,event.task);
        if(frame.command==50063){   // trận nào đang mở, server chỉ báo khi đổi: giữ cho Duelist dựng lại sau khi người trả nhân vật
            if(event_states_.size()>=16)event_states_.erase(event_states_.begin());
            event_states_.push_back(frame);
        }
        Hooks hooks(*this,io);
        for(auto* c:all())c->observe(frame,event,hooks.io);
        if(frame.command==162&&event.forced){
            carried_.reset();carried_until_=config_?io.now_ms+2*std::uint64_t(config_->integer("reply_ms")):0;
            if(const auto* a=carrier())for(const auto& [tag,value]:*event.forced)
                if(const auto* map=std::get_if<std::int64_t>(&value.data);tag==3&&map)carried_=contracts::RegionEntry{io.view.session,int(*map),a->id()};
        }
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        contracts::FinishIntent named;
        if(finish)named=[&](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& current,
                            const std::string& receipt,bool reconciled){return close(finish,0,outcome,current,receipt,reconciled);};
        for(auto* c:all())c->interrupted(named);
    }
    void yield_control(bool yielding)override{
        if(yielding_==yielding)return;
        if(yielding){handed_=memory();duelist_->stop();}   // việc người làm không thành trí nhớ của bot; người lái thì bot thôi đánh người ngay
        yielding_=yielding;
        if(!yielding)next_activity_=0;   // chọn lại việc ở nhịp sau
    }
    // Trí nhớ qua lần khởi động lại (KiemTheMobile#363).
    [[nodiscard]] std::map<std::string,std::string> memory()const override{
        if(handed_)return *handed_;
        std::map<std::string,std::string> out;
        for(const auto* a:every_activity())if(auto text=a->memory();!text.empty())out[a->id()]=std::move(text);
        return out;
    }
    void recall(const std::map<std::string,std::string>& saved,const GameIo& io)override{
        if(handed_)handed_=saved;   // người xin lái trước lúc đọc xong: bản lúc giao chính là bản này, không phải bản rỗng
        for(auto* a:every_activity()){
            const auto it=saved.find(a->id());if(it==saved.end())continue;
            const bool ok=a->recall(it->second,io);
            std::cout<<"brain-memory="<<(ok?"RECALLED":"IGNORED")<<" part="<<it->first<<" bytes="<<it->second.size()<<"\n"<<std::flush;
        }
    }
    // Bộ não như mới tạo ở đúng trạng thái này: dựng lại mọi con rồi cho chúng thấy lại những gì server chỉ báo một lần.
    void control_returned(const GameIo& outer)override{
        const auto kept=memory();handed_=kept;   // dựng lại hỏng giữa chừng thì trí nhớ vẫn còn
        yielding_=false;
        if(failed_)return;
        std::vector<std::unique_ptr<Capability>> old;   // giữ tới khi dựng xong: con cũ trỏ lẫn nhau
        const auto* previous=survival_.get();
        const auto retire=[&](auto& child){old.push_back(std::move(child));};
        carried_.reset();
        retire(train_);retire(dojo_);retire(gifts_);retire(guild_war_);retire(military_camp_);retire(camp_squad_);retire(family_fuben_);retire(family_squad_);retire(emperor_tomb_);retire(lantern_);retire(faction_battle_);retire(song_jin_);retire(bai_hu_);retire(bai_hu_squad_);retire(mi_jing_);retire(mi_jing_squad_);retire(you_long_);retire(xoyo_);retire(xoyo_squad_);retire(clan_);retire(follower_);retire(party_);retire(firm_);retire(help_);retire(help_squad_);retire(firm_squad_);retire(desk_);retire(pirate_);retire(army_);retire(main_quest_);retire(main_squad_);retire(squad_);retire(gatherer_);
        retire(crafter_);retire(outfitter_);retire(looter_);retire(survival_);retire(builder_);retire(duelist_);retire(hunter_);retire(buyer_);supply_buyer_.reset();retire(mover_);retire(rider_);
        build(previous);
        for(auto& child:old)child.reset();
        ++turns_;
        open_.reset();opened_=0;timed_out_=false;carried_.reset();
        activity_.clear();activity_known_=false;follow_logged_=escorting_=false;invited_.clear();reason_.clear();outfit_turn_=false;
        needs_.clear();power_need_=0;maxed_=parked_=homing_=false;
        if(config_)set_behavior_config(config_);
        // Người có thể vừa bấm vật phẩm hay NPC: server đo khoảng cách chung cho cả hai bên.
        clicks_.sent(160,outer.now_ms);goods_.sent(131,outer.now_ms);
        Hooks hooks(*this,outer);
        const auto show=[&](int command,const ktmcore::session::WorldEvent& event){
            const ktmcore::serialization::Frame frame{command,{}};
            for(auto* c:all())c->observe(frame,event,hooks.io);
        };
        if(bag_reloaded_){ktmcore::session::WorldEvent event;event.goods.reload=true;show(237,event);}
        for(const auto& frame:event_states_){const ktmcore::session::WorldEvent event;for(auto* c:all())c->observe(frame,event,hooks.io);}
        for(const auto& [command,task]:tasks_){ktmcore::session::WorldEvent event;event.task=task;show(command,event);}
        recall(kept,hooks.io);
        std::cout<<"brain-replanned=control-returned turn="<<turns_<<" quests="<<tasks_.size()<<"\n"<<std::flush;
    }
    // Phiên đã tải role (104); mỗi phiên một bộ não. Chỉ từ chối vào thế giới khi bộ não hoặc một con đã hỏng.
    [[nodiscard]] bool role_loaded(const GameIo&)override{
        clicks_.session_bound();goods_.session_bound();
        return !failed_;
    }
    // Contract thao tác treo (AGENTS.md): hàm thuần, kể cả khi bộ não đã hỏng.
    [[nodiscard]] contracts::IntentVerdict judge_intent(const contracts::OpenIntent& intent,const GameIo& io)const override{
        if(!io.view.server_state)return {contracts::RequestPhase::indeterminate,"reason=no-server-state"};
        return judge(intent,*io.view.server_state,io.view.joined_faction());
    }
    // Như MainQuest::region_entry của đường cũ: hồi sinh về thành trước, rồi cổng của Mover.
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{
        if(failed_)return {};
        if(auto entry=survival_->region_entry())return entry;
        if(auto entry=mover_->region_entry())return entry;
        return carried_;
    }
    // Đã vào map mới trên cùng phiên. true: đúng lần đổi map một con đang chờ (hồi sinh, cổng, Xa Phu). false: server tự
    // chuyển; Mover bỏ chặng dở và nhịp sau lập lại đường từ map mới. Cả hai trường hợp bot vẫn ở trong game.
    [[nodiscard]] bool region_entered(const GameIo& io)override{
        if(failed_)return false;
        duelist_->stop();   // sang map khác thì hết phép đánh; hoạt động giao lại nếu vẫn đúng trận
        Hooks hooks(*this,io);
        const auto carried=std::exchange(carried_,std::nullopt);
        if(survival_->region_entry())return survival_->region_entered(hooks.io);
        if(mover_->region_entered(hooks.io))return true;   // không phải chặng của Mover thì nó bỏ chặng dở
        return carried&&io.view.server_state&&io.view.server_state->character.role.number(12)==carried->destination_map;
    }
    // Phiên kết thúc: mọi con đóng ý định đang chờ thành indeterminate. Không có phiên sau cho bộ não này.
    void socket_closed(const contracts::SessionIdentity&,std::uint64_t,const contracts::FinishIntent& finish)override{
        interrupted(finish);
    }
    [[nodiscard]] CapabilityStatus status()const override{
        if(failed_)return {false,reason_};
        const Activity* r=running();
        if(!r)r=stuck();
        auto reason=(r?r:main_quest_.get())->status().reason;
        if(r==train_.get())if(const auto* a=stuck()){   // nói cả vì sao đang farm
            const auto need=*a->power_need();
            const auto name=monster_name(need.map,need.monster),id=std::to_string(need.monster);
            reason+=", chờ đủ sức đánh "+(name.empty()?"quái "+id:name+" ("+id+")");
        }
        return {busy_except(nullptr),std::move(reason)};
    }
};
} // namespace

std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data,
                                             const Children& children){
    try{
        return std::make_unique<GameBrain>(config,std::move(data),children);
    }catch(const std::exception& error){
        return std::make_unique<FailedBrain>(error.what());
    }
}
} // namespace brain_detail

std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,std::shared_ptr<const contracts::GameData> data){
    brain_detail::Children children;
    children.outfitter=[](std::shared_ptr<const contracts::GameData> d,Mover& m,Buyer& b,ClickClock* c){
        return economy::make_outfitter(std::move(d),{m,b,c});};
    children.crafter=[](std::shared_ptr<const contracts::GameData> d,Buyer& b,ClickClock* c){
        return economy::make_crafter(std::move(d),{b,c});};
    children.army=[](std::shared_ptr<const contracts::GameData> d,quest::Ports p){return quest::make_army(std::move(d),p);};
    return brain_detail::make_brain(config,std::move(data),children);
}
} // namespace ktmbot::gameplay
