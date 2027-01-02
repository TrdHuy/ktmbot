#include "judge.hpp"
#include "mount/contract/mount.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

namespace ktmbot::gameplay {
namespace {
using I = std::int64_t;
using ktmcore::serialization::List;
using ktmcore::serialization::Object;
using Phase = contracts::RequestPhase;
using contracts::IntentVerdict;

std::optional<I> integer(std::string_view text) {
    I n = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
    if (error != std::errc{} || end != text.data() + text.size()) return {};
    return n;
}
std::vector<std::string_view> split(std::string_view text, char by) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const auto at = text.find(by);
        out.push_back(text.substr(0, at));
        if (at == std::string_view::npos) break;
        text.remove_prefix(at + 1);
    }
    return out;
}
// before_state: "<khóa>=<giá trị>;...". Khóa là phần trước dấu '=' đầu tiên của mỗi mảnh.
class Before {
    std::map<std::string_view, std::string_view> values_;
public:
    explicit Before(std::string_view text) {
        for (auto part : split(text, ';'))
            if (const auto at = part.find('='); at != std::string_view::npos) values_.emplace(part.substr(0, at), part.substr(at + 1));
    }
    std::optional<std::string_view> text(std::string_view key) const {
        const auto it = values_.find(key);
        return it == values_.end() ? std::nullopt : std::optional(it->second);
    }
    std::optional<I> number(std::string_view key) const {
        const auto v = text(key);
        return v ? integer(*v) : std::nullopt;
    }
};
I field(const Object& row, int key, I fallback = 0) {
    for (const auto& [tag, value] : row)
        if (tag == key) if (const auto* n = std::get_if<I>(&value.data)) return *n;
    return fallback;
}
// GoodsData: 1 Id, 2 GoodsID, 3 Using (-1 trong túi), 4 Forge_level, 7 Site, 9 GCount.
struct Row { I db = 0, item = 0, slot = -1, forge = 0, count = 0; };
struct Bag {
    std::vector<Row> rows;
    explicit Bag(const ktmcore::session::World& w) {
        for (const auto& r : w.goods.storage.rows(0)) {
            const Row row{field(r, 1), field(r, 2), field(r, 3, -1), field(r, 4), field(r, 9)};
            if (field(r, 7) == 0 && row.db > 0 && row.count > 0) rows.push_back(row);
        }
    }
    const Row* find(I db) const {
        const auto it = std::find_if(rows.begin(), rows.end(), [&](const Row& r) { return r.db == db; });
        return it == rows.end() ? nullptr : &*it;
    }
    I count(I item) const {
        I n = 0;
        for (const auto& r : rows) if (r.item == item && r.slot < 0) n += r.count;
        return n;
    }
};
std::string kv(std::string_view key, I value) { return std::string(key) + "=" + std::to_string(value); }

struct Judge {
    const Before before;
    const ktmcore::session::World& world;
    const Bag bag;
    const int faction_now;
    I role(int tag) const { return world.character.role.number(tag); }
    // MoneyType: 0 bạc khóa (thẻ 41), 1 bạc thường (thẻ 7).
    std::optional<I> wallet() const {
        const auto type = before.number("money-type");
        if (!type || (*type != 0 && *type != 1)) return {};
        return role(*type == 0 ? 41 : 7);
    }
    static IntentVerdict yes(std::string why) { return {Phase::confirmed, std::move(why)}; }
    static IntentVerdict no(std::string why) { return {Phase::rejected, std::move(why)}; }
    static IntentVerdict unknown(std::string why) { return {Phase::indeterminate, "reason=" + std::move(why)}; }
    static IntentVerdict missing() { return unknown("before-state-incomplete"); }
    static IntentVerdict over() { return no("ended-with-session=1"); }

    IntentVerdict moved(std::string_view key, bool free) const {
        const auto to = before.number(key);
        if (!to) return missing();
        const auto why = kv("map-now", role(12)) + ";" + kv("map-wanted", *to);
        if (role(12) == *to) return yes(why);
        return free ? no(why) : unknown("fee-may-be-paid;" + why);
    }
    IntentVerdict travel() const {
        const auto price = before.number("price");
        return price ? moved("to-map", *price == 0) : missing();
    }
    IntentVerdict gained(std::string_view key) const {
        const auto item = before.number("item"), had = before.number(key);
        if (!item || !had) return missing();
        const auto now = bag.count(*item);
        const auto why = kv("item", *item) + ";" + kv("count-before", *had) + ";" + kv("count-now", now);
        return now > *had ? yes(why) : no(why);
    }
    IntentVerdict spent_one(I had, I now, const std::string& what) const {
        const auto why = what + ";" + kv("count-before", had) + ";" + kv("count-now", now);
        if (now == had - 1) return yes(why);
        return now == had ? no(why) : unknown("count-mismatch;" + why);
    }
    IntentVerdict consumed_row() const {
        const auto db = before.number("db"), had = before.number("count-before");
        if (!db || !had || *had < 1) return missing();
        const auto* row = bag.find(*db);
        return spent_one(*had, row ? row->count : 0, kv("db", *db));
    }
    IntentVerdict used_item() const {
        const auto item = before.number("item"), had = before.number("before-count");
        if (!item || !had || *had < 1) return missing();
        return spent_one(*had, bag.count(*item), kv("item", *item));
    }
    IntentVerdict bought() const {
        const auto item = before.number("item"), had = before.number("before-count"), balance = before.number("before-balance"),
                   quantity = before.number("quantity"), cost = before.number("cost"), money = wallet();
        if (!item || !had || !balance || !quantity || !cost || !money) return missing();
        const auto now = bag.count(*item);
        const auto why = kv("item", *item) + ";" + kv("count-before", *had) + ";" + kv("count-now", now) + ";" +
                         kv("balance-before", *balance) + ";" + kv("balance-now", *money);
        if (now == *had + *quantity && *money == *balance - *cost) return yes(why);
        return now == *had && *money == *balance ? no(why) : unknown("goods-and-money-disagree;" + why);
    }
    IntentVerdict exchanged() const {
        const auto amount = before.number("amount"), silver = before.number("before-silver"), bound = before.number("before-bound"),
                   prestige = before.number("before-prestige");
        if (!amount || !silver || !bound || !prestige) return missing();
        const auto why = kv("silver-before", *silver) + ";" + kv("silver-now", role(7)) + ";" + kv("bound-before", *bound) + ";" +
                         kv("bound-now", role(41)) + ";" + kv("prestige-before", *prestige) + ";" + kv("prestige-now", role(47));
        if (role(7) >= *silver + *amount) return yes(why);
        return role(41) >= *bound && role(47) >= *prestige ? no(why) : unknown("paid-without-silver;" + why);
    }
    IntentVerdict sold() const {
        const auto db = before.number("db"), balance = before.number("before-balance"), gain = before.number("gain"), money = wallet();
        if (!db) return missing();
        if (bag.find(*db)) return no(kv("db", *db) + ";still-in-bag=1");
        if (!balance || !gain || !money) return missing();
        const auto why = kv("db", *db) + ";still-in-bag=0;" + kv("balance-before", *balance) + ";" + kv("balance-now", *money) + ";" +
                         kv("gain", *gain);
        return *money >= *balance + *gain ? yes(why) : unknown("item-gone-without-money;" + why);
    }
    IntentVerdict worn(bool equip) const {
        const auto db = before.number("db"), slot = before.number("slot");
        if (!db || !slot) return missing();
        const auto* row = bag.find(*db);
        if (!row) return unknown("item-gone;" + kv("db", *db));
        const auto why = kv("db", *db) + ";" + kv("slot-now", row->slot);
        return (equip ? row->slot == *slot : row->slot < 0) ? yes(why) : no(why);
    }
    IntentVerdict enhanced() const {
        const auto db = before.number("db"), forge = before.number("forge"), balance = before.number("before-balance"), money = wallet();
        const auto stones = before.text("stone-dbs");
        if (!db || !forge) return missing();
        const auto* row = bag.find(*db);
        if (!row) return unknown("item-gone;" + kv("db", *db));
        auto why = kv("db", *db) + ";" + kv("forge-before", *forge) + ";" + kv("forge-now", row->forge);
        if (row->forge > *forge) return yes(why);
        if (!balance || !money || !stones || stones->empty()) return missing();
        std::size_t total = 0, left = 0;
        for (auto text : split(*stones, '|')) {
            const auto stone = integer(text);
            if (!stone) return missing();
            ++total;
            left += bag.find(*stone) != nullptr;
        }
        why += ";" + kv("stones", I(total)) + ";" + kv("stones-now", I(left)) + ";" + kv("balance-before", *balance) + ";" +
               kv("balance-now", *money);
        if (row->forge == *forge && left == total && *money == *balance) return no(why);
        if (row->forge == *forge && left == 0 && *money < *balance) return no(why + ";server-enhance-failed=1");
        return unknown("stones-and-money-disagree;" + why);
    }
    IntentVerdict composed() const {
        const auto balance = before.number("before-balance"), money = wallet();
        const auto stones = before.text("stone-dbs");
        if (!balance || !money || !stones || stones->empty()) return missing();
        std::size_t total = 0, left = 0;
        for (auto text : split(*stones, '|')) {
            const auto stone = integer(text);
            if (!stone) return missing();
            ++total;
            left += bag.find(*stone) != nullptr;
        }
        const auto why = kv("stones", I(total)) + ";" + kv("stones-now", I(left)) + ";" + kv("balance-before", *balance) + ";" +
                         kv("balance-now", *money);
        if (left == 0 && *money < *balance) return yes(why);
        return left == total && *money == *balance ? no(why) : unknown("stones-and-money-disagree;" + why);
    }
    IntentVerdict crafted() const {
        const auto item = before.number("item"), had = before.number("have");
        const auto materials = before.text("materials");
        if (!item || !had) return missing();
        const auto now = bag.count(*item);
        auto why = kv("item", *item) + ";" + kv("count-before", *had) + ";" + kv("count-now", now);
        if (now > *had) return yes(why);
        if (!materials || materials->empty()) return missing();
        bool intact = now == *had;
        for (auto text : split(*materials, '|')) {
            const auto at = text.find('*');
            const auto material = integer(text.substr(0, at));
            const auto count = at == std::string_view::npos ? std::nullopt : integer(text.substr(at + 1));
            if (!material || !count) return missing();
            const auto left = bag.count(*material);
            why += ";" + kv("material-" + std::to_string(*material), left);
            intact = intact && left == *count;
        }
        return intact ? no(why) : unknown("materials-changed-without-product;" + why);
    }
    // RoleData 26: nhiệm vụ đang làm (1 DbID, 2 mã); 61: nhiệm vụ xong gần nhất theo loại (2 mã).
    bool task_in(int tag, int key, I id) const {
        for (const auto& [t, value] : world.character.role.fields)
            if (t == tag) if (const auto* rows = std::get_if<List>(&value.data))
                for (const auto& v : *rows)
                    if (const auto* row = std::get_if<Object>(&v.data); row && field(*row, key, -1) == id) return true;
        return false;
    }
    IntentVerdict accepted() const {
        const auto task = before.number("task");
        if (!task || *task <= 0) return missing();
        const bool active = task_in(26, 2, *task), done = task_in(61, 2, *task);
        const auto why = kv("task", *task) + ";" + kv("active", active) + ";" + kv("done", done);
        return active || done ? yes(why) : no(why);
    }
    IntentVerdict turned_in() const {
        const auto task = before.number("task"), db = before.number("db");
        if (!task || *task <= 0 || !db || *db <= 0) return missing();
        const bool active = task_in(26, 1, *db), done = task_in(61, 2, *task);
        const auto why = kv("task", *task) + ";" + kv("db", *db) + ";" + kv("active", active) + ";" + kv("done", done);
        if (active) return no(why);
        return done ? yes(why) : unknown("task-gone-not-done;" + why);
    }
    IntentVerdict army_left() const {
        const auto task = before.number("task");
        if (!task || *task <= 0) return missing();
        const bool active = task_in(26, 2, *task);
        const auto why = kv("task", *task) + ";" + kv("active", active);
        return active ? no(why) : yes(why);
    }
    IntentVerdict joined() const {
        const auto faction = before.number("faction");
        if (!faction || *faction <= 0) return missing();
        const auto why = kv("faction-wanted", *faction) + ";" + kv("faction-now", faction_now);
        if (faction_now == *faction) return yes(why);
        return faction_now == 0 ? no(why) : unknown("other-faction;" + why);
    }
    IntentVerdict revived() const {
        const auto why = kv("hp-now", role(16));
        return role(16) > 0 ? yes(why) : no(why);
    }
};
// Hết hiệu lực cùng phiên cũ, không động tới tài sản: đi bộ, đòn đánh, hội thoại, cộng điểm (hỏi lại trước mỗi lần), tổ đội.
constexpr std::array ended_with_session{
    std::string_view{"b1.move"}, std::string_view{"b1.combat.cast"}, std::string_view{"b1.recover.sit"},
    std::string_view{"economy.npc-open"}, std::string_view{"economy.shop-open"}, std::string_view{"economy.shop-select"},
    std::string_view{"main.quest.open"}, std::string_view{"main.quest.offer"}, std::string_view{"main.quest.turnin"},
    std::string_view{"main.quest.shop-open"}, std::string_view{"main.quest.shop-select"}, std::string_view{"army.talk"},
    std::string_view{"army.accept"}, std::string_view{"pirate.talk"}, std::string_view{"pirate.accept"},
    std::string_view{"firm.talk"}, std::string_view{"firm.accept"},
    std::string_view{"dojo.choose"}, std::string_view{"dojo.go"}, std::string_view{"dojo.join"}, std::string_view{"dojo.map"}, std::string_view{"dojo.revive"},
    std::string_view{"xoyo.talk"}, std::string_view{"xoyo.enter"}, std::string_view{"xoyo.map"},
    std::string_view{"mi_jing.talk"}, std::string_view{"mi_jing.choose"}, std::string_view{"mi_jing.map"}, std::string_view{"mi_jing.revive"},
    std::string_view{"bai_hu_tang.talk"}, std::string_view{"bai_hu_tang.choose"}, std::string_view{"bai_hu_tang.map"}, std::string_view{"bai_hu_tang.revive"},
    std::string_view{"you_long.talk"}, std::string_view{"you_long.fight"}, std::string_view{"you_long.award"}, std::string_view{"you_long.map"},
    std::string_view{"build.potential"}, std::string_view{"build.skills"},
    std::string_view{"duel.cast"}, std::string_view{"song_jin.talk"}, std::string_view{"song_jin.enter"},
    std::string_view{"song_jin.leave"}, std::string_view{"song_jin.map"},
    std::string_view{"faction_battle.talk"}, std::string_view{"faction_battle.enter"}, std::string_view{"faction_battle.map"},
    std::string_view{"lantern.talk"}, std::string_view{"lantern.answer"},
    std::string_view{"emperor_tomb.talk"}, std::string_view{"emperor_tomb.choose"}, std::string_view{"emperor_tomb.map"}, std::string_view{"emperor_tomb.revive"},
    std::string_view{"family_fuben.talk"}, std::string_view{"family_fuben.choose"}, std::string_view{"family_fuben.map"}, std::string_view{"family_fuben.revive"},
    std::string_view{"military_camp.talk"}, std::string_view{"military_camp.choose"}, std::string_view{"military_camp.map"}, std::string_view{"military_camp.revive"}, std::string_view{"military_camp.open"},
    std::string_view{"guild_war.talk"}, std::string_view{"guild_war.choose"},
    std::string_view{"b6.party"}, std::string_view{"b6.clan"}, std::string_view{"mount.toggle"},
    std::string_view{"mail.claim"},     // thư: server nhớ thư đã nhận, phiên mới hỏi lại danh sách
    std::string_view{"gift.claim"}};   // quà: server nhớ mốc đã nhận, phiên mới hỏi lại trang trước khi nhận
} // namespace

IntentVerdict judge(const contracts::OpenIntent& intent, const ktmcore::session::World& world, int faction) {
    const Judge j{Before(intent.before_state), world, Bag(world), faction};
    if (j.role(12) <= 0) return Judge::unknown("role-not-loaded");
    const std::string_view op = intent.request.capability_id;
    if (std::find(ended_with_session.begin(), ended_with_session.end(), op) != ended_with_session.end()) return Judge::over();
    if (op == "b1.move.portal") return j.moved("destination", true);
    if (op == "movement.travel") return j.travel();
    if (op == "b1.revive.town") return j.revived();
    if (op == "b1.loot.take") return j.gained("item-count-before");
    if (op == "loot.gather") return j.gained("have");
    if (op == "b4.food.use" || op == "b1.potion.use") return j.consumed_row();
    if (op == "main.quest.use-item" || op == "economy.drink" || op == "economy.open" || op == "economy.reward") return j.used_item();
    if (op == "economy.buy") return j.bought();
    if (op == "economy.sell") return j.sold();
    if (op == "economy.exchange") return j.exchanged();
    if (op == "economy.equip" || op == "economy.unequip") return j.worn(op == "economy.equip");
    if (op == "economy.enhance") return j.enhanced();
    if (op == "economy.compose") return j.composed();
    if (op == "economy.craft") return j.crafted();
    if (op == "main.quest.accept") return j.accepted();
    if (op == "main.quest.complete" || op == "main.quest.answer") return j.turned_in();
    if (op == "army.turnin" || op == "army.cancel" || op == "pirate.turnin" || op == "pirate.cancel" || op == "firm.turnin" || op == "firm.cancel") return j.army_left();
    if (op == "build.join_faction") return j.joined();
    // Xin về hòa bình (KiemTheMobile#390): chế độ PK server báo (thẻ 10, gói 151).
    if (op == "duel.peace") {
        const auto why = "pk-mode=" + std::to_string(j.role(10));
        return j.role(10) == 0 ? Judge::yes(why) : Judge::no(why);
    }
    if (op == "song_jin.revive" || op == "faction_battle.revive") return j.revived();
    return Judge::unknown("unknown-operation");
}

IntentVerdict judge_live(const contracts::OpenIntent& intent, const ktmcore::session::World& world, int faction) {
    const std::string_view op = intent.request.capability_id;
    if (world.character.role.number(12) <= 0) return Judge::unknown("role-not-loaded");
    // Hết giờ mà không đủ bằng chứng server đã làm thì đóng rejected kèm outcome=unknown (không bao giờ ghi là đã làm),
    // vì ý định treo chặn mọi việc sau. Mỗi loại nêu cái giá khi kết quả tới muộn hơn cả hạn chờ.
    auto settle = [&](std::string_view late) {
        auto verdict = judge(intent, world, faction);
        if (verdict.phase != Phase::indeterminate) return verdict;
        return Judge::no("outcome=unknown;late=" + std::string(late) + ";" + verdict.evidence);
    };
    // Túi đồ nói đúng món đó đang ở đâu. Tới muộn: Outfitter xem lại túi trước khi gửi nên không gửi lại món đã xong; gói gửi
    // trùng thì server không còn món ở chỗ cũ để làm lần hai. Cường hóa, ghép hết giờ thì tắt tới phiên sau.
    if (op == "economy.equip" || op == "economy.unequip" || op == "economy.sell" || op == "economy.enhance" ||
        op == "economy.compose") return settle("bag-reread");
    // Ăn, uống bình (KiemTheMobile#283): đúng món đó còn bao nhiêu. Tới muộn: Survival chưa dùng món nào nữa tới khi server
    // đi qua lệnh này (survival/server_passed.hpp), nên không tốn thêm món.
    if (op == "b4.food.use" || op == "b1.potion.use") return settle("blocks-reuse");
    // Vật phẩm nhiệm vụ: tới muộn thì tiến độ nhiệm vụ (139) tăng và quest không dùng nữa.
    if (op == "main.quest.use-item") return settle("quest-progress-stops-reuse");
    // Mua: Buyer đếm lại túi trước mỗi lần mua. Tới muộn: dư nhiều nhất một lượt mua, trong trần buy_max_spend.
    if (op == "economy.buy") return settle("one-more-batch");
    // Đổi bạc: Outfitter không đổi nữa trong phiên và chỉ đổi khi bạc thường còn thiếu. Tới muộn: có thêm bạc thường, không mất gì.
    if (op == "economy.exchange") return settle("silver-reread");
    // Chế: Crafter lập lại kế hoạch từ túi trước mỗi lần chế. Tới muộn: dư nhiều nhất một lượt chế.
    if (op == "economy.craft") return settle("one-more-batch");
    // Uống bình tinh lực, hoạt lực, mở rương: Crafter đếm lại túi trước mỗi lần dùng. Tới muộn: dùng thêm nhiều nhất một món.
    if (op == "economy.drink" || op == "economy.open" || op == "economy.reward") return settle("one-more-item");
    // Nhặt: Looter bỏ qua món rơi đó; tới muộn thì chỉ có thêm món trong túi.
    if (op == "b1.loot.take") return settle("item-in-bag");
    // Nhận, trả nhiệm vụ: danh sách nhiệm vụ của server. Tới muộn thì danh sách đổi, quest đọc lại trước mỗi bước; server không
    // nhận hay trả hai lần.
    if (op == "main.quest.accept" || op == "main.quest.complete" || op == "main.quest.answer") return settle("quest-list-reread");
    // Hồi sinh: máu server báo. Tới muộn: server bỏ lệnh hồi sinh khi đã sống (KT_TCPHandler_Revive.cs:88).
    if (op == "b1.revive.town") return settle("revive-ignored-when-alive");
    // Hội thoại, cửa hàng mở muộn, ngồi: không động tới tài sản. Bước sau chỉ nhận trả lời mới của đúng NPC nó vừa bấm.
    for (std::string_view free : {"economy.npc-open", "economy.shop-open", "economy.shop-select", "main.quest.open", "main.quest.offer",
                                  "main.quest.turnin", "b1.recover.sit"})
        if (op == free) return Judge::no("timed-out-no-asset=1");
    // Lên, xuống ngựa: thẻ 54 nói đang cưỡi hay không. Tới muộn thì thẻ 54 đổi theo, Rider đọc lại trước mỗi lần gửi.
    if (op == "mount.toggle") {
        const auto want = Before(intent.before_state).number("want");
        const bool riding = mount::riding(world);
        const auto why = "riding=" + std::to_string(riding);
        return want && (*want != 0) == riding ? Judge::yes(why) : Judge::no(why);
    }
    // Nhận quà: tới muộn thì server ghi mốc đã nhận, lần hỏi trang sau thấy; không gửi lại mốc cũ.
    if (op == "gift.claim" || op == "mail.claim") return Judge::no("timed-out-page-reread=1");
    // Builder không cộng nữa ở cấp này; lên cấp thì hỏi lại điểm còn (50001), hoặc tính từ cấp kỹ năng server vừa gửi (45000).
    if (op == "build.potential" || op == "build.skills") return Judge::no("timed-out-asks-server-before-next=1");
    // Trong trận (KiemTheMobile#390): không động tới tài sản, bước sau xem lại trạng thái server trước khi gửi.
    if (op == "duel.cast" || op == "song_jin.talk" || op == "song_jin.enter" || op == "song_jin.leave" || op == "song_jin.map" ||
        op == "faction_battle.talk" || op == "faction_battle.enter" || op == "faction_battle.map")
        return Judge::no("timed-out-no-asset=1");
    if (op == "duel.peace" || op == "song_jin.revive" || op == "faction_battle.revive") return judge(intent, world, faction);
    // Còn lại: con tự đóng trong cùng nhịp (đi, qua cổng, Xa Phu, đòn đánh, hái, quân doanh, vào phái, tổ đội, gia tộc).
    return Judge::unknown("session-alive");
}
} // namespace ktmbot::gameplay
