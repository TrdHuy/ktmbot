#pragma once
// Nhận quà hằng ngày (contract KiemTheMobile#386). Luật ở ../AGENTS.md, mục cùng tên.
#include "../../../../libs/gametypes/src/contract/game_data.hpp"
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <memory>
#include <string_view>

namespace ktmbot::gameplay::activities {
// Trang quà trong bảng Phúc Lợi. Giá trị là mã gói hỏi trang; gói nhận quà là mã đó cộng 1. Thứ tự khai báo là thứ tự hỏi và nhận: quà
// online mất khi sang ngày nên đứng đầu. Mốc quà, món quà, mốc nào đã nhận: đọc từ gói server trả, không có bảng nào trong code.
enum class GiftPage : int { online = 541, login = 543, total = 553, level = 634 };

// Số ô trống server đòi trước khi trao quà, cả bốn trang (KTGlobal.IsHaveSpace(10)); hằng trong mã server, không có trong config.
inline constexpr int kGiftFreeSlots = 10;
// Quà online và quà đăng nhập vào túi sau khi server trả lời từng này ms (GetAwardByTime(7)).
inline constexpr std::uint64_t kGiftDeliveryMs = 7000;
// Túi vẫn thiếu ô mà chỉ số ô đổi: hai dòng gift=STATE của một trang cách nhau ít nhất từng này ms.
inline constexpr std::uint64_t kGiftBagLogMs = 60000;

// Đọc trả lời của gói nhận quà (page + 1): given là server đã ghi nhận mốc; bag_short là server nói rõ túi thiếu ô; refused là mọi lời từ
// chối khác; malformed là thân gói không đúng dạng (không tính là trả lời).
enum class GiftReply : int { given, bag_short, refused, malformed };
[[nodiscard]] GiftReply read_gift_reply(GiftPage page, std::string_view body);

// Quà online: còn bao nhiêu ms nữa thì mốc sớm nhất chưa nhận mở được, tính từ lúc trang tới. Server đòi số giây online LỚN HƠN mốc.
// 0 là mở được ngay; nullopt là hết mốc. online_seconds, claimed_step: số server báo trong trang.
struct OnlineStep { int step = 0; int seconds = 0; };
[[nodiscard]] std::optional<std::uint64_t> next_online_ms(int online_seconds, int claimed_step, const std::vector<OnlineStep>& steps);

// Người nhận quà. Không phải hoạt động, không xếp hạng, không đi đâu. tick chỉ được gọi khi không con nào khác bận; trả idle khi không có gì
// để gửi. status().busy khi đang chờ trả lời một gói nhận quà; chết, bị đánh hay đổi map thì tick bỏ chờ ngay trong nhịp đó và trả idle.
// data: giới hạn chồng của món, để tính số ô khi nhận thư (mail.hpp, KiemTheMobile#454); để trống thì không đụng tới thư.
[[nodiscard]] std::unique_ptr<Capability> make_gifts(std::shared_ptr<const contracts::GameData> data = {});
} // namespace ktmbot::gameplay::activities
