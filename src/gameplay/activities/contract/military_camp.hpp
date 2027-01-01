#pragma once
// Contract Quân doanh (KiemTheMobile#396, AGENTS.md mục cùng tên): hoạt động "military_camp". Hàm thuần bên dưới không gửi gói, không đọc config. Tiêu
// chí xong: tests/military_camp_criteria_test.cpp.
#include "xoyo.hpp"   // xoyo_meeting: giờ hẹn dùng chung
#include <compare>
#include <set>

namespace ktmbot::gameplay::activities {
// squad: một Squad riêng.
struct MilitaryCampPorts { Mover& mover; Hunter& hunter; Squad& squad; };
// Activity id "military_camp". Khóa activity_military_camp, military_camp_*, hunt_max_kill_ms. GameData::military_camp() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_military_camp(std::shared_ptr<const ktmbot::contracts::GameData> data, MilitaryCampPorts ports);

inline constexpr int kMilitaryCampFightPercent = 50;   // chỉ vào khi hạ đủ quái bắt buộc trong chừng này phần trăm thời gian của phó bản
inline constexpr int kMilitaryCampStuckPart = 4;       // không có tiến triển suốt 1/4 thời gian phó bản là kẹt
inline constexpr int kMilitaryCampMisses = 2;          // hẹn mà không vào được chừng này lần trong ngày thì thôi tới ngày mai
inline constexpr std::int64_t kMilitaryCampReturnMs = 120000;   // phó bản còn ít hơn chừng này thì không vào lại nữa

// Tuần của giờ máy chủ (mili giây từ 01/01/0001, một ngày thứ Hai): đổi vào 0 giờ thứ Hai như TimeUtil.GetIso8601WeekOfYear của server.
[[nodiscard]] std::int64_t military_camp_week(std::int64_t server_ms);

// Trí nhớ. rounds: số lượt đã vào hôm nay, chung mọi phó bản. completed: số lượt đã hoàn thành trong tuần. lost: map của phó bản đã thua -> sức cả đội
// (military_camp_power) lúc thua; 0 là chưa biết.
struct MilitaryCampRecord { int rounds = 0; int completed = 0; std::map<int, double> lost; };
// Đội sẽ vào: level là cấp quái (military_camp_level), mỗi người rate máu mỗi giây.
struct CampTeam { int level = 0; double rate = 0; int people = 0; };
// Cấp quái: trung bình cấp cả đội, làm tròn lên. Rỗng: 0.
[[nodiscard]] int military_camp_level(const std::vector<int>& levels);
[[nodiscard]] double military_camp_power(const CampTeam& team);
// Chưa thua phó bản này, hoặc sức đội không dưới lần thua * (1 + stronger_percent / 100). Lần thua chưa biết sức: chỉ cần đội có số đo.
[[nodiscard]] bool military_camp_may_retry(const MilitaryCampRecord& record, int map, const CampTeam& team, int stronger_percent);

// Thưởng của một lượt cho người cấp level đã hoàn thành completed lượt trong tuần. chests: số rương chắc chắn được.
struct CampReward { std::int64_t exp = 0, silver = 0; int repute = 0, chests = 0; auto operator<=>(const CampReward&) const = default; };
[[nodiscard]] CampReward military_camp_reward(const ktmbot::contracts::MilitaryCampDef& def, const ktmbot::contracts::CampEvent& event, int level, int completed);

// Tổng máu cả đội phải hạ mới qua được: trùm, quái của cơ quan, quái rơi món (each_member thì mỗi người một phần). Không tính quái thường khác và quái phụ của trùm.
[[nodiscard]] std::int64_t military_camp_hp(const ktmbot::contracts::CampEvent& event, int level, int people);
// Đội ít nhất mấy người mới đi: min_people là khóa military_camp_min_people, server đòi nhiều hơn thì theo server. Mọi chỗ tính sức, chọn phó bản, lập đội trước khi
// vào dùng số này; đội thật đông hơn thì tính theo đội thật.
[[nodiscard]] int military_camp_people(const ktmbot::contracts::MilitaryCampDef& def, int min_people);
// Cần cả đội dồn vào một con quái hp máu: một mình hạ lâu hơn kill_ms. rate <= 0: có.
[[nodiscard]] bool military_camp_focus(std::int64_t hp, double rate, std::uint64_t kill_ms);
// Đội qua nổi không: đủ kịp giờ, và cả đội dồn vào thì mỗi quái thường phải hạ không lâu hơn kill_ms (khóa hunt_max_kill_ms). Trùm chỉ tính giờ.
// rate <= 0 hoặc people < 1: sai.
[[nodiscard]] bool military_camp_fit(const ktmbot::contracts::CampEvent& event, const CampTeam& team, std::uint64_t kill_ms);
// Các phó bản nên xin, tốt nhất đứng trước: qua nổi, chưa thua hoặc đã mạnh hơn; nhiều thưởng trước (CampReward của người cấp level), ngang nhau thì theo thứ tự
// trong file. Hết lượt trong ngày: rỗng.
[[nodiscard]] std::vector<int> military_camp_choices(const ktmbot::contracts::MilitaryCampDef& def, const MilitaryCampRecord& record, int level, const CampTeam& team,
                                                     std::uint64_t kill_ms, int stronger_percent);

// Bảng tiến độ của server (50061, trường 3). stage: thứ tự trong CampEvent::stages, -1 khi không đọc được. tasks: thứ tự nhiệm vụ trong tầng -> chữ sau dấu
// ": ", rỗng nếu không có. Chỉ gồm nhiệm vụ đang làm. done: đã xong cả phó bản.
struct CampBoard { int stage = -1; bool done = false; std::map<int, std::string> tasks; };
[[nodiscard]] CampBoard military_camp_board(const ktmbot::contracts::CampEvent& event, const std::vector<std::string>& lines);
// "a/b" cuối cùng trong chữ tiến độ. Đoán số xui ("lượt 1/3, chọn một trong các số 5, 60, 7, đã chọn 2 người") thì là lượt thứ mấy.
[[nodiscard]] std::optional<std::pair<int, int>> military_camp_count(const std::string& progress);
// Đoán số: "từ 26 đến 50, lượt của [Tên], đã đoán 2/6". Đoán số giữa: 100 số thì tối đa 7 lần, server cho 6 rồi chơi lại, nên có thể phải chơi thêm ván.
struct CampGuess { int from = 0, to = 0; std::string who; };
[[nodiscard]] std::optional<CampGuess> military_camp_guess(const std::string& progress);

// Chia việc: mọi bot xếp theo role ID tăng dần rồi tự biết phần mình, không hỏi nhau. Phần tử thứ i trong count việc thuộc người thứ i % people.
struct CampSeat { int rank = 0, people = 1; };
[[nodiscard]] CampSeat military_camp_seat(std::int64_t me, const std::set<std::int64_t>& inside);

// Đường đi trong map phó bản có cổng và bẫy: các vùng đi bộ rời nhau, nối bằng cổng dịch chuyển trong map. Bước vào cổng hoặc bẫy là bị đưa đi, nên chỗ
// quanh chúng không phải đường đi. Cửa đang đóng (CampBarrier) đưa vào như bẫy.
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
