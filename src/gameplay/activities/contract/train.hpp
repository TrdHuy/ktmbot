#pragma once
// Contract farm quái (KiemTheMobile#331, AGENTS.md mục "Farm quái"): hoạt động "train", chỉ chạy khi không hoạt động nào khác sẵn sàng.
// Hàm thuần bên dưới không gửi gói. Tiêu chí xong: tests/train_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <set>
#include <tuple>
#include <vector>

namespace ktmbot::gameplay::activities {
struct TrainPorts { Mover& mover; Hunter& hunter; Looter& looter; Crafter* crafter = nullptr; };
// Activity id "train" (contracts::fallback_activity). Khóa activity_train.
[[nodiscard]] std::unique_ptr<Activity> make_train(std::shared_ptr<const ktmbot::contracts::GameData> data, TrainPorts ports);

// Luật server, viết trong code C# chứ không có trong config (EliteMonsterManager.cs CreateMonster, CanRespanElite; MonsterZone.cs khoảng
// dòng 1075). Dùng để tính trước khi đi; tới nơi thì theo máu thật của con quái.
inline constexpr int kEliteLife = 40, kLeaderLife = 70;      // máu gấp mấy lần quái thường cùng mã
inline constexpr int kEliteAfter = 31, kLeaderAfter = 51;    // hạ từng này con thường trong bãi thì được ra
inline constexpr int kEliteAreaCount = 10;                   // SpawnArea::count nhỏ hơn thì bãi không bao giờ ra
// Khoảng nghỉ giữa hai con thường, để ước số con mỗi giờ. Log 26-27/12/2026: 2 đến 5 giây.
inline constexpr std::uint64_t kStepMs = 4000;

// Kinh nghiệm bot cấp me nhận khi tự hạ một con thường cấp monster, không ở đội nào (MonsterDeadHelper.cs):
//  - gốc theo cấp quái: 1-8: 50, 9-18: 100, 19-28: 150, 29-38: 200, 39-48: 300, 49-58: 400, 59-68: 500, 69-78: 650, 79-88: 800, 89-98: 850,
//    99-108: 900, 109-118: 950, 119-128: 1000, 129-138: 1100, 139-149: 1250; ngoài bảng là 0 (server lấy khóa đầu tiên LỚN HƠN cấp quái);
//  - d = me - monster. me >= 100: quái từ cấp 90 thì đủ, dưới thì 1. Còn lại: d < -13 là 1; d < -5 là gốc * (14 + d) / 10; d <= 5 là đủ;
//    d <= 20 là gốc * (30 - d) / 25; hơn nữa là gốc * 2 / 5. Chia nguyên, ít nhất 1 khi gốc khác 0.
// Tinh Anh, Thủ Lĩnh cho đúng bằng con thường.
[[nodiscard]] int kill_exp(int me, int monster);

// Điểm trung bình (tinh lực cộng hoạt lực) của một bình rơi từ quái cấp monster: trung bình ItemDef::energy của các món ở mốc cấp cao nhất
// không quá monster. 0 khi server không có luật rơi hoặc mốc trống.
[[nodiscard]] double bottle_points(const ktmbot::contracts::GameData& data, int monster);

// Một bãi: phần tử thứ area của MonsterSpawn::areas. elite: tới đó để hạ cả Tinh Anh, Thủ Lĩnh; false: chỉ đánh quái thường.
struct TrainSpot { int map = 0; int monster = 0; int area = -1; bool elite = false; bool operator==(const TrainSpot&) const = default; };
using AreaKey = std::tuple<int, int, int>;   // map, monster, area
struct TrainView {
    int level = 0;
    std::int64_t role = 0;           // để mỗi bot bắt đầu ở một bãi khác nhau
    double rate = 0;                 // Hunter::usual_rate; 0 là chưa đo
    std::uint64_t limit_ms = 0;      // hunt_max_kill_ms
    bool capped = false;             // hôm nay đã đủ số bình server cho
    int max_monster = 0;             // cấp quái cao nhất được chọn; 0 là không giới hạn (hạ xuống khi bot chết nhiều)
    std::vector<int> maps;           // map tới được, thường không phải phụ bản
    std::set<AreaKey> avoid;         // có người khác, không tới được, hoặc hạ đủ mà không ra con nào
    std::set<AreaKey> held;          // đang có Tinh Anh, Thủ Lĩnh quá sức đứng đó
};
// Bãi nên tới. Chỉ xét quái ordinary, max_hp > 0, cấp không quá max_monster, bãi không trong avoid.
//  1. Bãi vừa sức khi max_hp hạ xong trong limit_ms với rate. Bãi vừa sức cho Tinh Anh khi cả con nặng nhất (max_hp * kLeaderLife) cũng xong
//     trong limit_ms, count >= kEliteAreaCount, không trong held, và bottle_points > 0. Không áp hunt_kill_slack_percent.
//  2. Chưa capped và có bãi vừa sức cho Tinh Anh: lấy cấp quái cho bottle_points cao nhất, bằng nhau thì kinh nghiệm mỗi giờ cao hơn;
//     elite = true.
//  3. Còn lại: cấp quái có kinh nghiệm mỗi giờ cao nhất trong các bãi vừa sức; elite = false. Bãi trong held chỉ lấy khi cấp đó không còn
//     bãi nào khác.
//  4. rate = 0: chỉ xét quái không cao hơn cấp bot, lấy cấp cao nhất; elite = false. Đánh vài con là có số đo rồi chọn lại.
//  5. Cùng điểm, cùng kinh nghiệm thì xếp bãi theo (map, monster, area) rồi lấy bãi thứ role chia dư số bãi.
// Kinh nghiệm mỗi giờ = kill_exp * 3600000 / (max_hp / rate * 1000 + kStepMs).
[[nodiscard]] std::optional<TrainSpot> choose_spot(const ktmbot::contracts::GameData& data, const TrainView& view);

// Số bình đã rơi cho mình trong ngày của máy chủ. Server không báo khi hết trần nên bot tự đếm.
struct BottleDay { std::int64_t day = -1; int count = 0; };
// server_ms: SCClientHeart::Ticks (giờ máy chủ, mili giây). Sang ngày khác thì đếm lại từ dropped; cùng ngày thì cộng dồn.
[[nodiscard]] BottleDay count_bottles(BottleDay had, std::int64_t server_ms, int dropped);
} // namespace ktmbot::gameplay::activities
