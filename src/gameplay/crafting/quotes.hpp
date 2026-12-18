#pragma once

#include "../economy/transactions.hpp"
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ktmbot::gameplay::crafting {
using economy::Action;
using economy::Quote;
using inventory::Assets;

// These are projections of GameServer's REAL LifeSkill.xml and per-session
// shop/forge offers. The runtime loader must supply the actual config SHA.
// No local roll of probability, production, or currency is permitted.
struct Material { std::int64_t item_id=0, quantity=0; bool unbound_only=false; };
struct Recipe {
    std::int64_t id=0, profession=0, required_level=0, output_template=0;
    std::int64_t energy_id=-1, energy_cost=0;
    std::vector<Material> materials;
    std::string config_sha;
    bool runtime_config_verified=false;
};
struct ProfessionState {
    std::int64_t profession=0, level=0;
    bool server_observed=false;
};
[[nodiscard]] inline std::optional<Quote> plan_recipe(const Recipe& recipe,
                                                       const ProfessionState& skill,
                                                       const Assets& assets) {
    if (!recipe.runtime_config_verified || recipe.config_sha.empty() || recipe.id<=0 ||
        recipe.profession<=0 || recipe.required_level<=0 || recipe.output_template<=0 ||
        recipe.energy_id<0 || recipe.energy_cost<0 || recipe.materials.empty() ||
        !skill.server_observed || skill.profession!=recipe.profession ||
        skill.level<recipe.required_level || !assets.server_observed) return std::nullopt;
    Quote out;
    out.action=Action::craft;
    out.config_sha=recipe.config_sha;
    out.server_offer_key="craft:"+std::to_string(recipe.id);
    out.server_offer_observed=true;
    out.target_template=recipe.output_template;
    out.minimum_free_slots=1; // GameServer DoCrafting requires at least one slot.
    out.debit.energy.emplace(recipe.energy_id,recipe.energy_cost);
    for (const auto& material : recipe.materials) {
        if (material.item_id<=0 || material.quantity<=0) return std::nullopt;
        if (material.unbound_only) {
            auto& bound=out.debit.unbound_materials[material.item_id];
            if (bound>std::numeric_limits<std::int64_t>::max()-material.quantity)
                return std::nullopt;
            bound+=material.quantity;
        }
        auto& amount=out.debit.materials[material.item_id];
        if (amount>std::numeric_limits<std::int64_t>::max()-material.quantity)
            return std::nullopt;
        amount+=material.quantity;
    }
    return out;
}

struct ShopOffer {
    std::int64_t shop=0, offer=0, item_template=0, currency_id=-1;
    std::int64_t unit_price=-1, stock=-1, units=0;
    std::string config_sha;
    bool server_observed=false;
};
[[nodiscard]] inline std::optional<Quote> plan_purchase(const ShopOffer& offer) {
    if (!offer.server_observed || offer.config_sha.empty() || offer.shop<=0 || offer.offer<=0 ||
        offer.item_template<=0 || offer.currency_id<0 || offer.unit_price<0 ||
        offer.units<=0 || offer.stock<offer.units ||
        offer.unit_price>std::numeric_limits<std::int64_t>::max()/offer.units)
        return std::nullopt;
    Quote out;
    out.action=Action::shop_buy;
    out.config_sha=offer.config_sha;
    out.server_offer_key="shop:"+std::to_string(offer.shop)+":"+std::to_string(offer.offer);
    out.server_offer_observed=true;
    out.target_template=offer.item_template;
    out.target_count=offer.units;
    out.minimum_free_slots=1;
    out.debit.currency.emplace(offer.currency_id,offer.unit_price*offer.units);
    return out;
}

struct EnhanceOffer {
    std::int64_t target_db=0, current_forge=-1, money_id=-1, money_cost=-1;
    std::int64_t required_bag_slots=0;
    std::vector<Material> stones;
    std::string config_sha, server_quote_id;
    bool server_observed=false, equipment_eligible=false;
};
[[nodiscard]] inline std::optional<Quote> plan_enhancement(const EnhanceOffer& offer,
                                                            const Assets& assets) {
    const auto* target=assets.find(offer.target_db);
    if (!offer.server_observed || !offer.equipment_eligible || offer.config_sha.empty() ||
        offer.server_quote_id.empty() || offer.target_db<=0 || offer.money_id<0 ||
        offer.money_cost<0 || offer.required_bag_slots<0 || offer.stones.empty() ||
        !target || !target->equipment || target->forge!=offer.current_forge) return std::nullopt;
    Quote out;
    out.action=Action::enhance;
    out.config_sha=offer.config_sha;
    out.server_offer_key=offer.server_quote_id;
    out.server_offer_observed=true;
    out.target_db=offer.target_db;
    out.debit.currency.emplace(offer.money_id,offer.money_cost);
    out.minimum_free_slots=offer.required_bag_slots;
    for (const auto& stone : offer.stones) {
        if (stone.item_id<=0 || stone.quantity<=0) return std::nullopt;
        if (stone.unbound_only) {
            auto& bound=out.debit.unbound_materials[stone.item_id];
            if (bound>std::numeric_limits<std::int64_t>::max()-stone.quantity) return std::nullopt;
            bound+=stone.quantity;
        }
        auto& count=out.debit.materials[stone.item_id];
        if (count>std::numeric_limits<std::int64_t>::max()-stone.quantity)
            return std::nullopt;
        count+=stone.quantity;
    }
    return out;
}

// Completion of the TRADE handshake is server-authoritative: both parties'
// locked offers and the current ticket MUST be observed before B4 can commit.
struct TradeLine { std::int64_t db_id=0, units=0; };
struct TradeOffer {
    std::int64_t ticket=0, peer=0, currency_id=-1, offered_amount=0;
    bool current_ticket_observed=false, own_locked=false, peer_locked=false;
    std::vector<TradeLine> items;
    std::string config_sha;
};
[[nodiscard]] inline std::optional<Quote> plan_trade_commit(const TradeOffer& trade) {
    if (trade.ticket<=0 || trade.peer<=0 || trade.currency_id<0 || trade.offered_amount<0 ||
        trade.config_sha.empty() || !trade.current_ticket_observed ||
        !trade.own_locked || !trade.peer_locked) return std::nullopt;
    Quote out;
    out.action=Action::trade_commit;
    out.config_sha=trade.config_sha;
    out.server_offer_key="trade:"+std::to_string(trade.ticket)+":"+std::to_string(trade.peer);
    out.server_offer_observed=true;
    out.debit.currency.emplace(trade.currency_id,trade.offered_amount);
    for (const auto& item : trade.items) {
        if (item.db_id<=0 || item.units<=0 || !out.transfer_db.emplace(item.db_id,item.units).second)
            return std::nullopt;
    }
    return out;
}

// The GameServer can pay locked currency for a bound NPC sale. The quote,
// including payout type/amount, must come from a server-validated sale rule.
struct SaleOffer {
    std::int64_t shop=0, item_db=0, payout_currency=-1, payout=0;
    bool allow_bound=false, server_rule_verified=false;
    std::string config_sha;
};
[[nodiscard]] inline std::optional<Quote> plan_sale(const SaleOffer& sale) {
    if (!sale.server_rule_verified || sale.config_sha.empty() || sale.shop<=0 ||
        sale.item_db<=0 || sale.payout_currency<0 || sale.payout<0) return std::nullopt;
    Quote out;
    out.action=Action::shop_sell;
    out.config_sha=sale.config_sha;
    out.server_offer_key="sale:"+std::to_string(sale.shop)+":"+std::to_string(sale.item_db);
    out.server_offer_observed=true;
    out.target_db=sale.item_db;
    out.allow_bound_sale=sale.allow_bound;
    return out;
}
} // namespace ktmbot::gameplay::crafting
