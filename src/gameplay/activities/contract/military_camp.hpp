#pragma once
// Contract Quân doanh (KiemTheMobile#396, AGENTS.md mục cùng tên): hoạt động "military_camp". Hàm thuần bên dưới không gửi gói, không đọc config. Tiêu
// chí xong: tests/military_camp_criteria_test.cpp.
#include "xoyo.hpp"   // xoyo_meeting: giờ hẹn dùng chung
#include <set>

namespace ktmbot::gameplay::activities {
// squad: một Squad riêng.
struct MilitaryCampPorts { Mover& mover; Hunter& hunter; Squad& squad; };
// Activity id "military_camp". Khóa activity_military_camp, military_camp_party_*, military_camp_min_people. GameData::military_camp() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_military_camp(std::shared_ptr<const ktmbot::contracts::GameData> data, MilitaryCampPorts ports);

inline constexpr int kMilitaryCampFightPercent = 50;   // chỉ vào khi hạ đủ quái bắt buộc trong chừng này phần trăm thời gian của phó bản
inline constexpr int kMilitaryCampStuckPart = 4;       // bảng tiến độ và máu trùm không đổi suốt 1/4 thời gian phó bản là kẹt
inline constexpr int kMilitaryCampMisses = 2;          // hẹn mà không vào được chừng này lần trong ngày thì thôi tới ngày mai

// Tuần của giờ máy chủ (mili giây từ 01/01/0001, một ngày thứ Hai): đổi vào 0 giờ thứ Hai như TimeUtil.GetIso8601WeekOfYear của server.
[[nodiscard]] std::int64_t military_camp_week(std::int64_t server_ms);

// Trong tuần này, theo map của phó bản: đã vào mấy lượt, phó bản nào đã thua.
struct MilitaryCampWeek { std::map<int, int> rounds; std::set<int> lost; };
[[nodiscard]] bool military_camp_left(const ktmbot::contracts::MilitaryCampDef& def, const ktmbot::contracts::CampEvent& event, const MilitaryCampWeek& week);
// Tổng máu của quái phải hạ mới qua được, ở cấp level (cấp cao nhất trong đội).
[[nodiscard]] std::int64_t military_camp_hp(const ktmbot::contracts::CampEvent& event, int level);
// Đội ít nhất mấy người mới đi: min_people là khóa military_camp_min_people, server đòi nhiều hơn thì theo server. Mọi chỗ tính sức, chọn phó bản, lập đội trước khi
// vào dùng số này; đội thật đông hơn thì tính theo đội thật.
[[nodiscard]] int military_camp_people(const ktmbot::contracts::MilitaryCampDef& def, int min_people);
// people người, mỗi người rate máu mỗi giây, có kịp không. rate <= 0 hoặc people < 1: sai.
[[nodiscard]] bool military_camp_fit(const ktmbot::contracts::CampEvent& event, int level, double rate, int people);
// Các phó bản nên xin, tốt nhất đứng trước: còn lượt, chưa thua, kịp giờ; nhiều kinh nghiệm trước, ngang nhau thì theo thứ tự trong file.
[[nodiscard]] std::vector<int> military_camp_choices(const ktmbot::contracts::MilitaryCampDef& def, const MilitaryCampWeek& week, int level, double rate, int people);

// Bảng tiến độ của server (50061, trường 3). stage: thứ tự trong CampEvent::stages, -1 khi không đọc được. tasks: thứ tự nhiệm vụ trong tầng -> chữ sau dấu
// ": ", rỗng nếu không có. Chỉ gồm nhiệm vụ đang làm. done: đã xong cả phó bản.
struct CampBoard { int stage = -1; bool done = false; std::map<int, std::string> tasks; };
[[nodiscard]] CampBoard military_camp_board(const ktmbot::contracts::CampEvent& event, const std::vector<std::string>& lines);
// "a/b" cuối cùng trong chữ tiến độ.
[[nodiscard]] std::optional<std::pair<int, int>> military_camp_count(const std::string& progress);
// Đoán số: "từ 26 đến 50, lượt của [Tên], đã đoán 2/6". Đoán số giữa: 100 số thì tối đa 7 lần, server cho 6 rồi chơi lại, nên có thể phải chơi thêm ván.
struct CampGuess { int from = 0, to = 0; std::string who; };
[[nodiscard]] std::optional<CampGuess> military_camp_guess(const std::string& progress);

// Chia việc: mọi bot xếp theo role ID tăng dần rồi tự biết phần mình, không hỏi nhau. Phần tử thứ i trong count việc thuộc người thứ i % people.
struct CampSeat { int rank = 0, people = 1; };
[[nodiscard]] CampSeat military_camp_seat(std::int64_t me, const std::set<std::int64_t>& inside);

// Đường đi trong map phó bản có cổng và bẫy: các vùng đi bộ rời nhau, nối bằng cổng dịch chuyển trong map. Bước vào cổng hoặc bẫy là bị đưa đi, nên chỗ
// quanh chúng không phải đường đi.
class CampPaths {
public:
    static constexpr int kMargin = 40;   // chừa thêm ngoài bán kính cổng, bẫy
    CampPaths(const ktmbot::contracts::MapInfo& map, const std::vector<ktmbot::contracts::CampPortal>& portals, const std::vector<ktmbot::contracts::SpawnArea>& traps);
    // -1: đi bộ thẳng tới to. >= 0: vào cổng thứ đó trước (ít cổng nhất). nullopt: không có đường.
    [[nodiscard]] std::optional<int> next(ktmbot::contracts::Point from, ktmbot::contracts::Point to) const;
private:
    struct Door { std::set<int> from; int to = 0; };
    [[nodiscard]] int zone(ktmbot::contracts::Point at) const;
    int cell_ = 0, cols_ = 0, rows_ = 0;
    std::vector<int> zones_;             // 0: không đi được
    std::vector<Door> doors_;
};
} // namespace ktmbot::gameplay::activities
