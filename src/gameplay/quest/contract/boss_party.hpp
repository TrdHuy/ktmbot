#pragma once

    #include "../../../../libs/gametypes/src/contract/game_data.hpp"
    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <cstdint>
    #include <optional>
    #include <vector>

    namespace ktmbot::gameplay::quest {
    // ----- Tự tổ đội hạ trùm chính tuyến (KiemTheMobile#318, AGENTS.md mục cùng tên) -----
    // Luật thuần: không gửi gói, không đọc config, không nhớ gì. Tiêu chí xong: tests/boss_party_criteria_test.cpp.

    // Luật server, không phải hành vi nên không thành khóa.
    inline constexpr int kTeamMax = 6;             // KTTeamManager.MaxTeamSize
    // Đứng cách trùm và đội trưởng không quá khoảng này. Server tính nhiệm vụ trong 2000 quanh xác (MonsterDeadHelper.cs:739); chừa 500 vì
    // vị trí đồng đội trên client chậm tới 5 giây.
    inline constexpr int kTeamReach = 1500;

    // Giờ hẹn đang mở. begin: người đang kẹt trùm bắt đầu gom. helpers: người chỉ đi giúp mới bắt đầu gom, để đội có chỗ cho người kẹt
    // trước. until: thôi gom.
    struct Meeting { std::uint64_t begin = 0, helpers = 0, until = 0; };
    // every_ms, wait_ms: khóa pirate_party_every_ms, pirate_party_wait_ms. Mốc hẹn lệch nửa nhịp so với Hải Tặc: k * every_ms + every_ms / 2.
    // helpers = begin + wait_ms / 2. nullopt khi now_ms không nằm trong [begin, until).
    [[nodiscard]] std::optional<Meeting> boss_meeting(std::uint64_t now_ms, std::uint64_t every_ms, std::uint64_t wait_ms);

    // Một quãng đã đi giúp, khi bot không kẹt trùm nào.
    struct HelpSpan { std::uint64_t begin = 0, end = 0; };
    // Còn được đi giúp không: tổng phần các quãng nằm trong 24 giờ gần nhất chưa tới budget_ms (khóa boss_party_help_ms). budget_ms = 0: không.
    [[nodiscard]] bool may_help(const std::vector<HelpSpan>& spans, std::uint64_t now_ms, std::uint64_t budget_ms);

    // Tốc độ mất máu của trùm khi cả đội cùng đánh, đo ở trận gần nhất của chuyến này, thắng hay thua (Hunter::team_rate).
    struct TeamPace { int size = 0; double rate = 0; };
    // Cần mấy người để hạ con hp máu trong limit_ms, kể cả mình; ít nhất là 1.
    //  1. Có pace: tính theo tốc độ trung bình mỗi người của đội, làm tròn lên, có thể ra hơn kTeamMax. pace.rate <= 0 thì là pace.size + 1.
    //  2. Chưa có pace: coi ai cũng mạnh như mình. own là expected_rate của mình với con đó. Đây chỉ là đoán, nên không ra quá kTeamMax;
    //     own <= 0 thì là kTeamMax.
    //  hp <= 0 (chưa biết máu): 2.
    [[nodiscard]] int people_needed(std::int64_t hp, std::uint64_t limit_ms, double own, const std::optional<TeamPace>& pace);

    // Lần gần nhất dẫn đội đánh con này mà không kịp. levels: tổng cấp cả đội. mark: tình trạng sức mạnh của mình lúc đó.
    struct TeamLoss { int size = 0; int levels = 0; PowerMark mark; };
    // Trùm mình đang kẹt.
    struct BossCase { std::int64_t hp = 0; std::uint64_t limit_ms = 0; double own = 0; PowerMark mark; std::optional<TeamLoss> lost; };
    // Đội lúc này: số người, tổng cấp.
    struct TeamNow { int size = 0; int levels = 0; std::optional<TeamPace> pace; };

    // Mỗi người cầm đội trưởng một lượt. handovers: số lần đổi đội trưởng kể từ lúc lập đội hoặc từ trận trùm gần nhất.
    // Dưới size: first. Dưới 2 * size: second. Còn lại: over, hai vòng không ai có trùm để đánh thì tan đội.
    enum class Round { first, second, over };
    [[nodiscard]] Round party_round(int handovers, int size);

    // Đội trưởng có dẫn đội đi đánh trùm của mình không. Xét theo thứ tự:
    //  1. Đội dưới 2 người, hoặc round = over: không.
    //  2. Đã thua mà không có gì đổi (không đông hơn, tổng cấp không cao hơn, mark như cũ): không. Không bao giờ đánh lại y như cũ.
    //  3. Có pace: people_needed <= size.
    //  4. Chưa từng thua con này: people_needed <= size.
    //  5. Còn lại (đoán là thiếu người, hoặc đã thua nhưng nay có thứ đổi): chỉ ở vòng second, để trùm chắc ăn của người khác đi trước.
    //     Vòng này cho đánh thử, vì không bỏ con nào chỉ vì đoán.
    [[nodiscard]] bool may_lead(const BossCase& boss, const TeamNow& team, Round round);

    // Người nhận đội trưởng kế tiếp: role ID nhỏ nhất trong các ID lớn hơn me; không có thì ID nhỏ nhất. members gồm cả me. 0 khi chỉ còn me.
    [[nodiscard]] std::int64_t next_leader(const std::vector<std::int64_t>& members, std::int64_t me);

    // Một con quái đang thấy, là mục tiêu của ít nhất một nhiệm vụ săn chính tuyến ở map này (người gọi lọc bằng GameData), máu đang giảm và
    // đội trưởng đứng cạnh nó. Máu chưa đầy không đủ: trùm bị đánh dở không hồi máu, nên con không ai đánh cũng có thể thiếu máu.
    struct Sight { int monster = 0; contracts::Point at; std::int64_t hp = 0, hp_max = 0; };
    // Thành viên biết đánh con nào mà không cần ai nói: con còn sống, đã mất máu, cách đội trưởng không quá kTeamReach. Nhiều con thì lấy con
    // có hp_max lớn nhất; bằng nhau thì con gần đội trưởng nhất. nullopt: đội trưởng chưa ra tay.
    [[nodiscard]] std::optional<int> leader_target(const std::vector<Sight>& seen, contracts::Point leader);
    } // namespace ktmbot::gameplay::quest
