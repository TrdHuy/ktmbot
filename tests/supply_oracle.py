"""Food restock purchases (main.supply.buy-food) checked against source shop rules.

The bot journals each purchase only after its own ACK, balance and bag
postconditions. This ledger independently re-derives the reviewed offer,
price and currency from source, then supplies the GameDB oracle with the
exact silver debit and item credit per quest. Final DB values are never input.
"""
import re
import xml.etree.ElementTree as ET
from pathlib import Path

from quest_shop_source import food_shop_rules

OPERATION = 'main.supply.buy-food'
TAVERN = (6, 6782)
_RECEIPT = re.compile(
    r'server buy-item task=(\d+);map=(\d+);xp=\d+;level=\d+;offer=(\d+);item=(\d+);'
    r'quantity=(\d+);cost=(\d+);currency=([01]);supply=1;server-purchase-ack=0')


def require(value, message):
    if not value:
        raise RuntimeError(message)


def tavern_rules(bundle, items):
    config = Path(bundle)/'resources/Config/Config'
    entry = [x for x in ET.parse(config/'KT_Map/MapConfig.xml').getroot()
             if x.tag == 'Map' and x.get('ID') == str(TAVERN[0])]
    require(len(entry) == 1, 'tavern map metadata missing')
    folder = Path(bundle)/'resources/Config/MapConfig'/entry[0].attrib['MapCode']
    return food_shop_rules(bundle, folder, TAVERN[0], TAVERN[1], list(items))


def validated_supply_ledger(bundle, chain, receipts, food_items=(), enabled=False):
    selected = [r for r in receipts if isinstance(r, (list, tuple)) and len(r) == 5 and r[2] == OPERATION]
    if not enabled:
        require(not selected, 'food purchases without an explicit food-shop policy')
        return None
    require(food_items, 'food-shop policy requires explicit food items')
    rules = {(r['offer'], r['item'], r['currency']): r for r in tavern_rules(bundle, food_items)}
    purchases, seen = [], set()
    for bot, intent, _, status, receipt in selected:
        require((bot, intent) not in seen, 'duplicate food purchase receipt'); seen.add((bot, intent))
        require(status == 'confirmed', 'unresolved or rejected food purchase')
        m = _RECEIPT.fullmatch(receipt or '')
        require(m is not None, 'invalid food purchase receipt format')
        task, map_id, offer, item, quantity, cost, currency = map(int, m.groups())
        rule = rules.get((offer, item, currency))
        require(rule is not None and map_id == rule['map'], 'food purchase outside reviewed tavern offer')
        require(task in chain, 'food purchase outside the quest chain')
        require(0 < quantity <= 50 and cost == quantity*rule['price'], 'food purchase cost differs from source price')
        purchases.append({'intent': intent, 'task': task, 'item': item, 'quantity': quantity,
                          'cost': cost, 'currency': currency, 'offer': offer, 'tab': rule['tab']})
    return {'basis': 'source tavern offer/price/currency + confirmed journal; final DB is comparison only',
            'purchases': purchases, 'config_sha': next(iter(rules.values()))['config_sha']}
