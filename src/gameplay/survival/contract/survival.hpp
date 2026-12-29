#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <cstdint>
    #include <memory>
    #include <vector>

    namespace ktmbot::gameplay::survival {
    // Sống sót cần đi (về thành, tới Tửu Lầu) và mua (thức ăn), nhận qua tham số.
    // rider (contract thú cưỡi): xuống ngựa trước khi ngồi hồi, như client. nullptr: ngồi như trước.
    struct Ports { Mover& mover; Buyer& buyer; ClickClock& clicks; Rider* rider = nullptr; };
    // previous: bản đang chạy trong cùng phiên mà bản mới thay (KiemTheMobile#294, người điều khiển bot vừa trả nhân vật). Chỉ lấy
    // sang điều server báo một lần và hạn mức đã dùng: bảng hồi sinh còn mở, các lần hồi sinh đã tính, túi đã được server ghi
    // lại sau đăng nhập, lệnh ăn, uống chưa rõ kết quả và hiệu ứng món đã dùng còn tới bao giờ (KiemTheMobile#283, AGENTS.md mục
    // "Không ăn, uống thừa dù một món"). Mọi kế hoạch và số liệu khác bỏ. Không giữ con trỏ. nullptr: phiên mới.
    [[nodiscard]] std::unique_ptr<Survival> make_survival(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                          Ports ports, const Survival* previous = nullptr);

    // ----- B4: quy tắc thuần thay các file luật hunt-recovery, combat-potions, hunt-food, food-shop -----
    // (tiêu chí xong: tests/b4_criteria_test.cpp; chi tiết ở AGENTS.md)

    // Thuốc và thức ăn đọc từ ItemDef: genre 17, consumed, script = 0, có ít nhất một ItemEffect hồi phục giá trị > 0.
    // lifepotion_v/manapotion_v là bình (food = false), lifegrow_v/managrow_v là thức ăn (food = true); tính theo
    // effect hồi phục đầu tiên có giá trị > 0. Món khác bỏ qua.
    struct Consumable {
        int item = 0;
        bool food = false;
        int resource = 0;                 // 0 máu, 1 nội lực: theo effect đầu tiên có giá trị > 0
        int per_tick = 0;                 // value của effect đó
        std::int64_t duration_ms = 0;     // duration_ms của effect đó
        int buff = 0;                     // ItemDef::buff
        int min_level = 0;                // ItemDef::req_level
    };
    // Mọi thuốc, thức ăn theo ItemID tăng dần.
    [[nodiscard]] std::vector<Consumable> consumables(const ktmbot::contracts::GameData& data);
    // Buff hồi phục, thay dòng "buff" của file luật: buff > 0 của mọi vật phẩm genre 17 có ItemEffect lifepotion_v,
    // manapotion_v, lifegrow_v hoặc managrow_v giá trị > 0, kể cả món bot không dùng (có script, không consumed).
    // Tăng dần, không trùng.
    [[nodiscard]] std::vector<int> recovery_buffs(const ktmbot::contracts::GameData& data);
    // Được dùng vật phẩm item ở map: MapInfo::allow_use_item và item không nằm trong banned_items. Map không có: false.
    [[nodiscard]] bool usable_here(const ktmbot::contracts::GameData& data, int map, int item);
    // Nơi hồi sinh "về thành" (lựa chọn 1) khi chết ở map: mọi revive_points() nếu map có trong GameData, không phải
    // phụ bản và MapInfo::type thuộc {"village", "city", "faction", "fight"}; loại khác (sự kiện, phụ bản, chiến
    // trường) server tự xử lý riêng nên trả rỗng. Không có danh sách map thành viết tay. Khác rỗng nghĩa là bấm "về thành"
    // được; nơi về thật do server chọn, có thể là điểm đã lưu ở Thủ Khố, không có ở đây (KiemTheMobile#381).
    [[nodiscard]] std::vector<ktmbot::contracts::RevivePoint> revive_destinations(const ktmbot::contracts::GameData& data,
                                                                                int map);
    } // namespace ktmbot::gameplay::survival
