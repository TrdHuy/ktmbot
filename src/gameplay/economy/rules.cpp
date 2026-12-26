// Quy tắc thuần của contract B4 (contract/economy.hpp). Mỗi hàm chép đúng công thức server ở cây KiemThe/ (server
// Linux chỉ biên dịch cây này); dòng code được dẫn ở contract. Không gửi gói, không đọc trạng thái nhân vật.
#include "contract/economy.hpp"
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <functional>
#include <tuple>

namespace ktmbot::gameplay::economy {
namespace c = ktmbot::contracts;
namespace {
bool is_equip(const c::ItemDef& i) { return i.genre >= 1 && i.genre <= 4; }   // ItemManager.KD_ISEQUIP

// equip_value với bảng đã lấy sẵn (equip_values() trả bản sao, tránh chép lại cho mỗi món).
std::int64_t value_of(const c::EquipValueTable& t, const c::ItemDef& item, int forge) {
    if (!is_equip(item) || item.detail > 11) return item.value;   // CanEquipBeEnhance: DetailType <= 11
    auto rate = [](const std::map<int, int>& m, int k) { auto it = m.find(k); return it == m.end() ? 0.0 : double(it->second); };
    double total = double(item.value);
    std::vector<std::optional<double>> magic(item.magic.size());
    for (std::size_t k = 0; k < item.magic.size(); ++k) {
        const auto pos = t.magic_position_rate.find(int(k) + 1);
        const double r = pos == t.magic_position_rate.end() ? 1.0 : double(pos->second) / 100;
        const auto mv = t.magic_value.find({item.magic[k].name, item.magic[k].level});
        if (mv == t.magic_value.end()) continue;
        magic[k] = std::floor(r * double(mv->second));
        total += *magic[k];
    }
    for (std::size_t i = 0; i < item.magic.size(); ++i)
        for (std::size_t j = 0; j < item.magic.size(); ++j) {
            if (!magic[i] || !magic[j]) continue;
            const auto source = t.combine_source.find(item.magic[i].name);
            const auto target = t.combine_target.find(item.magic[j].name);
            if (source == t.combine_source.end() || target == t.combine_target.end() || source->second < 0 ||
                std::size_t(source->second) >= target->second.size()) continue;
            double n = std::sqrt(target->second[std::size_t(source->second)]) / 10;
            n = (n - 1) * item.magic[i].level * item.magic[j].level / 400;
            total += std::floor((*magic[i] + *magic[j]) * n);
        }
    const double level_rate = rate(t.level_rate, item.level), type_rate = rate(t.type_rate, item.detail);
    double enhance = 0;
    for (int f = 0; f <= forge; ++f) if (auto it = t.enhance_value.find(f); it != t.enhance_value.end()) enhance += double(it->second);
    total = std::floor(total / 100 * level_rate);
    total = std::floor(total / 100 * type_rate);
    total += std::floor(enhance / 100 * type_rate);
    return std::int64_t(total);
}
bool currency_allowed(const std::string& currency, bool allow_silver) {
    return currency == "bound_silver" || (allow_silver && currency == "silver");
}
constexpr int kWeapon = 3;   // KE_EQUIP_POSITION.emEQUIPPOS_WEAPON
constexpr int kHorseDetail = 12;   // KE_ITEM_EQUIP_DETAILTYPE.equip_horse
std::int64_t unit_price(const c::ShopOffer& o) { return std::int64_t(o.price) - std::int64_t(o.price) * o.discount / 100; }
// gear_score với bảng đã lấy sẵn.
GearScore score_of(const c::EquipValueTable& t, const c::ItemDef& def, const Gear& g) {
    // Mã bài: so theo tốc cưỡi (contract thú cưỡi), không theo bậc của mẫu.
    if (is_equip(def) && def.detail == kHorseDetail) return {def.ride_speed, value_of(t, def, g.forge), basic_total(def, g.rolled)};
    return {def.level, value_of(t, def, g.forge), basic_total(def, g.rolled)};
}
// Vị trí -> điểm cao nhất của món đang mặc (vũ khí chỉ khi weapon_fits).
std::map<int, GearScore> worn_scores(const c::GameData& data, const c::EquipValueTable& t, const std::set<int>& cats,
                                     const std::vector<Gear>& owned) {
    std::map<int, GearScore> out;
    for (const auto& g : owned) {
        if (g.slot < 0) continue;
        const auto* d = data.item(g.item);
        if (!d || (g.slot == kWeapon && !weapon_fits(d, cats))) continue;
        const auto s = score_of(t, *d, g);
        auto it = out.find(g.slot);
        if (it == out.end() || s > it->second) out[g.slot] = s;
    }
    return out;
}
// Món đồ tặng phái hoặc đồ thưởng: khóa và có thuộc tính xanh/ẩn.
bool gift(const c::ItemDef& d, const Gear& g) { return g.bound && !d.magic.empty(); }
} // namespace

bool can_wear(const c::ItemDef& item, const Wearer& who) {
    if (!is_equip(item)) return false;
    for (const auto& r : item.requirements) {
        if (r.kind == 1 && who.route != r.value) return false;
        if (r.kind == 5 && who.level < r.value) return false;
        if (r.kind == 6 && who.faction != r.value) return false;
        if (r.kind == 7 && who.series != r.value) return false;
        if (r.kind == 8 && who.sex != r.value) return false;
    }
    return true;
}

int equip_slot(const c::ItemDef& item) {
    // ItemManager.g_anEquipPos: chỉ số DetailType 0..18 -> KE_EQUIP_POSITION (HEAD 0, BODY 1, BELT 2, WEAPON 3, FOOT 4,
    // CUFF 5, AMULET 6, RING 7, NECKLACE 8, PENDANT 9, HORSE 10, MASK 11, BOOK 12, ZHEN 13, SIGNET 14, MANTLE 15, CHOP 16).
    static constexpr int pos[] = {-1, 3, 3, 1, 7, 8, 6, 4, 2, 0, 5, 9, 10, 11, 12, 13, 14, 15, 16};
    if (!is_equip(item) || item.detail < 0 || item.detail >= int(std::size(pos))) return -1;
    return pos[item.detail];
}

std::int64_t equip_value(const c::GameData& data, int item, int forge) {
    const auto* def = data.item(item);
    if (!def) return 0;
    if (!is_equip(*def) || def->detail > 11) return def->value;
    return value_of(data.equip_values(), *def, forge);
}

std::set<int> route_weapon_categories(const c::GameData& data, const c::FactionRoute& route) {
    std::set<int> out;
    for (int id : route.skills)
        if (const auto* s = data.skill(id); s && s->damage && s->target_enemy && s->type != 3 && s->weapon_limit != 0)
            out.insert(s->weapon_limit);
    return out;
}

bool weapon_fits(const c::ItemDef* weapon, const std::set<int>& categories) {
    if (categories.empty()) return true;
    if (!weapon) return categories.contains(11);   // emKEQUIP_WEAPON_CATEGORY_HAND: tay không
    return categories.contains(weapon->category);
}

std::vector<int> rolled_basic(std::string_view props) {
    // Base64 chuẩn (Convert.FromBase64String): bỏ khoảng trắng, '=' ở cuối.
    std::string bytes;
    unsigned buffer = 0;
    int bits = 0;
    for (char ch : props) {
        int v;
        if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
        else if (ch == '+') v = 62;
        else if (ch == '/') v = 63;
        else if (ch == '=') break;
        else if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') continue;
        else return {};
        buffer = (buffer << 6) | unsigned(v);
        bits += 6;
        if (bits >= 8) { bits -= 8; bytes.push_back(char((buffer >> bits) & 0xFF)); }
    }
    std::size_t at = 0;
    auto varint = [&](std::uint64_t& out) {
        out = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (at >= bytes.size()) return false;
            const auto b = std::uint8_t(bytes[at++]);
            out |= std::uint64_t(b & 0x7F) << shift;
            if (!(b & 0x80)) return true;
        }
        return false;
    };
    std::vector<int> out;
    while (at < bytes.size()) {
        std::uint64_t key = 0, v = 0;
        if (!varint(key)) return {};
        const auto field = key >> 3;
        switch (key & 7) {
        case 0:
            if (!varint(v)) return {};
            if (field == 2) out.push_back(int(std::int32_t(std::uint32_t(v))));
            break;
        case 1: if (bytes.size() - at < 8) return {}; at += 8; break;
        case 5: if (bytes.size() - at < 4) return {}; at += 4; break;
        case 2: {
            if (!varint(v) || v > bytes.size() - at) return {};
            const std::size_t end = at + std::size_t(v);
            if (field == 2) {
                while (at < end) { std::uint64_t x = 0; if (!varint(x) || at > end) return {}; out.push_back(int(std::int32_t(std::uint32_t(x)))); }
            } else at = end;
            break;
        }
        default: return {};
        }
    }
    return out;
}

std::int64_t basic_total(const c::ItemDef& item, const std::vector<int>& rolled) {
    if (!is_equip(item)) return 0;
    std::int64_t total = 0;
    for (std::size_t i = 0; i < item.basic.size(); ++i)
        for (std::size_t k = 0; k < 3; ++k) {
            const int lo = item.basic[i].min[k], hi = item.basic[i].max[k];
            if (lo <= 0) continue;   // GenerateProbs: PA có Min > 0 mới có giá trị
            int d = 0;
            if (const auto at = 3 * i + k; at < rolled.size() && rolled[at] >= 0 && rolled[at] <= hi - lo) d = rolled[at];
            total += lo + d;
        }
    return total;
}

GearScore gear_score(const c::GameData& data, const Gear& gear) {
    const auto* def = data.item(gear.item);
    if (!def) return {};
    return score_of(data.equip_values(), *def, gear);
}

std::vector<std::pair<std::int64_t, int>> better_equipment(const c::GameData& data, const Wearer& who,
                                                           const std::set<int>& weapon_categories,
                                                           const std::vector<Gear>& owned) {
    const auto table = data.equip_values();
    const auto worn = worn_scores(data, table, weapon_categories, owned);
    std::map<int, std::pair<GearScore, std::int64_t>> best;   // vị trí -> (điểm, db)
    for (const auto& g : owned) {
        if (g.slot >= 0) continue;
        const auto* d = data.item(g.item);
        if (!d || !can_wear(*d, who)) continue;
        const int slot = equip_slot(*d);
        if (slot < 0 || (slot == kWeapon && !weapon_fits(d, weapon_categories))) continue;
        const auto v = score_of(table, *d, g);
        auto it = best.find(slot);
        if (it == best.end() || v > it->second.first || (v == it->second.first && g.db < it->second.second))
            best[slot] = {v, g.db};
    }
    std::vector<std::pair<std::int64_t, int>> out;
    for (const auto& [slot, pick] : best) {
        auto w = worn.find(slot);
        if (w == worn.end() || pick.first > w->second) out.emplace_back(pick.second, slot);
    }
    return out;
}

std::optional<std::int64_t> weapon_to_remove(const c::GameData& data, const Wearer& who, const std::set<int>& weapon_categories,
                                             const std::vector<Gear>& owned) {
    if (!weapon_categories.contains(11)) return std::nullopt;
    std::optional<std::int64_t> worn;
    for (const auto& g : owned) {
        const auto* d = data.item(g.item);
        if (g.slot == kWeapon && d && !weapon_fits(d, weapon_categories)) worn = g.db;
        if (g.slot < 0 && d && equip_slot(*d) == kWeapon && can_wear(*d, who) && weapon_fits(d, weapon_categories))
            return std::nullopt;
    }
    return worn;
}

bool sellable(const c::ItemDef& item, int forge, bool expires) {
    return item.detail != 16 && forge < 8 && !expires;   // KD_ISSIGNET, Forge_level >= 8, Endtime != ConstGoodsEndTime
}

std::vector<std::int64_t> surplus_equipment(const c::GameData& data, const Wearer& who,
                                            const std::vector<Gear>& owned, const std::set<int>& keep) {
    const auto table = data.equip_values();
    std::map<int, GearScore> worn;
    for (const auto& g : owned)
        if (g.slot >= 0) if (const auto* d = data.item(g.item)) {
            const auto s = score_of(table, *d, g);
            if (auto it = worn.find(g.slot); it == worn.end() || s > it->second) worn[g.slot] = s;
        }
    Wearer any_level = who;
    any_level.level = INT_MAX;
    std::vector<std::int64_t> out;
    for (const auto& g : owned) {
        if (g.slot >= 0 || keep.contains(g.item)) continue;
        const auto* d = data.item(g.item);
        if (!d || !is_equip(*d) || !sellable(*d, g.forge, false) || gift(*d, g)) continue;
        const int slot = equip_slot(*d);
        if (slot == slot_by_name("horse")) continue;   // Mã bài không bao giờ thừa: con đang mặc có thể hết hạn rồi mất
        const bool never = !can_wear(*d, any_level);
        const auto w = worn.find(slot);
        if (never || (w != worn.end() && score_of(table, *d, g) < w->second)) out.push_back(g.db);
    }
    return out;
}

int slot_by_name(std::string_view name) {
    for (int slot = 0; slot <= 10; ++slot) if (slot_name(slot) == name) return slot;
    return -1;
}

std::string_view slot_name(int slot) {
    // KE_EQUIP_POSITION (Entities/Enumeration.cs:474-566), chỉ các vị trí cửa hàng có bán.
    static constexpr std::string_view names[] = {"head", "body", "belt", "weapon", "foot", "cuff", "amulet", "ring",
                                                 "necklace", "pendant", "horse"};
    return slot >= 0 && slot < int(std::size(names)) ? names[slot] : std::string_view{};
}

std::optional<GearPurchase> cheapest_mount(const c::GameData& data, const Wearer& who, const std::vector<Gear>& owned,
                                           const GearShopping& shopping) {
    const int slot = slot_by_name("horse");
    for (const auto& g : owned)
        if (const auto* d = data.item(g.item); d && equip_slot(*d) == slot && (g.slot >= 0 || can_wear(*d, who))) return std::nullopt;
    const auto table = data.equip_values();
    std::optional<GearPurchase> best;
    std::tuple<std::int64_t, GearScore, int, int, int, int, int> best_key{};
    for (const auto& d : data.items()) {
        if (equip_slot(d) != slot || !can_wear(d, who)) continue;
        const auto score = score_of(table, d, Gear{0, d.id, 0, -1});
        for (const auto& o : data.offers(d.id)) {
            const auto hops = shopping.map_hops.find(o.map);
            const auto price = unit_price(o);
            if (o.item != d.id || !currency_allowed(o.currency, shopping.allow_silver) || o.repute != -1 ||
                !offer_open(o, who.faction, {}) || hops == shopping.map_hops.end() || price > shopping.max_spend) continue;
            // Ngựa nhanh hơn trước nên đảo dấu điểm (chỉ level, là ride_speed, khác nhau giữa các con ngựa cùng giá).
            const auto key = std::make_tuple(price, GearScore{-score.level, -score.value, -score.basic}, hops->second, o.map, o.npc,
                                             o.shop, o.offer);
            if (!best || key < best_key) { best = GearPurchase{o, slot, score}; best_key = key; }
        }
    }
    return best;
}

int exchange_units(std::int64_t short_silver, std::int64_t spare_bound, std::int64_t prestige, std::int64_t prestige_keep) {
    if (short_silver <= 0) return 0;
    const auto units = (short_silver + kExchangeUnit - 1) / kExchangeUnit;
    if (units > kExchangeMaxUnits || units * kExchangeUnit > spare_bound || prestige - units < prestige_keep) return 0;
    return int(units);
}

// Món nên mua cho từng vị trí theo shopping.slots; first_only thì dừng ở vị trí đầu tiên có món (gear_to_buy).
static std::vector<GearPurchase> pick_gear(const c::GameData& data, const Wearer& who, const std::set<int>& weapon_categories,
                                           const std::vector<Gear>& owned, const GearShopping& shopping, bool first_only) {
    std::vector<GearPurchase> out;
    if (shopping.slots.empty()) return out;
    const auto table = data.equip_values();
    auto have = worn_scores(data, table, weapon_categories, owned);
    for (const auto& g : owned) {
        if (g.slot >= 0) continue;
        const auto* d = data.item(g.item);
        if (!d || !can_wear(*d, who)) continue;
        const int slot = equip_slot(*d);
        if (slot < 0 || (slot == kWeapon && !weapon_fits(d, weapon_categories))) continue;
        const auto s = score_of(table, *d, g);
        if (auto it = have.find(slot); it == have.end() || s > it->second) have[slot] = s;
    }
    std::set<int> wanted(shopping.slots.begin(), shopping.slots.end());
    // Bước empty_slot chỉ vị trí trống, upgrade chỉ vị trí đã có món (contract trang-bi-theo-cap, thứ tự bước).
    const bool repute = shopping.need == GearShopping::Need::repute;
    if (shopping.need == GearShopping::Need::empty_slot || shopping.need == GearShopping::Need::upgrade)
        std::erase_if(wanted, [&](int slot) { return have.contains(slot) == (shopping.need == GearShopping::Need::empty_slot); });
    if (wanted.empty()) return out;
    std::map<int, std::vector<std::pair<const c::ItemDef*, GearScore>>> candidates;   // vị trí -> ứng viên
    for (const auto& d : data.items()) {
        const int slot = equip_slot(d);
        if (!wanted.contains(slot) || !can_wear(d, who) || (slot == kWeapon && !weapon_fits(&d, weapon_categories))) continue;
        const auto s = score_of(table, d, Gear{0, d.id, 0, -1});
        if (auto it = have.find(slot); it != have.end() && !(s > it->second)) continue;
        candidates[slot].push_back({data.item(d.id), s});
    }
    for (int slot : shopping.slots) {
        if (!wanted.contains(slot)) continue;
        std::optional<GearPurchase> best;
        std::tuple<std::size_t, int, std::int64_t, int, int, int, int, int> best_key{};
        for (const auto& [def, score] : candidates[slot]) {
            if (!def) continue;
            for (const auto& o : data.offers(def->id)) {
                if (o.item != def->id || !currency_allowed(o.currency, shopping.allow_silver)) continue;
                // Contract do-danh-vong: món cần danh vọng chỉ ở bước repute; cửa hàng của phái bot thì mọi bước.
                if (repute != (o.repute != -1)) continue;
                if (!offer_open(o, who.faction, repute ? shopping.repute : std::map<int, int>{})) continue;
                std::size_t kind = 0;
                if (repute && !shopping.repute_kinds.empty()) {
                    const auto it = std::find(shopping.repute_kinds.begin(), shopping.repute_kinds.end(), o.repute);
                    if (it == shopping.repute_kinds.end()) continue;
                    kind = std::size_t(it - shopping.repute_kinds.begin());
                }
                const auto hops = shopping.map_hops.find(o.map);
                if (hops == shopping.map_hops.end()) continue;
                const auto price = unit_price(o);
                const auto money = shopping.money.find(o.currency);
                const std::int64_t balance = money == shopping.money.end() ? 0 : money->second;
                if (price > shopping.max_spend || price + shopping.reserve > balance) continue;
                const auto key = std::make_tuple(kind, hops->second, price, o.currency == "bound_silver" ? 0 : 1, o.map,
                                                 o.npc, o.shop, o.offer);
                if (!best || score > best->score || (score == best->score && key < best_key)) {
                    best = GearPurchase{o, slot, score};
                    best_key = key;
                }
            }
        }
        if (best) out.push_back(*best);
        if (best && first_only) break;
    }
    return out;
}

std::optional<GearPurchase> gear_to_buy(const c::GameData& data, const Wearer& who, const std::set<int>& weapon_categories,
                                        const std::vector<Gear>& owned, const GearShopping& shopping) {
    const auto list = pick_gear(data, who, weapon_categories, owned, shopping, true);
    return list.empty() ? std::nullopt : std::optional(list.front());
}

std::vector<GearPurchase> gear_wishlist(const c::GameData& data, const Wearer& who, const std::set<int>& weapon_categories,
                                        const std::vector<Gear>& owned, const GearShopping& shopping) {
    return pick_gear(data, who, weapon_categories, owned, shopping, false);
}

// ----- Đồ danh vọng (contract do-danh-vong) -----

std::map<int, int> repute_levels(const ktmcore::session::World& world) {
    namespace s = ktmcore::serialization;
    std::map<int, int> out;
    for (const auto& [tag, value] : world.character.role.fields) {
        if (tag != 59) continue;
        const auto* list = std::get_if<s::List>(&value.data);
        if (!list) continue;
        for (const auto& v : *list) {
            const auto* row = std::get_if<s::Object>(&v.data);
            if (!row) continue;
            std::optional<std::int64_t> id, level;
            for (const auto& [k, x] : *row)
                if (const auto* n = std::get_if<std::int64_t>(&x.data)) {
                    if (k == 1) id = *n;
                    else if (k == 2) level = *n;
                }
            if (id && level && *id > 0 && *id <= INT_MAX && *level >= 0 && *level <= INT_MAX) out[int(*id)] = int(*level);
        }
    }
    return out;
}

bool offer_open(const c::ShopOffer& o, int faction, const std::map<int, int>& repute) {
    if (o.other_limits || o.barter_item != 0) return false;
    if (o.restricted && o.repute == -1 && o.faction == 0) return false;   // restricted không rõ lý do: như other_limits
    if (o.faction != 0 && o.faction != faction) return false;
    if (o.repute == -1) return true;
    const auto it = repute.find(o.repute);
    return it != repute.end() && it->second >= o.repute_level;
}

std::vector<int> repute_kinds(const std::vector<std::string>& names) {
    std::vector<int> out;
    for (const auto& name : names) {
        int v = 0;
        const auto* end = name.data() + name.size();
        const auto [p, ec] = std::from_chars(name.data(), end, v);
        if (name.empty() || ec != std::errc{} || p != end || v <= 0) continue;
        if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    }
    return out;
}

int max_forge(const c::ItemDef& item) {
    if (!is_equip(item) || item.detail < 1 || item.detail > 11) return 0;
    if (item.level <= 3) return 4;
    if (item.level <= 6) return 8;
    if (item.level <= 8) return 12;
    if (item.level <= 9) return 14;
    return item.artifact ? 16 : 14;
}

bool is_crystal(const c::ItemDef& item) {
    return item.genre == 18 && item.detail == 1 && (item.particular == 1 || item.particular == 114);
}

std::optional<EnhanceQuote> enhance_quote(const c::GameData& data, int item, int forge, const std::vector<int>& crystals) {
    const auto* def = data.item(item);
    if (!def || forge < 0 || forge >= max_forge(*def)) return std::nullopt;
    std::int64_t all = 0;
    for (int id : crystals) {
        const auto* x = data.item(id);
        if (!x || !is_crystal(*x)) return std::nullopt;
        all += x->value;
    }
    const auto table = data.equip_values();
    const auto need_it = table.enhance_value.find(forge + 1);
    const std::int64_t need = need_it == table.enhance_value.end() ? 0 : need_it->second;
    int type_rate = 100;   // GetEnhItem: thiếu dòng thì 100
    if (auto it = table.type_rate.find(def->detail); it != table.type_rate.end()) type_rate = it->second;
    type_rate = type_rate / 100;   // "Chia 100 cho cẩn thận": chia nguyên như server
    double cost = double(type_rate) * double(need);
    const auto money = std::int64_t(cost * 0.1);
    cost -= double(money);
    if (cost <= 0) return std::nullopt;
    const double prob = std::floor(double(all) / cost * 100);
    EnhanceQuote q;
    q.money = money;
    q.true_prob = prob > INT_MAX ? INT_MAX : int(prob);
    q.prob = std::min(q.true_prob, 100);
    return q;
}

CraftPlan plan_craft(const c::GameData& data, int item, int count, const std::map<int, int>& skill_levels,
                     const std::map<int, std::int64_t>& bag, bool allow_cost) {
    const auto recipes = data.recipes();
    auto level_of = [&](int skill) { auto it = skill_levels.find(skill); return it == skill_levels.end() ? 1 : it->second; };
    auto pick = [&](int wanted, const std::set<int>& planning) -> const c::RecipeDef* {
        const c::RecipeDef* best = nullptr;
        int best_rate = -1;
        for (const auto& r : recipes) {
            int rate = -1;
            for (const auto& p : r.products) if (p.item == wanted) rate = std::max(rate, p.rate);
            if (rate < 0 || r.skill_level > level_of(r.skill) || (r.cost != 0 && !allow_cost)) continue;
            if (std::any_of(r.materials.begin(), r.materials.end(), [&](const c::ItemCount& m) { return m.item == wanted || planning.contains(m.item); }))
                continue;
            if (rate > best_rate || (rate == best_rate && best && r.id < best->id)) { best = &r; best_rate = rate; }
        }
        return best;
    };
    CraftPlan plan;
    auto stock = bag;
    // Đưa túi tới need món wanted. false khi không có công thức (để người gọi xếp vào missing).
    std::function<bool(int, std::int64_t, std::set<int>, int)> reach = [&](int wanted, std::int64_t need,
                                                                         std::set<int> planning, int depth) {
        const std::int64_t have = stock[wanted];
        if (have >= need) return true;
        const auto* r = depth < 4 ? pick(wanted, planning) : nullptr;
        if (!r) return false;
        planning.insert(wanted);
        const std::int64_t times = need - have;
        for (const auto& m : r->materials) {
            const std::int64_t total = times * m.count;
            if (stock[m.item] >= total) continue;
            if (!reach(m.item, total, planning, depth + 1)) {
                const std::int64_t lack = total - stock[m.item];
                auto it = std::find_if(plan.missing.begin(), plan.missing.end(), [&](const c::ItemCount& x) { return x.item == m.item; });
                if (it == plan.missing.end()) plan.missing.push_back({m.item, lack});
                else it->count += lack;
                stock[m.item] = total;   // coi như đã mua, để lập tiếp phần còn lại
            }
        }
        for (const auto& m : r->materials) stock[m.item] -= times * m.count;
        stock[wanted] += times;
        plan.steps.push_back({r->id, int(std::min<std::int64_t>(times, INT_MAX))});
        return true;
    };
    const bool found = reach(item, count, {}, 0);
    plan.feasible = found && plan.missing.empty();
    if (!plan.feasible) plan.steps.clear();
    return plan;
}

std::optional<c::ShopOffer> cheapest_offer(const c::GameData& data, int item, bool allow_silver) {
    std::optional<c::ShopOffer> best;
    auto unit = [](const c::ShopOffer& o) { return std::int64_t(o.price) - std::int64_t(o.price) * o.discount / 100; };
    auto key = [&](const c::ShopOffer& o) {
        return std::make_tuple(unit(o), o.currency == "bound_silver" ? 0 : 1, o.map, o.npc, o.shop, o.offer);
    };
    for (const auto& o : data.offers(item)) {
        if (o.restricted || o.barter_item != 0 || o.item != item || !currency_allowed(o.currency, allow_silver)) continue;
        if (!best || key(o) < key(*best)) best = o;
    }
    return best;
}
// ----- Thứ tự bước, dịp mua, luật tiền (contract trang-bi-theo-cap) -----

namespace {
constexpr std::pair<GearStep, std::string_view> kSteps[] = {
    {GearStep::weapon, "weapon"}, {GearStep::bag, "bag"}, {GearStep::empty_slot, "empty_slot"},
    {GearStep::upgrade, "upgrade"}, {GearStep::repute, "repute"}, {GearStep::enhance, "enhance"}};
constexpr std::pair<GearOccasion, std::string_view> kOccasions[] = {
    {GearOccasion::login, "login"}, {GearOccasion::level_up, "level_up"}, {GearOccasion::faction_join, "faction_join"},
    {GearOccasion::weak, "weak"}, {GearOccasion::town, "town"}};
} // namespace

std::optional<GearStep> gear_step_by_name(std::string_view name) {
    for (const auto& [step, text] : kSteps) if (text == name) return step;
    return std::nullopt;
}
std::string_view gear_step_name(GearStep step) {
    for (const auto& [s, text] : kSteps) if (s == step) return text;
    return {};
}
std::vector<GearStep> gear_steps(const std::vector<std::string>& order) {
    std::vector<GearStep> out;
    auto add = [&](GearStep s) { if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s); };
    for (const auto& name : order) if (auto s = gear_step_by_name(name)) add(*s);
    for (const auto& [step, text] : kSteps) add(step);
    return out;
}
std::optional<GearOccasion> gear_occasion_by_name(std::string_view name) {
    for (const auto& [o, text] : kOccasions) if (text == name) return o;
    return std::nullopt;
}
bool bot_weak(const std::vector<std::uint64_t>& deaths, std::uint64_t now_ms, std::uint64_t fight_ms, const WeakRule& rule) {
    if (rule.kill_ms > 0 && fight_ms >= rule.kill_ms) return true;
    if (rule.deaths_needed <= 0) return false;
    int n = 0;
    for (auto t : deaths) if (t <= now_ms && now_ms - t < rule.window_ms) ++n;
    return n >= rule.deaths_needed;
}
std::int64_t spare_money(std::int64_t balance, std::int64_t reserve, std::int64_t waiting, bool supplies_short) {
    if (supplies_short) return 0;
    return std::max<std::int64_t>(0, balance - reserve - waiting);
}
} // namespace ktmbot::gameplay::economy
