#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <functional>
    #include <memory>
    #include <optional>
    #include <string>

    namespace ktmbot::gameplay::social {
    // ----- Tổ đội -----
    // Đọc party_mode, party_partner, social_retry_ms, reply_ms từ config hành vi (set_behavior_config) ở mỗi nhịp.
    // party_mode = off thì tick trả idle, không gửi gì. rules_dir:
    //   - rỗng (bộ não dựng như vậy): chế độ thật (contract B6, AGENTS.md mục "Tổ đội thật"). Quyền tổ đội của map lấy từ
    //     GameData::map(id)->team (MapSetting.xml), không đọc file luật nào; không chat, không bao giờ tự rời đội.
    //   - khác rỗng: lane QA cô lập như cũ (party.txt, chat.txt, tùy chọn party-leave.txt), dữ liệu triển khai do nơi
    //     dựng truyền vào, không phải khóa hành vi.
    struct Ports { std::string rules_dir; };
    [[nodiscard]] std::unique_ptr<Capability> make_party(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                         Ports ports);

    // ----- Đi theo đội trưởng (contract B6) -----
    // Điểm vào map to_map khi đi từ (from_map, here) với cấp level theo đúng luật đường đi của Mover (plan_route,
    // route_* của config hành vi): nơi đến của chặng cuối. nullopt khi không có đường (phụ bản, map cấp cao hơn bot,
    // không có cổng hay NPC dịch chuyển). Bộ não cài bằng movement::plan_route trong file lắp ráp.
    using MapEntry = std::function<std::optional<contracts::Point>(int from_map, contracts::Point here, int to_map,
                                                                   int level)>;
    struct FollowPorts {
        Mover& mover;          // Mover chung của bộ não; Follower gọi go/cancel/tick như Looter
        MapEntry entry;        // rỗng thì không theo sang map khác
    };

    // Follower đọc follow_leader, follow_distance, follow_cross_map, social_retry_ms từ config hành vi ở mỗi nhịp.
    class Follower : public Capability {
    public:
        // true khi ở nhịp này bot đang theo đội trưởng: có config, follow_leader = true, bot còn sống, ở trong đội và
        // không phải đội trưởng, đội trưởng có trong bảng thành viên, và:
        //   - cùng map và biết vị trí đội trưởng (thực thể trong tầm nhìn, hoặc 50023 có tọa độ >= 0); hoặc
        //   - khác map, follow_cross_map = true, entry trả điểm vào map của đội trưởng, và chưa trong thời gian chờ
        //     social_retry_ms sau lần không tới được.
        // Bộ não khi đó không chạy hoạt động (set_active(false), chỉ làm xong việc dở) và Outfitter; Survival, Looter
        // vẫn chạy trước. Thân hàm không đổi trạng thái.
        [[nodiscard]] virtual bool following(const GameIo& io) const = 0;
        // KiemTheMobile#318: đi theo đội trưởng một nhịp dù follow_leader, follow_cross_map đang tắt, cho đội tự lập. Khoảng cách, đường đi,
        // chờ thử lại như khi following. idle: đã ở gần, hoặc lúc này chưa tới được (lý do ở status().reason). Thôi gọi thì nhịp tick sau dừng Mover
        // như khi thôi theo. Không đổi kết quả của following. Thân mặc định cho Follower giả của test.
        virtual contracts::TickResult escort(GameIo& io) { (void)io; return contracts::TickResult::idle; }
    };
    [[nodiscard]] std::unique_ptr<Follower> make_follower(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                          FollowPorts ports);

    // ----- Đội tự lập (contract đội Hải Tặc) -----
    // Đọc party_mode, social_retry_ms, reply_ms từ config hành vi. Quyền đội tra GameData::map(id)->team. Luật chọn đội trưởng, mời,
    // nhận lời, rời: AGENTS.md mục "Đội tự lập".
    [[nodiscard]] std::unique_ptr<Squad> make_squad(std::shared_ptr<const ktmbot::contracts::GameData> data);

    // ----- Gia tộc và bang hội (contract B6) -----
    // Đọc family_mode, family_name, family_member, guild_mode, guild_name, social_retry_ms, reply_ms từ config hành vi ở mỗi nhịp.
    // Hai khóa *_mode = off thì tick trả idle, không gửi gì. KiemTheMobile#395 cho phép hai việc trước đây bị cấm: lập gia tộc (50082) chỉ khi
    // family_mode = found, và đồng ý đơn xin vào (50090) chỉ với người có tên trong family_member. Vẫn không bao giờ gửi: tạo bang (50100), giải
    // tán (50086, 50112), đuổi, đổi chức, từ chối đơn. Luồng chi tiết: AGENTS.md mục "Gia tộc và bang hội".
    [[nodiscard]] std::unique_ptr<Capability> make_clan(std::shared_ptr<const ktmbot::contracts::GameData> data);
    } // namespace ktmbot::gameplay::social
