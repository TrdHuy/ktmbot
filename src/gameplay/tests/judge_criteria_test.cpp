// Tiêu chí xong của contract thao tác treo cho bộ não (KiemTheMobile#250; AGENTS.md, "Contract thao tác treo"): bảng phán
// quyết của Brain::judge_intent. Chạy ở mọi lần build.
#include "../contract/gameplay.hpp"
#include "../judge.hpp"
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace c = ktmbot::contracts;
namespace s = ktmcore::serialization;
using I = std::int64_t;
using P = c::RequestPhase;

struct Data final : c::GameData {
    std::string sha = std::string(64, 'd'); std::vector<c::Gate> none; c::AttackSkill attack{1, 200, 0};
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int) const override { return nullptr; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return none; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return &attack; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
};

struct Good { I db, item, count, slot = -1, forge = 0; };
// Trạng thái server gửi ở 104 khi bot vào lại. Mặc định: map 6, bạc 500, bạc khóa 1000, còn sống, phái 0.
struct Server {
    I map = 6, silver = 500, bound = 1000, hp = 100, faction = 0, prestige = 0;
    std::vector<Good> bag;
    std::vector<std::pair<I, I>> active;   // {db, task} đang làm
    std::vector<I> done;                   // nhiệm vụ đã xong
};

static s::Object role(const Server& v) {
    s::List goods, tasks, finished;
    for (const auto& g : v.bag)
        goods.push_back({s::Object{{1, {g.db}}, {2, {g.item}}, {3, {g.slot}}, {4, {g.forge}}, {7, {I(0)}}, {9, {g.count}},
                                   {10, {I(1)}}, {11, {I(goods.size())}}}});
    // TaskData: 1 DbID, 2 DoingTaskID, 3 TaskVal1. Nhiệm vụ đã xong: QuestInfo 1 TaskClass, 2 CurTaskIndex (cùng khóa
    // quest/observed.hpp đọc ở thẻ 26 và 61; túi là thẻ 27).
    for (const auto& [db, task] : v.active) tasks.push_back({s::Object{{1, {db}}, {2, {task}}, {3, {I(0)}}}});
    for (I task : v.done) finished.push_back({s::Object{{1, {I(0)}}, {2, {task}}}});
    return {{1, {I(7)}}, {4, {v.faction}}, {5, {I(20)}}, {7, {v.silver}}, {12, {v.map}}, {13, {I(100)}}, {14, {I(200)}}, {16, {v.hp}},
            {17, {I(100)}}, {25, {I(60)}}, {41, {v.bound}}, {47, {v.prestige}}, {26, {tasks}}, {27, {goods}}, {61, {finished}}};
}

struct Case { const char* why; const char* operation; const char* before; Server server; P want; };

int main() {
    const Good food{11, 128, 2};
    const std::vector<Case> cases{
        // Hết hiệu lực cùng phiên cũ
        {"đi bộ", "b1.move", "map=48;x=1;y=2", {}, P::rejected},
        {"đi bộ, chưa có map", "b1.move", "map=48;x=1;y=2", {.map = 0}, P::indeterminate},
        {"ra đòn", "b1.combat.cast", "task=1;map=6;monster=2;actor=3;hp=4;skill=5", {}, P::rejected},
        {"ngồi hồi máu", "b1.recover.sit", "action=8", {}, P::rejected},
        {"mở NPC", "main.quest.open", "task=1;db=0", {}, P::rejected},
        {"mở hội thoại trả", "main.quest.turnin", "task=1;db=5", {}, P::rejected},
        {"mở tiệm", "economy.shop-open", "npc=1", {}, P::rejected},
        {"cộng tiềm năng", "build.potential", "remaining=5", {}, P::rejected},
        {"tổ đội", "b6.party", "team=-1;target=0", {}, P::rejected},
        {"lên ngựa", "mount.toggle", "want=1;riding=0", {}, P::rejected},
        // Đổi map
        {"cổng: đã sang", "b1.move.portal", "a=1 to=38;map=1;portal=2;destination=38", {.map = 38}, P::confirmed},
        {"cổng: chưa sang", "b1.move.portal", "a=1 to=38;map=1;portal=2;destination=38", {.map = 1}, P::rejected},
        {"Xa Phu: đã tới", "movement.travel", "map=14;to-map=22;price=0;currency=", {.map = 22}, P::confirmed},
        {"Xa Phu miễn phí: chưa đi", "movement.travel", "map=14;to-map=22;price=0;currency=", {.map = 14}, P::rejected},
        {"Xa Phu có giá: chưa đi", "movement.travel", "map=14;to-map=22;price=90;currency=silver", {.map = 14}, P::indeterminate},
        {"hồi sinh: đã sống", "b1.revive.town", "method=1;hp-before=0", {.hp = 50}, P::confirmed},
        {"hồi sinh: còn chết", "b1.revive.town", "method=1;hp-before=0", {.hp = 0}, P::rejected},
        // Túi
        {"nhặt được", "b1.loot.take", "item=128;count=2;item-count-before=0", {.bag = {food}}, P::confirmed},
        {"chưa nhặt", "b1.loot.take", "item=128;count=2;item-count-before=2", {.bag = {food}}, P::rejected},
        {"hái được", "loot.gather", "item=128;have=1;want=5", {.bag = {food}}, P::confirmed},
        {"chưa hái", "loot.gather", "item=128;have=2;want=5", {.bag = {food}}, P::rejected},
        {"đã ăn", "b4.food.use", "item=128;db=11;count-before=3", {.bag = {food}}, P::confirmed},
        {"ăn miếng cuối", "b4.food.use", "item=128;db=11;count-before=1", {}, P::confirmed},
        {"chưa ăn", "b4.food.use", "item=128;db=11;count-before=2", {.bag = {food}}, P::rejected},
        {"ăn: số lệch", "b4.food.use", "item=128;db=11;count-before=5", {.bag = {food}}, P::indeterminate},
        {"đã uống", "b1.potion.use", "item=128;db=11;count-before=3", {.bag = {food}}, P::confirmed},
        {"đã dùng vật phẩm", "main.quest.use-item", "item=128;item-db=11;before-count=3;progress=0", {.bag = {food}}, P::confirmed},
        {"chưa dùng vật phẩm", "main.quest.use-item", "item=128;item-db=11;before-count=2;progress=0", {.bag = {food}}, P::rejected},
        // Mua
        {"đã mua", "economy.buy", "item=128;before-count=0;before-balance=1010;quantity=2;cost=10;money-type=0", {.bag = {food}}, P::confirmed},
        {"chưa mua", "economy.buy", "item=128;before-count=2;before-balance=1000;quantity=2;cost=10;money-type=0", {.bag = {food}}, P::rejected},
        {"mua bằng bạc thường", "economy.buy", "item=128;before-count=0;before-balance=510;quantity=2;cost=10;money-type=1", {.bag = {food}}, P::confirmed},
        {"mất tiền chưa có đồ", "economy.buy", "item=128;before-count=2;before-balance=1010;quantity=2;cost=10;money-type=0", {.bag = {food}}, P::indeterminate},
        {"có đồ chưa mất tiền", "economy.buy", "item=128;before-count=0;before-balance=1000;quantity=2;cost=10;money-type=0", {.bag = {food}}, P::indeterminate},
        {"mua, ý định cũ thiếu money-type", "economy.buy", "item=128;before-count=2;before-balance=1000;quantity=2;cost=10", {.bag = {food}}, P::indeterminate},
        // Bán, mặc
        {"chưa bán", "economy.sell", "db=11;item=128;before-balance=1000;money-type=0;gain=5", {.bag = {food}}, P::rejected},
        {"đã bán", "economy.sell", "db=12;item=9;before-balance=990;money-type=0;gain=10", {.bag = {food}}, P::confirmed},
        {"mất đồ chưa có tiền", "economy.sell", "db=12;item=9;before-balance=1000;money-type=0;gain=10", {.bag = {food}}, P::indeterminate},
        // Đổi bạc khóa ở Chủ Thương Hội (KiemTheMobile#287)
        {"đã đổi bạc", "economy.exchange", "amount=10000;before-silver=500;before-bound=11000;before-prestige=21", {.silver = 10500, .bound = 1000, .prestige = 20}, P::confirmed},
        {"chưa đổi bạc", "economy.exchange", "amount=10000;before-silver=500;before-bound=1000;before-prestige=21", {.prestige = 21}, P::rejected},
        {"đổi: mất bạc khóa mà chưa có bạc", "economy.exchange", "amount=10000;before-silver=500;before-bound=11000;before-prestige=21", {.prestige = 20}, P::indeterminate},
        {"đổi: thiếu khóa", "economy.exchange", "amount=10000;before-silver=500", {}, P::indeterminate},
        {"đã mặc", "economy.equip", "db=20;item=5;slot=3", {.bag = {{20, 5, 1, 3}}}, P::confirmed},
        {"chưa mặc", "economy.equip", "db=20;item=5;slot=3", {.bag = {{20, 5, 1}}}, P::rejected},
        {"mặc: mất đồ", "economy.equip", "db=20;item=5;slot=3", {}, P::indeterminate},
        {"đã tháo", "economy.unequip", "db=20;item=5;slot=3", {.bag = {{20, 5, 1}}}, P::confirmed},
        // Cường hóa
        {"cường hóa thành công", "economy.enhance", "db=20;item=5;forge=1;stones=2;money-type=0;before-balance=1100;stone-dbs=30|31",
         {.bag = {{20, 5, 1, 3, 2}}}, P::confirmed},
        {"chưa cường hóa", "economy.enhance", "db=20;item=5;forge=1;stones=2;money-type=0;before-balance=1000;stone-dbs=30|31",
         {.bag = {{20, 5, 1, 3, 1}, {30, 8, 1}, {31, 8, 1}}}, P::rejected},
        {"cường hóa thất bại", "economy.enhance", "db=20;item=5;forge=1;stones=2;money-type=0;before-balance=1100;stone-dbs=30|31",
         {.bag = {{20, 5, 1, 3, 1}}}, P::rejected},
        {"cường hóa: mất tiền còn đá", "economy.enhance", "db=20;item=5;forge=1;stones=2;money-type=0;before-balance=1100;stone-dbs=30|31",
         {.bag = {{20, 5, 1, 3, 1}, {30, 8, 1}, {31, 8, 1}}}, P::indeterminate},
        {"cường hóa, ý định cũ thiếu khóa", "economy.enhance", "db=20;item=5;forge=1;stones=2;money-type=0", {.bag = {{20, 5, 1, 3, 1}}}, P::indeterminate},
        // Ghép Huyền Tinh (KiemTheMobile#380)
        {"đã ghép", "economy.compose", "stones=2;money-type=0;before-balance=1020;stone-dbs=30|31", {.bag = {{40, 8, 1}}}, P::confirmed},
        {"chưa ghép", "economy.compose", "stones=2;money-type=0;before-balance=1000;stone-dbs=30|31", {.bag = {{30, 8, 1}, {31, 8, 1}}}, P::rejected},
        {"ghép: mất tiền còn đá", "economy.compose", "stones=2;money-type=0;before-balance=1020;stone-dbs=30|31", {.bag = {{30, 8, 1}, {31, 8, 1}}}, P::indeterminate},
        {"ghép: mất đá còn tiền", "economy.compose", "stones=2;money-type=0;before-balance=1000;stone-dbs=30|31", {}, P::indeterminate},
        {"ghép: mất một viên", "economy.compose", "stones=2;money-type=0;before-balance=1020;stone-dbs=30|31", {.bag = {{30, 8, 1}}}, P::indeterminate},
        {"ghép: thiếu khóa", "economy.compose", "stones=2;money-type=0", {}, P::indeterminate},
        // Chế đồ
        {"đã chế", "economy.craft", "recipe=1;item=128;have=1;want=2;materials=40*3", {.bag = {food}}, P::confirmed},
        {"chưa chế", "economy.craft", "recipe=1;item=128;have=2;want=3;materials=40*3", {.bag = {food, {41, 40, 3}}}, P::rejected},
        {"mất nguyên liệu chưa có đồ", "economy.craft", "recipe=1;item=128;have=2;want=3;materials=40*3", {.bag = {food, {41, 40, 1}}}, P::indeterminate},
        {"chế, ý định cũ thiếu materials", "economy.craft", "recipe=1;item=128;have=2;want=3", {.bag = {food}}, P::indeterminate},
        {"đã uống bình", "economy.drink", "item=128;before-count=3;gather=0;make=5", {.bag = {food}}, P::confirmed},
        {"chưa uống bình", "economy.drink", "item=128;before-count=2;gather=0;make=5", {.bag = {food}}, P::rejected},
        {"đã mở rương", "economy.open", "item=301;before-count=1;got=265;got-before=0", {.bag = {{50, 265, 10}}}, P::confirmed},
        {"đã dùng quà, không kiểm món nhận được", "economy.reward", "item=335;before-count=2", {.bag = {{50, 335, 1}}}, P::confirmed},
        {"chưa dùng quà", "economy.reward", "item=335;before-count=1", {.bag = {{50, 335, 1}}}, P::rejected},
        {"chưa mở rương", "economy.open", "item=301;before-count=1;got=265;got-before=0", {.bag = {{50, 301, 1}}}, P::rejected},
        {"nhận quà: hỏi lại trang, không treo", "gift.claim", "page=541;id=1", {}, P::rejected},
        {"nhận thư: hỏi lại hộp thư, không treo", "mail.claim", "mail=9", {}, P::rejected},
        // Nhiệm vụ
        {"đã nhận", "main.quest.accept", "task=137;map=1;db=0", {.active = {{900, 137}}}, P::confirmed},
        {"chưa nhận", "main.quest.accept", "task=137;map=1;db=0", {.done = {136}}, P::rejected},
        {"đã trả", "main.quest.complete", "task=137;map=1;db=900", {.done = {137}}, P::confirmed},
        {"chưa trả", "main.quest.complete", "task=137;map=1;db=900", {.active = {{900, 137}}, .done = {136}}, P::rejected},
        {"trả: mất nhiệm vụ mà chưa xong", "main.quest.complete", "task=137;map=1;db=900", {.done = {136}}, P::indeterminate},
        {"trả lời câu hỏi", "main.quest.answer", "task=137;map=1;db=900", {.done = {137}}, P::confirmed},
        {"Nghĩa Quân: đã trả", "army.turnin", "map=1;choice=2;task=500", {.active = {{900, 137}}}, P::confirmed},
        {"Nghĩa Quân: chưa trả", "army.turnin", "map=1;choice=2;task=500", {.active = {{901, 500}}}, P::rejected},
        {"Nghĩa Quân: đã hủy", "army.cancel", "map=1;choice=2;task=500", {}, P::confirmed},
        {"Nghĩa Quân: không rõ nhiệm vụ", "army.turnin", "map=1;choice=2;task=0", {}, P::indeterminate},
        {"Nghĩa Quân: nhận", "army.accept", "map=1;choice=2;task=0", {}, P::rejected},
        // Phái
        {"đã vào phái", "build.join_faction", "faction=3;script=1;free=2;item=3;db=4", {.faction = 3}, P::confirmed},
        {"chưa vào phái", "build.join_faction", "faction=3;script=1;free=2;item=3;db=4", {}, P::rejected},
        {"vào phái khác", "build.join_faction", "faction=3;script=1;free=2;item=3;db=4", {.faction = 5}, P::indeterminate},
        // Không đủ dữ liệu
        {"loại lạ", "lab.unknown", "a=1", {}, P::indeterminate},
        {"thiếu khóa", "b4.food.use", "item=128", {.bag = {food}}, P::indeterminate},
        {"giá trị không phải số", "b4.food.use", "item=128;db=x;count-before=2", {.bag = {food}}, P::indeterminate},
    };
    int failures = 0;
    const auto brain = ktmbot::gameplay::make_brain({}, std::make_shared<Data>());
    const char* names[] = {"not_sent", "pending", "confirmed", "rejected", "timed_out", "indeterminate", "superseded"};
    for (const auto& k : cases) {
        ktmcore::session::Receiver receiver;
        receiver.world.bind(role(k.server));
        const c::SessionIdentity now{"b1", "qa", 7, 3, 1};
        const c::CoreStateView view{now, &receiver.world, 1000, false};
        const c::WorkerBudget budget{now, 1, 0, 4096, 1, true, true, true};
        bool touched = false;
        const c::StartIntent start = [&](const c::ProtocolRequest&, const std::string&) { touched = true; return false; };
        const c::FinishIntent finish = [&](const c::ProtocolOutcome&, const c::SessionIdentity&, const std::string&, bool) { touched = true; return false; };
        const c::Send send = [&](int, std::span<const std::uint8_t>) { touched = true; return false; };
        const s::Schema schema;
        const c::GameIo io{view, budget, receiver, schema, 1000, start, finish, send};
        c::OpenIntent intent;
        intent.request = {{"b1", "qa", 7, 2, 1}, k.operation, "x-2-1-1", 1, true};
        intent.before_state = k.before;
        const auto verdict = brain->judge_intent(intent, io);
        if (verdict.phase != k.want || verdict.evidence.empty() || touched) {
            ++failures;
            std::cerr << "FAIL " << k.why << " (" << k.operation << "): " << names[std::size_t(verdict.phase) % 7] << ", cần "
                      << names[std::size_t(k.want) % 7] << "; evidence=" << verdict.evidence << (touched ? "; đã gửi hoặc ghi" : "") << "\n";
        }
    }
    // Ghép Huyền Tinh hết giờ khi phiên còn sống (KiemTheMobile#380): luôn đóng được, nếu không ý định treo chặn mọi việc sau.
    for (const Case& k : {Case{"ghép: hết giờ, đã làm", "", "", {.bag = {{40, 8, 1}}}, P::confirmed},
                          Case{"ghép: hết giờ, chưa làm", "", "", {.bound = 1020, .bag = {{30, 8, 1}, {31, 8, 1}}}, P::rejected},
                          Case{"ghép: hết giờ, mới xóa một viên", "", "", {.bag = {{30, 8, 1}}}, P::rejected}}) {
        ktmcore::session::Receiver receiver;
        receiver.world.bind(role(k.server));
        c::OpenIntent intent;
        intent.request.capability_id = "economy.compose";
        intent.before_state = "stones=2;money-type=0;before-balance=1020;stone-dbs=30|31";
        const auto verdict = ktmbot::gameplay::judge_live(intent, receiver.world, int(receiver.world.character.role.number(4)));
        if (verdict.phase != k.want) { ++failures; std::cerr << "FAIL " << k.why << "; evidence=" << verdict.evidence << "\n"; }
    }
    if (failures) { std::cerr << "judge-criteria=FAIL " << failures << "/" << cases.size() << "\n"; return 1; }
    std::cout << "judge-criteria=PASS " << cases.size() << "\n";
    return 0;
}
