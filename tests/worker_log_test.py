"""worker_log.py trên dòng log thật (ktmbot-qa/moc-qa/ca/dat-137 và ca/nt-cfg, chép nguyên văn)."""
import unittest

import worker_log as w

# Dòng chép nguyên văn từ ca/dat-137/worker.log (một bot, nhiệm vụ 137, map 6 -> 1 -> 38), lược bớt dòng lặp.
DAT_137 = """\
game-data=PASS maps=195 sha=187e5df94b6029542c6d3b88886ec54cb5cc055fcb1264abf8e46fba4fce9312 ms=4054 at=2026-12-24T10:52:45.316+0700
gameplay=ON game_sha=187e5df94b6029542c6d3b88886ec54cb5cc055fcb1264abf8e46fba4fce9312 at=2026-12-24T10:52:45.316+0700
main-route=PLAN maps=6>1>38 legs=npc,gate task=137 at=2026-12-24T10:52:46.317+0700 bot=ktb01d764f1
main-step=QUEUED task=137 kind=move monster=2204 return-hunt=1 from=6 to=38 at=2026-12-24T10:52:46.332+0700 bot=ktb01d764f1
main-step=CONFIRMED task=137 kind=move generation=2 at=2026-12-24T10:53:54.384+0700 bot=ktb01d764f1
main-step=QUEUED task=137 kind=food item=128 db=11346873 at=2026-12-24T10:53:54.386+0700 bot=ktb01d764f1
main-step=CONFIRMED task=137 kind=food generation=2 at=2026-12-24T10:53:54.461+0700 bot=ktb01d764f1
main-quest=BLOCKED reason=waiting for travel NPC 3698 to be visible at=2026-12-24T10:53:54.525+0700 bot=ktb01d764f1
main-step=QUEUED task=137 kind=travel monster=2204 return-hunt=1 from=6 to=38 npc=3698 from=6 to=1 at=2026-12-24T10:53:55.284+0700 bot=ktb01d764f1
main-travel-map=QUEUED npc=3698 from=6 to=1 map=1 task=137 at=2026-12-24T10:53:56.609+0700 bot=ktb01d764f1
main-portal-region=PASS role=200110 map=1 generation=2 at=2026-12-24T10:53:57.760+0700
main-travel=PASS npc=3698 from=6 to=1 entry=8242,675 task=137 generation=3 at=2026-12-24T10:54:04.004+0700 bot=ktb01d764f1
main-step=CONFIRMED task=137 kind=travel generation=3 at=2026-12-24T10:54:04.004+0700 bot=ktb01d764f1
main-route=PLAN maps=1>38 legs=gate task=137 at=2026-12-24T10:54:04.028+0700 bot=ktb01d764f1
main-step=QUEUED task=137 kind=portal monster=2204 return-hunt=1 from=1 to=38 at=2026-12-24T10:54:40.886+0700 bot=ktb01d764f1
main-portal=PASS task=137 from=1 to=38 entry=970,1023 same-socket=1 generation=5 at=2026-12-24T10:54:48.312+0700 bot=ktb01d764f1
main-step=CONFIRMED task=137 kind=portal generation=5 at=2026-12-24T10:54:48.312+0700 bot=ktb01d764f1
main-quest=BLOCKED reason=waiting for visible quest monsters at=2026-12-24T10:54:48.331+0700 bot=ktb01d764f1
main-step=QUEUED task=137 kind=hunt-cast monster=2204 actor=2130773319 skill=194 at=2026-12-24T10:56:54.249+0700 bot=ktb01d764f1
main-step=CONFIRMED task=137 kind=hunt-cast generation=7 at=2026-12-24T10:56:54.745+0700 bot=ktb01d764f1
main-hunt=HIT skill=194 task=137 target=2130773319 amount=43 hp=572 kills=0 at=2026-12-24T10:56:54.745+0700 bot=ktb01d764f1
main-step=QUEUED task=137 kind=hunt-cast monster=2204 actor=2130773320 skill=194 at=2026-12-24T10:57:30.285+0700 bot=ktb01d764f1
main-step=CONFIRMED task=137 kind=hunt-cast generation=7 at=2026-12-24T10:57:30.757+0700 bot=ktb01d764f1
main-hunt=HIT skill=194 task=137 target=2130773320 amount=18 hp=0 kills=1 at=2026-12-24T10:57:30.757+0700 bot=ktb01d764f1
main-step=QUEUED task=137 kind=hunt-cast monster=2204 actor=2130773326 skill=194 at=2026-12-24T10:58:53.785+0700 bot=ktb01d764f1
main-step=REJECTED task=137 kind=hunt-cast ack=12 generation=11 at=2026-12-24T10:58:53.849+0700 bot=ktb01d764f1
main-task=COMPLETE task=137 count=1 level=12 xp=4550 at=2026-12-24T11:05:09.424+0700 bot=ktb01d764f1
worker-summary=PASS peak-online=1 total-frames=35365 heartbeats=55/55 recoveries=0 at=2026-12-24T11:35:58.300+0700
"""
# Nhật ký ý định tương ứng (bot, operation, status, receipt) như bots.sqlite của ca đó.
SHA = '187e5df94b6029542c6d3b88886ec54cb5cc055fcb1264abf8e46fba4fce9312'
DAT_137_JOURNAL = [
    ('ktb01d764f1', 'b1.move', 'confirmed', 'server move purpose=task=137 monster=2204 return-hunt=1 from=6 to=38;...'),
    ('ktb01d764f1', 'b4.food.use', 'confirmed', f'server food task=137;map=6;...;food-source={SHA};...'),
    ('ktb01d764f1', 'movement.travel', 'confirmed', 'server travel purpose=task=137 ...;npc=3698;from=6;to=1;entered=1'),
    ('ktb01d764f1', 'b1.move.portal', 'confirmed', 'server portal purpose=task=137 ...;same-socket=1'),
    ('ktb01d764f1', 'b1.combat.cast', 'confirmed', 'server hunt-cast task=137;...;skill=194'),
    ('ktb01d764f1', 'b1.combat.cast', 'confirmed', 'server hunt-cast task=137;...;skill=194'),
    ('ktb01d764f1', 'b1.combat.cast', 'rejected', 'server hunt-rejected task=137;map=38;actor=2130773326;ack=12'),
]
# Chép nguyên văn từ ca/nt-cfg/worker.log (config hành vi đổi lúc chạy, kỹ năng bị server từ chối).
NT_CFG = """\
behavior-config=APPLIED bot=ktb01d764f1 sha=705bd48d3d96da0732b5be921c17a301795ca2b6ebe4d6c1d29071da9fe3ddeb at=2026-12-24T15:56:37.100+0700
behavior-config=INVALID bot=ktb01d764f1 origin=bot:ktb01d764f1 key=potion_hp_percent reason=potion_hp_percent phải từ 0 đến 99 at=2026-12-24T16:08:59.398+0700
main-route=PLAN maps=51>16>12>48 legs=gate,npc,gate task=187 at=2026-12-24T16:15:12.520+0700 bot=ktb01d764f1
main-hunt=SKIP skill=194 ack=3 task=192 at=2026-12-24T16:30:17.302+0700 bot=ktb01d764f1
main-loot=QUEUED auto=12 item=337 role=200110 generation=14 at=2026-12-24T16:07:23.281+0700 bot=ktb01d764f1
"""


class WorkerLogTest(unittest.TestCase):
    def test_parse_line_strips_stamp_and_joins_reason(self):
        tag, status, fields = w.parse_line(
            'main-quest=BLOCKED reason=waiting for travel NPC 3698 to be visible at=2026-12-24T10:53:54.525+0700 bot=ktb01d764f1')
        self.assertEqual((tag, status), ('main-quest', 'BLOCKED'))
        self.assertEqual(fields, {'reason': 'waiting for travel NPC 3698 to be visible'})
        self.assertIsNone(w.parse_line('ktmcore: free text line'))

    def test_hunt_hits_current_format(self):
        hits = w.hunt_hits(DAT_137)
        self.assertEqual(hits[1], {'skill': 194, 'task': 137, 'target': 2130773320, 'amount': 18, 'hp': 0, 'kills': 1})
        self.assertTrue(any(h['amount'] > 0 and h['hp'] == 0 for h in hits), 'có đòn hạ quái')

    def test_old_hunt_format_rejected(self):
        old = 'main-hunt=HIT task=117 target=101 amount=10 hp=0 progress=1\n'
        with self.assertRaisesRegex(RuntimeError, 'skill'):
            w.hunt_hits(old)

    def test_routes_travels_portals(self):
        self.assertEqual(w.route_plans(DAT_137)[0], {'maps': [6, 1, 38], 'legs': ['npc', 'gate'], 'task': 137, 'avoid': []})
        self.assertEqual(w.route_plans(NT_CFG)[0]['legs'], ['gate', 'npc', 'gate'])
        self.assertEqual(w.travels(DAT_137), [{'npc': 3698, 'from': 6, 'to': 1, 'generation': 3,
                                               'entry': (8242, 675), 'task': '137'}])
        self.assertEqual(w.portals(DAT_137)[0]['to'], 38)
        with self.assertRaisesRegex(RuntimeError, 'maps/legs'):
            w.route_plans('main-route=PLAN maps=6>38\n')
        with self.assertRaisesRegex(RuntimeError, 'số chặng'):
            w.route_plans('main-route=PLAN maps=6>1>38 legs=gate task=1\n')

    def test_behavior_config_and_skips(self):
        configs = w.behavior_configs(NT_CFG)
        self.assertEqual([c['status'] for c in configs], ['APPLIED', 'INVALID'])
        self.assertEqual((configs[1]['key'], configs[1]['reason']), ('potion_hp_percent', 'potion_hp_percent phải từ 0 đến 99'))
        self.assertEqual(w.hunt_skips(NT_CFG), [{'skill': 194, 'ack': 3, 'task': 192}])
        with self.assertRaisesRegex(RuntimeError, 'bot/sha'):
            w.behavior_configs('behavior-config=APPLIED bot=x sha=short\n')

    def test_game_sha_and_completed(self):
        self.assertEqual(w.game_sha(DAT_137), SHA)
        self.assertEqual(w.completed_tasks(DAT_137), [137])
        with self.assertRaises(RuntimeError):
            w.game_sha('gameplay=OFF reason=x\n')

    def test_check_steps_matches_journal(self):
        proof = w.check_steps(DAT_137, DAT_137_JOURNAL)
        self.assertEqual(proof['quest_receipts'], 7)
        self.assertEqual(proof['kinds']['hunt-cast'], 3)
        # Thiếu một biên nhận, hay Xa Phu có biên nhận mà log không PASS: bắt được.
        with self.assertRaisesRegex(RuntimeError, 'send/receipt'):
            w.check_steps(DAT_137, DAT_137_JOURNAL[:-1])
        no_travel = DAT_137.replace('main-travel=PASS', 'main-travel=FAIL')
        with self.assertRaisesRegex(RuntimeError, 'main-travel=PASS'):
            w.check_steps(no_travel, DAT_137_JOURNAL)
        # Nhặt đồ, bình máu, build có dòng log riêng, không tính vào main-step.
        extra = DAT_137_JOURNAL + [('ktb01d764f1', 'b1.loot.take', 'confirmed', 'server loot ...'),
                                   ('ktb01d764f1', 'build.skills', 'confirmed', 'server 45000 skills raised')]
        self.assertEqual(w.check_steps(DAT_137, extra)['quest_receipts'], 7)


if __name__ == '__main__':
    unittest.main()
