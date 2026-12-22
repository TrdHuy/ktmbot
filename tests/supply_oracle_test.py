"""Food restock purchase ledger against source tavern offers; no backend."""
import unittest
from unittest import mock

import supply_oracle as oracle

RULES = [{'map': 6, 'npc': 6782, 'item': 128, 'offer': 821, 'tab': 201, 'choice': -31, 'price': 1,
          'currency': 0, 'config_sha': 'e'*64},
         {'map': 6, 'npc': 6782, 'item': 128, 'offer': 821, 'tab': 21, 'choice': -32, 'price': 1,
          'currency': 1, 'config_sha': 'e'*64}]


def receipt(task=117, map_id=6, offer=821, item=128, quantity=5, cost=5, currency=0):
    return (f'server buy-item task={task};map={map_id};xp=10;level=5;offer={offer};item={item};'
            f'quantity={quantity};cost={cost};currency={currency};supply=1;server-purchase-ack=0')


class SupplyOracleTest(unittest.TestCase):
    def setUp(self):
        patcher = mock.patch.object(oracle, 'tavern_rules', lambda bundle, items: RULES)
        patcher.start(); self.addCleanup(patcher.stop)

    def ledger(self, rows, **kw):
        args = dict(bundle='unused', chain=[116, 117], receipts=rows, food_items=[128], enabled=True)
        args.update(kw)
        return oracle.validated_supply_ledger(**args)

    def test_bound_and_silver_purchases_follow_source_price(self):
        result = self.ledger([('bot', 'a', oracle.OPERATION, 'confirmed', receipt()),
                              ('bot', 'b', oracle.OPERATION, 'confirmed', receipt(currency=1, quantity=3, cost=3))])
        self.assertEqual([(p['currency'], p['cost'], p['tab']) for p in result['purchases']], [(0, 5, 201), (1, 3, 21)])

    def test_other_operations_are_ignored(self):
        self.assertEqual(self.ledger([('bot', 'q', 'main.quest.buy-item', 'confirmed', 'anything')])['purchases'], [])

    def test_rejections(self):
        cases = {
            'wrong cost': receipt(cost=4),
            'unknown offer': receipt(offer=822),
            'wrong map': receipt(map_id=35),
            'outside chain': receipt(task=999),
            'oversized batch': receipt(quantity=51, cost=51),
            'quest-shop shaped': receipt().replace(';supply=1', ';supply=0'),
        }
        for name, text in cases.items():
            with self.subTest(name), self.assertRaises(RuntimeError):
                self.ledger([('bot', 'x', oracle.OPERATION, 'confirmed', text)])
        for status in ('pending', 'indeterminate', 'rejected'):
            with self.subTest(status), self.assertRaises(RuntimeError):
                self.ledger([('bot', 'x', oracle.OPERATION, status, receipt())])
        with self.assertRaises(RuntimeError):
            self.ledger([('bot', 'x', oracle.OPERATION, 'confirmed', receipt())]*2)

    def test_disabled_policy_rejects_any_purchase(self):
        self.assertIsNone(self.ledger([], enabled=False))
        with self.assertRaises(RuntimeError):
            self.ledger([('bot', 'x', oracle.OPERATION, 'confirmed', receipt())], enabled=False)
        with self.assertRaises(RuntimeError):
            self.ledger([], food_items=[])


if __name__ == '__main__':
    unittest.main()
