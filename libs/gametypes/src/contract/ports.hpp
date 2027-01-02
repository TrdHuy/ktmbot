#pragma once
// Giao diện các module gameplay con cung cấp cho nhau. Module con không gọi nhau trực tiếp:
// gameplay dựng từng con rồi đưa con trỏ giao diện này cho con cần dùng (architecture §8, quy tắc 1 và 5).
#include "game_data.hpp"
#include "game_io.hpp"
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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
    // KiemTheMobile#396: từ nay không lập đường nào ở map đi qua các vùng này (cổng trong phó bản, bẫy), kể cả đường của Hunter; vòng xa bao nhiêu cũng vòng. Vùng
    // chứa chỗ đứng hoặc đích thì không tránh. Không có đường vòng thì coi như không có đường. Gọi lại thì thay danh sách cũ của map đó, rỗng là thôi tránh. Chặng
    // đang đi không đổi. Thân mặc định cho Mover giả của test.
    virtual void avoid(int map, std::vector<contracts::SpawnArea> areas) { (void)map; (void)areas; }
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

// ----- Tối đa bao lâu một con quái (KiemTheMobile#298, luật ở src/gameplay/combat/AGENTS.md mục "Tối đa bao lâu một con") -----
// Những thứ làm bot đánh nhanh lên hay chậm đi. Khác nhau một trường là "có thứ đã đổi": số đo cũ không còn đúng, phải đo lại, và
// con quái đã để lại được xét lại. Không có máu tối đa, vì lên ngựa cũng làm nó đổi. #308 dùng chung kiểu này.
struct PowerMark {
    int level = 0;
    std::map<int, std::pair<int, int>> gear;   // ô mặc, trừ ô ngựa -> (mã món, cấp cường hóa)
    std::map<int, int> skills;                 // chiêu -> cấp đã học cộng phần đồ cộng thêm
    bool operator==(const PowerMark&) const = default;
};
// Vì sao bot không đánh tiếp một con quái.
enum class PowerWhy : int {
    forecast = 0,   // chưa đánh, tính trước đã thấy quá lâu
    slow = 1,       // đang đánh, máu có xuống nhưng tính ra quá lâu
    healing = 2,    // đang đánh, máu không xuống (quái hồi nhanh hơn bot đánh)
    limit = 3,      // đã đánh hết thời gian cho phép
    defeat = 4      // bot chết lúc đang săn nó (KiemTheMobile#308)
};
struct TooStrong {
    int map = 0, monster = 0;
    PowerWhy why = PowerWhy::forecast;
    std::int64_t hp = 0;              // máu lúc bắt đầu đánh; chưa thấy quái thì máu trong config
    double rate = 0;                  // máu quái mất mỗi giây đo được, đã trừ phần nó hồi; <= 0 là không xuống. defeat mà chưa đánh đủ
                                      // hunt_probe_ms thì lấy bằng usual
    std::uint64_t need_ms = 0;        // thời gian hạ dự kiến cả con; 0 là không bao giờ hạ được
    std::uint64_t limit_ms = 0;       // hunt_max_kill_ms lúc đó
    std::uint64_t fought_ms = 0;      // đã đánh bao lâu; 0 khi forecast
    int count = 0;                    // lần thứ mấy trong phiên Hunter từ chối quái, chỉ tăng
    double usual = 0;                 // tốc độ đo được trên quái khác lúc đó (PowerState::rate); 0 là chưa có. So với rate để biết con này
                                      // khó đánh hơn quái thường bao nhiêu
    int party = 1;                    // HuntGoal::party của trận đó. Lớn hơn 1: rate là của cả đội, không nói gì về sức riêng của bot
};
// Tình trạng sức mạnh, bộ não tính ở mỗi nhịp rồi đưa cho mọi hoạt động.
struct PowerState {
    PowerMark mark;          // Hunter::power_mark
    bool lacking = false;    // còn thiếu bình, thức ăn hoặc còn điểm chưa cộng (Survival::supplies_short, Builder::points_pending)
    bool maxed = false;      // đã nâng hết cỡ: Outfitter::maxed, không points_pending, và không thiếu bình, thức ăn hoặc thiếu mà không
                             // mua được (Survival::can_restock sai)
    double rate = 0;         // Hunter::usual_rate: máu quái mất mỗi giây đo được từ khi có mark này; 0 là chưa đo lại
    bool can_measure = false;   // còn hoạt động khác, kể cả train, đang sẵn sàng: cứ làm việc đó, nó sẽ đo lại tốc độ
};

// Đánh quái tới khi đủ số lượng hoặc đủ vật phẩm rơi.
// Contract Hải Tặc: special = true khi nhiệm vụ chỉ đích danh một quái không phải quái thường (MonsterSpawn::ordinary sai, ví
// dụ hải tặc MonsterType 4). Khi đó Hunter nhận quái ấy, không áp hunt_max_kill_ms (người gọi tự giới hạn bằng thời gian
// rồi gọi stop) và fight_ms trả 0. false: đúng như trước.
// KiemTheMobile#298: trial = true là đánh thử: bỏ qua phần tính trước (kể cả đã từ chối con này), quên thời gian đã đánh cũ, vẫn dừng
// theo luật lúc đang đánh.
// KiemTheMobile#318: party là số người cùng đội đang đánh con này, kể cả mình; 1 là một mình. Lớn hơn 1 thì vẫn theo luật lúc đang đánh, với tốc
// độ là của cả đội. Trận đó không vào mẫu của usual_rate, và bị dừng thì không làm Hunter từ chối con đó khi bot đánh một mình.
struct HuntGoal { int map = 0; int monster = 0; int kills = 0; int drop_item = 0; int drop_count = 0; std::string why;
                  bool special = false; bool trial = false; int party = 1;
                  // KiemTheMobile#331, chỉ hoạt động train dùng. area >= 0: ở yên trong bãi thứ area của MonsterSpawn::areas.
                  // elite: hạ cả Tinh Anh, Thủ Lĩnh cùng mã quái (MonsterData trường 17 là 1, 2), con nào ra thì đánh con đó trước.
                  int area = -1; bool elite = false;
                  // KiemTheMobile#318, chỉ đội hạ trùm dùng. Khác 0: chỉ đánh đúng con quái có mã này (MonsterData trường 1), dù quanh đó còn con
                  // khác cùng monster; chưa thấy nó thì đi tìm như thường. Đổi actor là mục tiêu mới, đo thời gian lại từ đầu. 0: con nào cũng được.
                  std::int64_t actor = 0;
                  // KiemTheMobile#387, chỉ dùng trong phụ bản: chỗ quái đứng do người gọi đưa. Khác rỗng thì Hunter dùng các chỗ này thay cho
                  // GameData::spawns (không có quái phụ bản), chỉ đánh ở map đang đứng, không bao giờ tự đi sang map khác.
                  std::vector<contracts::SpawnArea> areas = {}; };
// KiemTheMobile#331. Số con do chính bot hạ (đòn cuối) và số lần thấy con quá sức, đếm từ lần hunt nhận mục tiêu mới nhất.
struct HuntTally {
    int normal = 0, elite = 0, leader = 0;
    int held = 0;       // Tinh Anh, Thủ Lĩnh đã bỏ vì quá hunt_max_kill_ms, hoặc đang đứng trong bãi mà tính trước là quá
    int others = 0;     // người chơi khác đang đánh quái trong bãi lúc này
};
class Hunter : public Capability {
public:
    // false: không săn được mục tiêu này lúc này, lý do ở status().reason. Do quái quá sức (KiemTheMobile#298) thì too_strong() có
    // giá trị, và gọi lại cùng mục tiêu vẫn false tới khi power_mark đổi, config mới, hoặc goal.trial. Hoạt động nhận false phải đổi hướng.
    virtual bool hunt(const HuntGoal& goal) = 0;
    virtual void stop() = 0;
    // KiemTheMobile#298: có giá trị từ lúc Hunter kết luận quái của mục tiêu quá sức tới khi hunt nhận được một mục tiêu. Đang săn mà kết
    // luận thì Hunter thôi đánh, tick trả idle, và hunt kế tiếp với cùng mục tiêu trả false. Thân mặc định cho Hunter giả của test.
    [[nodiscard]] virtual std::optional<TooStrong> too_strong() const { return {}; }
    // KiemTheMobile#298: tính từ trạng thái server báo lúc này, không gửi gói.
    [[nodiscard]] virtual PowerMark power_mark(const GameIo& io) const { (void)io; return {}; }
    // KiemTheMobile#298: tốc độ hạ quái đo được ở tình trạng sức mạnh hiện tại (loss_rate); 0 khi chưa đủ mẫu.
    [[nodiscard]] virtual double usual_rate() const { return 0; }
    // KiemTheMobile#318: tốc độ mất máu của quái ở trận theo đội gần nhất (HuntGoal::party > 1), thắng hay bị dừng; 0 khi chưa có trận nào đủ
    // hunt_probe_ms. Quái chết sớm hơn thì tính trên cả trận. Nhận một trận theo đội mới thì về 0, để không lấy nhầm số của trận trước.
    [[nodiscard]] virtual double team_rate() const { return 0; }
    // KiemTheMobile#387: máu mỗi giây do riêng mình gây ra (45014) vào quái không thường (MonsterSpawn::ordinary sai, hoặc trùm phụ bản) ở trận gần
    // nhất đủ hunt_probe_ms, một mình hay theo đội, thắng hay thua. 0: chưa đo. Không lấy số từ lúc train.
    // KiemTheMobile#397: tính cả quái loại 4, 5 của mục tiêu có areas, nhưng chỉ con đang nhắm: chiêu đánh lan trúng con khác không làm đo lại từ đầu.
    [[nodiscard]] virtual double boss_rate() const { return 0; }
    // KiemTheMobile#331. Thân mặc định cho Hunter giả của test.
    [[nodiscard]] virtual HuntTally tally() const { return {}; }
    // Contract trang-bi-theo-cap: đã đánh mục tiêu hiện tại bao lâu (now_ms trừ lúc server nhận đòn đầu tiên vào mục
    // tiêu đó). 0 khi không có mục tiêu, mục tiêu vừa chết, bị đổi hoặc bỏ, hay chưa có đòn nào được nhận, và khi HuntGoal::special. Từ
    // KiemTheMobile#298 không còn là dấu hiệu bot yếu (đã bỏ khóa weak_kill_ms).
    [[nodiscard]] virtual std::uint64_t fight_ms(std::uint64_t now_ms) const = 0;
    // Contract thú cưỡi: true khi chiêu mạnh nhất Hunter dùng được lúc đứng dưới đất là chiêu không dùng được lúc cưỡi
    // (SkillDef::horse_limit), tính theo kỹ năng, phái, vũ khí server báo lúc này. Thân mặc định cho Hunter giả của test.
    [[nodiscard]] virtual bool needs_foot(const GameIo& io) const { (void)io; return false; }
};

// KiemTheMobile#390, #391: đánh người chơi khác. Luật an toàn: src/gameplay/combat/AGENTS.md, mục "Đánh người". Hunter không bao giờ đánh
// người; chỉ Duelist làm được, và chỉ trong trận do server mở (Tống Kim, thi đấu môn phái, Tranh đoạt lãnh thổ).
// Một lần giao việc cũng là phép đánh: hết until_ms thì hết phép. Hoạt động phải giao lại ở mỗi nhịp còn được đánh; ngừng giao (bị tắt, người
// lái, bộ não chọn việc khác) thì phép tự hết. until_ms không được quá now_ms + kDuelLeaseMs.
// event: mã sự kiện của gói 50063 (20 Tống Kim, 21 thi đấu môn phái, 50 Tranh đoạt lãnh thổ). map: map của trận, đọc từ config server.
// hold, leash: chỉ đuổi trong leash quanh hold; leash 0 là không giới hạn. Không thấy ai đánh được thì đi về hold.
// siege (KiemTheMobile#398): mã quái của công trình đang đánh, 0 là không có. Khác 0 thì chỉ đánh quái có mã đó, đánh tới khi hạ dù quá hunt_max_kill_ms; người
// phe kia được đánh trước công trình, kể cả người đứng ngoài leash mà cách mình không quá kSiegeGuard.
inline constexpr std::uint64_t kDuelLeaseMs = 2000;
inline constexpr int kSiegeGuard = 300;
// prefer (KiemTheMobile#466): mã quái nên đánh trước các quái khác đang thấy; không đổi thứ tự người trước quái, không đổi luật bỏ mục tiêu quá sức. Rỗng thì như trước.
struct DuelGoal { int event = 0; int map = 0; std::uint64_t until_ms = 0; contracts::Point hold; int leash = 0; std::string why; int siege = 0;
                  std::vector<int> prefer = {}; };
class Duelist : public Capability {
public:
    // Đánh đối phương gần nhất: người và quái phe kia. false (lý do ở status().reason): thiếu event, map, hoặc until_ms quá xa.
    virtual bool fight(const DuelGoal& goal) = 0;
    // Bỏ phép ngay, không ra đòn mới. Đòn đã gửi vẫn đóng ý định như thường.
    virtual void stop() = 0;
    // KiemTheMobile#466: quái có mã này mà Duelist đã bỏ vì quá sức (duel=DROP), và đã hạ được, đếm từ lúc trận mở. Mỗi con đếm một lần.
    struct Tally { int dropped = 0, killed = 0; };
    [[nodiscard]] virtual Tally tally(int monster) const { (void)monster; return {}; }
    // Bộ não gọi ở mọi nhịp, kể cả khi mọi hoạt động tắt. true: đang ở ngoài trận mà server còn để chế độ chiến trường; Duelist lo xin về hòa
    // bình (combat::peace_due) và bộ não không cho đánh gì tới khi false.
    virtual bool settle(GameIo& io) { (void)io; return false; }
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
    // KiemTheMobile#298: đang supplies_short và lúc này mua được (đủ tiền ít nhất một món, có chỗ bán tới được). Thiếu mà không mua
    // được thì không chặn việc "đã nâng hết cỡ". Thân mặc định cho Sống sót giả của test.
    [[nodiscard]] virtual bool can_restock(const GameIo& io) const { (void)io; return false; }
    // KiemTheMobile#294, sắp nhường nhân vật cho người: đang ngồi hồi thì đóng ý định ngồi là chưa rõ qua io.finish, không chờ hết
    // sit_timeout_ms. Không gửi gói. Không ngồi thì không làm gì. Thân mặc định để Sống sót giả trong test cũ còn build.
    virtual void end_rest(const GameIo& io) { (void)io; }
};

// KiemTheMobile#466: nhặt đúng một món rơi đang thấy. Chỉ hoạt động đang giữ trận dùng, khi bộ não không tự tick Looter.
struct GroundDrop { std::int64_t id = 0; int item = 0; contracts::Point at; };
// Nhặt đồ rơi quanh bot khi an toàn.
class Looter : public Capability {
public:
    [[nodiscard]] virtual bool has_pending_drop() const = 0;
    // KiemTheMobile#331: số món item đã rơi cho mình (server ghi bot là chủ) từ đầu phiên, nhặt được hay không. Mỗi món rơi đếm một lần.
    [[nodiscard]] virtual int dropped(int item) const { (void)item; return 0; }
    // KiemTheMobile#466: các món đang nằm đất mà server cho mình nhặt ngay: của mình, hoặc của đội mình đang ở (gói 147 ghi mã đội). Gần trước. Không xét khóa loot, chỗ trống,
    // đường đi.
    [[nodiscard]] virtual std::vector<GroundDrop> ours(const GameIo& io) const { (void)io; return {}; }
    // Đi nhặt đúng món id; các nhịp sau tick tới khi has_pending_drop sai. false: món không còn, túi đầy, hoặc đang bận. stop_take: bỏ nếu còn đang đi; lần nhặt đã gửi thì vẫn chờ server.
    virtual bool take(std::int64_t id) { (void)id; return false; }
    virtual void stop_take() {}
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
                   std::uint64_t until_ms = 0; std::string why;
                   std::int64_t family = 0;   // KiemTheMobile#395: khác 0 thì chỉ nhận người của gia tộc này (thẻ 8), như một điều kiện của "hợp"
                   // KiemTheMobile#467: tên hoạt động để rao tìm người ("Tiêu Dao Cốc"); rỗng thì không rao, không chừa chỗ, gom như trước. family khác 0 thì
                   // rao ở kênh gia tộc, không thì kênh thế giới. any_size: ai hợp tới cũng đi được, kể cả khi tổ đội đã đủ 6 (Vượt ải gia tộc).
                   // leave_server_ms: until_ms tính theo giờ máy chủ, cùng gốc với gói nhịp tim; 0 là chưa biết.
                   std::string title = {}; bool any_size = false; std::int64_t leave_server_ms = 0;
                   // KiemTheMobile#468. radius khác 0: chỉ mời, nhận lời và duyệt đơn của người đứng cách at không quá chừng này. only khác 0: chỉ với đúng
                   // người này; họ đang ở đội khác mà đội đó còn chỗ thì xin vào (50027) thay vì mời. Đội đầy thì không xin.
                   int radius = 0; std::int64_t only = 0; };
// Một thành viên theo server báo (50018, 50023 mỗi 5 giây). Khác map thì at, hp là -1.
struct SquadMember { std::int64_t role = 0; int level = 0; int map = 0; contracts::Point at; std::int64_t hp = 0, hp_max = 0; };
// members gồm cả mình. complete: đội do gather lập đã đủ need, và đã đủ 6 người hoặc đã tới until_ms.
// gave_seat (KiemTheMobile#467): trong chuyến này mình đã nhường chỗ cho người chơi xin vào. Hoạt động thôi chuyến, không tính là hẹn hỏng. Đúng tới khi gather chuyến khác.
struct SquadView { bool in_team = false; bool leader = false; bool complete = false; std::vector<SquadMember> members; bool gave_seat = false; };
class Squad : public Capability {
public:
    // Nhận việc gom đội; gọi lại với cùng why thì cập nhật need, until_ms. false (lý do ở status().reason) khi party_mode khác off
    // (người vận hành đang tự quản đội) hoặc goal thiếu map, khoảng cấp. Người gọi tự đi tới at rồi tick Squad.
    virtual bool gather(const SquadGoal& goal) = 0;
    [[nodiscard]] virtual SquadView view(const GameIo& io) const = 0;
    // Thôi gom, và rời đội (50025) nếu đội đó do gather lập hoặc vào. Không bao giờ rời đội có từ trước.
    virtual void leave() = 0;
    // KiemTheMobile#318: nhường đội trưởng cho role (gói 50022, nhịp tick sau mới gửi). Xong khi bảng đội của server đổi đội trưởng. false và
    // không gửi gì khi: không ở đội do gather lập, mình không phải đội trưởng, role không có trong đội, đang chờ server, hoặc map không cho đổi
    // đội trưởng (MapInfo::team.change_leader). Thân mặc định cho Squad giả của test.
    virtual bool promote(std::int64_t role) { (void)role; return false; }
    // KiemTheMobile#467: đội đã bắt đầu làm việc (nhận nhiệm vụ chung, lên đường): từ đây không đổi chỗ cho người xin vào nữa, tới khi gather chuyến khác.
    virtual void under_way() {}
};

// Phát triển nhân vật: vào phái, cộng điểm tiềm năng và điểm kỹ năng theo nhánh. Phái, nhánh, trọng số và dịch vụ
// vào phái tra GameData lúc chạy (factions(), services()), không có bảng phái viết tay.
// faction = 0: Builder chọn ngẫu nhiên đều trong các phái hợp giới tính bot (FactionDef::sex_limit -1 hoặc bằng
// RoleData.RoleSex) và có dịch vụ vào phái dùng được. branch = 0: Builder tự chọn nhánh (AGENTS.md của build).
struct FactionGoal { int faction = 0; int branch = 0; std::string why; };
struct FactionPick { int faction = 0, route = 0; bool operator==(const FactionPick&) const = default; };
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
    // KiemTheMobile#517: among xếp lại theo ý Builder, hợp ý nhất trước (build::rank_picks với config và nhân vật lúc này). Không gửi gì, không đổi trạng thái.
    // Thân mặc định giữ nguyên thứ tự, cho Builder giả của test.
    [[nodiscard]] virtual std::vector<FactionPick> rank(const std::vector<FactionPick>& among, const GameIo& io) const { (void)io; return among; }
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
    // KiemTheMobile#331: việc tự làm lúc rảnh, theo thứ tự: uống bình tinh lực, hoạt lực; chế sẵn món nộp; luyện nghề (economy/AGENTS.md mục
    // "Luyện nghề, chế đồ Nghĩa Quân"). true: có việc, các nhịp sau tick như craft. false: không có gì làm lúc này.
    virtual bool spare_work(const GameIo& io) { (void)io; return false; }
    // Việc lúc rảnh đang dừng vì thiếu bao nhiêu bạc thường; 0 là không thiếu. Bộ não đưa vào OutfitSignals::craft_silver.
    [[nodiscard]] virtual std::int64_t silver_short() const { return 0; }
};

// B4. Lo đồ đạc giữa các hoạt động: bán đồ thừa, mặc trang bị tốt hơn hợp phái/nhánh/giới/cấp, mua Huyền Tinh và
// cường hóa. Không phải hoạt động và không chen sống sót. Bộ não chỉ cho chạy khi hoạt động hiện tại không bận.
// Contract trang-bi-theo-cap: điều Outfitter cần biết từ module khác. Bộ não điền ở mỗi nhịp, trước wants_turn và
// tick của Outfitter, từ Survival::supplies_short, Hunter::fight_ms, focus của hoạt động đang chạy và
// Builder::points_pending.
struct OutfitSignals {
    bool supplies_short = false;   // thiếu thức ăn hoặc bình: không tiêu tiền cho đồ danh vọng, cường hóa
    std::uint64_t fight_ms = 0;    // đã đánh mục tiêu hiện tại bao lâu; không còn mở dịp "yếu" (KiemTheMobile#298)
    // Cổng sẵn sàng (ready_gate): nhiệm vụ săn quái hoạt động đang làm (ActivityFocus::task khi target là
    // kill_monster hoặc monster_drop; 0 khi không săn) và Builder::points_pending.
    int hunt_task = 0;
    bool points_pending = false;
    // KiemTheMobile#298: TooStrong::count lớn nhất trong Activity::power_need của mọi hoạt động; 0 là chưa có. Tăng lên thì mở ngay một
    // lượt mua của dịp "yếu" (khi buy_gear_occasions có weak), không chờ đủ weak_deaths.
    int power_need = 0;
    // Đang có hoạt động dừng vì quái quá sức. Khi đó Outfitter còn việc nâng đồ làm được (maxed sai, ví dụ vừa kiếm đủ tiền) cũng mở lượt.
    bool power_wanted = false;
    std::int64_t craft_silver = 0;   // KiemTheMobile#331: Crafter::silver_short
    // KiemTheMobile#380: có hẹn với đội hoặc đang ở đội tự lập. Khi đó supplies_short cũng đúng; cờ này để biết không được bỏ đi ghép Huyền Tinh.
    bool appointment = false;
    // KiemTheMobile#388: số ô trống lớn nhất trong Activity::bag_slots của mọi hoạt động đang bật. Túi trống ít hơn thì bán đồ thừa như lúc
    // nhiệm vụ đã xong mà thiếu ô nhận thưởng (KiemTheMobile#284). 0: không cần.
    int bag_slots = 0;
};
class Outfitter : public Capability {
public:
    // true khi có việc nên làm ở nhịp này theo config hành vi (túi gần đầy, có đồ tốt hơn chưa mặc, có thể cường hóa...).
    [[nodiscard]] virtual bool wants_turn(const GameIo& io) const = 0;
    virtual void set_signals(const OutfitSignals& signals) = 0;
    // KiemTheMobile#298: đồ đạc đã nâng hết cỡ: không lượt mua hay lượt sẵn sàng nào đang mở, và với tiền dư lúc này không bước nào của
    // gear_steps còn việc làm được (mặc đồ trong túi, mua, đổi danh vọng, cường hóa) theo đúng luật tiền, tầm đi và công tắc của config.
    // Bán đồ, đổi bạc và mua ngựa không tính. Việc vừa thử mà không xong (không tới được NPC, server từ chối) thì coi như hết, tới khi lên
    // cấp, túi có món mới, hoặc đủ tiền cho món trước đó chưa đủ; nếu không bot đi mua mãi. Thân mặc định cho Outfitter giả của test.
    [[nodiscard]] virtual bool maxed(const GameIo& io) const { (void)io; return true; }
};

// ----- Nhờ giúp, đi giúp qua chat (KiemTheMobile#468, social/AGENTS.md mục cùng tên) -----
struct HelpPlace { int map = 0; contracts::Point at; };
// Việc mình nhờ. target, level, hp: con phải hạ. people: cần thêm mấy người, không kể mình. at: chỗ mình đứng chờ. until_ms: thôi chờ (đồng hồ GameIo::now_ms).
// until_server_ms: mốc đó theo giờ máy chủ, 0 là chưa biết.
struct HelpAsk { std::string target; int level = 0; std::int64_t hp = 0; int people = 0; HelpPlace at; std::uint64_t until_ms = 0; std::int64_t until_server_ms = 0; std::string why; };
// Lời nhờ nghe được. who: tên người nhờ, chat không cho biết mã nhân vật. channel: kênh đã nghe. at rỗng: họ chưa nói ở đâu. people, level: 0 là không nói.
struct HelpCall { std::string who; int channel = 0; std::optional<HelpPlace> at; int people = 0; int level = 0; std::uint64_t heard_ms = 0; };
// Người nói và nghe chat nhờ giúp. Chỉ biết điều hiện trên khung chat như người chơi; không biết ai là bot. Mỗi bot một cái, bộ não tick ở mọi nhịp.
class HelpDesk : public Capability {
public:
    // Nhờ giúp. Gọi lại cùng why thì cập nhật, không nói lại từ đầu. false (lý do ở status().reason) khi help_ask tắt, thiếu target, chỗ, hoặc không có kênh nào
    // nói được. Nói mấy câu, kênh nào: social/contract/help_chat.hpp, help_channel.
    virtual bool ask(const HelpAsk& ask) = 0;
    virtual void stop_asking() = 0;
    // Mấy người đã nhận lời việc đang nhờ. 0 khi không nhờ gì. Nhận lời chưa chắc là sẽ tới.
    [[nodiscard]] virtual int coming() const = 0;
    // Các lời nhờ của người khác còn mở mà chưa đủ người nhận, cũ trước. Chưa xét tới lượt hay sức mình. Rỗng khi help_go tắt.
    [[nodiscard]] virtual std::vector<HelpCall> calls(const GameIo& io) const = 0;
    // Xin nhận lời nhờ của who. hops: số lần đổi map, -1 là chưa biết chỗ; khi đó câu trả lời hỏi luôn vị trí. Nói sau khi tới lượt (help_turn), thôi nếu trong lúc
    // chờ đã đủ người khác nhận. Gọi lại ở mỗi nhịp cho tới khi khác waiting.
    enum class Answer { waiting, said, taken, closed };
    virtual Answer answer(const std::string& who, int hops, const GameIo& io) = 0;
};

// ----- Việc Thương Hội làm trong trận Tống Kim (KiemTheMobile#466; quest/AGENTS.md, mục "Nhiệm vụ làm trong Tống Kim") -----
// Thương Hội biết nhiệm vụ và hội thoại, Tống Kim biết trận. Tống Kim hỏi want, tự lo đường đi và lúc nào đi; tới nơi thì gọi visit ở mỗi nhịp.
// npc: có nhiệm vụ trả được ngay ở NPC này trong trận; 0 là không. must: chỉ trong trận mới trả được (giao thư). item, missing: món còn thiếu mấy cái; 0 là không thiếu gì.
struct BattleWant { int npc = 0; bool must = false; int item = 0; int missing = 0; };
class BattleErrand {
public:
    virtual ~BattleErrand() = default;
    [[nodiscard]] virtual BattleWant want(const GameIo& io) const = 0;
    // Đang đứng cạnh NPC: trả, rồi nhận và làm tiếp mọi việc xong được tại chỗ. working: gọi lại ở nhịp sau, chưa được rời chỗ. done: hết việc ở đây. idle: NPC không cho, thôi tới hết
    // trận. Không đi đâu, không bao giờ hủy nhiệm vụ.
    virtual TickResult visit(GameIo& io) = 0;
    // Trận đóng hoặc mình ngã: thôi chờ lần bấm đang dở.
    virtual void leave(GameIo& io) = 0;
};

// Một hoạt động game (chính tuyến, Bạch Hổ Đường, Quân Doanh...). Sống sót không phải hoạt động.
class Activity : public Capability {
public:
    [[nodiscard]] virtual const std::string& id() const = 0;
    [[nodiscard]] virtual bool ready(const GameIo& io) const = 0;   // đủ điều kiện tham gia lúc này
    virtual void set_active(bool active) = 0;                       // tắt thì làm xong việc dở, không bắt đầu việc mới
    [[nodiscard]] virtual std::optional<ActivityFocus> focus() const = 0;  // nullopt nếu không làm gì
    // KiemTheMobile#298: bộ não đưa ở mỗi nhịp cho mọi hoạt động, trước ready, kể cả hoạt động không được tick.
    virtual void set_power(const PowerState& power) { (void)power; }
    // KiemTheMobile#298: con quái hoạt động này đang phải dừng vì quá sức; nullopt khi không có. Có giá trị suốt lúc đang nâng sức mạnh và lúc
    // đã để con đó lại, tới khi được đánh lại hoặc nhiệm vụ xong. Thân mặc định cho hoạt động không săn quái.
    [[nodiscard]] virtual std::optional<TooStrong> power_need() const { return {}; }
    // ----- Trí nhớ qua lần khởi động lại (KiemTheMobile#363) -----
    // Phần của hoạt động này trong Brain::memory, cùng luật: rỗng khi không có gì để nhớ, chỉ đổi khi điều cần nhớ đổi. Hoạt động tự chọn định
    // dạng, bắt đầu bằng số phiên bản. Thân mặc định cho hoạt động không cần nhớ.
    [[nodiscard]] virtual std::string memory() const { return {}; }
    // Nhận lại văn bản memory() đã trả ở lần chạy trước, sau set_behavior_config, trước ready và tick đầu tiên. false: không đọc được
    // (hỏng, thiếu, phiên bản lạ) và không đổi gì trong hoạt động. Không gửi gói, không ném lỗi.
    [[nodiscard]] virtual bool recall(const std::string& saved, const GameIo& io) { (void)saved; (void)io; return false; }
    // KiemTheMobile#318: hoạt động có hẹn với đội ở nhịp này: đang trong đội nó lập, hoặc đang giờ hẹn mà nó cần đi. Bộ não cho nó chạy trước mọi
    // hoạt động khác, bất kể activity_order, vì đồng đội chỉ chờ có hạn. true thì ready cũng true. Thân mặc định: không bao giờ có hẹn.
    [[nodiscard]] virtual bool meeting(const GameIo& io) const { (void)io; return false; }
    // KiemTheMobile#363: hẹn đang có (meeting đúng) chỉ là đi giúp đội người khác, bot không cần chuyến đó cho việc của mình.
    [[nodiscard]] virtual bool helping(const GameIo& io) const { (void)io; return false; }
    // KiemTheMobile#363: đang đánh dở một mình một con mà bỏ đi là mất công đã đánh. Bộ não giữ hoạt động này, việc khác chờ, kể cả hẹn đi giúp
    // (helping); chỉ hẹn mà bot cần cho việc của mình (meeting đúng, helping sai) được cắt ngang. true thì ready cũng true.
    [[nodiscard]] virtual bool unfinished(const GameIo& io) const { (void)io; return false; }
    // KiemTheMobile#388: hôm nay hoạt động này còn cho ra món item được không, ở cấp, sức và số lượt lúc này. Trả tên tiếng Việt của hoạt động để ghi
    // lý do; rỗng là không. Không xét giờ mở, giờ hẹn hay việc đang bận: những thứ đó chỉ cần chờ. Không xét công tắc activity_<id>: bộ não
    // chỉ hỏi hoạt động đang bật. Chỉ trả tên khi món đó thật sự vào túi bot.
    [[nodiscard]] virtual std::string gives(int item, const GameIo& io) const { (void)item; (void)io; return {}; }
    // KiemTheMobile#466: còn trận nào của hoạt động này hôm nay hoặc ngày mai mà làm được nhiệm vụ quest không. Trả câu cho người đọc ("trận Tống Kim 19 giờ"); rỗng là không. Khác gives:
    // ở đây bot chưa chắc có món, nên người hỏi không tính hạn chờ. Bộ não chỉ hỏi hoạt động đang bật.
    [[nodiscard]] virtual std::string battles(const contracts::QuestDef& quest, const GameIo& io) const { (void)quest; (void)io; return {}; }
    // KiemTheMobile#466: việc làm trong trận của hoạt động khác; chỉ Thương Hội có.
    [[nodiscard]] virtual BattleErrand* errand() { return nullptr; }
    // KiemTheMobile#388: hoạt động đang phải dừng tới khi túi trống ít nhất chừng này ô; 0 là không.
    // KiemTheMobile#490: hoạt động sắp đi cũng trả số ô muốn có; không dọn được tới mức đó thì vẫn có thể đi.
    [[nodiscard]] virtual int bag_slots() const { return 0; }
};

} // namespace ktmbot::gameplay
