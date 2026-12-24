"""Source-derived food consumption from durable, authority-bound receipts.

Định dạng hiện tại (gameplay/survival/survival.cpp): biên nhận `server food task=...`, trường `food-source=` là
SHA của config server mà worker đã nạp (dòng log `gameplay=ON game_sha=`), không còn SHA của file luật thức ăn
riêng (hunt-food.txt đã bỏ). Biên nhận đối chiếu túi sau khi server ghi lại túi (`server food reconciled=bag`)
không có bằng chứng buff nên bị từ chối rõ ràng.

This verifies the journal contract independently of the C++ implementation.
It is not an independent packet decoder. Raw use/bag/buff packets remain in
the QA trace for a separate audit; final GameDB counts are only comparisons.
"""
from collections import Counter
import re
import xml.etree.ElementTree as ET
from pathlib import Path
from quest_food_source import food_rules

OPERATION = 'b4.food.use'
_BEFORE = re.compile(
    r'task=(\d+);map=(\d+);item=(\d+);db=(\d+);count-before=(\d+);'
    r'buff=(\d+);buff-level=(\d+);food-source=([0-9a-f]{64})')
_RECEIPT = re.compile(
    r'server food task=(\d+);map=(\d+);xp=(\d+);level=(\d+);'
    r'item=(\d+);db=(\d+);count-before=(\d+);count-after=(\d+);consumed=(\d+);'
    r'buff=(\d+);buff-level=(\d+);buff-duration=(\d+);own-buff=1;'
    r'food-source=([0-9a-f]{64});bot-hex=([0-9a-f]+);world-hex=([0-9a-f]+);'
    r'role=(\d+);lease=(\d+);generation=(\d+)')


def require(value, message):
    if not value:
        raise RuntimeError(message)


def read_food_intents(sql):
    """Read the original pre-send state and authority from the stopped BotStore."""
    columns = ('bot_id', 'intent_id', 'before_state', 'world', 'role_id',
               'lease_epoch', 'connection_generation')
    rows = sql.execute(
        'SELECT i.bot_id,i.intent_id,i.before_state,a.world,a.role_id,'
        'a.lease_epoch,a.connection_generation FROM intents i '
        'LEFT JOIN gameplay_intent_authority a '
        'ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id '
        'WHERE i.operation=? ORDER BY i.rowid', (OPERATION,)).fetchall()
    return [dict(zip(columns, row)) for row in rows]


def validated_food_ledger(bundle, before, chain, receipts, contexts=(),
                          allowed_items=(), map_ids=(), game_sha=None):
    """game_sha: SHA config server worker đã nạp (worker_log.game_sha); mọi food-source= phải bằng nó."""
    selected = [row for row in receipts if row[2] == OPERATION]
    if not allowed_items:
        require(not selected and not contexts, 'food receipts without explicit food policy')
        return None
    require(isinstance(game_sha, str) and re.fullmatch('[0-9a-f]{64}', game_sha),
            'food oracle needs the worker game_sha (gameplay=ON game_sha=)')
    rules = food_rules(bundle, allowed_items, map_ids)
    tasks = {int(x.get('ID')): x.attrib for x in ET.parse(Path(bundle)/
             'resources/Config/Config/KT_Task/SystemTasks.xml').iter('Task')}
    catalog = {x['item']: x for x in rules['items']}
    permissions = {(x['map'], x['item']) for x in rules['permissions']}
    require(len({row[0] for row in receipts}) <= 1, 'multiple bot identities in food ledger')
    authority = {}
    for row in contexts:
        key = (row.get('bot_id'), row.get('intent_id'))
        require(all(isinstance(x, str) and x for x in key) and key not in authority,
                'duplicate/invalid food intent authority')
        require(isinstance(row.get('world'), str) and row['world'] and
                all(type(row.get(k)) is int and 0 < row[k] <= 9223372036854775807
                    for k in ('role_id', 'lease_epoch', 'connection_generation')),
                'missing/invalid food intent authority')
        authority[key] = row
    seen = set(); previous_counts = {}; last_authority = None
    last_task = -1; consumed = Counter(); uses = []
    for bot, intent, operation, status, receipt in selected:
        key = (bot, intent)
        require(key not in seen, 'duplicate food journal receipt')
        seen.add(key)
        require(status == 'confirmed', 'unresolved or rejected food receipt')
        require(not (receipt or '').startswith('server food reconciled=bag;'),
                'bag-reconciled food receipt has no own-buff proof')
        require(key in authority, 'missing food intent authority')
        context = authority[key]
        m = _RECEIPT.fullmatch(receipt or '')
        b = _BEFORE.fullmatch(context.get('before_state') or '')
        require(m is not None and b is not None, 'invalid food receipt/before-state format')
        task, map_id, xp, level, item, db, count0, count1, count, buff, buff_level, duration = map(int, m.groups()[:12])
        source, bot_hex, world_hex = m.groups()[12:15]
        role, lease, generation = map(int, m.groups()[15:])
        try:
            receipt_bot = bytes.fromhex(bot_hex).decode('utf-8')
            receipt_world = bytes.fromhex(world_hex).decode('utf-8')
        except (ValueError, UnicodeError) as exc:
            raise RuntimeError('invalid food receipt identity encoding') from exc
        require(receipt_bot == bot and receipt_world == context['world'] and
                role == context['role_id'] == before['role'] and
                lease == context['lease_epoch'] and generation == context['connection_generation'],
                'stale/foreign food receipt authority')
        current_authority = (lease, generation)
        require(last_authority is None or current_authority >= last_authority,
                'food receipt authority moved backwards')
        last_authority = current_authority
        require(tuple(map(int, b.groups()[:7])) == (task, map_id, item, db, count0, buff, buff_level)
                and b[8] == source == game_sha, 'food receipt differs from original intent/source')
        t = tasks.get(task, {})
        # Survival ăn khi đang có nhiệm vụ săn và thiếu buff, kể cả trên đường tới map săn (ca dat-137 ăn ở map 6,
        # map săn 38, TargetMapCode -6): chỉ ràng buộc nhiệm vụ săn; map do quyền dùng vật phẩm của từng map quyết định.
        require(task in chain and t.get('TargetType') in ('1', '2'),
                'food receipt is not for a source hunt objective')
        index = chain.index(task)
        require(index >= last_task, 'food receipt task order moved backwards')
        last_task = index
        rule = catalog.get(item)
        require(rule is not None and (map_id, item) in permissions and db > 0 and
                0 < count0 <= 2147483647 and count1 == count0 - rule['consumed'] and
                count == rule['consumed'] and buff == rule['buff'] and buff_level == rule['buff_level'] and
                level >= max(1, rule['min_level']) and duration == rule['duration_ms'],
                'food receipt contradicts source item/buff/consumption rule')
        slot = (task, item, db)
        require(slot not in previous_counts or previous_counts[slot] == count0,
                'duplicated/stale food bag decrement')
        previous_counts[slot] = count1
        consumed[item] += rule['consumed']
        uses.append({'bot': bot, 'intent': intent, 'task': task, 'map': map_id, 'item': item,
                     'db': db, 'count_before': count0, 'count_after': count1,
                     'consumed': rule['consumed'], 'buff': buff, 'buff_level': buff_level,
                     'buff_duration': duration, 'role': role, 'world': receipt_world,
                     'lease': lease, 'generation': generation})
    require(seen == set(authority), 'orphan food intent authority')
    return {'basis': 'source rule + confirmed journal; final DB is comparison only',
            'confirmed_uses': len(uses), 'consumed': dict(sorted(consumed.items())),
            'uses': uses, 'source': rules, 'game_sha': game_sha}
