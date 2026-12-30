"""Ghép báo cáo của agent với PR trên GitHub thành bảng "Cần anh duyệt" và "Agent đang bị chặn". Hàm thuần, không đọc file hay mạng.

GitHub quyết định PR nào còn mở, CI ra sao và PR nào xếp trên PR nào. Báo cáo cho biết cần Owner làm gì và PR đang chặn việc gì.
"""

NEEDS = {'review': 'duyệt', 'answer': 'trả lời', 'wait': 'khoan merge', 'none': 'không cần'}


def key(pull):
    return f"{pull['repo']}/pull/{pull['number']}"


def label(ref):
    """`me/app/pull/9` -> `app#9`; ticket của repo tổng cũng cùng dạng."""
    repo, _, number = ref.rsplit('/', 2)
    return f"{repo.split('.')[-1].split('/')[-1]}#{number}"


def closure(ref, edges):
    """Mọi việc phải chờ `ref`, kể cả gián tiếp; vòng lặp không làm treo."""
    seen, todo = [], list(edges.get(ref, ()))
    while todo:
        item = todo.pop(0)
        if item != ref and item not in seen:
            seen.append(item)
            todo += edges.get(item, ())
    return seen


def group(pull, report, self_merge):
    must = self_merge and pull['contract']
    if pull['draft']:
        return 'notready'
    if pull['approved']:
        return 'merge'
    if report:
        if report['need'] == 'wait':
            return 'hold'
        return 'agent' if report['need'] == 'none' and not must else 'owner'
    if pull['conflict'] or pull['pending']:
        return 'notready'
    return 'agent' if self_merge and not must else 'owner'


def build(pulls, reports, sessions, issues, tickets_repo, self_merge_repos):
    """Thêm vào từng PR: báo cáo, đang chặn gì, duyệt sau PR nào, nhóm. Trả về các dòng "Agent đang bị chặn"."""
    opened = {key(p): p for p in pulls}
    tickets = {f'{tickets_repo}/issues/{t["number"]}': t for t in issues}
    heads = {(p['repo'], p['branch']): key(p) for p in pulls}
    edges, notes = {k: [] for k in opened}, {}

    def edge(before, after):
        if before in opened and after != before and (after in opened or after in tickets) and after not in edges[before]:
            edges[before].append(after)

    for k, p in opened.items():
        p['parent'] = heads.get((p['repo'], p['base']))
        if p['parent']:
            edge(p['parent'], k)
        report = reports.get(k)
        for ref, note in report['blocks'] if report else ():
            edge(k, ref)
            notes[k, ref] = note
        for ref in report['after'] if report else ():
            edge(ref, k)

    def item(before, ref):
        """Một việc đang bị PR `before` chặn, kèm agent phải chờ."""
        if ref in opened:
            row, agents = opened[ref], [a['name'] for a in opened[ref]['agents']]
        else:
            row = tickets[ref]
            agents = [s['name'] for s in sessions if row['number'] in s['tickets']]
        report = reports.get(before)
        return {'label': label(ref), 'url': row['url'], 'text': notes.get((before, ref)) or row['title'],
                'agents': agents or ([report['name']] if report else [])}

    for k, p in opened.items():
        report = reports.get(k)
        waits = [b for b in opened if k in edges[b]]
        p['blocks'] = [item(k, ref) for ref in edges[k]]
        p['weight'] = len(closure(k, edges))
        p['after'] = [{'label': label(b), 'url': opened[b]['url']} for b in waits]
        p['group'] = group(p, report, p['repo'] in self_merge_repos)
        p['warnings'] = []
        if report:
            if report['head'] != p['head']:
                p['warnings'].append('Báo cáo cũ: PR có commit mới sau báo cáo')
            if p['parent'] and p['parent'] not in report['after']:
                p['warnings'].append(f"Báo cáo thiếu thứ tự: PR này xếp trên {label(p['parent'])}")
            if report['need'] == 'none' and p['group'] == 'owner':
                p['warnings'].append('Báo cáo ghi không cần duyệt, nhưng PR đổi contract')
        p['report'] = report and {x: report[x] for x in ('at', 'name', 'need', 'ask', 'done', 'checked', 'ci_note')}

    blocked = []
    for k, p in opened.items():
        if p['after'] or not edges[k]:
            continue        # chỉ hiện PR đứng đầu chuỗi; các PR sau nằm trong phần "đang dừng"
        by_agent = {}
        for ref in closure(k, edges):
            row = item(k, ref)
            for name in row.pop('agents') or ['chưa rõ']:
                by_agent.setdefault(name, []).append(row)
        blocked += [{'agent': name, 'items': rows, 'wait': {'label': label(k), 'url': p['url'], 'title': p['title']}, 'group': p['group'], 'at': p['since']}
                    for name, rows in by_agent.items()]
    blocked += [{'agent': s['name'], 'items': [], 'wait': None, 'question': s['question'] or s['doing'], 'group': 'question', 'at': s['at']}
                for s in sessions if s['status'] == 'waiting']
    return sorted(blocked, key=lambda r: (-len(r['items']), r['at'] or 0))


def todo(pulls, reports):
    """PR đang mở mà phiên phụ trách phải nộp hoặc nộp lại báo cáo: {mã phiên: [(khóa PR, 'missing' | 'stale')]}."""
    out = {}
    for p in pulls:
        report = reports.get(key(p))
        if p['draft'] or p['approved'] or len(p['agents']) != 1 or (report and report['head'] == p['head']):
            continue
        out.setdefault(p['agents'][0]['id'], []).append([key(p), 'stale' if report else 'missing'])
    return out
