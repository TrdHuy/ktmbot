// Test contract của libs/gametypes: mọi header biên dịch độc lập, không cần gì trong src/.
#include "../contract/activity.hpp"
#include "../contract/behavior_config.hpp"
#include "../contract/budget.hpp"
#include "../contract/capability.hpp"
#include "../contract/common.hpp"
#include "../contract/connection.hpp"
#include "../contract/game_data.hpp"
#include "../contract/game_io.hpp"
#include "../contract/journal.hpp"
#include "../contract/ports.hpp"
#include "../contract/protocol.hpp"
#include "../contract/state.hpp"
#include "../contract/store.hpp"
#include <type_traits>
using namespace ktmbot::contracts;

static_assert(std::is_abstract_v<Capability>);
static_assert(std::is_base_of_v<Capability, Brain>);
static_assert(std::is_abstract_v<GameData>);
static_assert(std::is_abstract_v<ktmbot::gameplay::Mover> && std::is_abstract_v<ktmbot::gameplay::Hunter>);
static_assert(std::is_abstract_v<ktmbot::gameplay::Buyer> && std::is_abstract_v<ktmbot::gameplay::Builder>);

static_assert(std::is_abstract_v<ktmbot::gameplay::ClickClock>);
// Contract hái vật: điểm thu thập trong GameData, năng lực Gatherer qua Ports.
static_assert(std::is_same_v<decltype(&GameData::grow_points), std::vector<GrowPointDef> (GameData::*)(int) const>);
static_assert(std::is_same_v<decltype(GrowPointDef{}.at), Point> && std::is_same_v<decltype(GrowPointDef{}.collect_ms), std::int64_t> &&
              std::is_same_v<decltype(GrowPointDef{}.respawn_ms), std::int64_t> && std::is_same_v<decltype(GrowPointDef{}.interrupt_on_damage), bool>);
static_assert(std::is_abstract_v<ktmbot::gameplay::Gatherer> && std::is_base_of_v<Capability, ktmbot::gameplay::Gatherer>);
static_assert(std::is_same_v<decltype(&ktmbot::gameplay::Gatherer::gather), bool (ktmbot::gameplay::Gatherer::*)(const ktmbot::gameplay::GatherGoal&)>);
static_assert(std::is_same_v<decltype(&ktmbot::gameplay::Gatherer::count_in_bag), int (ktmbot::gameplay::Gatherer::*)(int) const>);
// Contract config-hanh-vi: config hành vi đọc theo schema, không có giá trị mặc định trong code.
static_assert(std::is_abstract_v<BehaviorConfig> && std::is_abstract_v<BehaviorFiles>);
static_assert(std::is_same_v<decltype(BehaviorResult{}.config), std::shared_ptr<const BehaviorConfig>>);
static_assert(std::is_same_v<decltype(&Capability::set_behavior_config),
                             void (Capability::*)(std::shared_ptr<const BehaviorConfig>)>);
static_assert(kBehaviorSchemaVersion == 39);
// KiemTheMobile#466: việc Thương Hội trong Tống Kim là interface; phép đánh, lần nhặt cũ không đổi nghĩa.
static_assert(std::is_abstract_v<ktmbot::gameplay::BattleErrand> && ktmbot::gameplay::BattleWant{}.npc == 0 && ktmbot::gameplay::BattleWant{}.missing == 0);
// Contract thú cưỡi (KiemTheMobile#287): Rider là interface; món không phải ngựa có ride_speed 0; Mover, Hunter giả cũ vẫn dựng được.
static_assert(std::is_abstract_v<ktmbot::gameplay::Rider> && std::is_base_of_v<Capability, ktmbot::gameplay::Rider>);
static_assert(ItemDef{}.ride_speed == 0);
static_assert(std::is_same_v<decltype(&ktmbot::gameplay::Hunter::needs_foot), bool (ktmbot::gameplay::Hunter::*)(const GameIo&) const>);
// Contract B5: loại nhiệm vụ theo TaskClasses của server, danh sách nhiệm vụ theo loại, Nghĩa Quân chơi được.
static_assert(int(ktmbot::contracts::QuestKind::main) == 0 && int(ktmbot::contracts::QuestKind::army) == 2 &&
              int(ktmbot::contracts::QuestKind::pirate) == 4);
static_assert(std::is_same_v<decltype(&ktmbot::contracts::GameData::quests_of_kind),
                             std::vector<int> (ktmbot::contracts::GameData::*)(int) const>);
static_assert(ktmbot::contracts::activities[1].id == "army" && ktmbot::contracts::activities[1].implemented);
// Contract Hải Tặc: hoạt động chơi được; mục tiêu săn được chỉ đích danh quái không phải quái thường, mặc định không.
static_assert(ktmbot::contracts::activities[2].id == "pirate" && ktmbot::contracts::activities[2].implemented);
static_assert(ktmbot::contracts::activities[6].id == "xoyo" && ktmbot::contracts::activities[6].implemented);   // KiemTheMobile#387
static_assert(ktmbot::contracts::activities[9].id == "mi_jing" && ktmbot::contracts::activities[9].implemented);   // KiemTheMobile#392
// KiemTheMobile#298: train là việc cuối cùng, không xếp hạng được.
// KiemTheMobile#468: "help" cũng không xếp hạng được. HelpDesk là interface.
static_assert(ktmbot::contracts::help_activity.id == "help" &&
              std::none_of(ktmbot::contracts::activities.begin(), ktmbot::contracts::activities.end(),
                           [](const auto& a) { return a.id == ktmbot::contracts::help_activity.id; }));
static_assert(std::is_abstract_v<ktmbot::gameplay::HelpDesk> && std::is_base_of_v<Capability, ktmbot::gameplay::HelpDesk>);
// KiemTheMobile#517: "dojo" cũng không xếp hạng được. Chưa có gói 50155 thì không ở trong chuỗi.
static_assert(ktmbot::contracts::opening_activity.id == "dojo" &&
              std::none_of(ktmbot::contracts::activities.begin(), ktmbot::contracts::activities.end(),
                           [](const auto& a) { return a.id == ktmbot::contracts::opening_activity.id; }));
static_assert(int(ktmbot::contracts::DojoNext::join) == 3);
static_assert(ktmbot::contracts::fallback_activity.id == "train" &&
              std::none_of(ktmbot::contracts::activities.begin(), ktmbot::contracts::activities.end(),
                           [](const auto& a) { return a.id == ktmbot::contracts::fallback_activity.id; }));
static_assert(!ktmbot::gameplay::HuntGoal{}.special);
// Contract đội Hải Tặc: Squad là interface; đội mặc định chưa có, chưa đủ; máu quái 0 là chưa biết.
static_assert(std::is_abstract_v<ktmbot::gameplay::Squad>);
static_assert(!ktmbot::gameplay::SquadView{}.in_team && !ktmbot::gameplay::SquadView{}.complete);
static_assert(std::is_same_v<decltype(ktmbot::contracts::MonsterSpawn::max_hp), std::int64_t>);
// Contract đội hạ trùm chính tuyến (KiemTheMobile#318): mặc định là đánh một mình; Hunter, Squad, Activity giả cũ vẫn dựng được.
static_assert(ktmbot::gameplay::HuntGoal{}.party == 1 && ktmbot::gameplay::TooStrong{}.party == 1);
static_assert(std::is_same_v<decltype(&ktmbot::gameplay::Squad::promote), bool (ktmbot::gameplay::Squad::*)(std::int64_t)>);
static_assert(std::is_same_v<decltype(&ktmbot::gameplay::Activity::meeting), bool (ktmbot::gameplay::Activity::*)(const GameIo&) const>);
// Contract nhat-ky-bot: sổ nhật ký là interface; tên loại cố định cho file và dashboard.
static_assert(std::is_abstract_v<BotJournal> && std::is_abstract_v<JournalBook>);
static_assert(journal_kind_name(JournalKind::session) == "session" && journal_kind_name(JournalKind::decision) == "decision" &&
              journal_kind_name(JournalKind::intent) == "intent" && journal_kind_name(JournalKind::result) == "result" &&
              journal_kind_name(JournalKind::error) == "error" && journal_kind_name(JournalKind::config) == "config");
static_assert(kJournalKinds.size() == 6);
static_assert(std::is_same_v<decltype(&BotJournal::record), void (BotJournal::*)(JournalKind, std::string_view, std::string_view)>);
static_assert(std::is_same_v<decltype(&BotJournal::limits), void (BotJournal::*)(const JournalLimits&)>);
static_assert(std::is_same_v<decltype(JournalLimits{}.keep_days), std::int64_t> &&
              std::is_same_v<decltype(JournalLimits{}.max_bytes), std::int64_t>);
// Contract config-hanh-vi (cfg-store): Store ghi, đọc audit behavior_set và liệt kê settings cho behavior-migrate.
static_assert(std::is_same_v<decltype(&Store::audit),
                             std::int64_t (Store::*)(const std::string&, const std::string&, const std::string&)>);
static_assert(std::is_same_v<decltype(&Store::audits),
                             std::vector<AuditRow> (Store::*)(const std::string&, const std::string&, std::size_t)>);
static_assert(std::is_same_v<decltype(&Store::audit_row), std::optional<AuditRow> (Store::*)(std::int64_t)>);
static_assert(std::is_same_v<decltype(&Store::settings), std::vector<SettingRow> (Store::*)()>);
static_assert(std::is_same_v<decltype(AuditRow{}.detail), std::string> && std::is_same_v<decltype(AuditRow{}.id), std::int64_t>);
static_assert(std::is_same_v<decltype(SettingRow{}.value), std::string>);
// Contract bản config đang chạy: worker ghi, manager đọc (config/README.md, "Bản đang chạy").
static_assert(std::is_same_v<decltype(&Store::put_running_behavior), void (Store::*)(const RunningBehavior&)>);
static_assert(std::is_same_v<decltype(&Store::running_behavior),
                             std::optional<RunningBehavior> (Store::*)(const std::string&)>);
static_assert(std::is_same_v<decltype(&Store::clear_running_behavior),
                             void (Store::*)(const std::string&, const std::string&)>);
static_assert(std::is_same_v<decltype(RunningBehavior{}.values), std::string> &&
              std::is_same_v<decltype(RunningBehavior{}.applied_ms), std::int64_t> &&
              std::is_same_v<decltype(RunningBehavior{}.file_ok), bool>);
// Contract nội lực: chi phí kỹ năng theo cấp đọc từ config server.
static_assert(std::is_same_v<decltype(SkillDef{}.cost_type), int> &&
              std::is_same_v<decltype(SkillDef{}.cost), std::vector<int>>);
// GET /behavior/schema, /behavior/default trả nguyên văn hai file (giữ x-suggest, x-enum-labels...).
static_assert(std::is_same_v<decltype(BehaviorSchema{}.text), std::string>);
static_assert(std::is_same_v<decltype(&BehaviorFiles::defaults), std::string (BehaviorFiles::*)() const>);
static_assert(std::is_same_v<decltype(QuestDef{}.target_items), std::vector<ItemCount>>);
static_assert(std::is_same_v<decltype(QuestDef{}.reward.items), std::vector<ItemCount>>);
static_assert(std::is_same_v<decltype(RegionEntry{}.destination_map), int>);
// B3: phái, nhánh, kỹ năng, dịch vụ đọc từ Lua.
static_assert(std::is_same_v<decltype(FactionRoute{}.potential_weights), std::array<int, 4>>);
static_assert(std::is_same_v<decltype(FactionDef{}.routes), std::vector<FactionRoute>>);
static_assert(std::is_same_v<decltype(NpcService{}.selections), std::vector<int>>);
static_assert(static_cast<int>(NpcServiceKind::join_faction) == 0 && static_cast<int>(NpcServiceKind::shop) == 1 &&
              static_cast<int>(NpcServiceKind::repair) == 2);
static_assert(std::is_same_v<decltype(&GameData::factions), std::vector<FactionDef> (GameData::*)() const>);
static_assert(std::is_same_v<decltype(&GameData::skill), const SkillDef* (GameData::*)(int) const>);
static_assert(std::is_same_v<decltype(&GameData::services), std::vector<NpcService> (GameData::*)(NpcServiceKind) const>);

// B4: vật phẩm, cửa hàng, cường hóa, chế đồ, hồi sinh, cổng Crafter/Outfitter.
static_assert(static_cast<int>(NpcServiceKind::enhance) == 3 && static_cast<int>(NpcServiceKind::consume) == 4);
static_assert(std::is_same_v<decltype(&GameData::item), const ItemDef* (GameData::*)(int) const>);
static_assert(std::is_same_v<decltype(&GameData::items), std::vector<ItemDef> (GameData::*)() const>);
static_assert(std::is_same_v<decltype(&GameData::equip_values), EquipValueTable (GameData::*)() const>);
static_assert(std::is_same_v<decltype(&GameData::recipes), std::vector<RecipeDef> (GameData::*)() const>);
static_assert(std::is_same_v<decltype(&GameData::life_skills), std::vector<LifeSkillDef> (GameData::*)() const>);
static_assert(std::is_same_v<decltype(&GameData::revive_points), std::vector<RevivePoint> (GameData::*)() const>);
static_assert(std::is_same_v<decltype(ShopOffer{}.selections), std::vector<int>>);
static_assert(std::is_same_v<decltype(ItemDef{}.effects), std::vector<ItemEffect>>);
static_assert(std::is_same_v<decltype(RecipeDef{}.materials), std::vector<ItemCount>>);
static_assert(std::is_same_v<decltype(MapInfo{}.type), std::string>);
static_assert(std::is_same_v<decltype(SkillDef{}.weapon_limit), int>);
static_assert(std::is_abstract_v<ktmbot::gameplay::Crafter> && std::is_abstract_v<ktmbot::gameplay::Outfitter>);
static_assert(std::is_base_of_v<Capability, ktmbot::gameplay::Crafter> && std::is_base_of_v<Capability, ktmbot::gameplay::Outfitter>);

// Đi đường an toàn: quái theo map, dịch chuyển bằng NPC.
static_assert(static_cast<int>(NpcServiceKind::travel) == 5);
static_assert(std::is_same_v<decltype(&GameData::map_spawns), std::vector<MonsterSpawn> (GameData::*)(int) const>);
static_assert(std::is_same_v<decltype(NpcService{}.to_map), int> && std::is_same_v<decltype(NpcService{}.arrive), Point>);
static_assert(std::is_same_v<decltype(NpcService{}.price), std::int64_t> && std::is_same_v<decltype(NpcService{}.currency), std::string>);

// GameData chỉ cài phần bắt buộc (như GameData giả của test cũ) vẫn build và map_spawns mặc định rỗng.
namespace {
class OldData final : public GameData {
public:
    const std::string& source_sha() const override { return sha_; }
    const MapInfo* map(int) const override { return nullptr; }
    std::vector<NpcSpot> npcs(int) const override { return {}; }
    const std::vector<Gate>& gates() const override { return gates_; }
    std::vector<MonsterSpawn> spawns(int) const override { return {}; }
    const AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<ShopOffer> offers(int) const override { return {}; }
    const QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
private:
    std::string sha_;
    std::vector<Gate> gates_;
};
} // namespace

// Contract di-nhu-client: chặng đi đóng theo cách client tin vị trí (protocol.hpp Evidence, RequestPhase::superseded).
static_assert(static_cast<int>(RequestPhase::superseded) == 6, "superseded thêm ở cuối, không đổi mã cũ");
static_assert(std::is_same_v<decltype(ProtocolOutcome{}.evidence), Evidence>);
static_assert(std::is_same_v<decltype(&ktmbot::gameplay::Mover::walking), bool (ktmbot::gameplay::Mover::*)() const>);

static bool client_prediction_rules() {
    const SessionIdentity id{"bot", "qa", 17, 2, 3};
    ProtocolOutcome move{{id, "b1.move", "main-2-3-1-move", 10, true}, RequestPhase::confirmed, false, true,
                         Evidence::client_prediction};
    const ProtocolOutcome dflt;
    if (dflt.evidence != Evidence::server || !move.predicted_for(id) || move.committed_for(id)) return false;
    move.phase = RequestPhase::superseded;
    if (!move.predicted_for(id)) return false;
    auto other = move;other.request.capability_id = "b1.hunt";       // chỉ di chuyển được dùng dự tính
    auto rejected = move;rejected.phase = RequestPhase::rejected;     // dự tính chỉ có confirmed/superseded
    auto observed = move;observed.server_observed = true;             // 161 thì là Evidence::server
    auto newer = id;newer.connection_generation = 4;                  // không dùng để đối chiếu phiên khác
    return !other.predicted_for(id) && !rejected.predicted_for(id) && !observed.predicted_for(id) && !move.predicted_for(newer);
}

// Contract luôn ở trong game: tên cause ổn định cho log bot-session=, mặc định là lỗi trong bot (không bao giờ ngầm là
// "người vận hành tắt"), RegionEntry mang cause của lần đổi map đang chờ.
static bool in_game_types() {
    using C = SessionEndCause;
    const SessionEnd end;
    const RegionEntry entry{SessionIdentity{}, 38, "portal"};
    return std::string(session_end_cause_name(C::operator_stop)) == "operator_stop" &&
           std::string(session_end_cause_name(C::network)) == "network" &&
           std::string(session_end_cause_name(C::server_closed)) == "server_closed" &&
           std::string(session_end_cause_name(C::login_rejected)) == "login_rejected" &&
           std::string(session_end_cause_name(C::bot_fault)) == "bot_fault" &&
           std::string(session_end_cause_name(C::lease_lost)) == "lease_lost" &&
           end.cause == C::bot_fault && end.reason.empty() && end.server_code == 0 &&
           entry.destination_map == 38 && entry.cause == "portal" && RegionEntry{}.cause.empty();
}

int main() {
    if (!client_prediction_rules()) return 1;
    if (!in_game_types()) return 1;
    const OldData old;
    const NpcService travel;
    const bool travel_defaults = old.map_spawns(38).empty() && old.services(NpcServiceKind::travel).empty() &&
                                 travel.to_map == 0 && travel.price == 0 && travel.currency.empty();
    if (!travel_defaults) return 1;
    Point p;
    WorkerBudget budget;
    QuestDef q;
    // Mặc định "không ràng buộc" cho các điều kiện mới, để config thiếu thuộc tính vẫn đọc đúng.
    const bool open = q.max_level == 0 && q.sex == 0 && q.faction == 0 && q.prev == 0 && !q.target_pos && !q.reward.other;
    // Mặc định B3: mọi giới tính, chưa có trọng số (không cộng), dịch vụ chưa ràng buộc điều kiện.
    const FactionDef f;
    const FactionRoute r;
    const NpcService s;
    const bool b3 = f.sex_limit == -1 && r.potential_weights == std::array<int, 4>{} && s.faction == 0 &&
                    s.faction_selection_base == 0 && s.min_level == 0 && s.free_slots == 0;
    // Mặc định B4: món bán chưa ràng buộc, map cho dùng vật phẩm (hành vi đọc từ config, không còn struct Behavior).
    const ShopOffer o;
    const MapInfo m;
    const ItemDef i;
    const bool b4 = !o.restricted && o.barter_item == 0 && o.limit == -1 && m.allow_use_item && m.banned_items.empty() &&
                    i.stack == 1 && i.series == -1 && i.script == 0;
    // Mặc định contract nội lực: chưa biết loại chi phí, không tốn gì. Bản đang chạy mới tạo là file hợp lệ.
    const SkillDef k;
    const RunningBehavior run;
    const bool mana = k.cost_type == -1 && k.cost.empty() && run.file_ok && run.problems == "[]" && run.applied_ms == 0;
    // Contract nhat-ky-bot: phân loại dòng log và che bí mật (hàm thuần trong journal.hpp).
    const auto line = [](std::string_view text, JournalKind kind, std::string_view event, std::string_view rest) {
        const auto got = classify_journal_line(text);
        return got.kind == kind && got.event == event && got.text == rest;
    };
    const bool classified =
        line("async-bot-online=b1 role=7", JournalKind::session, "async-bot-online", "b1 role=7") &&
        line("behavior-config=APPLIED bot=b1 sha=ab", JournalKind::config, "behavior-config", "APPLIED bot=b1 sha=ab") &&
        line("behavior-config=INVALID bot=b1 key=n", JournalKind::error, "behavior-config", "INVALID bot=b1 key=n") &&
        line("brain-failed=b1 reason=x", JournalKind::error, "brain-failed", "b1 reason=x") &&
        line("main-quest=FAIL reason=x", JournalKind::error, "main-quest", "FAIL reason=x") &&
        line("main-portal=REJECTED map=1", JournalKind::decision, "main-portal", "REJECTED map=1") &&
        line("Xin chào=1", JournalKind::decision, "log", "Xin chào=1") &&
        line("không có dấu bằng", JournalKind::decision, "log", "không có dấu bằng");
    const bool redacted =
        redact_journal_text("login user=a password=xyz ok=1") == "login user=a password=*** ok=1" &&
        redact_journal_text("sdk_token=QQ account-password=\"a b\" Pass=1 passage=2 sign=s") ==
            "sdk_token=*** account-password=*** Pass=*** passage=2 sign=***" &&
        redact_journal_text("reason=\"bot token=abc dừng\" x=1") == "reason=\"bot token=*** dừng\" x=1" &&
        redact_journal_text("không có trường") == "không có trường";
    const bool owned = journal_line_owned_by_worker("bot-session=logout bot=b1 cause=operator_stop") &&
                       journal_line_owned_by_worker("session-ended=b1 cause=network") &&
                       !journal_line_owned_by_worker("main-quest=PASS") && !journal_line_owned_by_worker("x bot-session=");
    if (!classified || !redacted || !owned) return 1;
    return (p.x == 0 && p.y == 0 && !budget.worker_owns_lease && open && b3 && b4 && mana) ? 0 : 1;
}
