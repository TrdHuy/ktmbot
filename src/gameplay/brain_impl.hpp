#pragma once
// Phần trong của brain.cpp, tách ra để test bộ não thay Outfitter, Crafter, Nghĩa Quân (và tổ đội, Follower, gia tộc)
// bằng bản giả (B4: hai con này do module economy cài, test brain không phụ thuộc cài đặt đó). Không phải contract:
// chỉ brain.cpp và tests/ của gameplay dùng.
#include "contract/gameplay.hpp"
#include "activities/contract/dojo.hpp"
#include "activities/contract/emperor_tomb.hpp"
#include "activities/contract/faction_battle.hpp"
#include "activities/contract/family_fuben.hpp"
#include "activities/contract/guild_war.hpp"
#include "activities/contract/military_camp.hpp"
#include "activities/contract/help.hpp"
#include "activities/contract/lantern.hpp"
#include "activities/contract/song_jin.hpp"
#include "activities/contract/train.hpp"
#include "activities/contract/xoyo.hpp"
#include "activities/contract/bai_hu_tang.hpp"
#include "activities/contract/mi_jing.hpp"
#include "activities/contract/you_long.hpp"
#include "quest/contract/quest.hpp"
#include "social/contract/help_chat.hpp"
#include "social/contract/social.hpp"
#include "../../libs/gametypes/src/contract/activity.hpp"
#include <functional>

namespace ktmbot::gameplay::brain_detail {
struct Children {
    std::function<std::unique_ptr<Outfitter>(std::shared_ptr<const contracts::GameData>,Mover&,Buyer&,ClickClock*)> outfitter;
    std::function<std::unique_ptr<Crafter>(std::shared_ptr<const contracts::GameData>,Buyer&,ClickClock*)> crafter;
    // Contract B5: hoạt động Nghĩa Quân (make_brain truyền quest::make_army, test truyền bản giả).
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,quest::Ports)> army;
    // Contract Hải Tặc: hoạt động truy nã Hải Tặc (make_brain truyền quest::make_pirate; để trống thì dùng bản thật).
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,quest::Ports)> pirate;
    // Farm quái (KiemTheMobile#331; để trống thì dùng activities::make_train). train_on: như contracts::fallback_activity.implemented, test đặt
    // riêng để chạy được khi cờ của contract còn tắt.
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::TrainPorts)> train;
    bool train_on=contracts::fallback_activity.implemented;
    // Contract đội Hải Tặc: đội tự lập (để trống thì dùng social::make_squad).
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> squad;
    // Tiêu Dao Cốc (KiemTheMobile#387): Squad riêng và hoạt động (để trống thì dùng bản thật).
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> xoyo_squad;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::XoyoPorts)> xoyo;
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> mi_jing_squad;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::MiJingPorts)> mi_jing;
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> bai_hu_squad;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::BaiHuPorts)> bai_hu;
    // Du Long Các (KiemTheMobile#389), để trống thì dùng activities::make_you_long.
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::YouLongPorts)> you_long;
    // Tống Kim (KiemTheMobile#390): Duelist duy nhất của bot và hoạt động (để trống thì dùng bản thật).
    std::function<std::unique_ptr<Duelist>(std::shared_ptr<const contracts::GameData>,Mover&,Rider*)> duelist;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::SongJinPorts)> song_jin;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::FactionBattlePorts)> faction_battle;
    // Đoán hoa đăng (KiemTheMobile#393), để trống thì dùng activities::make_lantern.
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::LanternPorts)> lantern;
    // Thương Hội (KiemTheMobile#388), để trống thì dùng quest::make_firm.
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,quest::Ports)> firm;
    // Nhờ giúp, đi giúp qua chat (KiemTheMobile#468): người nghe và nói chung, Squad riêng của Thương Hội và của "help"; để trống thì dùng bản thật. help_on: như
    // train_on.
    std::function<std::unique_ptr<HelpDesk>(std::shared_ptr<const contracts::GameData>)> desk;
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> firm_squad,help_squad;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::HelpPorts)> help;
    bool help_on=contracts::help_activity.implemented;
    // Tần Lăng (KiemTheMobile#397), để trống thì dùng activities::make_emperor_tomb.
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::EmperorTombPorts)> emperor_tomb;
    // Vượt ải gia tộc (KiemTheMobile#395) và Squad riêng của nó, để trống thì dùng bản thật.
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> family_squad;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::FamilyFubenPorts)> family_fuben;
    // Quân doanh (KiemTheMobile#396) và Squad riêng của nó, để trống thì dùng bản thật.
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> camp_squad;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::MilitaryCampPorts)> military_camp;
    // Tranh đoạt lãnh thổ (KiemTheMobile#398), để trống thì dùng bản thật.
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::GuildWarPorts)> guild_war;
    // Thiên Võ Đường (KiemTheMobile#517), để trống thì dùng activities::make_dojo.
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,activities::DojoPorts)> dojo;
    // Đội hạ trùm chính tuyến (KiemTheMobile#318): Squad riêng của chính tuyến, và chính tuyến (để trống thì dùng bản thật).
    std::function<std::unique_ptr<Squad>(std::shared_ptr<const contracts::GameData>)> main_squad;
    std::function<std::unique_ptr<Activity>(std::shared_ptr<const contracts::GameData>,quest::Ports)> main_quest;
    // Contract B6 (AGENTS.md mục "Contract B6"). Để trống thì dùng bản thật của module social.
    std::function<std::unique_ptr<Capability>(std::shared_ptr<const contracts::GameData>,social::Ports)> party;
    std::function<std::unique_ptr<social::Follower>(std::shared_ptr<const contracts::GameData>,social::FollowPorts)> follower;
    std::function<std::unique_ptr<Capability>(std::shared_ptr<const contracts::GameData>)> clan;
    // Nhận quà hằng ngày (KiemTheMobile#386; để trống thì dùng activities::make_gifts).
    std::function<std::unique_ptr<Capability>()> gifts;
};
// Hoạt động đang bật theo config hành vi: activity_order rồi các hoạt động còn lại của danh mục, chỉ giữ hoạt động
// code chơi được và có công tắc activity_<id> bằng true.
[[nodiscard]] std::vector<std::string> ranked_activities(const contracts::BehaviorConfig& config);
[[nodiscard]] std::unique_ptr<contracts::Brain> make_brain(const BrainConfig& config,
                                                           std::shared_ptr<const contracts::GameData> data,
                                                           const Children& children);
} // namespace ktmbot::gameplay::brain_detail
