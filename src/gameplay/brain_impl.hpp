#pragma once
// Phần trong của brain.cpp, tách ra để test bộ não thay Outfitter và Crafter bằng bản giả (B4: hai con này do module
// economy cài, test brain không phụ thuộc cài đặt đó). Không phải contract: chỉ brain.cpp và tests/ của gameplay dùng.
#include "contract/gameplay.hpp"
#include <functional>

namespace ktmbot::gameplay::brain_detail {
struct Children {
    std::function<std::unique_ptr<Outfitter>(const PolicyValues&,std::shared_ptr<const contracts::GameData>,
                                             Mover&,Buyer&,ClickClock*)> outfitter;
    std::function<std::unique_ptr<Crafter>(const PolicyValues&,std::shared_ptr<const contracts::GameData>,Buyer&)> crafter;
};
// "resources_dir" chỉ còn đọc policy.txt (khóa giới hạn) và các file nhỏ npc-probe, hunt-policy, movement-recovery.
[[nodiscard]] PolicyValues expand(PolicyValues policy);
[[nodiscard]] std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,
                                                           std::shared_ptr<const contracts::GameData> data,
                                                           const Children& children);
} // namespace ktmbot::gameplay::brain_detail
