#pragma once

#include "transactions.hpp"
#include <ktmcore/protocol/inventory.hpp>
#include <ktmcore/protocol/commerce.hpp>
#include <ktmcore/protocol/trade.hpp>
#include <ktmcore/protocol/forge.hpp>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/serialization/framing.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ktmbot::gameplay::economy {
// Pure ktmcore-backed packet builders; the worker owns the real socket,
// journal persistence, ACK matching, and send once. Opcode/layout must come
// from the pinned Client/GameServer protocol inventory, never from guesses.
struct Packet {
    std::uint16_t opcode = 0;
    ktmcore::serialization::Bytes body;
};
[[nodiscard]] inline std::optional<Packet> ascii_packet(int opcode, std::string text) {
    if (opcode <= 0 || opcode > 65535 || text.empty()) return std::nullopt;
    return Packet{static_cast<std::uint16_t>(opcode),
                  ktmcore::serialization::Bytes{text.begin(),text.end()}};
}
[[nodiscard]] inline bool dispatchable(const JournalEntry& txn, Action kind) noexcept {
    return txn.phase == Phase::ready && txn.request.valid() &&
           txn.request.has_side_effect && txn.quote.action==kind &&
           txn.before.complete_for(txn.request.session);
}
[[nodiscard]] inline std::optional<Packet> shop_buy(const JournalEntry& txn,
        const ktmcore::protocol::Shop& shop, std::int64_t offer_id,
        std::int64_t count, int opcode) {
    if (!dispatchable(txn,Action::shop_buy) || offer_id<=0 || count<=0 ||
        count!=txn.quote.target_count ||
        txn.quote.server_offer_key.find(":"+std::to_string(offer_id),
            txn.quote.server_offer_key.find(":")+1)==std::string::npos) return {};
    auto text=shop.buy(txn.request.session.role_id,offer_id,count);
    return text?ascii_packet(opcode,*text):std::nullopt;
}
[[nodiscard]] inline std::optional<Packet> shop_sell(const JournalEntry& txn,
        const ktmcore::protocol::Shop& shop, int opcode) {
    if (!dispatchable(txn,Action::shop_sell)) return {};
    const auto* item=txn.before.find(txn.quote.target_db);
    if (!item) return {};
    ktmcore::protocol::Item row{item->db_id,item->template_id,item->slot,item->forge,
                                item->site,item->count,item->binding,item->index};
    ktmcore::protocol::SaleKey key{txn.request.session.role_id,item->template_id,
                                  item->index,item->count,item->binding,item->forge};
    auto text=shop.sell(txn.request.session.role_id,item->db_id,row,key);
    return text?ascii_packet(opcode,*text):std::nullopt;
}
[[nodiscard]] inline std::optional<Packet> equipment(const JournalEntry& txn,
        const ktmcore::protocol::ItemCheck& checked, int opcode) {
    if (!dispatchable(txn,Action::equip) && !dispatchable(txn,Action::unequip)) return {};
    const auto* item=txn.before.find(txn.quote.target_db);
    if (!item) return {};
    ktmcore::protocol::Item row{item->db_id,item->template_id,item->slot,item->forge,
                                item->site,item->count,item->binding,item->index};
    auto action=txn.quote.action==Action::equip?ktmcore::protocol::Action::equip:
                                                ktmcore::protocol::Action::unequip;
    auto text=ktmcore::protocol::modify(txn.request.session.role_id,
        txn.request.session.role_id,row,checked,action,true);
    return ascii_packet(opcode,text);
}
[[nodiscard]] inline std::optional<Packet> trade_commit(const JournalEntry& txn,
        ktmcore::protocol::Trade& trade, std::int64_t cash, int opcode) {
    if (!dispatchable(txn,Action::trade_commit) || trade.ticket()<=0 ||
        txn.quote.server_offer_key.find("trade:"+std::to_string(trade.ticket())+":")!=0) return {};
    // ktmcore updates local sent_done_ here: NEVER invoke twice on ACK loss.
    auto text=trade.change(txn.request.session.role_id,
                            ktmcore::protocol::TradeChange{.action=11,.ticket=trade.ticket()},cash);
    return text?ascii_packet(opcode,*text):std::nullopt;
}
[[nodiscard]] inline std::optional<Packet> enhance(const JournalEntry& txn,
        const ktmcore::protocol::ForgeOrder& order,
        const ktmcore::serialization::Schema& schema,
        std::string_view layout, int opcode) {
    if (!dispatchable(txn,Action::enhance) || order.item!=txn.quote.target_db ||
        order.stones.empty() || opcode<=0 || opcode>65535 || layout.empty()) return {};
    auto fields=ktmcore::protocol::forge_fields(ktmcore::protocol::ForgeOp::enhance,order);
    auto data=ktmcore::serialization::encode_message(schema,layout,fields);
    return data && !data->empty()?std::optional<Packet>{Packet{static_cast<std::uint16_t>(opcode),std::move(*data)}}:
                                  std::nullopt;
}
} // namespace ktmbot::gameplay::economy
