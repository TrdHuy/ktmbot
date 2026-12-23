'use strict';
const $ = id => document.getElementById(id);
// Every value from logs or the DB goes through text nodes; no HTML is ever built from data.
const el = (tag, props = {}, ...children) => {
  const node = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (v === null || v === undefined || v === false) continue;
    if (k === 'on') for (const [name, fn] of Object.entries(v)) node.addEventListener(name, fn);
    else if (k === 'data') Object.assign(node.dataset, v);
    else if (k === 'class') node.className = v;
    else node[k] = v;
  }
  node.append(...children.flat().filter(x => x !== null && x !== undefined && x !== false));
  return node;
};
const STATES = {online: ['Đang chơi', 'ok'], starting: ['Đang vào game', 'warn'], recovering: ['Đang vào lại game', 'warn'],
  stopping: ['Đang dừng', 'warn'], lost: ['Mất worker', 'bad'], quarantined: ['Bị cách ly', 'bad'],
  paused: ['Tạm dừng', 'muted'], draining: ['Đã rút', 'muted'], offline: ['Đã dừng', 'muted']};
const DESIRED = {online: 'Chạy', paused: 'Tạm dừng', draining: 'Rút', offline: 'Dừng'};
const ACTIONS = {start: 'Chạy', pause: 'Tạm dừng', resume: 'Chạy tiếp', drain: 'Rút', stop: 'Dừng'};
const STEPS = {'b1.move': 'Di chuyển', 'b1.move.portal': 'Qua cổng', 'b1.combat.cast': 'Đánh quái', 'b1.loot.take': 'Nhặt đồ',
  'b1.potion.use': 'Dùng thuốc', 'b1.revive.town': 'Hồi sinh', 'b1.recover.sit': 'Ngồi hồi máu', 'b3.attributes.allocate': 'Cộng điểm',
  'main.quest.open': 'Nói chuyện NPC', 'main.quest.offer': 'Xem nhiệm vụ', 'main.quest.accept': 'Nhận nhiệm vụ',
  'main.quest.turnin': 'Trả nhiệm vụ', 'main.quest.complete': 'Xong nhiệm vụ', 'main.quest.answer': 'Trả lời câu hỏi',
  'main.quest.use-item': 'Dùng vật phẩm', 'main.quest.shop-open': 'Mở cửa hàng', 'main.quest.shop-select': 'Chọn cửa hàng',
  'main.quest.buy-item': 'Mua đồ', 'main.supply.buy-food': 'Mua thức ăn', 'b4.food.use': 'Ăn'};
const OUTCOMES = {pending: ['đang chờ', 'muted'], confirmed: ['thành công', 'ok'], rejected: ['bị từ chối', 'warn'], indeterminate: ['chưa rõ kết quả', 'bad']};
const RESULTS = {running: ['Đang chạy', 'ok'], passed: ['Đạt', 'ok'], failed: ['Không đạt', 'bad'], stopped: ['Đã dừng', 'muted'], unknown: ['Chưa rõ', 'warn']};
const UNKNOWN = 'chưa rõ';
let form = null, names = {tasks: {}, maps: {}}, state = null, detail = null, received = 0, busy = false;
const sent = new Map(), panels = new Map();

async function api(path, body, again) {
  const reply = await fetch(path, body === undefined ? {signal: AbortSignal.timeout(10000)} : {
    method: 'POST', body: JSON.stringify(body), signal: AbortSignal.timeout(10000),
    headers: {'Content-Type': 'application/json', 'X-Form-Token': form || ''}});
  const data = await reply.json();
  // The token changes when the dashboard restarts: fetch the new one and send once more.
  if (reply.status === 403 && body !== undefined && !again) { form = (await api('/api/session')).form; return api(path, body, true); }
  if (!reply.ok) throw new Error(data.error);
  return data;
}
const message = e => e.name === 'TimeoutError' || e instanceof TypeError ? 'Không kết nối được dashboard' : e.message;
let toastTimer;
function toast(text) {
  $('toast').textContent = text; $('toast').classList.add('show');
  clearTimeout(toastTimer); toastTimer = setTimeout(() => $('toast').classList.remove('show'), 4000);
}
const duration = s => s < 60 ? `${Math.max(0, Math.round(s))} giây` : s < 3600 ? `${Math.floor(s / 60)} phút` : s < 86400 ? `${Math.floor(s / 3600)} giờ ${Math.floor(s % 3600 / 60)} phút` : `${Math.floor(s / 86400)} ngày`;
const ago = ms => duration((Date.now() - ms) / 1000) + ' trước';
const clock = ms => new Date(ms).toLocaleString('vi-VN', {hour12: false});
const label = (map, key) => map[key] || [key, 'muted'];
const named = (table, id) => id === null || id === undefined ? UNKNOWN : table[id] ? `${id} · ${table[id].trim()}` : String(id);

function ask(title, text, yes) {
  return new Promise(done => {
    const box = $('confirm');
    $('confirm-title').textContent = title; $('confirm-text').textContent = text; $('confirm-yes').textContent = yes;
    let answer = false;
    $('confirm-yes').onclick = () => { answer = true; box.close(); };
    $('confirm-no').onclick = () => box.close();
    box.onclose = () => done(answer);
    box.showModal(); $('confirm-no').focus();
  });
}
async function botAction(cluster, bot, action, now = false) {
  if (now && !await ask(`Dừng ngay ${bot.id}?`, 'Bot đang làm dở một bước. Dừng ngay có thể để lại thao tác chưa rõ kết quả, khi đó bot sẽ không chạy lại được.', 'Dừng ngay')) return;
  if (action === 'stop' && !now && !await ask(`Dừng ${bot.id}?`, 'Bot sẽ làm xong bước hiện tại rồi thoát game.', 'Dừng bot')) return;
  try {
    const r = await api('/api/bot-action', {cluster, id: bot.id, action, now});
    if (r.waiting) toast(`${bot.id} sẽ ${ACTIONS[action].toLowerCase()} sau khi làm xong bước hiện tại`);
    else { sent.set(cluster + '/' + bot.id, {action, at: Date.now()}); toast(`Đã gửi lệnh "${ACTIONS[action]}" tới ${bot.id}`); }
  } catch (e) { toast(message(e)); }
  refresh(true);
}
async function botTrace(cluster, bot, on) {
  try { await api('/api/bot-trace', {cluster, id: bot, on}); toast(on ? `Đã bật trace cho ${bot}, có hiệu lực sau vài giây` : `Đã tắt trace cho ${bot}`); }
  catch (e) { toast(message(e)); }
  refresh(true);
}
// Behavior keeps one panel per open bot, so a refresh never wipes what the operator is typing.
const ORIGIN = o => o === 'default' ? 'mặc định' : o.startsWith('bot:') ? 'riêng bot này' :
  o.startsWith('group:') ? `theo nhóm ${o.slice(6)}` : o.startsWith('world:') ? `theo world ${o.slice(6)}` : o;
function behaviorPanel(now, data) {
  const box = now.behaviorBox ||= el('div', {class: 'behavior'});
  if (!data || box.contains(document.activeElement) || now.behaviorSaving) return box;
  const editable = Boolean(now.cluster);
  const save = async (key, value) => {
    now.behaviorSaving = true;
    try { await api('/api/bot-behavior', {cluster: now.cluster, id: now.id, key, value});
      toast(value === null ? 'Đã đưa về mặc định; bot áp dụng ở bước kế tiếp' : 'Đã lưu; bot áp dụng ở bước kế tiếp'); }
    catch (e) { toast(message(e)); }
    finally { now.behaviorSaving = false; document.activeElement?.blur(); refresh(true); }
  };
  const line = row => {
    const input = row.kind === 'switch'
      ? el('input', {type: 'checkbox', checked: row.value === 'enabled', disabled: !editable, ariaLabel: row.label})
      : row.kind === 'choice'
        ? el('select', {disabled: !editable, ariaLabel: row.label}, row.options.map(([value, textContent]) => el('option', {value, textContent, selected: value === row.value})))
        : el('input', {type: 'number', min: row.min, max: row.max, step: 1, value: row.value, placeholder: row.note || '', disabled: !editable, ariaLabel: row.label});
    const value = () => row.kind === 'switch' ? (input.checked ? 'enabled' : 'disabled') : input.value.trim();
    const store = el('button', {textContent: 'Lưu', disabled: true, on: {click: () => value() === '' ? save(row.key, null) : save(row.key, value())}});
    input.addEventListener(row.kind === 'number' ? 'input' : 'change', () => { store.disabled = value() === row.value; });
    return el('tr', {}, el('td', {data: {l: 'Hành vi'}}, row.label, row.note ? el('div', {class: 'muted', textContent: row.note}) : null),
      el('td', {data: {l: 'Giá trị'}}, input),
      el('td', {data: {l: 'Nguồn'}, class: row.own ? 'ok' : 'muted', textContent: ORIGIN(row.origin)}),
      el('td', {}, editable ? el('div', {class: 'bar'}, store, row.own ? el('button', {textContent: 'Về mặc định', on: {click: () => save(row.key, null)}}) : null) : null));
  };
  // Groups stay folded; the summary line says what is set without opening them.
  const opened = now.behaviorOpen ||= new Set();
  const group = (key, title, brief, ...x) => el('details', {class: 'group', open: opened.has(key), on: {toggle: e => { opened[e.target.open ? 'add' : 'delete'](key); }}},
    el('summary', {}, el('b', {}, title), el('span', {class: 'muted', textContent: brief})), ...x);
  const short = row => row.kind === 'switch' ? `${row.label}: ${row.value === 'enabled' ? 'bật' : 'tắt'}` :
    row.kind === 'choice' ? row.options.find(o => o[0] === row.value)?.[1] : `${row.label}: ${row.value || 'theo bản chạy'}`;
  const acts = data.activities.rows, on = acts.filter(a => a.on);
  const swap = (i, j) => { const ids = acts.map(a => a.id); [ids[i], ids[j]] = [ids[j], ids[i]]; save('activity_order', ids.join(',')); };
  const activities = el('ol', {class: 'activities'}, acts.map((a, i) => el('li', {},
    el('label', {}, el('input', {type: 'checkbox', checked: a.on, disabled: !editable || !a.playable, ariaLabel: a.label,
      on: {change: e => save(a.id, e.target.checked ? 'enabled' : 'disabled')}}),
      el('span', {}, a.label, a.playable ? null : el('span', {class: 'muted', textContent: ' chưa hỗ trợ'}), a.note ? el('span', {class: 'warn note', textContent: a.note}) : null)),
    editable ? el('span', {class: 'bar'},
      el('button', {textContent: '↑', ariaLabel: `Đưa ${a.label} lên trước`, disabled: i === 0, on: {click: () => swap(i, i - 1)}}),
      el('button', {textContent: '↓', ariaLabel: `Đưa ${a.label} xuống sau`, disabled: i === acts.length - 1, on: {click: () => swap(i, i + 1)}})) : null)));
  const history = data.history.map(h => `${clock(h.at_ms)}  ${h.scope}:${h.subject}  ${h.key}: ${h.old_value ?? '(mặc định)'} → ${h.new_value ?? '(mặc định)'}  (${h.actor})`);
  box.replaceChildren(...[el('h3', {textContent: 'Cấu hình bot'}),
    editable ? null : el('p', {class: 'muted', textContent: 'Lượt chạy chỉ xem, không sửa được.'}),
    group('activity', 'Hoạt động', on.length ? on.map(a => a.label).join(' → ') : 'chưa bật hoạt động nào',
      el('p', {class: 'muted', textContent: 'Khi nhiều hoạt động cùng làm được, bot làm mục xếp trên. Bot xong thao tác đang dở rồi mới đổi.'}), activities,
      editable && data.activities.origin.startsWith('bot:') ? el('button', {textContent: 'Về thứ tự mặc định', on: {click: () => save('activity_order', null)}}) : null),
    ...data.groups.map(([key, title]) => { const mine = data.rows.filter(r => r.group === key);
      return group(key, title, mine.slice(0, 3).map(short).join(' · '), el('table', {}, el('tbody', {}, mine.map(line)))); }),
    history.length ? el('details', {open: now.historyOpen, on: {toggle: e => { now.historyOpen = e.target.open; }}},
      el('summary', {}, `Lịch sử thay đổi (${history.length})`), el('pre', {textContent: history.join('\n')})) : null].filter(Boolean));
  return box;
}
async function clusterAction(cluster, action) {
  const online = cluster.bots.filter(b => b.desired === 'online').length;
  if (action === 'stop' && !await ask(`Tắt cụm ${cluster.name}?`, `${online} bot đang chạy sẽ làm xong bước hiện tại rồi thoát game, có thể mất vài phút. Khi bật lại cụm, các bot này tự chạy tiếp.`, 'Tắt cụm')) return;
  try { await api('/api/cluster-action', {cluster: cluster.id, action}); toast(action === 'start' ? 'Đang bật cụm' : 'Đang tắt cụm'); }
  catch (e) { toast(message(e)); }
  refresh(true);
}
const leave = (cluster, bot) => state.clusters.find(c => c.id === cluster)?.leaving[bot.id];
function buttons(cluster, bot, alive) {
  const b = (action, usable, cls) => el('button', {class: cls, disabled: !alive || !usable, textContent: ACTIONS[action],
    title: alive ? '' : 'Manager đang tắt', on: {click: () => botAction(cluster, bot, action)}});
  const run = bot.desired === 'online', leaving = leave(cluster, bot);
  if (leaving && !leaving.error) return el('div', {class: 'bar'}, el('button', {class: 'danger', disabled: !alive, textContent: 'Dừng ngay', on: {click: () => botAction(cluster, bot, 'stop', true)}}));
  return el('div', {class: 'bar'}, bot.desired === 'paused' ? b('resume', true) : b('start', !run),
    b('pause', run), b('drain', run), b('stop', bot.desired !== 'offline', 'danger'));
}
// Mở kênh xem ở tab mới; trang host tự lấy vé. Bot chưa online thì nút mờ, có giải thích.
function watchButton(cluster, bot) {
  const label = 'Xem trong game';
  if (!cluster || !bot.watch) return el('span', {class: 'watch off', title: cluster && bot.state === 'online' ? 'Worker chưa mở kênh xem' : 'Bot chưa online'}, el('button', {disabled: true, textContent: label}));
  return el('a', {class: 'watch button', href: `/watch-page/${encodeURIComponent(bot.id)}?cluster=${encodeURIComponent(cluster)}`, target: '_blank', rel: 'noopener', textContent: label});
}
const stateText = bot => { const [text, tone] = label(STATES, bot.state); return el('span', {class: 'state ' + tone, textContent: text}); };
function actionText(bot) {
  if (!bot.action) return el('span', {class: 'muted', textContent: 'Chưa có'});
  const [text, tone] = label(OUTCOMES, bot.action.status);
  return el('span', {}, `${STEPS[bot.action.operation] || bot.action.operation} `, el('span', {class: tone, textContent: text}),
    el('span', {class: 'muted', textContent: ago(bot.action.at)}));
}
function order(cluster, bot) {
  const key = cluster + '/' + bot.id, note = sent.get(key), leaving = leave(cluster, bot);
  if (leaving) return el('span', {class: 'note ' + (leaving.error ? 'bad' : 'warn'), textContent: leaving.error || `Sẽ ${ACTIONS[leaving.action].toLowerCase()} khi xong bước hiện tại (${duration(Date.now() / 1000 - leaving.since)})`});
  if (!note) return null;
  const want = {start: 'online', resume: 'online', pause: 'paused', drain: 'draining', stop: 'offline'}[note.action];
  const done = want === 'online' ? bot.state === 'online' : bot.state === want;
  if (done || Date.now() - note.at > 120000) { sent.delete(key); return null; }
  return el('span', {class: 'muted', textContent: `Đã gửi "${ACTIONS[note.action]}", đang chờ bot`});
}
function botRows(list, source, alive) {
  const cell = (name, ...x) => el('td', {data: {l: name}}, el('span', {}, ...x));
  return list.map(bot => el('tr', {},
    cell('Bot', el('button', {class: 'link', textContent: bot.id, on: {click: () => openDetail({...source, id: bot.id})}}),
      el('span', {class: 'muted', textContent: bot.role ? `role ${bot.role}` : 'chưa có role'})),
    cell('Trạng thái', stateText(bot), source.cluster ? order(source.cluster, bot) : null,
      DESIRED[bot.desired] && source.cluster ? el('span', {class: 'muted', textContent: `Đặt: ${DESIRED[bot.desired]}${bot.trace ? ' · Đang trace' : ''}`}) : null),
    cell('Cấp', String(bot.level ?? UNKNOWN)), cell('Map', named(names.maps, bot.map)),
    cell('Nhiệm vụ', named(names.tasks, bot.task)), cell('Việc gần nhất', actionText(bot)),
    source.cluster ? el('td', {}, buttons(source.cluster, bot, alive)) : null));
}
const HEAD = ['Bot', 'Trạng thái', 'Cấp', 'Map', 'Nhiệm vụ', 'Việc gần nhất'];
const botTable = (rows, control) => el('table', {}, el('thead', {}, el('tr', {}, [...HEAD, ...(control ? ['Điều khiển'] : [])].map(h => el('th', {textContent: h})))), el('tbody', {}, rows));

function processBox(title, p, extra) {
  return el('div', {}, title, el('b', {class: p ? 'ok' : 'bad', textContent: p ? 'Đang chạy' : 'Đã tắt'}),
    el('span', {class: 'muted', textContent: p ? `PID ${p.pid} · ${duration(p.uptime)} · CPU ${p.cpu === null ? '…' : p.cpu.toLocaleString('vi-VN') + '%'} · RAM ${(p.rss / 1048576).toFixed(0)} MB` : ''}), extra);
}
// The frame holding inputs is built once; only the parts below it are replaced on refresh.
function panel(cluster) {
  if (panels.has(cluster.id)) return panels.get(cluster.id);
  const p = {search: el('input', {type: 'search', placeholder: 'Tìm bot', ariaLabel: 'Tìm bot', on: {input: draw}}),
    filter: el('select', {ariaLabel: 'Lọc trạng thái', on: {change: draw}}, el('option', {value: '', textContent: 'Mọi trạng thái'}),
      Object.entries(STATES).map(([k, v]) => el('option', {value: k, textContent: v[0]}))),
    top: el('div'), list: el('div'), count: el('span', {class: 'muted'})};
  p.root = el('section', {}, p.top, el('div', {class: 'bar filters'}, p.search, p.filter, p.count), p.list);
  panels.set(cluster.id, p);
  $('clusters').append(p.root);
  return p;
}
// Replacing nodes would drop keyboard focus, so put it back on the same control.
function keepFocus(root, change) {
  const focusable = () => [...root.querySelectorAll('button,summary')];
  const active = document.activeElement, at = focusable().indexOf(active), text = active?.textContent;
  change();
  // A reused node (the behavior panel) is moved, not rebuilt: give its focus back.
  if (active && active !== document.body && document.contains(active) && document.activeElement !== active) { active.focus({preventScroll: true}); return; }
  if (at >= 0) { const all = focusable(); (all[at]?.textContent === text ? all[at] : all.find(b => b.textContent === text))?.focus({preventScroll: true}); }
}
function draw() {
  if (!state) return;
  for (const c of state.clusters) {
    const p = panel(c), op = c.operation;
    const alerts = c.alerts.map(a => el('li', {class: a.level === 'error' ? 'bad' : 'warn', textContent: (a.bot ? a.bot + ': ' : '') + a.text}));
    if (op && !op.running && op.ok === false) alerts.unshift(el('li', {class: 'bad', textContent: `${op.action === 'start' ? 'Bật' : 'Tắt'} cụm lỗi: ${op.text}`}));
    const online = c.bots.filter(b => b.state === 'online').length;
    keepFocus(p.top, () => p.top.replaceChildren(
      el('div', {class: 'bar'}, el('h2', {textContent: c.name}), op?.running ? el('span', {class: 'warn', textContent: op.text + '…'}) : null,
        el('button', {textContent: 'Log worker', on: {click: () => openLog(c, 'worker')}}), el('button', {textContent: 'Log manager', on: {click: () => openLog(c, 'manager')}}),
        el('button', {class: 'primary', textContent: 'Bật cụm', disabled: op?.running || (c.manager && c.worker), on: {click: () => clusterAction(c, 'start')}}),
        el('button', {class: 'danger', textContent: 'Tắt cụm', disabled: op?.running || (!c.manager && !c.worker), on: {click: () => clusterAction(c, 'stop')}})),
      el('div', {class: 'facts'}, processBox('Manager', c.manager), processBox('Worker', c.worker),
        el('div', {}, 'Bot đang chơi', el('b', {textContent: `${online} / ${c.bots.length}`}), el('span', {class: 'muted', textContent: `${c.bots.filter(b => b.desired === 'online').length} bot đặt "Chạy"`}))),
      alerts.length ? el('ul', {class: 'alerts'}, alerts) : el('p', {class: 'ok', textContent: 'Không có cảnh báo.'})));
    const q = p.search.value.trim().toLowerCase(), want = p.filter.value;
    const shown = c.bots.filter(b => (!want || b.state === want) && (!q || `${b.id} ${b.account} ${b.role || ''}`.toLowerCase().includes(q)));
    p.count.textContent = shown.length === c.bots.length ? '' : `${shown.length} / ${c.bots.length} bot`;
    keepFocus(p.list, () => p.list.replaceChildren(shown.length ? botTable(botRows(shown, {cluster: c.id}, !!c.manager), true) :
      el('p', {class: 'muted', textContent: c.bots.length ? 'Không có bot khớp bộ lọc.' : 'Chưa có bot nào trong cụm.'})));
  }
  $('runs-section').hidden = !state.runs.length;
  keepFocus($('runs'), () => $('runs').replaceChildren(el('table', {}, el('thead', {}, el('tr', {}, ['Lượt', 'Kết quả', 'Nhiệm vụ xong', 'Cập nhật'].map(h => el('th', {textContent: h})))),
    el('tbody', {}, state.runs.map(r => { const [text, tone] = label(RESULTS, r.result);
      return el('tr', {}, el('td', {data: {l: 'Lượt'}}, el('span', {}, el('button', {class: 'link', textContent: r.name, on: {click: () => openRun(r.name)}}))),
        el('td', {data: {l: 'Kết quả'}}, el('span', {}, el('span', {class: 'state ' + tone, textContent: text}), r.reason ? el('span', {class: 'muted', textContent: r.reason}) : null)),
        el('td', {class: 'num', data: {l: 'Nhiệm vụ xong'}}, String(r.tasks)), el('td', {data: {l: 'Cập nhật'}}, r.at ? clock(r.at * 1000) : UNKNOWN)); })))));
}
function show(title, next) {
  detail = next; $('detail-title').textContent = title; $('detail-body').replaceChildren(el('p', {class: 'muted', textContent: 'Đang tải…'}));
  if (!$('detail').open) $('detail').showModal();
  refreshDetail();
}
const openDetail = source => show(source.id, {kind: 'bot', ...source});
const openRun = name => show('Lượt ' + name, {kind: 'run', run: name});
const openLog = (c, role) => show(`Log ${role} · ${c.name}`, {kind: 'log', cluster: c.id, role});
const openTrace = (source, file) => show(`Trace · ${source.id}`, {kind: 'trace', cluster: source.cluster, run: source.run, id: source.id, file});
const GROUPS = {'': 'Mọi loại dòng', 'intent|log|fault|trace': 'Thao tác và log', 'hunt|cast|hit|state': 'Đánh quái và trạng thái', 'send|recv|phase': 'Gói tin và kết nối'};
const size = n => n < 1048576 ? `${Math.ceil(n / 1024)} KB` : `${(n / 1048576).toLocaleString('vi-VN', {maximumFractionDigits: 1})} MB`;
// Built once so typing in the filter survives refreshes; only the lines and labels are updated.
function traceBar(now, bot, files) {
  const open = file => el('button', {textContent: file === 'live' ? 'Xem trace' : 'Xem trace lúc lỗi', on: {click: () => openTrace(now, file)}});
  return el('div', {}, el('h3', {textContent: 'Trace'}), el('div', {class: 'bar'},
    now.cluster ? el('button', {textContent: bot.trace ? 'Tắt trace' : 'Bật trace', ariaPressed: String(bot.trace), on: {click: () => botTrace(now.cluster, bot.id, !bot.trace)}}) : null,
    bot.trace || files.live ? open('live') : null, files.fault ? open('fault') : null,
    el('span', {class: 'muted', textContent: [bot.trace && now.cluster ? 'Đang ghi' : '', files.live ? size(files.live.size) : '',
      files.fault ? `Lỗi gần nhất ${ago(files.fault.at * 1000)}` : 'Chưa ghi nhận lỗi'].filter(Boolean).join(' · ')})));
}
function traceView(now) {
  const v = now.view = {lines: [], box: el('pre', {tabIndex: 0}), note: el('p', {class: 'muted'}),
    toggle: now.cluster ? el('button', {on: {click: () => botTrace(now.cluster, now.id, !v.on)}}) : null,
    file: el('select', {ariaLabel: 'Chọn trace', on: {change: () => { now.file = v.file.value; v.lines = []; paintTrace(now); refreshDetail(); }}},
      el('option', {value: 'live', textContent: 'Ghi liên tục'}), el('option', {value: 'fault', textContent: 'Lúc bot lỗi'})),
    group: el('select', {ariaLabel: 'Loại dòng', on: {change: () => paintTrace(now)}}, Object.entries(GROUPS).map(([value, textContent]) => el('option', {value, textContent}))),
    search: el('input', {type: 'search', placeholder: 'Lọc dòng', ariaLabel: 'Lọc dòng', on: {input: () => paintTrace(now)}}),
    save: el('a', {textContent: 'Tải về', download: ''})};
  v.file.value = now.file;
  $('detail-body').replaceChildren(el('div', {class: 'bar filters'}, el('button', {textContent: '← Về bot', on: {click: () => openDetail(now)}}), v.toggle, v.file, v.group, v.search, v.save), v.note, v.box);
}
function paintTrace(now) {
  const v = now.view, q = v.search.value.trim().toLowerCase(), kind = v.group.value && new RegExp(`^\\S+ (${v.group.value}) |^===`);
  const shown = v.lines.filter(l => (!kind || kind.test(l)) && (!q || l.toLowerCase().includes(q)));
  const follow = v.box.scrollHeight - v.box.scrollTop - v.box.clientHeight < 40;
  // 2026-12-20T18:34:05.123+0700 hit ... -> 18:34:05.123 hit ...
  v.box.textContent = shown.map(l => l.startsWith('===') ? '\n' + l : l.replace(/^[\d-]+T([\d:.]+)[+-]\d{4} /, '$1  ')).join('\n').trim() ||
    (v.lines.length ? 'Không có dòng khớp bộ lọc.' : now.file === 'live' ? 'Chưa có trace. Bật công tắc để bắt đầu ghi.' : 'Chưa có lần lỗi nào được ghi.');
  if (follow) v.box.scrollTop = v.box.scrollHeight;
}
const logLine = l => (l.at ? new Date(l.at * 1000).toLocaleTimeString('vi-VN', {hour12: false}) + '  ' : '') + l.text;
function logBox(lines) {
  const old = $('detail-body').querySelector('pre'), follow = !old || old.scrollHeight - old.scrollTop - old.clientHeight < 40, top = old?.scrollTop || 0;
  const box = el('pre', {tabIndex: 0, textContent: lines.map(logLine).join('\n') || 'Chưa có dòng log nào.'});
  requestAnimationFrame(() => { box.scrollTop = follow ? box.scrollHeight : top; });
  return box;
}
async function refreshDetail() {
  const now = detail; if (!now || now.loading) return;
  const selected = getSelection();  // do not wipe text being copied
  if (!selected.isCollapsed && $('detail-body').contains(selected.anchorNode)) return;
  now.loading = true;
  try {
    const query = extra => '?' + new URLSearchParams({...(now.cluster ? {cluster: now.cluster} : {run: now.run}), ...extra});
    let body;
    if (now.kind === 'trace') {
      if (!now.view) traceView(now);
      const v = now.view, file = now.file, data = await api('/api/trace' + query({id: now.id, file}));
      if (detail !== now || now.file !== file) return;
      v.on = !!state.clusters.find(c => c.id === now.cluster)?.bots.find(b => b.id === now.id)?.trace;
      if (v.toggle) { v.toggle.textContent = v.on ? 'Tắt trace' : 'Bật trace'; v.toggle.ariaPressed = String(v.on); }
      v.save.href = '/api/trace-file' + query({id: now.id, file}); v.save.hidden = !data.lines.length;
      v.note.textContent = (now.cluster ? v.on ? 'Đang ghi trace. ' : 'Trace đang tắt. ' : '') + (data.cut ? 'Chỉ hiện phần mới nhất, tải về để xem đủ.' : '');
      if (v.lines.length !== data.lines.length || v.lines.at(-1) !== data.lines.at(-1)) { v.lines = data.lines; paintTrace(now); }
      else if (!v.lines.length) paintTrace(now);
      return;
    }
    if (now.kind === 'log') {
      const data = await api('/api/log' + query({role: now.role}));
      body = [logBox(data.lines)];
    } else if (now.kind === 'run') {
      const [run, log] = await Promise.all([api('/api/run?' + new URLSearchParams({run: now.run})), api('/api/log' + query({role: 'worker'}))]);
      body = [run.db_error ? el('p', {class: 'bad', textContent: run.db_error}) : botTable(botRows(run.bots, {run: now.run}, false), false),
        el('h3', {textContent: 'Log worker'}), logBox(log.lines)];
    } else {
      const d = await api('/api/bot' + query({id: now.id})), b = d.bot, c = b.counts;
      const cluster = now.cluster && state.clusters.find(x => x.id === now.cluster);
      const item = (name, value) => el('div', {}, name, el('b', {}, value));
      const opened = new Set([...$('detail-body').querySelectorAll('details[open]')].map(x => x.dataset.key));
      const fold = (key, title, ...x) => el('details', {data: {key}, open: opened.has(key)}, el('summary', {}, title), ...x);
      body = [now.run ? el('button', {textContent: '← Về lượt ' + now.run, on: {click: () => openRun(now.run)}}) : buttons(now.cluster, b, !!cluster?.manager),
        now.run ? null : watchButton(now.cluster, b),
        el('div', {class: 'facts'}, item('Trạng thái', stateText(b)), item('Cấp · EXP', `${b.level ?? UNKNOWN} · ${b.xp ?? UNKNOWN}`),
          item('Map', named(names.maps, b.map)), item('Nhiệm vụ', named(names.tasks, b.task)), item('Nhiệm vụ đã xong', String(c.tasks)),
          item('Lượt đánh trúng · Nhặt đồ', `${c.hits} · ${c.loot}`), item('Dùng thuốc · Hồi sinh', `${c.potions} · ${c.revives}`), item('Lần kết nối lại do lỗi', String(b.retries))),
        el('p', {class: 'muted', textContent: `Tài khoản ${b.account} · nhóm ${b.group} · DB cập nhật ${ago(b.updated_at)}`}),
        traceBar(now, b, d.trace_files),
        behaviorPanel(now, d.behavior),
        el('h3', {textContent: 'Các bước gần nhất'}), d.steps.length ? el('table', {}, el('tbody', {}, d.steps.slice(0, 30).map(s => { const [text, tone] = label(OUTCOMES, s.status);
          return el('tr', {}, el('td', {data: {l: 'Lúc'}}, clock(s.at)), el('td', {data: {l: 'Việc'}}, el('span', {}, fold(s.id, STEPS[s.operation] || s.operation, el('pre', {textContent: `${s.before}\n→ ${s.result || '(chưa có phản hồi)'}`})))),
            el('td', {data: {l: 'Kết quả'}, class: tone}, text)); }))) : el('p', {class: 'muted', textContent: 'Bot chưa làm gì.'}),
        el('h3', {textContent: 'Lệnh và quyền chạy'}), fold('audit', `${d.audit.length} dòng gần nhất`, el('pre', {textContent: d.audit.map(a => `${clock(a.at_ms)}  ${a.action}  ${a.detail}`).join('\n')})),
        d.config && Object.keys(d.config).length ? [el('h3', {textContent: 'Cấu hình đang áp dụng'}), fold('config', `${Object.keys(d.config).length} mục`, el('pre', {textContent: Object.entries(d.config).map(([k, v]) => `${k} = ${v.value}  (${v.origin})`).join('\n')}))] : null,
        el('h3', {textContent: 'Log'}), d.log_complete ? null : el('p', {class: 'muted', textContent: 'Bản worker này không ghi tên bot ở mọi dòng, nên chỉ lọc được các dòng có tên hoặc role của bot này.'}), logBox(d.log)].flat();
    }
    if (detail === now) keepFocus($('detail-body'), () => $('detail-body').replaceChildren(...body.filter(Boolean)));
  } catch (e) { if (detail === now) $('detail-body').replaceChildren(el('p', {class: 'bad', textContent: message(e)})); }
  finally { now.loading = false; }
}
async function refresh(now) {
  if (!form || busy || (document.hidden && !now)) return;
  busy = true;
  try { state = await api('/api/state'); received = Date.now(); draw(); await refreshDetail(); }
  catch {}
  finally { busy = false; age(); }
}
function age() {
  const late = (Date.now() - received) / 1000;
  $('fresh').className = late > 8 ? 'stale' : '';
  $('fresh').textContent = !received ? 'Đang tải…' : late > 8 ? `Mất kết nối, số liệu cũ ${duration(late)}` : 'Đang cập nhật trực tiếp';
}
async function open() {
  try { form = (await api('/api/session')).form; names = await api('/api/names'); refresh(true); }
  catch { form = null; age(); setTimeout(open, 3000); }
}
$('detail-close').onclick = () => $('detail').close();
$('detail').addEventListener('close', () => { detail = null; });
document.addEventListener('visibilitychange', () => refresh(true));
setInterval(refresh, 2000); setInterval(() => { if (form) age(); }, 1000);
open();
