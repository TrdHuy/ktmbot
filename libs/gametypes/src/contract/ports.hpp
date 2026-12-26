#pragma once
// Giao diện các module gameplay con cung cấp cho nhau. Module con không gọi nhau trực tiếp:
// gameplay dựng từng con rồi đưa con trỏ giao diện này cho con cần dùng (architecture §8, quy tắc 1 và 5).
#include "game_data.hpp"
#include "game_io.hpp"
#include <cstdint>
#include <string>

namespace ktmbot::gameplay {

using contracts::Capability;
using contracts::CapabilityStatus;
using contracts::GameIo;
using contracts::Point;
using contracts::TickResult;

// Đi tới một điểm, qua cổng nếu khác map. Đi bộ như client thật (movement/AGENTS.md, "Đi như client thật"): một C107
// cho cả đường, tự tính vị trí theo thời gian, tới nơi khi hết thời gian đi dự tính mà server không gửi 161 (đóng ý định
// bằng Evidence::client_prediction, protocol.hpp). Không đăng nhập lại để xác nhận chặng đi.
struct MoveGoal { int map = 0; Point at; int tolerance = 0; std::string why; };
class Mover : public Capability {
public:
    // Rảnh: nhận mục tiêu. Đang đi bộ (walking()): đổi đích như client đuổi mục tiêu (Client
    // KTLeaderMovingManager.cs:50-107, 145-245): ở nhịp tick kế tiếp đóng chặng cũ superseded tại vị trí dự tính rồi
    // gửi C107 mới từ đó. false nếu đang qua cổng/NPC (chờ server đổi map) hoặc mục tiêu không tới được.
    virtual bool go(const MoveGoal& goal) = 0;
    // Rảnh: bỏ mục tiêu. Đang đi bộ: dừng như client (KTLeaderMovingManager.cs:384-419, TCPGame.cs:495-516): ở nhịp
    // tick kế tiếp gửi C413 tại vị trí dự tính và đóng chặng superseded. Đang qua cổng/NPC thì không hủy.
    virtual void cancel() = 0;
    // Đang đi bộ một chặng trong map (đã gửi C107, chưa hết thời gian dự tính): go/cancel ngắt được. Thân mặc định
    // false để Mover giả trong test cũ còn build.
    [[nodiscard]] virtual bool walking() const { return false; }
    [[nodiscard]] virtual bool arrived() const = 0;
    // Đang qua cổng ("portal") hoặc đi NPC dịch chuyển ("travel") và đã nhận 123 đổi map của server: chờ đúng lần
    // chuyển vùng này (xem Brain::region_entry).
    [[nodiscard]] virtual std::optional<contracts::RegionEntry> region_entry() const = 0;
    // Như Brain::region_entered, trong cùng phiên: true thì đã xác nhận chặng cổng/NPC ngay bằng map và tọa độ của 123
    // (ý định confirmed, log main-portal=PASS hoặc main-travel=PASS), nhịp kế đi tiếp chặng sau. false khi không chờ
    // lần đổi map này: bỏ chặng dở, lập lại đường từ vị trí mới ở nhịp kế.
    // Không tới hạn phản hồi (không có 123): đợi thêm tối đa stuck_reload_timeout_ms trong phiên; vẫn không có thì
    // đóng ý định indeterminate, bỏ chặng (main-portal=REJECTED / main-travel=REJECTED reason=no-map-change) và lập
    // lại đường từ vị trí server đang báo, tối đa stuck_max_repaths lần như ngoài tầm cổng. Không đăng nhập lại.
    [[nodiscard]] virtual bool region_entered(const GameIo& io) = 0;
};

// Đánh quái tới khi đủ số lượng hoặc đủ vật phẩm rơi.
// Contract Hải Tặc: special = true khi nhiệm vụ chỉ đích danh một quái không phải quái thường (MonsterSpawn::ordinary sai, ví
// dụ hải tặc MonsterType 4). Khi đó Hunter nhận quái ấy, không áp trần hunt_max_actions (người gọi tự giới hạn bằng thời gian
// rồi gọi stop) và fight_ms trả 0 (đánh lâu là bình thường, không phải dấu hiệu bot yếu). false: đúng như trước.
struct HuntGoal { int map = 0; int monster = 0; int kills = 0; int drop_item = 0; int drop_count = 0; std::string why;
                  bool special = false; };
class Hunter : public Capability {
public:
    virtual bool hunt(const HuntGoal& goal) = 0;
    virtual void stop() = 0;
    // Contract trang-bi-theo-cap: đã đánh mục tiêu hiện tại bao lâu (now_ms trừ lúc server nhận đòn đầu tiên vào mục
    // tiêu đó). 0 khi không có mục tiêu, mục tiêu vừa chết, bị đổi hoặc bỏ, hay chưa có đòn nào được nhận, và khi HuntGoal::special. Outfitter
    // dùng để biết bot đánh một con quá lâu (khóa weak_kill_ms).
    [[nodiscard]] virtual std::uint64_t fight_ms(std::uint64_t now_ms) const = 0;
    // Contract thú cưỡi: true khi chiêu mạnh nhất Hunter dùng được lúc đứng dưới đất là chiêu không dùng được lúc cưỡi
    // (SkillDef::horse_limit), tính theo kỹ năng, phái, vũ khí server báo lúc này. Thân mặc định cho Hunter giả của test.
    [[nodiscard]] virtual bool needs_foot(const GameIo& io) const { (void)io; return false; }
    // KiemTheMobile#308: nội lực một lần dùng chiêu chính, tính theo kỹ năng, phái, vũ khí, cấp chiêu server báo lúc này. Chiêu
    // chính là chiêu đầu tiên trong thứ tự Hunter đang dùng (hunt_skill_order), không xét nội lực hiện có, có cost_type 1 và chi phí
    // không quá nội lực tối đa (thẻ 19). 0 khi không có chiêu nào như vậy. Bộ não đưa cho Survival::set_mana_need.
    [[nodiscard]] virtual int mana_need(const GameIo& io) const { (void)io; return 0; }
};

// Contract thú cưỡi (KiemTheMobile#287, src/gameplay/mount/AGENTS.md). Chủ duy nhất của trạng thái cưỡi: chỉ Rider gửi 50046.
// ground: đang đứng dưới đất. mounted: đang cưỡi, server cho xuống ngay. locked: đang cưỡi, chưa đủ 15 giây từ lần đổi trước
// (hoặc vừa bị từ chối). changing: đã gửi lệnh, đang chờ server.
enum class Footing : int { ground = 0, mounted = 1, locked = 2, changing = 3 };
class Rider : public Capability {
public:
    [[nodiscard]] virtual Footing footing(const GameIo& io) const = 0;
    // Có nên lên ngựa cho quãng đường còn lại không (px, theo đường đi; cả các map sau). Không gửi gì. false khi đang cưỡi, đang
    // chờ server, chưa đủ 15 giây, không mặc Mã bài, mount_use tắt, hoặc không đáng (AGENTS.md "Luật lên").
    [[nodiscard]] virtual bool worth_mounting(const GameIo& io, double distance) const = 0;
    // Gửi lệnh lên (mount) hoặc xuống (dismount) ngựa. true: đã gửi, footing là changing; người gọi không gửi gì tới khi footing
    // khác changing. false: không gửi (đã ở trạng thái muốn, đang khóa, nhật ký không nhận); người gọi làm tiếp như đang có.
    // Chỉ gọi khi không có ý định nào đang mở.
    virtual bool mount(GameIo& io) = 0;
    virtual bool dismount(GameIo& io) = 0;
};

// Mua ở NPC bán hàng; số tiền tối đa luôn có giới hạn.
// B4: Buyer chỉ mua món có trong GameData::offers(offer.item), không đọc file luật. Người gọi điền ít nhất offer.item
// và offer.currency; điền thêm map, npc, shop, offer thì Buyer chỉ chọn món khớp mọi trường khác 0. Không chọn món
// restricted, trừ món offer_open đúng với phái (RoleData 4) và danh vọng (RoleData 59) server báo (contract
// do-danh-vong: món cần danh vọng, cửa hàng của phái). count là số món phải có trong túi khi xong (không phải số mua thêm). max_spend > 0 là trần tổng tiền của
// lần này; 0 nghĩa là đúng giá server tính, và luôn không vượt khóa chính sách buy_max_spend (AGENTS economy).
// allow_silver: món bạc khóa không mua được thì được mua món cùng vật phẩm bằng bạc thường.
struct PurchaseGoal { contracts::ShopOffer offer; int count = 0; int max_spend = 0; bool allow_silver = false; std::string why; };
class Buyer : public Capability {
public:
    virtual bool buy(const PurchaseGoal& goal) = 0;
    [[nodiscard]] virtual int count_in_bag(int item) const = 0;
};

// Việc hoạt động đang làm, để sống sót biết có nên mua thức ăn, kiểm hồi phục có làm đổi nhiệm vụ không.
struct ActivityFocus {
    int task = 0;              // mã nhiệm vụ đang làm; 0 nếu không phải nhiệm vụ
    contracts::QuestTarget target = contracts::QuestTarget::none;
    int progress = 0;          // tiến độ server đã báo
    bool ready = false;        // đủ điều kiện trả
    int db_id = 0;             // mã bản ghi nhiệm vụ phía server
};

// Nhịp click vật phẩm dùng chung (ăn, uống bình, dùng vật phẩm nhiệm vụ): server từ chối click quá dày.
class ClickClock {
public:
    virtual ~ClickClock() = default;
    [[nodiscard]] virtual bool ready(std::uint64_t now_ms) const = 0;
    virtual void note(std::uint64_t now_ms) = 0;
};

// KiemTheMobile#308: đồ dùng bot đang thiếu, Sống sót báo, bộ não đưa cho hoạt động để biết lúc thua thiếu gì.
struct Lacks {
    bool hp_potion = false;    // potion và potion_hp_percent bật mà túi không còn bình máu dùng được
    bool mana = false;         // đang cần bình nội lực (chiêu chính tốn nội lực và potion_mp_for_skill bật, hoặc potion_mp_percent bật) mà túi
                               // không còn bình dùng được. Không xét nội lực hiện có: hồi sinh làm nó tự đầy mà bot vẫn thiếu bình
    bool food = false;         // food_eat bật mà không còn buff thức ăn và túi không còn thức ăn dùng được
    bool operator==(const Lacks&) const = default;
};

// Sống sót: hồi sinh, ngồi hồi, ăn thức ăn, uống bình, mua lại thức ăn. Luôn được ưu tiên trước hoạt động.
class Survival : public Capability {
public:
    // true khi sống sót cần nắm quyền điều khiển ở nhịp này (chết, máu thấp, hết thức ăn...).
    [[nodiscard]] virtual bool needs_control() const = 0;
    virtual void set_focus(const std::optional<ActivityFocus>& focus) = 0;
    // Hồi sinh về thành ở map khác ("revive"): chờ đúng lần chuyển vùng này (xem Brain::region_entry).
    [[nodiscard]] virtual std::optional<contracts::RegionEntry> region_entry() const = 0;
    // Như Mover::region_entered: xác nhận hồi sinh ngay trong phiên bằng máu và map của role sau 123 (client đóng
    // khung hồi sinh khi nhận 123, PlayZone_Network.cs:599-602), rồi nhịp kế trả quyền điều khiển. Không đăng nhập lại.
    [[nodiscard]] virtual bool region_entered(const GameIo& io) = 0;
    // Contract trang-bi-theo-cap: true khi thức ăn hoặc bình dùng được trong túi đang dưới ngưỡng mua lại của config
    // (cùng điều kiện mua của Sống sót: food_buy với food_min, food_batch; potion với potion_min, potion_stock của
    // từng loại bình đang bật), kể cả khi chưa tới lúc đi mua (supply_only_when_hunting) hay chưa đủ tiền. Outfitter
    // không tiêu tiền cho đồ danh vọng và cường hóa khi true.
    [[nodiscard]] virtual bool supplies_short(const GameIo& io) const = 0;
    // KiemTheMobile#294, sắp nhường nhân vật cho người: đang ngồi hồi thì đóng ý định ngồi là chưa rõ qua io.finish, không chờ hết
    // sit_timeout_ms. Không gửi gói. Không ngồi thì không làm gì. Thân mặc định để Sống sót giả trong test cũ còn build.
    virtual void end_rest(const GameIo& io) { (void)io; }
    // KiemTheMobile#308: nội lực chiêu chính cần (Hunter::mana_need), bộ não đưa ở mỗi nhịp trước supplies_short và tick. > 0 và
    // potion_mp_for_skill bật thì bình nội lực được uống khi nội lực dưới mức này lúc đang săn, và được mua như bình máu.
    virtual void set_mana_need(int mana) { (void)mana; }
    [[nodiscard]] virtual Lacks lacks(const GameIo& io) const { (void)io; return {}; }
    // KiemTheMobile#308: true khi trong một giờ gần nhất đã hồi sinh từ revive_per_hour lần trở lên. Bot đã sống lại ở thành; bộ não
    // không cho hoạt động nào chạy tới khi hàm này false. Thân mặc định cho Sống sót giả của test.
    [[nodiscard]] virtual bool resting(const GameIo& io) const { (void)io; return false; }
};

// Nhặt đồ rơi quanh bot khi an toàn.
class Looter : public Capability {
public:
    [[nodiscard]] virtual bool has_pending_drop() const = 0;
};

// Contract hái vật. Thu thập ở điểm thu thập trên map (GameData::grow_points) tới khi túi có count món item, như client
// tự làm nhiệm vụ thu thập (Client AutoQuest_CollectGrowPoint.cs:21-71, GScene_Actions.cs:28-148). Điểm, vị trí, thời
// gian thu thập, thời gian mọc lại tra GameData lúc chạy; không có danh sách điểm hay vật phẩm viết tay.
// map > 0: chỉ hái ở map đó (TargetMapCode); map <= 0: map nào có điểm code cũng được. code: Code của điểm (TargetNPC).
// item, count: vật phẩm phải có trong túi khi xong (PropsName, TargetNum); không phải số lần hái.
struct GatherGoal { int map = 0; int code = 0; int item = 0; int count = 0; std::string why; };
class Gatherer : public Capability {
public:
    // Nhận việc. false (lý do ở status().reason) nếu đang làm mục tiêu khác, goal thiếu code/item/count, hoặc GameData
    // không có điểm code nào ở map được phép. Cùng goal đang làm thì true và làm tiếp. true thì các nhịp sau tự làm (đi
    // tới điểm qua Mover, bấm 50041, chờ thanh tiến trình, lặp) và trả done khi count_in_bag(item) >= count.
    virtual bool gather(const GatherGoal& goal) = 0;
    // Bỏ mục tiêu: không bấm lần mới; lần bấm đang chờ server vẫn đóng ý định như thường.
    virtual void stop() = 0;
    // Tổng số món item trong túi theo server báo (như ItemManager.GetItemCountInBag).
    [[nodiscard]] virtual int count_in_bag(int item) const = 0;
};

// Contract đội Hải Tặc. Tự lập đội với người chơi đang đứng cùng chỗ hẹn, chỉ bằng gói đội của game (tạo, mời, nhận lời, rời) như
// người chơi thật. Không biết ai là bot, không có danh sách tên, không nói chuyện với bot khác qua worker.
// map, at: chỗ hẹn. min_level, max_level: khoảng cấp nhận vào đội. need: số người ít nhất kể cả mình. until_ms: hết giờ gom người
// (cùng đồng hồ với GameIo::now_ms).
struct SquadGoal { int map = 0; contracts::Point at; int min_level = 0; int max_level = 0; int need = 2;
                   std::uint64_t until_ms = 0; std::string why; };
// Một thành viên theo server báo (50018, 50023 mỗi 5 giây). Khác map thì at, hp là -1.
struct SquadMember { std::int64_t role = 0; int level = 0; int map = 0; contracts::Point at; std::int64_t hp = 0, hp_max = 0; };
// members gồm cả mình. complete: đội do gather lập đã đủ need, và đã đủ 6 người hoặc đã tới until_ms.
struct SquadView { bool in_team = false; bool leader = false; bool complete = false; std::vector<SquadMember> members; };
class Squad : public Capability {
public:
    // Nhận việc gom đội; gọi lại với cùng why thì cập nhật need, until_ms. false (lý do ở status().reason) khi party_mode khác off
    // (người vận hành đang tự quản đội) hoặc goal thiếu map, khoảng cấp. Người gọi tự đi tới at rồi tick Squad.
    virtual bool gather(const SquadGoal& goal) = 0;
    [[nodiscard]] virtual SquadView view(const GameIo& io) const = 0;
    // Thôi gom, và rời đội (50025) nếu đội đó do gather lập hoặc vào. Không bao giờ rời đội có từ trước.
    virtual void leave() = 0;
};

// Phát triển nhân vật: vào phái, cộng điểm tiềm năng và điểm kỹ năng theo nhánh. Phái, nhánh, trọng số và dịch vụ
// vào phái tra GameData lúc chạy (factions(), services()), không có bảng phái viết tay.
// faction = 0: Builder chọn ngẫu nhiên đều trong các phái hợp giới tính bot (FactionDef::sex_limit -1 hoặc bằng
// RoleData.RoleSex) và có dịch vụ vào phái dùng được. branch = 0: Builder tự chọn nhánh (AGENTS.md của build).
struct FactionGoal { int faction = 0; int branch = 0; std::string why; };
class Builder : public Capability {
public:
    // Nhận việc vào phái. false (lý do ở status().reason) nếu đã có phái, đang bận, phái không hợp giới tính hoặc
    // không có dịch vụ vào phái dùng được. true thì các nhịp sau tự làm: dùng vật phẩm hoặc đi tới NPC, chọn hội
    // thoại theo NpcService, rồi trả done khi server báo phái mới (50003 hoặc RoleData của phiên mới).
    virtual bool join_faction(const FactionGoal& goal) = 0;
    [[nodiscard]] virtual int faction() const = 0;   // phái server báo; 0 = chưa vào phái
    // Contract trang-bi-theo-cap (cổng sẵn sàng): true khi Builder còn điểm tiềm năng hoặc điểm kỹ năng sẽ tự cộng
    // (potential_auto, skill_auto bật, server báo còn điểm, cách cộng của config chia được và chưa bị chặn ở cấp này),
    // hoặc đang chờ server xác nhận lần cộng. Chưa biết số điểm tiềm năng còn lại (chưa hỏi 50001 ở cấp này) thì true.
    [[nodiscard]] virtual bool points_pending(const GameIo& io) const = 0;
};

// B4. Chế đồ bằng kỹ năng sống tới khi túi có đủ vật phẩm (nhiệm vụ chế đồ TaskType 10: server chỉ đếm PropsName
// trong túi, ProcessTask.cs:771-800). Công thức, nguyên liệu tra GameData::recipes(), items(), offers().
struct CraftGoal { int item = 0; int count = 0; std::string why; };
class Crafter : public Capability {
public:
    // Nhận việc. false (lý do ở status().reason) nếu đang bận, không có công thức nào ra item, kỹ năng sống chưa đủ
    // cấp, hoặc thiếu nguyên liệu mà không chế được và không có món bán. true thì các nhịp sau tự làm: mua hoặc chế
    // nguyên liệu, gửi 50058, chờ 50059, lặp tới khi túi có count món (công thức Rate < 100 có thể phải chế lại).
    virtual bool craft(const CraftGoal& goal) = 0;
    [[nodiscard]] virtual int count_in_bag(int item) const = 0;
};

// B4. Lo đồ đạc giữa các hoạt động: bán đồ thừa, mặc trang bị tốt hơn hợp phái/nhánh/giới/cấp, mua Huyền Tinh và
// cường hóa. Không phải hoạt động và không chen sống sót. Bộ não chỉ cho chạy khi hoạt động hiện tại không bận.
// Contract trang-bi-theo-cap: điều Outfitter cần biết từ module khác. Bộ não điền ở mỗi nhịp, trước wants_turn và
// tick của Outfitter, từ Survival::supplies_short, Hunter::fight_ms, focus của hoạt động đang chạy và
// Builder::points_pending.
struct OutfitSignals {
    bool supplies_short = false;   // thiếu thức ăn hoặc bình: không tiêu tiền cho đồ danh vọng, cường hóa
    std::uint64_t fight_ms = 0;    // đã đánh mục tiêu hiện tại bao lâu: dịp "yếu" khi không dưới weak_kill_ms
    // Cổng sẵn sàng (ready_gate): nhiệm vụ săn quái hoạt động đang làm (ActivityFocus::task khi target là
    // kill_monster hoặc monster_drop; 0 khi không săn) và Builder::points_pending.
    int hunt_task = 0;
    bool points_pending = false;
    // KiemTheMobile#308: Activity::lost_fights của chính tuyến. Tăng lên thì mở ngay một lượt mua của dịp "yếu" (khi
    // buy_gear_occasions có weak), không chờ đủ weak_deaths.
    int lost_fights = 0;
    // KiemTheMobile#308: Survival::resting. true: không rời map đang đứng, không đóng lượt mua đang mở.
    bool resting = false;
};
class Outfitter : public Capability {
public:
    // true khi có việc nên làm ở nhịp này theo config hành vi (túi gần đầy, có đồ tốt hơn chưa mặc, có thể cường hóa...).
    [[nodiscard]] virtual bool wants_turn(const GameIo& io) const = 0;
    virtual void set_signals(const OutfitSignals& signals) = 0;
};

// Một hoạt động game (chính tuyến, Bạch Hổ Đường, Quân Doanh...). Sống sót không phải hoạt động.
class Activity : public Capability {
public:
    [[nodiscard]] virtual const std::string& id() const = 0;
    [[nodiscard]] virtual bool ready(const GameIo& io) const = 0;   // đủ điều kiện tham gia lúc này
    virtual void set_active(bool active) = 0;                       // tắt thì làm xong việc dở, không bắt đầu việc mới
    [[nodiscard]] virtual std::optional<ActivityFocus> focus() const = 0;  // nullopt nếu không làm gì
    // KiemTheMobile#308: ready sai vì đang yếu hơn mục tiêu đã thua, nhưng có thể săn quái vừa sức để lên cấp. Bộ não chỉ chọn
    // hoạt động này khi không hoạt động nào khác ready. Thân mặc định cho hoạt động không có việc luyện cấp.
    [[nodiscard]] virtual bool can_train(const GameIo& io) const { (void)io; return false; }
    // KiemTheMobile#308: Survival::lacks, bộ não đưa ở mỗi nhịp cho mọi hoạt động, kể cả khi hoạt động không được tick.
    virtual void set_lacks(const Lacks& lacks) { (void)lacks; }
    // KiemTheMobile#308: số trận thua đã tính từ đầu phiên, chỉ tăng.
    [[nodiscard]] virtual int lost_fights() const { return 0; }
};

} // namespace ktmbot::gameplay
