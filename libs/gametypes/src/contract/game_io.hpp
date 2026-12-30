#pragma once
// Giao diện một nhịp chơi giữa worker (giữ kết nối) và gameplay (ra quyết định).
// Kiểu dùng chung của hai module anh em nên đặt ở thư viện (architecture §8, quy tắc 5, 9).
#include "protocol.hpp"
#include "state.hpp"
#include "budget.hpp"
#include "behavior_config.hpp"
#include "trace.hpp"
#include <optional>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <ktmcore/serialization/framing.hpp>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/session/batch.hpp>
#include <ktmcore/session/world.hpp>

namespace ktmbot::contracts {

// Ghi nhật ký ý định trước khi gửi và kết quả sau khi server xác nhận (đang là QaStartIntent/QaFinishIntent).
// Kho bận (KiemTheMobile#275; src/worker/AGENTS.md, mục "Kho bận"):
//   - StartIntent ném StoreBusy: ý định chưa được ghi, không được gửi gói. Module để ngoại lệ đi qua, và trước khi start trả
//     về không được ghi nhận ý định là đang chờ; nhịp sau bộ não quyết định lại từ đầu.
//   - FinishIntent không ném vì kho bận. true nghĩa là đã lưu, hoặc worker đã nhận giữ và sẽ lưu trước mọi ý định mới.
using StartIntent = std::function<bool(const ProtocolRequest&, const std::string& before_state)>;
using FinishIntent = std::function<bool(const ProtocolOutcome&, const SessionIdentity& current,
                                        const std::string& receipt, bool reconciled)>;
// Gửi một gói lên server qua kết nối đang giữ lease. Trả false thì không được coi là đã gửi.
using Send = std::function<bool(int command, std::span<const std::uint8_t> body)>;

// Mọi thứ một module gameplay được dùng trong một nhịp. Mượn, không giữ qua nhịp sau.
struct GameIo {
    const CoreStateView& view;
    const WorkerBudget& budget;
    // Mover là module duy nhất ghi vào đây: vị trí của role (thẻ 13, 14, 15 của World) theo đường đang đi dự tính, như
    // client đặt Coordinate mỗi khung hình (Client GSprite_Moving.cs:56-69, 115-118). Module khác chỉ đọc. Trong lúc người
    // điều khiển (KiemTheMobile#294) bộ não không tick, session ghi các thẻ này theo gói của người (GameConnection::relay).
    ktmcore::session::Receiver& receiver;
    const ktmcore::serialization::Schema& schema;
    std::uint64_t now_ms = 0;
    const StartIntent& start;
    const FinishIntent& finish;
    const Send& send;
    BotTracer* trace = nullptr;            // vết chi tiết của bot (dialog, hit, cast, hunt...); nullptr = không ghi
};

// Lần đổi map bộ não đang chờ trong phiên (qua cổng, đi Xa Phu, hồi sinh về thành). cause là tên ổn định ghi vào log
// `bot-session=map-change cause=`: "portal", "travel", "revive". Đổi map không có RegionEntry khớp là do server tự
// chuyển bot (cause "server").
struct RegionEntry { SessionIdentity session; int destination_map = 0; std::string cause; };

// Contract "luôn ở trong game": không có kết quả nào xin worker đăng nhập lại. Mọi việc (đối chiếu vị trí, gỡ kẹt,
// đòn bị từ chối, hồi sinh, xác nhận nhiệm vụ, cộng điểm) xử lý trong phiên đang có, như client thật.
enum class TickResult : std::uint8_t {
    idle,     // không có gì để làm ở nhịp này
    working,  // đang làm, đã hoặc chưa gửi gói
    done,     // xong mục tiêu được giao
    failed    // dừng hẳn việc của module; lý do ở status().reason. Bot vẫn ở trong game (không đăng xuất)
};

struct CapabilityStatus {
    bool busy = false;          // đang giữa một hành động không được ngắt (đi dở, chờ xác nhận)
    std::string reason;         // vì sao đang chờ hoặc dừng, tiếng Việt, hiện trên dashboard
};

// Một khả năng có nhịp. Mọi module gameplay con và bộ não gameplay đều theo giao diện này.
class Capability {
public:
    virtual ~Capability() = default;
    virtual TickResult tick(GameIo& io) = 0;
    // Mỗi gói server gửi về, sau khi ktmcore đã cập nhật World. Vẫn gọi đủ trong lúc người điều khiển, khi tick dừng.
    virtual void observe(const ktmcore::serialization::Frame& frame,
                         const ktmcore::session::WorldEvent& event, const GameIo& io) = 0;
    // Phiên kết thúc (người vận hành tắt bot hoặc mất kết nối thật): ý định đang chờ phải được đóng là indeterminate,
    // không gửi lại. Không có phiên sau cho cùng đối tượng: không giữ trạng thái "chờ đối chiếu ở phiên mới".
    virtual void interrupted(const FinishIntent& finish) = 0;
    [[nodiscard]] virtual CapabilityStatus status() const = 0;
    // Config hành vi hiệu lực (contract config-hanh-vi, config/README.md). Worker gọi trên Brain trước nhịp đầu và mỗi
    // lần file config của bot đổi (bản mới đã hợp lệ); Brain chuyển cho mọi module con. Module đọc khóa từ bản mới nhất
    // ở mỗi quyết định, không giữ giá trị mặc định riêng. Thân rỗng cho module không đọc khóa nào (ví dụ Mover giả của
    // test); module có khóa override và chưa nhận config thì không làm gì có side effect.
    virtual void set_behavior_config(std::shared_ptr<const BehaviorConfig> config) { (void)config; }
};

// Contract thao tác treo (KiemTheMobile#250). Phán quyết một ý định của phiên trước theo trạng thái server gửi khi bot
// vào lại. phase: confirmed (server đã làm), rejected (server không làm, hoặc việc đã hết hiệu lực cùng phiên cũ),
// indeterminate (không chứng minh được: ý định giữ nguyên, bot không chơi). evidence: "<khóa>=<giá trị>;..." đã dùng để
// kết luận, hoặc vì sao không kết luận được; ghi vào receipt và log, không rỗng.
struct IntentVerdict { RequestPhase phase = RequestPhase::indeterminate; std::string evidence; };
struct OpenIntent;                         // store.hpp

// Bộ não của một bot: sống sót luôn ưu tiên, rồi mới tới hoạt động theo thứ tự cấu hình.
// Hành vi và danh sách hoạt động (activity_order, activity_<id>) đều đọc từ config hành vi (set_behavior_config), không
// cần khởi động lại; không còn kênh Behavior hay danh sách hoạt động dựng từ bảng settings.
class Brain : public Capability {
public:
    // Hoạt động đang chạy ("" nếu không có), để worker ghi log và dashboard hiển thị.
    [[nodiscard]] virtual std::string activity() const = 0;
    // Có được gửi xung vị trí 112 ở nhịp này không. Client gửi 112 mỗi 800 ms cả lúc đang đi, với vị trí tự tính
    // (Client GScene.cs:37-42, GScene_BackgroundWork.cs:68-84, TCPGame.cs:539-559); bot cũng gửi khi Mover đang đi bộ
    // (Mover::walking). Không gửi khi đang qua cổng/NPC (chờ server đổi map) hoặc đang hồi phục.
    [[nodiscard]] virtual bool scene_pulse_allowed() const = 0;

    // Vòng đời phiên, worker gọi theo thứ tự: role_loaded → (region_entry/region_entered)* → socket_closed.
    // Mỗi đối tượng Brain sống đúng một phiên: socket_closed là lần gọi vòng đời cuối; bật lại bot thì worker dựng
    // Brain mới. Ý định dở của lần chạy trước đối chiếu qua judge_intent.
    // Server tải role (104), trước 105. false thì worker kết thúc phiên (SessionEnd bot_fault), không gửi lại gì
    // (lý do ở status().reason, ví dụ đối chiếu di chuyển dở thất bại).
    [[nodiscard]] virtual bool role_loaded(const GameIo& io) = 0;
    // Lần đổi map bộ não đang chờ (cổng, Xa Phu, hồi sinh), để worker ghi cause vào log. Worker KHÔNG dùng nó để
    // duyệt: server đổi map thì kết nối luôn làm theo trong phiên (ConnectionHooks::on_map_change).
    [[nodiscard]] virtual std::optional<RegionEntry> region_entry() const = 0;
    // Server đã đặt bot lên lưới map mới, cùng socket, cùng thế hệ; map và tọa độ trong io.view là của gói 123 (như
    // client ServerMapConversion đặt RoleData.MapCode/PosX/PosY, PlayZone_Network.cs:4210-4223). Bộ não xác nhận việc
    // đang chờ ngay bằng view này. true: đây là lần đổi map đang chờ và đã xác nhận; false: server tự chuyển bot (GM,
    // script, bị đưa về thành): bộ não bỏ việc dở gắn với map cũ (đóng ý định rejected/indeterminate theo bằng chứng)
    // và lập lại kế hoạch từ vị trí mới. Cả hai trường hợp worker giữ phiên, không đăng nhập lại.
    [[nodiscard]] virtual bool region_entered(const GameIo& io) = 0;
    // Contract thao tác treo: worker gọi khi bot đã online, TRƯỚC tick đầu tiên, một lần cho mỗi Store::open_intents.
    // Chỉ đọc io.view (và GameData); không gửi gói, không ghi nhật ký, không đổi trạng thái bộ não. Luật từng loại ở
    // src/gameplay/AGENTS.md, mục "Contract thao tác treo". Loại lạ, before_state thiếu khóa cần dùng thì indeterminate.
    [[nodiscard]] virtual IntentVerdict judge_intent(const OpenIntent& intent, const GameIo& io) const {
        (void)intent; (void)io;
        return {RequestPhase::indeterminate, "reason=judge-not-implemented"};
    }
    // ----- Người điều khiển bot (KiemTheMobile#294; src/gameplay/AGENTS.md, mục cùng tên) -----
    // true: worker sắp giao nhân vật cho người. Từ nhịp kế tiếp bộ não chỉ làm xong thao tác đang chờ server, không mở việc
    // mới; đang đi bộ thì dừng như người thả tay (413, đóng b1.move là superseded); đang ngồi hồi thì đóng ý định ngồi như
    // lúc hết giờ. Vẫn được tick. false: thôi nhường, chơi tiếp như chưa có gì. Gọi lặp cùng giá trị thì không làm gì thêm.
    virtual void yield_control(bool yielding) { (void)yielding; }
    // Người vừa trả nhân vật, gọi trước tick kế tiếp; không còn ý định nào của bot đang mở. Bộ não bỏ mọi kế hoạch, mục
    // tiêu, đường đi, hội thoại, cửa hàng và số liệu đọc trước đó, rồi quyết định lại từ io.view như một bộ não mới vừa vào
    // game ở đúng chỗ này. Chỉ giữ điều server chỉ báo một lần và observe đã thấy: bảng hồi sinh (50010) còn mở, và các hạn
    // mức đếm theo thời gian (ví dụ revive_per_hour), và trí nhớ (memory) lúc yield_control(true). Giữ cả config hành vi. Không gửi gói trong hàm này.
    virtual void control_returned(const GameIo& io) { (void)io; }
    // ----- Trí nhớ qua lần khởi động lại (KiemTheMobile#363; src/gameplay/AGENTS.md, mục cùng tên) -----
    // Những điều bộ não cần nhớ sau khi worker hoặc bot khởi động lại, theo phần (id hoạt động -> văn bản). Không có gì để nhớ thì
    // không có phần đó. Worker gọi tối đa mỗi giây một lần, so với bản đã lưu và chỉ ghi phần đã đổi, nên văn bản chỉ được đổi khi điều
    // cần nhớ đổi: không để đồng hồ hay số đo đang chạy vào đây.
    [[nodiscard]] virtual std::map<std::string, std::string> memory() const { return {}; }
    // Bản đã lưu của lần chạy trước. Gọi đúng một lần, khi bot đã online, sau set_behavior_config đầu tiên và judge_intent, trước tick đầu
    // tiên; chưa lưu gì thì saved rỗng. Phần nào đọc không được thì bộ não ghi log, bỏ phần đó và chơi như chưa nhớ gì; không ném lỗi. Không
    // gửi gói trong hàm này.
    virtual void recall(const std::map<std::string, std::string>& saved, const GameIo& io) { (void)saved; (void)io; }
    // Phiên kết thúc (người vận hành tắt bot, mất lease, mất kết nối thật). Ý định đang chờ của phiên old đóng là
    // indeterminate qua finish. Không có phiên mới cho Brain này.
    virtual void socket_closed(const SessionIdentity& old, std::uint64_t now_ms, const FinishIntent& finish) = 0;
};

} // namespace ktmbot::contracts
