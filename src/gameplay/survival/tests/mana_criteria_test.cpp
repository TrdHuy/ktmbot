// Tiêu chí xong của PR cài đặt module survival (contract nội lực, architecture §9). Chỉ build khi bật
// -DKTMBOT_MANA_CRITERIA=ON; PR cài đặt bỏ cờ cho test này. Ca chạy thật (PR #81): tắt "Tự ăn" với potion_mp_percent = 0
// (mặc định, owner giữ) thì không có gì hồi nội lực khi săn, nội lực tụt còn 23/203. Người vận hành bật ngưỡng thì
// Survival uống và mua bình nội lực. Bình nội lực lấy từ ItemDef như bình máu
// (manapotion_v, ví dụ 111 Ngưng Thần Đơn (tiểu) trong medicine.xml, bán ở ShopItem 681), không có danh sách tay.
#include "../contract/survival.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;

static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra = "") {
    return fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"potion_reply_ms":3000)" + (extra.empty() ? "" : "," + extra) + "}");
}
struct MockBuyer final : g::Buyer {
    std::vector<g::PurchaseGoal> goals;
    bool buy(const g::PurchaseGoal& p) override { goals.push_back(p); return true; }
    int count_in_bag(int) const override { return 0; }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::working; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {}; }
};
static s::Schema schema() {
    auto out = s::build_schema({{"c2_g_client_revive", "int", {}}, {"cs_spr_use_goods", "int *int", {}},
                                {"monster_realive_data", "int int int int int int int int", {}},
                                {"scmap_change", "int int int int int int int uint", {}}});
    check(bool(out), "schema thử"); return *out;
}
static c::ItemDef medicine(int id, int buff, std::vector<c::ItemEffect> effects) {
    c::ItemDef i; i.id = id; i.genre = 17; i.buff = buff; i.effects = std::move(effects); i.consumed = true; i.stack = 50; return i;
}
// Map 38 đánh quái, map 6 thôn. Bình máu 100, bình nội lực 111, thức ăn 128 như config server thật.
static std::shared_ptr<Data> data() {
    auto d = std::make_shared<Data>();
    d->add_map(38, 10).type = "fight";
    d->add_map(6).type = "village";
    d->villages = {{6, {7800, 3400}}};
    d->item_list[100] = medicine(100, 100021, {{"lifepotion_v", 100, 5000}});
    d->item_list[111] = medicine(111, 100031, {{"manapotion_v", 100, 4500}});
    d->item_list[128] = medicine(128, 100020, {{"lifegrow_v", 15, 1800000}, {"managrow_v", 15, 1800000}});
    d->shop = {c::ShopOffer{6, 6782, 201, 201, 821, 128, 50, "bound_silver"},
               c::ShopOffer{6, 6782, 201, 202, 822, 100, 10, "bound_silver"},
               c::ShopOffer{6, 6782, 201, 203, 681, 111, 10, "bound_silver"}};
    return d;
}
static s::Object bag_row(int db, int item, int count) {
    return {{1, {I(db)}}, {2, {I(item)}}, {3, {I(-1)}}, {4, {I(0)}}, {7, {I(0)}}, {9, {I(count)}}, {10, {I(1)}}, {11, {I(0)}}};
}
struct Bot {
    std::shared_ptr<Data> d = data();
    MockMover mover; MockBuyer buyer; MockClicks clicks; World w;
    std::unique_ptr<g::Survival> sv;
    Bot(I mana, const std::string& extra) {
        w.schema = schema();
        sv = g::survival::make_survival(d, {mover, buyer, clicks});
        sv->set_behavior_config(cfg(extra));
        w.bind(38, 500, 500, {}, 12, 11);
        auto& role = w.receiver.world.character.role;
        role.set(16, I(100)); role.set(18, mana); role.set(10, I(0)); role.set(15, I(0)); role.set(9, I(0)); role.set(7, I(0));
        role.set(41, I(1000)); role.set(19, I(100)); role.set(21, I(100)); role.fields.emplace_back(36, s::Value{s::List{}});
        w.receiver.world.goods.storage.replace(0, {});
    }
    bool sent(int command) const { return std::count(w.sent.begin(), w.sent.end(), command) > 0; }
};

int main() try {
    // 1. Mặc định giữ potion_mp_percent = 0 (owner chốt ở #86): không uống, không mua bình nội lực.
    check(cfg()->integer("potion_mp_percent") == 0, "mặc định không dùng bình nội lực");

    // 2. Nội lực 20/100 ở map 38, túi có bình 111: ngưỡng 30 thì uống 111; ngưỡng 0 thì không uống.
    auto drink = [](const std::string& extra) {
        Bot b(20, extra);
        b.w.receiver.world.goods.storage.replace(0, {bag_row(9011, 111, 10)});
        b.w.now += 12000;
        std::ostringstream log; auto* old = std::cout.rdbuf(log.rdbuf());
        for (int i = 0; i < 3 && !b.sent(160); ++i) b.w.tick(*b.sv);
        std::cout.rdbuf(old);
        return b.sent(160) && log.str().find("item=111 db=9011") != std::string::npos;
    };
    check(drink(R"("potion_mp_percent":30)"), "nội lực 20% dưới potion_mp_percent 30: uống bình nội lực 111");
    check(!drink(R"("potion_mp_percent":0)"), "potion_mp_percent 0: không uống bình nội lực");
    check(!drink(R"("potion_mp_percent":10)"), "nội lực 20% không dưới 10: không uống");

    // 3. Đang săn, đủ thức ăn và bình máu, không có bình nội lực: potion_mp_percent > 0 thì mua 111 cho đủ potion_stock;
    //    potion_mp_percent 0 thì không mua bình nội lực.
    auto buy = [](const std::string& extra) {
        auto b = std::make_unique<Bot>(100, extra);
        b->w.receiver.world.goods.storage.replace(0, {bag_row(9001, 128, 5), bag_row(9002, 100, 5)});
        b->sv->set_focus(g::ActivityFocus{117, c::QuestTarget::kill_monster, 0, false, 33});
        b->w.tick(*b->sv);
        return b;
    };
    auto on = buy(R"("potion_mp_percent":30,"potion_stock":5)");
    check(on->buyer.goals.size() == 1 && on->buyer.goals[0].offer.item == 111 && on->buyer.goals[0].count == 5,
          "thiếu bình nội lực: mua 111 cho đủ potion_stock 5");
    auto off = buy(R"("potion_mp_percent":0)");
    check(off->buyer.goals.empty(), "potion_mp_percent 0: không mua bình nội lực");
    auto stock0 = buy(R"("potion_mp_percent":30,"potion_stock":0)");
    check(stock0->buyer.goals.empty(), "potion_stock 0: không mua bình nào");

    std::cout << "survival-mana-criteria=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "survival-mana-criteria=FAIL " << error.what() << "\n";
    return 1;
}
