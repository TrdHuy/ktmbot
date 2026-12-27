#pragma once
// Người xem điều khiển nhân vật trên chính phiên của bot (KiemTheMobile#294).
// Kiểu và luật dùng chung của worker (máy trạng thái), session (lọc và gửi gói), viewer (giao thức với client).
// Chỉ dùng thư viện chuẩn. Luật đầy đủ: src/worker/AGENTS.md, mục "Người điều khiển bot".
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot::contracts {

// Ai đang lái nhân vật. Chỉ worker đổi trạng thái này.
//   bot       → yielding : nhận yêu cầu điều khiển hợp lệ
//   yielding  → human    : bot đã nghỉ (không còn thao tác dở)
//   yielding  → bot      : quá control_yield_ms mà còn thao tác dở, người xin hủy hoặc mất kết nối
//   human     → returning: trả lại, hết hạn mất kết nối, hết hạn không thao tác
//   returning → bot      : đã vào game ổn định và bộ não đã lập lại kế hoạch
// Phiên kết thúc, bot được cho dừng hoặc mất lease: bỏ qua returning, ControlNotice cuối có state bot và mã lý do.
enum class ControlState : std::uint8_t { bot, yielding, human, returning };
[[nodiscard]] constexpr std::string_view control_state_name(ControlState state) noexcept {
    switch (state) {
    case ControlState::bot: return "bot";
    case ControlState::yielding: return "yielding";
    case ControlState::human: return "human";
    case ControlState::returning: return "returning";
    }
    return "bot";
}

// Vì sao có thông báo. Tên là phần ổn định cho client và log; chữ là câu client hiện nguyên văn.
enum class ControlCode : std::uint8_t {
    none,
    // Từ chối yêu cầu điều khiển
    taken, busy, stopping, not_in_game, quarantined, invalid_ticket, disabled,
    // Hết lượt điều khiển
    released, idle, link_lost, stopped, session_ended,
    // Một gói bị bỏ, lượt điều khiển vẫn tiếp tục
    forbidden, malformed, changing_map, too_fast, not_controller
};
struct ControlText { ControlCode code; std::string_view name, text; };
inline constexpr std::array kControlTexts{
    ControlText{ControlCode::none, "", ""},
    ControlText{ControlCode::taken, "taken", "Người khác đang điều khiển nhân vật này."},
    ControlText{ControlCode::busy, "busy", "Bot chưa làm xong việc đang dở. Hãy bấm Điều khiển lại sau ít giây."},
    ControlText{ControlCode::stopping, "stopping", "Bot đang được cho dừng."},
    ControlText{ControlCode::not_in_game, "not_in_game", "Nhân vật chưa vào game."},
    ControlText{ControlCode::quarantined, "quarantined", "Bot còn thao tác chưa rõ kết quả. Hãy gỡ trên dashboard trước."},
    ControlText{ControlCode::invalid_ticket, "invalid_ticket", "Yêu cầu điều khiển đã hết hạn. Hãy bấm Điều khiển lại."},
    ControlText{ControlCode::disabled, "disabled", "Bot này chưa bật tính năng điều khiển."},
    ControlText{ControlCode::released, "released", "Đã trả nhân vật lại cho bot."},
    ControlText{ControlCode::idle, "idle", "Đã trả lại cho bot vì lâu không có thao tác."},
    ControlText{ControlCode::link_lost, "link_lost", "Đã trả lại cho bot vì mất kết nối quá lâu."},
    ControlText{ControlCode::stopped, "stopped", "Bot đã được cho dừng nên lượt điều khiển kết thúc."},
    ControlText{ControlCode::session_ended, "session_ended", "Nhân vật đã mất kết nối với game."},
    ControlText{ControlCode::forbidden, "forbidden", "Không dùng được lệnh này khi đang điều khiển bot."},
    ControlText{ControlCode::malformed, "malformed", "Lệnh vừa rồi không hợp lệ nên không được gửi."},
    ControlText{ControlCode::changing_map, "changing_map", "Đang chuyển bản đồ, hãy đợi một chút."},
    ControlText{ControlCode::too_fast, "too_fast", "Thao tác quá nhanh, một số lệnh không được gửi."},
    ControlText{ControlCode::not_controller, "not_controller", "Bạn đang chỉ xem. Hãy bấm Điều khiển trước."},
};
[[nodiscard]] constexpr std::string_view control_code_name(ControlCode code) noexcept {
    for (const auto& row : kControlTexts) if (row.code == code) return row.name;
    return "";
}
[[nodiscard]] constexpr std::string_view control_code_text(ControlCode code) noexcept {
    for (const auto& row : kControlTexts) if (row.code == code) return row.text;
    return "";
}

// ----- Gói của người điều khiển -----
// Trình duyệt gửi [u16 command LE][body], body cùng dạng body của FrameDirection::bot_to_server: không checksum, không
// ticks, không XOR. Session đóng gói như gói của bot (ktmcore encode_client_frame), vì GameServer đóng kết nối khi ticks
// lùi hoặc checksum sai (GameServer Server/TCPManager.cs:404-439) và chỉ session biết ticks đã gửi.
inline constexpr std::size_t kMaxControlPacket = 16384;      // cả 2 byte command
inline constexpr std::size_t kControlPacketsPerSecond = 60;  // thùng token: nạp đều 60 mỗi giây, chứa tối đa 120
inline constexpr std::size_t kControlPacketBurst = 120;

// Danh sách chặn, không phải danh sách cho phép: lệnh không nêu ở đây thì được gửi, kể cả lệnh tiêu đồng.
enum class PacketRule : std::uint8_t {
    relay,          // gửi nguyên
    session_owned,  // session tự gửi. Client thật tự động gửi kèm nên bỏ im lặng, không báo lỗi
    map_change,     // 123: gửi khi đúng điều kiện, xem GameConnection::relay
    forbidden       // không bao giờ gửi, báo mã forbidden
};
// Nguồn: GameServer c0f5a92. Handler trả RESULT_FAILED thì server đóng kết nối (Server/TCPManager.cs:589-596).
//   20 CMD_LOGIN_ON2, 100 CMD_LOGIN_ON, 101 danh sách role, 102 tạo role, 104 chọn role: đăng nhập và chọn role
//      (KT_TCPHandler_Core.cs:1106, 1213, 812, 958, 209).
//   98, 99, 103: xóa và khôi phục role (enum TCPGameServerCmds; không có case trong ProcessCmd).
//   22 CMD_LOG_OUT: luôn RESULT_FAILED (Server/TCPCmdHandler.cs, case CMD_LOG_OUT).
//   10000..30767: lệnh các máy chủ nói với nhau và lệnh server báo cho client (CMD_DB_START_CMD ... CMD_DB_ERR_RETURN), trong đó
//      14000 CMD_SPR_KF_SWITCH_SERVER (server báo client chuyển máy chủ), 14001 CMD_SPR_CHANGE_NAME (đổi tên nhân vật). GameServer 56475a6
//      không có case nào cho dải này: client gửi thì rơi vào default của ProcessCmd và server đóng kết nối
//      (Server/TCPCmdHandler.cs:3091-3103). Ca thật 26/12/2026: gửi 14000, 160 ms sau server đóng. Client không bao giờ gửi lệnh nào ở đây.
//   50200 CMD_KT_GOI_COIN: nút mua gói đồng của client; server cũng không có case nên bấm là mất phiên.
//   1141 CMD_SPR_KUAFU_MAP_ENTER: chuyển nhân vật sang máy chủ khác (KuaFuMapManager.cs:235); phiên không theo được.
//   0xffff: server đóng kết nối ngay (Server/TCPManager.cs:455-468).
//   23 nhịp tim cần token của session (KT_TCPHandler_Core.cs:1455); 105 đồng bộ giờ lúc đăng nhập (:1601);
//   106, 124 vào map: session gửi sau 123 (KT_TCPHandler_Core.cs:109, KT_TCPHandler_Map.cs:29). Gửi 106 lần hai đặt lại nhân
//      vật trên lưới map.
inline constexpr int kServerCommandsFirst = 10000, kServerCommandsLast = 30767;
[[nodiscard]] constexpr PacketRule control_packet_rule(int command) noexcept {
    switch (command) {
    case 20: case 22: case 98: case 99: case 100: case 101: case 102: case 103: case 104: case 1141: case 50200: case 0xffff:
        return PacketRule::forbidden;
    case 23: case 105: case 106: case 124:
        return PacketRule::session_owned;
    case 123:
        return PacketRule::map_change;
    default:
        if (command >= kServerCommandsFirst && command <= kServerCommandsLast) return PacketRule::forbidden;
        return command < 0 || command > 0xffff ? PacketRule::forbidden : PacketRule::relay;
    }
}
// Gói client tự gửi đều đặn, không phải thao tác của người: không làm mới hạn control_idle_ms.
//   23 nhịp tim, 105, 106, 124 vào map, 112 vị trí (800 ms), 211 đã tải xong đối tượng, 613 ping (2 giây), 831 đồng bộ giờ.
[[nodiscard]] constexpr bool control_packet_is_automatic(int command) noexcept {
    switch (command) {
    case 23: case 105: case 106: case 112: case 124: case 211: case 613: case 831: return true;
    default: return false;
    }
}

// ----- Giữa worker và bên nhận khung (FrameSink, BotFeed) -----
struct ControlRequest {
    enum class Kind : std::uint8_t {
        take,       // xin điều khiển, hoặc nối lại bằng đúng key đang giữ
        give_back,  // trả lại; đang yielding thì hủy yêu cầu
        packet,     // một gói để gửi lên GameServer
        lost        // kết nối của người giữ key đã đóng
    };
    Kind kind = Kind::packet;
    std::string key;                    // khóa lượt điều khiển do dashboard sinh; không ghi log
    std::string by;                     // ai: IP trình duyệt do dashboard điền (chỉ với take)
    std::vector<std::uint8_t> packet;   // [u16 command LE][body], chỉ với packet
};
struct ControlNotice {
    // Trống: gửi cho mọi người xem đã gửi HELLO. Có giá trị: chỉ kết nối đang giữ key đó.
    std::string key;
    bool packet = false;                // true: báo một gói bị bỏ (code, command); các trường khác không có nghĩa
    int command = 0;
    ControlState state = ControlState::bot;
    ControlCode code = ControlCode::none;
    std::string holder;                 // key của người đang giữ hoặc đang xin; hub dùng để tính "mine", không gửi đi
    std::string by;
    bool linked = false;                // state human: kết nối của người điều khiển còn sống
    std::int64_t map = 0, x = 0, y = 0; // vị trí nhân vật trong World lúc báo
    std::int64_t yield_ms = 0, link_grace_ms = 0, idle_ms = 0;   // hạn đang áp dụng, từ config hành vi
};

} // namespace ktmbot::contracts
