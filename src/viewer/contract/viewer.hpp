#pragma once
// Kênh xem (#228): cho client Godot ở chế độ khán giả thấy đúng những gì bot thấy, live.
// Worker đưa mọi khung đi qua kết nối của bot vào BotFeed; FeedHub giữ ảnh chụp và phát cho
// người xem qua socket loopback. Dashboard nối vào hub, kiểm ticket rồi chuyển sang WebSocket.
// Kênh xem không bao giờ tự gửi gì lên server game. Người xem đã được trao quyền điều khiển (KiemTheMobile#294) thì hub
// chuyển gói của họ cho worker; worker và session quyết định gửi hay không. Mọi người xem khác chỉ nhận.
//
// Ảnh chụp cho người xem vào giữa chừng gồm ba phần, gửi theo thứ tự:
//   1. khung 104 (role_data) của phiên hiện tại;
//   2. khung trạng thái nhân vật (#237, FeedOptions::state_commands) của CẢ phiên, theo thứ tự đến,
//      cùng một thứ (một món đồ, tiền, cấp, bảng kỹ năng, bảng chỉ số...) chỉ giữ bản mới nhất;
//      không bị xóa khi bot vào map khác, nên người xem mở được bảng Trang bị, Kỹ năng, Nhân vật
//      đúng như server dù bot đã online lâu và không phải đăng nhập lại;
//      nhiệm vụ (#242) giữ theo TỪNG nhiệm vụ, không theo command: phát lại 104 rồi phần 2 phải cho đúng
//      danh sách đang làm, tiến độ và lịch sử đã trả như người xem từ đầu phiên;
//   3. khung vào map gần nhất (123 hoặc 162) và các khung khác đến sau nó, đã gộp.
// Khung trạng thái chỉ nằm ở phần 2, không lặp lại ở phần 3. Người xem đang nối nhận mọi khung live
// đúng thứ tự đến như trước.
#include "../../../libs/gametypes/src/contract/control.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ktmbot::viewer {

enum class Direction : std::uint8_t {
    server_to_bot = 0,   // khung server gửi bot, nguyên dạng [u32 độ dài][u16 command][body]
    bot_to_server = 1    // khung bot gửi lên, CHỈ các command trong FeedOptions::bot_commands
};

struct FeedOptions {
    // Khung bot gửi lên được chép cho người xem, để client vẽ chuyển động và kỹ năng của bot
    // (server không gửi lại chuyển động của chính nhân vật). Mặc định: di chuyển, dừng, kỹ năng, vị trí.
    std::vector<int> bot_commands{107, 413, 45009, 50008, 112};
    // Khung server_to_bot mang trạng thái của chính nhân vật, giữ trong ảnh chụp cho cả phiên (phần 2):
    //   130 thêm đồ, 131 đổi đồ (mặc, tháo, số lượng, vứt), 174 đồ rời túi, 237 cả túi đồ, 428 thuộc tính một món;
    //   138 bạc và bạc khóa, 170 đồng và đồng khóa; 141 cấp và kinh nghiệm;
    //   45000 bảng kỹ năng và điểm kỹ năng còn dư; 50001 chỉ số nhân vật và tiềm năng;
    //   50003 phái và nhánh; 50056 tinh lực, hoạt lực; 50069 danh vọng; 50133 uy danh và vinh dự;
    //   125 nhận nhiệm vụ, 139 tiến độ (giá trị -2 là đã trả, -1 là hủy), 156 hủy nhiệm vụ (#242);
    //   163 cấp cường hóa và khóa của một món (#237). 428 không thay được 163: client không đọc cấp
    //   cường hóa từ 428.
    // Không bao giờ chứa gói đăng nhập, chọn role (20, 100–105) hay nhịp tim (23).
    std::vector<int> state_commands{125, 130, 131, 138, 139, 141, 156, 163, 170, 174, 237, 428,
                                    45000, 50001, 50003, 50056, 50069, 50133};
    // Khung server_to_bot thêm vào phần 2 cho người điều khiển (KiemTheMobile#294): trạng thái của chính nhân vật mà server
    // không gửi lại khi vào map khác, nên hôm nay người xem vào sau lần đổi map bị thiếu. Luật gộp riêng từng lệnh ở
    // AGENTS.md, mục "Trạng thái thêm cho người điều khiển":
    //   45011 hồi chiêu, 45024 xóa hồi chiêu; 45015 hiệu ứng (buff); 151 chế độ PK, 152 trị PK; 50046 lên, xuống ngựa.
    std::vector<int> control_state_commands{151, 152, 45011, 45015, 45024, 50046};
    // Khóa chung của dashboard và worker (KTM_BOT_CONTROL_KEY): hub loopback không có đăng nhập, nên yêu cầu điều khiển phải
    // mang khóa này. Rỗng (tính năng tắt) hoặc yêu cầu sai khóa: nhận mã disabled, không tới worker. Không ghi log.
    std::string control_key;
    // Giới hạn ảnh chụp cho người xem vào giữa chừng. Vượt giới hạn thì bỏ khung cũ nhất của phần 3
    // trước; phần 2 chỉ bị cắt khi phần 3 đã hết. 104 và khung vào map không bao giờ bị bỏ.
    std::size_t max_snapshot_bytes = 4u << 20;
    // Mỗi người xem có hàng đợi riêng; đầy thì người đó bị ngắt với lý do "chậm", bot không bị chặn.
    std::size_t max_viewer_backlog_bytes = 1u << 20;
    std::size_t max_viewers_per_bot = 4;
};

// Một bot. Mọi hàm không chặn, không ném lỗi ra ngoài và không bao giờ làm bot chậm.
class BotFeed {
public:
    virtual ~BotFeed() = default;
    // Gọi cho từng khung sau khi worker đã xử lý. Trước khung 104 (role_data) của phiên hiện tại,
    // mọi khung bị bỏ: kênh xem không chứa gói đăng nhập, SDK hay danh sách role. Khung 104 mới
    // bắt đầu ảnh chụp mới (xóa cả phần trạng thái của phiên trước).
    virtual void frame(Direction direction, int command, std::span<const std::uint8_t> body) = 0;
    // Kết nối của bot đóng; ảnh chụp bị xóa tới phiên sau. Theo reason:
    //   "bot dừng": người xem nhận bản ghi kết thúc (loại 3) ngay.
    //   lý do khác ("bot mất kết nối"): giữ người xem, chờ phiên mới (khung 104, khi người vận hành bật lại bot)
    //   tối đa 120 giây; quá hạn thì gửi loại 3 với lý do đó. Bot không tự vào lại phiên.
    virtual void disconnected(const std::string& reason) = 0;
    // ----- Người điều khiển bot (KiemTheMobile#294) ----- như hai hàm cùng tên của worker::FrameSink; gốc src/ nối hai bên.
    [[nodiscard]] virtual std::vector<contracts::ControlRequest> take_control_requests() { return {}; }
    virtual void control_notice(const contracts::ControlNotice& notice) { (void)notice; }
};

// Một worker. Nghe ở loopback; port in vào log `viewer-port=` để dashboard tìm.
class FeedHub {
public:
    virtual ~FeedHub() = default;
    [[nodiscard]] virtual std::unique_ptr<BotFeed> open(const std::string& bot_id) = 0;
    // Phục vụ người xem; gọi trong vòng lặp của worker, chờ tối đa timeout_ms.
    virtual void poll(int timeout_ms) = 0;
    [[nodiscard]] virtual std::uint16_t port() const = 0;
};

// bind phải là địa chỉ loopback; port 0 = hệ điều hành chọn. Lỗi mở socket thì ném std::runtime_error.
[[nodiscard]] std::unique_ptr<FeedHub> make_feed_hub(const FeedOptions& options,
                                                     const std::string& bind = "127.0.0.1",
                                                     std::uint16_t port = 0);

// Giao thức socket loopback hub <-> dashboard (dashboard là bên nối vào):
//   dashboard gửi một dòng: "WATCH <bot_id>\n"
//   hub trả ảnh chụp (104, khung trạng thái, khung vào map và các khung sau, như đầu file), loại 2,
//   rồi live; mỗi bản ghi: [u8 loại][u32 độ dài nội dung, little-endian][nội dung]
//     loại 0: khung server_to_bot, nội dung = [u32 độ dài][u16 command][body] như trên dây
//     loại 1: khung bot_to_server đã bỏ lớp XOR, cùng dạng
//     loại 2: hết ảnh chụp, từ đây là live
//     loại 3: kết thúc, nội dung = lý do (UTF-8), một trong: "bot không online", "bot dừng",
//             "bot mất kết nối" (hết hạn chờ phiên mới), "chậm",
//             "quá nhiều người xem", "lệnh không hợp lệ", "kênh xem dừng"
//   Giữa hai phiên, người xem đang nối nhận khung 104 của phiên mới rồi live tiếp, không có loại 2 mới.
inline constexpr std::uint8_t kRecordServer = 0, kRecordBot = 1, kRecordLive = 2, kRecordEnd = 3;

// ----- Điều khiển bot trên cùng kết nối xem (KiemTheMobile#294) -----
// Chiều ngược lại, sau dòng WATCH: bản ghi cùng dạng [u8 loại][u32 LE độ dài][nội dung].
//   loại 16 HELLO : rỗng. Người xem hiểu loại 4 và muốn nhận nó. Hub trả ngay một bản ghi loại 4 với trạng thái hiện tại.
//                   Bản ghi đó không mang code, text: lý do của lượt trước hay của yêu cầu người khác không phải câu trả lời cho người mới vào.
//   loại 17 TAKE  : từ dashboard: "<control_key>\n<key>\n<by>", tối đa kMaxTakeRecord byte. Từ trình duyệt: vé điều khiển
//                   (dashboard đổi vé thành dòng trên, không chuyển thẳng). Phải sau HELLO.
//   loại 18 PACKET: [u16 command LE][body], tối đa contracts::kMaxControlPacket byte.
//   loại 19 RETURN: rỗng. Trả lại cho bot, hoặc hủy yêu cầu đang chờ.
// Chiều hub gửi thêm:
//   loại 4 CONTROL: một object JSON UTF-8, định dạng ở AGENTS.md, mục "Giao thức cho client". Chỉ gửi cho kết nối đã HELLO:
//                   client cũ đóng kênh khi gặp loại lạ.
// Luật của hub:
//   - PACKET, RETURN chỉ vào hàng đợi cho worker khi kết nối này đang giữ key mà worker công nhận (ControlNotice::holder).
//     Kết nối khác gửi PACKET thì bỏ gói, báo not_controller tối đa một lần mỗi giây.
//   - Vượt kControlPacketsPerSecond, kControlPacketBurst: bỏ gói, báo too_fast tối đa một lần mỗi giây.
//   - Loại lạ, độ dài quá mức, TAKE trước HELLO hoặc TAKE sai dạng: kết thúc kết nối đó, lý do "lệnh không hợp lệ".
//   - Kết nối giữ key đóng vì bất kỳ lý do gì (kể cả "chậm"): một ControlRequest lost.
//   - Mỗi người xem một hàng đợi duy nhất, theo đúng thứ tự worker gọi frame() và control_notice(). Loại 4 không bao giờ vượt
//     lên trước hay tụt lại sau loại 0, 1, 2: thấy human thì mọi khung và gói bot trước lúc giao quyền đã nằm phía trước.
//   - Từ thông báo state human tới thông báo rời human (returning, hoặc bot), người điều khiển đang nối không nhận bản ghi
//     loại 1: client đã tự vẽ chuyển động và chiêu của mình. Người xem khác vẫn nhận đủ, và ảnh chụp vẫn giữ các khung đó.
//   - WATCH, HELLO, TAKE gửi liền nhau được: ảnh chụp và loại 2 vào hàng đợi ngay lúc nhận WATCH, nên mọi loại 4 nằm sau loại 2.
//   - Hai kết nối cùng key (mạng rớt mà hub chưa biết): kết nối TAKE sau giữ quyền. Kết nối cũ thành người chỉ xem, lúc nó đóng
//     không sinh lost.
inline constexpr std::uint8_t kRecordControl = 4;
inline constexpr std::uint8_t kInputHello = 16, kInputTake = 17, kInputPacket = 18, kInputReturn = 19;
inline constexpr std::size_t kMaxTakeRecord = 512;

} // namespace ktmbot::viewer
