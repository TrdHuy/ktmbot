#pragma once
// Phần nhận thư của người nhận quà (KiemTheMobile#454, AGENTS.md mục "Nhận thư có quà"). gifts.cpp dùng; riêng free_slots thì hoạt động khác cũng dùng.
#include "contract/mail.hpp"
#include "../../../libs/gametypes/src/contract/behavior_config.hpp"
#include "../../../libs/gametypes/src/contract/game_data.hpp"
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace ktmbot::gameplay::activities {
// Số ô túi còn trống, đếm như KTGlobal.IsHaveSpace: ô có đồ là món ở túi (GoodsData 7 Site bằng 0), không đang mặc (3 Using âm), còn số
// lượng (9 GCount).
[[nodiscard]] std::int64_t free_slots(const ktmcore::session::World& world);

class MailBox {
    struct Letter {
        std::int64_t need = -1;        // số ô cần; âm: chưa mở thư
        std::string items;             // "mã*số,…" cho log
        std::int64_t token = 0, money = 0;
        const char* dropped = nullptr; // refused, silent: thôi tới lần vào game sau
    };
    struct Claim { contracts::ProtocolRequest request; std::int64_t mail = 0, map = 0, hp = 0; };

    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::map<std::int64_t, Letter> letters_;   // còn quà; mã nhỏ là thư cũ
    std::map<std::int64_t, const char*> dropped_;
    std::optional<std::int64_t> reading_;      // đang chờ: 0 là danh sách, khác 0 là thư đó
    std::optional<Claim> claim_;
    std::uint64_t deadline_ = 0, next_ = 0, recheck_ = 0, sequence_ = 0, logged_at_ = 0;
    bool ask_ = true;
    std::string logged_, logged_bag_;

    [[nodiscard]] std::uint64_t ms(std::string_view key) const { return std::uint64_t(config_->integer(key)); }
    void close(const contracts::FinishIntent& finish, contracts::RequestPhase phase, const std::string& receipt);
    void drop(std::int64_t mail, const char* why);
    void wait(const GameIo& io);
    bool request(GameIo& io, int command, std::int64_t mail);
    void claim(GameIo& io, std::int64_t mail);
    void read_list(const GameIo& io);
    void read_letter(const GameIo& io);
    void read_reply(std::string_view body, const GameIo& io);
    void report(std::uint64_t now, std::int64_t room);

public:
    explicit MailBox(std::shared_ptr<const contracts::GameData> data) : data_(std::move(data)) {}
    void configure(std::shared_ptr<const contracts::BehaviorConfig> config) { config_ = std::move(config); }
    [[nodiscard]] bool busy() const { return claim_.has_value(); }
    TickResult tick(GameIo& io);
    void observe(const ktmcore::serialization::Frame& frame, const GameIo& io);
    void interrupted(const contracts::FinishIntent& finish);
};
} // namespace ktmbot::gameplay::activities
