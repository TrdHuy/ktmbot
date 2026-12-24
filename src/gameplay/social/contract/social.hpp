#pragma once

    #include "../../../../libs/gametypes/src/contract/ports.hpp"
    #include <memory>
    #include <string>

    namespace ktmbot::gameplay::social {
    // Tổ đội đọc party_mode, party_partner từ config hành vi (set_behavior_config). party_mode = off thì tick trả idle,
    // không gửi gì. rules_dir: thư mục luật tổ đội của lượt chạy QA cô lập (party.txt, chat.txt, tùy chọn
    // party-leave.txt), do nơi dựng truyền vào như dữ liệu triển khai, không phải khóa hành vi; rỗng mà party_mode khác
    // off thì tick trả failed với lý do.
    struct Ports { std::string rules_dir; };
    [[nodiscard]] std::unique_ptr<Capability> make_party(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                         Ports ports);
    } // namespace ktmbot::gameplay::social
