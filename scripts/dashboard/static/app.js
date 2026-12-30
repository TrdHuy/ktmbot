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
const STATES = {online: ['Đang chơi', 'ok'], starting: ['Đang vào game', 'warn'], disconnected: ['Mất kết nối, chờ bật lại', 'bad'],
  stopping: ['Đang dừng', 'warn'], lost: ['Mất worker', 'bad'], quarantined: ['Bị cách ly', 'bad'],
  paused: ['Tạm dừng', 'muted'], draining: ['Đã rút', 'muted'], offline: ['Đã dừng', 'muted']};
const DESIRED = {online: 'Chạy', paused: 'Tạm dừng', draining: 'Rút', offline: 'Dừng'};
const ACTIONS = {start: 'Chạy', pause: 'Tạm dừng', resume: 'Chạy tiếp', drain: 'Rút', stop: 'Dừng'};
const STEPS = {'b1.move': 'Di chuyển', 'b1.move.portal': 'Qua cổng', 'b1.combat.cast': 'Đánh quái', 'b1.loot.take': 'Nhặt đồ',
  'b1.potion.use': 'Dùng thuốc', 'b1.revive.town': 'Hồi sinh', 'b1.recover.sit': 'Ngồi hồi máu', 'b3.attributes.allocate': 'Cộng điểm',
  'main.quest.open': 'Nói chuyện NPC', 'main.quest.offer': 'Xem nhiệm vụ', 'main.quest.accept': 'Nhận nhiệm vụ',
  'main.quest.turnin': 'Trả nhiệm vụ', 'main.quest.complete': 'Xong nhiệm vụ', 'main.quest.answer': 'Trả lời câu hỏi',
  'main.quest.use-item': 'Dùng vật phẩm', 'main.quest.shop-open': 'Mở cửa hàng', 'main.quest.shop-select': 'Chọn cửa hàng',
  'main.quest.buy-item': 'Mua đồ', 'main.supply.buy-food': 'Mua thức ăn', 'b4.food.use': 'Ăn',
  'movement.travel': 'Đi Xa Phu', 'loot.gather': 'Hái vật', 'economy.buy': 'Mua đồ', 'economy.sell': 'Bán đồ', 'economy.equip': 'Mặc đồ',
  'economy.unequip': 'Tháo đồ', 'economy.enhance': 'Cường hóa', 'economy.craft': 'Chế đồ', 'army.turnin': 'Trả nhiệm vụ Nghĩa Quân',
  'army.cancel': 'Hủy nhiệm vụ Nghĩa Quân', 'build.join_faction': 'Vào phái', 'gift.claim': 'Nhận quà hằng ngày'};
// Người vận hành phải xem gì trong game trước khi gỡ một thao tác treo.
const CHECKS = {'economy.buy': 'Xem túi đã có món cần mua chưa và bạc đã trừ chưa', 'economy.sell': 'Xem món còn trong túi không và bạc đã cộng chưa',
  'economy.enhance': 'Xem cấp cường hóa của món đồ, số Huyền Tinh và bạc', 'economy.craft': 'Xem túi đã có đồ chế chưa và nguyên liệu còn không',
  'economy.equip': 'Xem món đồ đang mặc hay trong túi', 'economy.unequip': 'Xem món đồ đang mặc hay trong túi',
  'main.quest.complete': 'Xem bảng nhiệm vụ và phần thưởng', 'main.quest.answer': 'Xem bảng nhiệm vụ và phần thưởng', 'army.turnin': 'Xem nhiệm vụ Nghĩa Quân và phần thưởng',
  'b4.food.use': 'Xem số thức ăn còn trong túi', 'b1.potion.use': 'Xem số bình còn trong túi', 'main.quest.use-item': 'Xem vật phẩm nhiệm vụ còn trong túi không',
  'movement.travel': 'Xem nhân vật đang ở map nào và bạc đã trừ chưa', 'build.join_faction': 'Xem nhân vật đang ở phái nào'};
const OUTCOMES = {pending: ['đang chờ', 'muted'], confirmed: ['thành công', 'ok'], rejected: ['bị từ chối', 'warn'], indeterminate: ['chưa rõ kết quả', 'bad'], released: ['người vận hành đã gỡ', 'muted'], superseded: ['đổi hướng', 'muted']};
const RESULTS = {running: ['Đang chạy', 'ok'], passed: ['Đạt', 'ok'], failed: ['Không đạt', 'bad'], stopped: ['Đã dừng', 'muted'], unknown: ['Chưa rõ', 'warn']};
const UNKNOWN = 'chưa rõ';
let form = null, names = {tasks: {}, maps: {}, skills: {}}, state = null, detail = null, received = 0, busy = false;
const sent = new Map(), panels = new Map();

async function api(path, body, again) {
  const reply = await fetch(path, body === undefined ? {signal: AbortSignal.timeout(10000)} : {
    method: 'POST', body: JSON.stringify(body), signal: AbortSignal.timeout(10000),
    headers: {'Content-Type': 'application/json', 'X-Form-Token': form || ''}});
  const data = await reply.json();
  // The token changes when the dashboard restarts: fetch the new one and send once more.
  if (reply.status === 403 && body !== undefined && !again) { form = (await api('/api/session')).form; return api(path, body, true); }
  if (!reply.ok) throw Object.assign(new Error(data.error), {status: reply.status, problems: data.problems || []});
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
  if (bot.control && ['pause', 'drain', 'stop'].includes(action) &&
    !await ask(`Có người đang điều khiển ${bot.id}`, 'Có người đang điều khiển bot này. Dừng sẽ ngắt người đó.', ACTIONS[action])) return;
  if (now && !await ask(`Dừng ngay ${bot.id}?`, 'Bot đang làm dở một bước. Dừng ngay có thể để lại thao tác chưa rõ kết quả. Lần chạy sau bot sẽ đối chiếu với server; không kết luận được thì bot bị cách ly tới khi có người gỡ.', 'Dừng ngay')) return;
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
// Form sinh từ schema (data.groups, data.advanced do dashboard dựng từ GET /behavior/schema): không có khóa nào viết ở đây.
const ORIGIN = o => !o ? 'chưa rõ' : o === 'default' ? 'mặc định' : o.startsWith('bot:') ? 'riêng bot này' :
  o.startsWith('group:') ? `theo nhóm ${o.slice(6)}` : o.startsWith('world:') ? `theo world ${o.slice(6)}` : o;
const SCOPE_TEXT = {bot: 'Riêng bot này', group: 'Nhóm', world: 'World'};
const showValue = (row, v) => v === null || v === undefined ? 'chưa rõ' : row.type === 'boolean' ? (v ? 'bật' : 'tắt') :
  row.type === 'choice' ? (row.options.find(o => o[0] === v)?.[1] ?? v) :
  row.type === 'list' ? (v.length ? v.map(x => row.options.find(o => o[0] === x)?.[1] ?? x).join(', ') : '(trống)') :
  `${v}${row.unit ? ' ' + row.unit : ''}`;
// Số mili giây cho người đọc: 120000 là "2 phút", 500 là "0,5 giây".
const readableMs = v => {
  const ms = Math.abs(v), hours = Math.floor(ms / 3600000), minutes = Math.floor(ms % 3600000 / 60000), seconds = ms % 60000 / 1000;
  return (v < 0 ? '-' : '') + ([hours && `${hours} giờ`, minutes && `${minutes} phút`, seconds && `${String(seconds).replace('.', ',')} giây`].filter(Boolean).join(' ') || '0 giây');
};
// Ô nhập theo kiểu của khóa; trả {node, read()} với read() là giá trị JSON hoặc undefined khi chưa hợp lệ.
function behaviorInput(row, editable) {
  const v = row.value;
  if (row.type === 'boolean') {
    const node = el('input', {type: 'checkbox', checked: v === true, disabled: !editable, ariaLabel: row.label});
    return {node, read: () => node.checked, event: 'change'};
  }
  if (row.type === 'integer' || row.type === 'number') {
    const node = el('input', {type: 'number', min: row.min, max: row.max, step: row.type === 'integer' ? 1 : 'any', value: v ?? '',
      disabled: !editable, ariaLabel: row.label});
    const unit = row.unit ? el('span', {class: 'muted'}) : null;
    const read = () => node.value.trim() === '' || !Number.isFinite(Number(node.value)) ? undefined : Number(node.value);
    const explain = () => { if (unit) unit.textContent = row.unit === 'ms' && read() !== undefined ? `ms = ${readableMs(read())}` : row.unit; };
    node.addEventListener('input', explain);
    explain();
    return {node: el('span', {class: 'bar'}, node, unit),
      read, event: 'input'};
  }
  if (row.type === 'choice') {
    const node = el('select', {disabled: !editable, ariaLabel: row.label},
      row.options.map(([value, textContent]) => el('option', {value, textContent, selected: value === v})));
    return {node, read: () => node.value, event: 'change'};
  }
  // Danh sách: có enum hoặc gợi ý thì từng mục là một ô chọn; x-ordered thêm nút lên/xuống.
  const picks = row.options.length ? row.options : [...new Set([...(row.suggest || []), ...(v || [])])].map(x => [x, row.names?.[x] || x]);
  if (picks.length) {
    let order = [...(v || []), ...picks.map(p => p[0]).filter(x => !(v || []).includes(x))];
    const chosen = new Set(v || []);
    const list = el(row.ordered ? 'ol' : 'ul', {class: row.ordered ? 'activities' : 'chips'});
    const paint = () => list.replaceChildren(...order.map((id, i) => el('li', {},
      el('label', {}, el('input', {type: 'checkbox', checked: chosen.has(id), disabled: !editable, ariaLabel: picks.find(p => p[0] === id)?.[1] ?? id,
        on: {change: e => { chosen[e.target.checked ? 'add' : 'delete'](id); list.dispatchEvent(new Event('change')); }}}),
        el('span', {textContent: picks.find(p => p[0] === id)?.[1] ?? id})),
      row.ordered && editable ? el('span', {class: 'bar'},
        el('button', {textContent: '↑', ariaLabel: 'Đưa lên trước', disabled: i === 0, on: {click: () => { [order[i - 1], order[i]] = [order[i], order[i - 1]]; paint(); list.dispatchEvent(new Event('change')); }}}),
        el('button', {textContent: '↓', ariaLabel: 'Đưa xuống sau', disabled: i === order.length - 1, on: {click: () => { [order[i + 1], order[i]] = [order[i], order[i + 1]]; paint(); list.dispatchEvent(new Event('change')); }}})) : null)));
    paint();
    const extra = row.options.length ? null : el('input', {type: 'text', placeholder: 'thêm giá trị khác, cách nhau bởi dấu phẩy', disabled: !editable, ariaLabel: row.label});
    return {node: el('div', {}, list, extra), event: 'change',
      read: () => [...order.filter(x => chosen.has(x)), ...(extra ? extra.value.split(',').map(x => x.trim()).filter(x => x && !chosen.has(x)) : [])],
      listen: fn => { list.addEventListener('change', fn); extra?.addEventListener('input', fn); }};
  }
  const node = el('input', {type: 'text', value: (v || []).join(', '), disabled: !editable, ariaLabel: row.label, placeholder: 'các giá trị cách nhau bởi dấu phẩy'});
  return {node, read: () => node.value.split(',').map(x => x.trim()).filter(Boolean), event: 'input'};
}
function behaviorPanel(now, data, skills) {
  const box = now.behaviorBox ||= el('div', {class: 'behavior'});
  if (box.contains(document.activeElement) || now.behaviorSaving) return box;
  if (!data) {
    box.replaceChildren(el('h3', {textContent: 'Cấu hình hành vi'}),
      el('p', {class: 'muted', textContent: now.cluster ? 'Manager đang tắt: bật cụm để xem và sửa hành vi.' : 'Lượt chạy chỉ xem, không có manager để đọc config hành vi.'}));
    return box;
  }
  const editable = Boolean(now.cluster);
  const scope = now.behaviorScope ||= 'bot';
  // Khóa của bảng kỹ năng (#340) sửa ở mục "Kỹ năng"; nhóm và world chưa có bảng riêng nên vẫn hiện ở đây.
  const table_keys = scope === 'bot' ? Object.values(skills?.keys || {}) : [];
  const groups = data.groups.map(g => ({...g, rows: g.rows.filter(r => !table_keys.includes(r.key))})).filter(g => g.rows.length);
  const file = data.files[scope];
  const errors = now.behaviorErrors ||= {};
  const send = async (path, body, done) => {
    now.behaviorSaving = true;
    try { await api(path, {cluster: now.cluster, bot: now.id, scope, ...body}); for (const k of Object.keys(errors)) delete errors[k]; toast(done); }
    catch (e) {
      for (const k of Object.keys(errors)) delete errors[k];
      if (e.status === 422) for (const p of e.problems) errors[p.key || ''] = p.reason;
      toast(e.status === 409 ? 'Có người vừa sửa, tải lại' : message(e));
    }
    finally { now.behaviorSaving = false; document.activeElement?.blur(); refresh(true); }
  };
  const save = (key, value) => send('/api/bot-behavior', {patch: {[key]: value}, base: file.sha},
    value === null ? 'Đã bỏ giá trị riêng; bot áp dụng ở quyết định kế tiếp' : 'Đã lưu; bot áp dụng ở quyết định kế tiếp');
  // Contract bản config đang chạy: ô có lỗi trong file (problems của manager) cũng báo đỏ cạnh ô.
  const fileErrors = Object.fromEntries(data.problems.filter(p => p.key).map(p => [p.key, p.reason]));
  const known = Object.fromEntries((skills?.rows || []).map(r => [r.id, r.name]));
  const line = row => {
    if (row.suggested === 'skills') row = {...row, suggest: Object.keys(known), names: {...skills?.names, ...known}};
    const input = behaviorInput(row, editable);
    const wrong = errors[row.key] || fileErrors[row.key];
    const own = row.set_in.includes(scope);
    const store = el('button', {textContent: 'Lưu', disabled: true, on: {click: () => { const v = input.read(); if (v !== undefined) save(row.key, v); }}});
    const changed = () => { const v = input.read(); store.disabled = v === undefined || JSON.stringify(v) === JSON.stringify(row.value); };
    (input.listen || (fn => input.node.addEventListener(input.event, fn, true)))(changed);
    return el('tr', {class: wrong ? 'invalid' : null},
      el('td', {data: {l: 'Hành vi'}, title: row.description}, el('span', {textContent: row.label}), el('div', {class: 'muted small', textContent: row.key}),
        wrong ? el('div', {class: 'bad', role: 'alert', textContent: wrong}) : null),
      el('td', {data: {l: 'Giá trị'}}, input.node),
      el('td', {data: {l: 'Nguồn'}, class: row.origin.startsWith(scope + ':') ? 'ok' : 'muted', textContent: ORIGIN(row.origin)}),
      el('td', {}, editable ? el('div', {class: 'bar'}, store, own ? el('button', {textContent: 'Về mặc định', title: 'Bỏ giá trị đặt ở lớp này, dùng giá trị của lớp dưới', on: {click: () => save(row.key, null)}}) : null) : null));
  };
  const opened = now.behaviorOpen ||= new Set();
  const group = (key, title, brief, ...x) => el('details', {class: 'group', open: opened.has(key), on: {toggle: e => { opened[e.target.open ? 'add' : 'delete'](key); }}},
    el('summary', {}, el('b', {}, title), el('span', {class: 'muted', textContent: brief})), ...x);
  const table = rows => el('table', {}, el('tbody', {}, rows.map(line)));
  const brief = rows => { const mine = rows.filter(r => r.origin !== 'default'); return mine.length ? mine.slice(0, 3).map(r => `${r.label}: ${showValue(r, r.value)}`).join(' · ') : 'theo mặc định'; };
  const problems = [...data.problems, ...Object.values(data.files).flatMap(f => f.problems)];
  const other = errors[''] ? el('p', {class: 'bad', role: 'alert', textContent: errors['']}) : null;
  const history = data.history.map(h => { const d = h.detail || {};
    return el('li', {}, el('span', {textContent: `${clock(h.at_ms)}  ${h.subject}  ${JSON.stringify(d.patch ?? {})}  (${d.actor ?? '?'}) ${String(d.before_sha || '—').slice(0, 8)} → ${String(d.after_sha || '—').slice(0, 8)}`}),
      editable && d.scope === scope ? el('button', {textContent: 'Khôi phục', title: 'Ghi lại nội dung file trước lần sửa này', on: {click: () => send('/api/bot-behavior-rollback', {audit: h.id}, 'Đã khôi phục')}}) : null); });
  box.classList.toggle('broken', problems.length > 0);
  // File đúng mà bot chưa nhận bản mới quá 5 s (so checked_ms và lúc trang thấy lệch lần đầu): dòng vàng.
  const run = data.running;
  const lag = run && !problems.length && !run.matches ? `${run.sha}|${data.sha}` : '';
  if (lag !== now.lagKey) { now.lagKey = lag; now.lagSince = Date.now(); }
  const stale = lag && Date.now() - now.lagSince > 5000 && Date.now() - run.checked_ms > 5000;
  box.replaceChildren(...[el('h3', {textContent: 'Cấu hình hành vi'}),
    editable ? el('div', {class: 'bar'}, el('span', {textContent: 'Sửa cho:'}), ...Object.keys(SCOPE_TEXT).map(s => el('button', {
      class: s === scope ? 'primary' : null, ariaPressed: String(s === scope),
      textContent: s === 'bot' ? SCOPE_TEXT.bot : `${SCOPE_TEXT[s]} ${data.files[s].subject}`,
      on: {click: () => { now.behaviorScope = s; behaviorPanel(now, data, skills); }}}))) : el('p', {class: 'muted', textContent: 'Lượt chạy chỉ xem, không sửa được.'}),
    el('p', {class: 'muted', textContent: 'Giá trị mặc định nằm trong behavior.default.json, chỉ đổi qua PR có owner duyệt. Bot áp dụng thay đổi ở quyết định kế tiếp, không phải vào lại game.'}),
    problems.length ? el('div', {class: run ? 'bad alert-box' : 'bad', role: 'alert'},
      el('b', {textContent: data.warning || 'Config hành vi sai, bot không chạy được với file này:'}),
      data.warning && !run ? el('p', {textContent: 'Config hành vi sai, bot không chạy được với file này:'}) : null,
      el('ul', {}, problems.map(p => el('li', {textContent: `${p.origin} ${p.key ? p.key + ': ' : ''}${p.reason}`})))) : null,
    stale ? el('p', {class: 'warn', role: 'status', textContent: `Bot chưa nhận bản mới (đang chạy sha ${String(run.sha).slice(0, 8)})`}) : null,
    data.note ? el('p', {class: 'warn', textContent: 'Chính tuyến: ' + data.note}) : null, other,
    ...groups.map(g => group(g.id, g.label, brief(g.rows), table(g.rows))),
    data.advanced.length ? group('advanced', data.advanced_label || 'Nâng cao', brief(data.advanced),
      el('p', {class: 'muted', textContent: 'Thời gian chờ server và ngân sách tính toán. Chỉ đổi khi biết rõ ảnh hưởng.'}), table(data.advanced)) : null,
    history.length ? el('details', {open: now.historyOpen, on: {toggle: e => { now.historyOpen = e.target.open; }}},
      el('summary', {}, `Lịch sử thay đổi (${history.length})`), el('ul', {class: 'history'}, history)) : null].filter(Boolean));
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
// Không worker nào giữ bot mà DB còn ghi trạng thái đang chạy: worker đã chết hoặc bị tắt ngang, ghi chú để khỏi hiểu nhầm.
const staleText = bot => bot.stale ? el('span', {class: 'muted', textContent: `Tắt đột ngột, trạng thái cũ: ${label(STATES, bot.stale)[0]}`}) : null;
// Bot vẫn trong game nhưng chính tuyến đứng yên: ghi lý do và từ lúc nào, để không nhìn nhầm là đang chơi bình thường.
const mountText = bot => bot.mount ? el('span', {class: 'muted', textContent: bot.mount}) : null;
// Luyện nghề, chế đồ Nghĩa Quân (#331): điểm, cấp nghề và đang chờ gì.
const craftText = bot => {
  const c = bot.craft;
  if (!c) return null;
  const skills = c.skills.map(([id, level]) => `${names.skills?.[id] || `nghề ${id}`} ${level}`).join(', ');
  const points = c.gather === null ? '' : `Tinh lực ${c.gather}, hoạt lực ${c.make}.`;
  return el('span', {class: 'muted', textContent: [points, skills && `${skills}.`, c.wait && `${c.wait}.`].filter(Boolean).join(' ')});
};
// Quà hằng ngày (#386): mỗi trang một câu. Còn biết giờ mở thì đếm ngược; tới giờ rồi thì bot nhận khi rảnh tay.
const giftText = bot => bot.gifts?.length ? el('span', {class: 'muted', textContent: bot.gifts.map(g => !g.until ? g.text
  : g.until > Date.now() ? `${g.name}, chờ thêm ${duration((g.until - Date.now()) / 1000)}` : `${g.name}, đã tới mốc, nhận khi rảnh tay`).join('. ') + '.'}) : null;
// Hoạt động có công tắc riêng (#386). Bảng bot chỉ ghi tối đa hai lý do cho gọn; trang của bot (full) ghi đủ, mỗi lý do một dòng.
const activityText = (bot, full) => {
  const pick = state => (bot.activities || []).filter(a => a.state === state);
  const say = a => `${a.name}: ${a.text}.`, list = rows => rows.map(a => a.name).join(', ');
  const waiting = pick('waiting'), ready = pick('ready'), off = pick('off'), more = full ? 0 : Math.max(0, waiting.length - 2);
  const lines = [...pick('doing').map(say), ...waiting.slice(0, waiting.length - more).map(say), more && `Còn ${more} hoạt động khác chưa đi được.`,
    ready.length && `Đang bật, chưa tới lượt: ${list(ready)}.`, off.length && (off.length === 1 ? `${off[0].name} đang tắt.` : `Đang tắt: ${list(off)}.`)].filter(Boolean);
  return (full ? lines : lines.length ? [lines.join(' ')] : []).map(textContent => el('span', {class: 'muted', textContent}));
};
const blockedText = bot => bot.blocked ? el('span', {class: 'muted warn', textContent: `Đang bị chặn từ ${ago(bot.blocked.since)}: ${bot.blocked.reason}`}) : null;
// Farm khi hết việc (#331). Bình chưa đếm (chưa có dòng train=STATE) thì không ghi số.
const farmText = bot => {
  if (!bot.training) return null;
  const t = bot.train, map = t && (names.maps[t.map] || `map ${t.map}`).trim();
  const text = !t ? 'Đang train' : !t.elite ? `Farm quái cấp ${t.level} lấy kinh nghiệm: ${map}, bãi ${t.area}.`
    : `Farm Tinh Anh: ${map}, quái cấp ${t.level}, bãi ${t.area}.${t.limit ? ` Bình hôm nay ${t.bottles}/${t.limit}.` : ''}`;
  return el('span', {class: 'muted', textContent: text});
};
// Quái quá sức (#298): đang nâng sức mạnh hay đã để lại con nào; vàng khi không còn việc khác, cần người vận hành quyết.
const powerText = bot => [farmText(bot), bot.power ? el('span', {class: bot.power.waiting ? 'muted warn' : 'muted',
  textContent: `${bot.power.waiting ? 'Đứng chờ ở thành, không còn việc nào vừa sức. ' : ''}${bot.power.text} (từ ${ago(bot.power.since)})`}) : null];
// Chuyến đi hạ trùm cùng đội (#318): thua cũng không tô đỏ, bot tự chờ đội mạnh hơn.
const partyText = bot => bot.party ? el('span', {class: 'muted', textContent: `${bot.party.text} (từ ${ago(bot.party.since)})`}) : null;
// Người điều khiển bot từ trang xem (#294).
const controlText = bot => {
  const c = bot.control;
  if (!c) return null;
  const what = c.state === 'yielding' ? 'Đang nhường' : c.state === 'returning' ? 'Đang trả lại cho bot' : c.linked ? 'Người đang điều khiển' : 'Người điều khiển mất kết nối';
  return el('span', {class: 'muted warn', textContent: `${what}: ${c.by || 'không rõ IP'}${c.since ? `, từ ${ago(c.since)}` : ''}`});
};
const controlLast = bot => bot.control_last ? `${bot.control_last.text || bot.control_last.code}${bot.control_last.at ? ` (${ago(bot.control_last.at)})` : ''}` : 'Chưa có';
// Bãi trống, bot đang đi tìm quái đi lạc (#297).
// Chết đủ hạn mức một giờ (#308): bot tự nghỉ ở thành rồi đi tiếp.
const restText = bot => bot.rest ? el('span', {class: 'muted warn', textContent: `Đang nghỉ ở thành vì chết nhiều lần trong một giờ, còn ${duration((bot.rest.until - Date.now()) / 1000)}.`}) : null;
const searchText = bot => bot.searching ? el('span', {class: 'muted', textContent: `Đang tìm quái từ ${ago(bot.searching.since)}: ${bot.searching.text}`}) : null;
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
    cell('Trạng thái', stateText(bot), controlText(bot), staleText(bot), blockedText(bot), restText(bot), ...powerText(bot), partyText(bot), searchText(bot), mountText(bot), craftText(bot), ...activityText(bot), giftText(bot), source.cluster ? order(source.cluster, bot) : null,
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
function drawWebClient(x) {
  const box = $('web-client');
  box.className = x?.error ? 'bad' : 'muted';
  box.textContent = !x?.commit ? '' : `Client web ${x.commit}` + (x.pending ? ` · đang chờ bản mới ${x.latest}` : '') + (x.error ? ` · lỗi lên bản: ${x.error}` : '');
}
function draw() {
  if (!state) return;
  drawWebClient(state.web_client);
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
// Nhật ký từng bot (contract nhat-ky-bot, README "Nhật ký từng bot"): luôn có, lọc theo loại, giờ, chữ; tải đúng bộ lọc.
const JOURNAL_KINDS = [['session', 'Phiên'], ['decision', 'Quyết định'], ['intent', 'Ý định'], ['result', 'Kết quả'], ['error', 'Lỗi'], ['config', 'Config']];
const JOURNAL_RANGES = [['hour', '1 giờ'], ['today', 'Hôm nay'], ['week', '7 ngày'], ['all', 'Tất cả'], ['custom', 'Từ–Tới']];
const journalTime = ms => { const d = new Date(ms); return d.toLocaleTimeString('vi-VN', {hour12: false}) + '.' + String(d.getMilliseconds()).padStart(3, '0'); };
function journalFilter(j) {
  const out = {kinds: JOURNAL_KINDS.map(k => k[0]).filter(k => j.kinds.has(k)).join(',')};
  const q = j.search.value.trim(); if (q) out.q = q;
  const now = Date.now(), range = j.range.value;
  if (range === 'hour') out.since = now - 3600e3;
  else if (range === 'today') { const d = new Date(); d.setHours(0, 0, 0, 0); out.since = d.getTime(); }
  else if (range === 'week') out.since = now - 7 * 86400e3;
  else if (range === 'custom') {
    if (j.from.value) out.since = new Date(j.from.value).getTime();
    if (j.to.value) out.until = new Date(j.to.value).getTime() + 59999;
  }
  return out;
}
function journalPanel(now) {
  const j = now.journal ||= (() => {
    const j = {kinds: new Set(JOURNAL_KINDS.map(k => k[0])), lines: [], cut: false, at: 0, loading: false, version: 0};
    const reload = () => { j.version++; j.lines = []; j.at = 0; j.extended = false; loadJournal(now); };
    j.usage = el('p', {class: 'muted'});
    j.chips = JOURNAL_KINDS.map(([kind, text]) => el('button', {textContent: text, ariaPressed: 'true', data: {kind},
      on: {click: e => { j.kinds.has(kind) ? j.kinds.delete(kind) : j.kinds.add(kind); e.currentTarget.ariaPressed = String(j.kinds.has(kind)); reload(); }}}));
    j.range = el('select', {ariaLabel: 'Khoảng thời gian', on: {change: () => { j.from.hidden = j.to.hidden = j.range.value !== 'custom'; reload(); }}},
      JOURNAL_RANGES.map(([value, textContent]) => el('option', {value, textContent})));
    j.range.value = 'today';
    j.from = el('input', {type: 'datetime-local', ariaLabel: 'Từ', hidden: true, on: {change: reload}});
    j.to = el('input', {type: 'datetime-local', ariaLabel: 'Tới', hidden: true, on: {change: reload}});
    let typing = 0;
    j.search = el('input', {type: 'search', placeholder: 'Tìm trong nhật ký', ariaLabel: 'Tìm trong nhật ký', on: {input: () => { clearTimeout(typing); typing = setTimeout(reload, 300); }}});
    j.save = el('a', {class: 'button', textContent: 'Tải về', download: ''});
    j.more = el('button', {textContent: 'Xem cũ hơn', hidden: true, on: {click: () => loadJournal(now, true)}});
    j.box = el('div', {class: 'journal', tabIndex: 0, role: 'log', ariaLabel: 'Nhật ký của bot'});
    j.root = el('div', {class: 'journal-panel'}, el('h3', {textContent: 'Nhật ký'}), j.usage,
      el('div', {class: 'bar filters'}, j.chips, j.range, j.from, j.to, j.search, j.save), j.more, j.box);
    return j;
  })();
  paintJournalUsage(j);
  return j.root;
}
function paintJournalUsage(j) {
  const u = j.usage_data;
  j.usage.textContent = [u?.keep_days != null && u?.max_mb != null ? `Giữ ${u.keep_days} ngày, tối đa ${u.max_mb} MB` : 'Giữ theo config của bot',
    u ? `đang dùng ${size(u.bytes)}` : '', u?.oldest ? `từ ${clock(u.oldest)}` : ''].filter(Boolean).join(' · ');
}
function paintJournal(j) {
  const follow = j.box.scrollHeight - j.box.scrollTop - j.box.clientHeight < 40, top = j.box.scrollTop;
  const kindName = Object.fromEntries(JOURNAL_KINDS);
  j.box.replaceChildren(...(j.lines.length ? j.lines.map(l => el('div', {class: 'j-' + l.kind},
    el('span', {class: 'j-at', textContent: l.at ? journalTime(l.at) : '–'}), el('span', {class: 'j-kind', textContent: kindName[l.kind] || l.kind}),
    el('span', {class: 'j-event', textContent: l.event}), el('span', {class: 'j-text', textContent: l.text})))
    : [el('p', {class: 'muted', textContent: 'Không có dòng nào khớp bộ lọc.'})]));
  j.more.hidden = !j.cut;
  j.box.scrollTop = follow ? j.box.scrollHeight : top;
}
async function loadJournal(now, older) {
  const j = now.journal; if (!j || j.loading) return;
  const stayDown = j.box.scrollHeight - j.box.scrollTop - j.box.clientHeight < 40;
  if (!older && j.at && (Date.now() - j.at < 3000 || !stayDown)) return;   // chỉ tự tải khi đang xem cuối danh sách
  const version = j.version, filter = journalFilter(j), base = now.cluster ? {cluster: now.cluster} : {run: now.run};
  if (!filter.kinds) { j.lines = []; j.cut = false; j.at = Date.now(); j.save.hidden = true; paintJournal(j); return; }
  j.loading = true;
  try {
    const ask = {...base, id: now.id, ...filter, limit: 1000};
    if (older && j.lines.length) ask.until = Math.min(ask.until ?? Infinity, j.lines[0].at - 1);
    const data = await api('/api/journal?' + new URLSearchParams(ask));
    if (detail !== now || version !== j.version) return;
    if (older) { j.lines = [...data.lines, ...j.lines]; j.cut = data.cut; j.extended = true; }
    else if (j.extended) {
      // Đã xem thêm phần cũ: giữ phần đó, chỉ nối các dòng mới hơn dòng cuối đang có.
      const last = j.lines.at(-1)?.at ?? -Infinity;
      j.lines = [...j.lines, ...data.lines.filter(l => l.at > last)];
    } else { j.lines = data.lines; j.cut = data.cut; }
    j.usage_data = data.usage;
    j.at = Date.now();
    j.save.href = '/api/journal-file?' + new URLSearchParams({...base, id: now.id, ...filter});
    j.save.hidden = !j.lines.length;
    paintJournalUsage(j);
    paintJournal(j);
  } catch (e) {
    j.box.replaceChildren(el('p', {class: 'bad', textContent: message(e)}));
  } finally { j.loading = false; }
}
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
// Thao tác treo và gỡ cách ly (README). Ô nhập giữ nguyên qua các lần tải lại trang chi tiết.
function stuckPanel(now, data) {
  if (!data || !data.intents.length && !data.rows.length) return null;
  now.release ||= {name: el('input', {placeholder: 'Tên của bạn', ariaLabel: 'Tên người gỡ', maxLength: 30, value: localStorage.getItem('operator') || ''}), notes: new Map()};
  const {name, notes} = now.release;
  const row = i => {
    if (!notes.has(i.intent)) notes.set(i.intent, el('input', {placeholder: 'Đã kiểm gì, kết quả ra sao', ariaLabel: 'Ghi chú đã kiểm gì', maxLength: 160}));
    const note = notes.get(i.intent), kept = data.rows.find(r => r.action === 'quarantined' && r.detail.intents?.includes(i.intent));
    return el('li', {}, el('b', {textContent: STEPS[i.operation] || i.operation}), ` · từ ${clock(i.at_ms)} · mã ${i.intent}`,
      kept ? el('p', {class: 'muted', textContent: `Lý do cách ly: ${kept.detail.reason}`}) : null,
      el('p', {textContent: `Cần làm: ${data.stopped ? '' : 'bấm Dừng và chờ bot thoát game. '}${CHECKS[i.operation] || 'Xem nhân vật trong game'}, rồi ghi lại và bấm Xác nhận gỡ.`}),
      el('details', {data: {key: 'stuck-' + i.intent}, open: !!now.release.open?.has(i.intent), on: {toggle: e => {
        (now.release.open ||= new Set())[e.target.open ? 'add' : 'delete'](i.intent); }}}, el('summary', {}, 'Chi tiết'),
        el('pre', {textContent: `Trước khi làm: ${i.before}\nKhi phiên kết thúc: ${i.receipt || '(chưa có phản hồi)'}`})),
      el('div', {class: 'bar'}, note, el('button', {class: 'danger', textContent: 'Xác nhận gỡ', disabled: !data.stopped,
        title: data.stopped ? '' : 'Dừng bot trước', on: {click: () => releaseIntent(now, i, name, note)}})));
  };
  const history = data.rows.map(r => { const d = r.detail;
    return el('li', {}, `${clock(r.at_ms)} · `, r.action === 'quarantined' ? `Bị cách ly: ${d.reason}` :
      `${d.actor} gỡ ${STEPS[d.operation] || d.operation} (${d.intent}): ${d.note}`); });
  return el('section', {class: 'stuck'}, el('h3', {textContent: 'Thao tác treo'}),
    data.intents.length ? [el('p', {class: 'muted', textContent: 'Bot tự đối chiếu với server mỗi lần vào game. Chỉ gỡ khi server không cho biết kết quả và bạn đã xem nhân vật.'}),
      el('div', {class: 'bar'}, name), el('ul', {class: 'alerts'}, data.intents.map(row))] : el('p', {class: 'ok', textContent: 'Không còn thao tác treo.'}),
    history.length ? el('details', {open: !!now.release.history, on: {toggle: e => { now.release.history = e.target.open; }}},
      el('summary', {}, `Lịch sử cách ly và gỡ (${history.length})`), el('ul', {class: 'history'}, history)) : null);
}
async function releaseIntent(now, intent, name, note) {
  if (!name.value.trim() || !note.value.trim()) { toast('Hãy nhập tên và ghi chú đã kiểm gì'); return; }
  if (!await ask('Xác nhận gỡ thao tác treo?', `${STEPS[intent.operation] || intent.operation} (${intent.intent}). Bot bỏ thao tác cũ và lần chạy sau tính tiếp theo trạng thái trong game, nên có thể làm việc tương tự nếu vẫn thiếu. Tên và ghi chú của bạn được lưu vào nhật ký.`, 'Xác nhận gỡ')) return;
  localStorage.setItem('operator', name.value.trim());
  try { await api('/api/intent-release', {cluster: now.cluster, id: now.id, intent: intent.intent, actor: name.value, note: note.value}); toast('Đã gỡ. Bấm Chạy để bot vào game'); }
  catch (e) { toast(message(e)); }
  refresh(true);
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
      const stuck = cluster?.manager ? await api('/api/intents' + query({id: now.id})).catch(() => null) : null;
      const item = (name, value) => el('div', {}, name, el('b', {}, value));
      const opened = new Set([...$('detail-body').querySelectorAll('details[open]')].map(x => x.dataset.key));
      const fold = (key, title, ...x) => el('details', {data: {key}, open: opened.has(key)}, el('summary', {}, title), ...x);
      body = [now.run ? el('button', {textContent: '← Về lượt ' + now.run, on: {click: () => openRun(now.run)}}) : buttons(now.cluster, b, !!cluster?.manager),
        now.run ? null : watchButton(now.cluster, b),
        el('div', {class: 'facts'}, item('Trạng thái', [stateText(b), controlText(b), staleText(b), blockedText(b), restText(b), ...powerText(b), partyText(b), searchText(b), mountText(b), craftText(b), ...activityText(b, true)]), item('Cấp · EXP', `${b.level ?? UNKNOWN} · ${b.xp ?? UNKNOWN}`),
          item('Map', named(names.maps, b.map)), item('Nhiệm vụ', named(names.tasks, b.task)), item('Nhiệm vụ đã xong', String(c.tasks)),
          item('Lượt đánh trúng · Nhặt đồ', `${c.hits} · ${c.loot}`), item('Dùng thuốc · Hồi sinh', `${c.potions} · ${c.revives}`), item('Lượt điều khiển gần nhất', controlLast(b)), item('Lần ra khỏi game gần nhất', b.ended ? `${b.ended.cause} · mã ${b.ended.code} · ${b.ended.reason}` : '—')),
        el('p', {class: 'muted', textContent: `Tài khoản ${b.account} · nhóm ${b.group} · DB cập nhật ${ago(b.updated_at)}`}),
        stuckPanel(now, stuck),
        journalPanel(now),
        traceBar(now, b, d.trace_files),
        skillsPanel(now, d.skills, d.behavior, b),
        behaviorPanel(now, d.behavior, d.skills),
        el('h3', {textContent: 'Các bước gần nhất'}), d.steps.length ? el('table', {}, el('tbody', {}, d.steps.slice(0, 30).map(s => { const [text, tone] = label(OUTCOMES, s.status);
          return el('tr', {}, el('td', {data: {l: 'Lúc'}}, clock(s.at)), el('td', {data: {l: 'Việc'}}, el('span', {}, fold(s.id, STEPS[s.operation] || s.operation, el('pre', {textContent: `${s.before}\n→ ${s.result || '(chưa có phản hồi)'}`})))),
            el('td', {data: {l: 'Kết quả'}, class: tone}, text)); }))) : el('p', {class: 'muted', textContent: 'Bot chưa làm gì.'}),
        el('h3', {textContent: 'Lệnh và quyền chạy'}), fold('audit', `${d.audit.length} dòng gần nhất`, el('pre', {textContent: d.audit.map(a => `${clock(a.at_ms)}  ${a.action}  ${a.detail}`).join('\n')})),
        d.config && Object.keys(d.config).length ? [el('h3', {textContent: 'Cấu hình đang áp dụng'}), fold('config', `${Object.keys(d.config).length} mục`, el('pre', {textContent: Object.entries(d.config).map(([k, v]) => `${k} = ${v.value}  (${v.origin})`).join('\n')}))] : null,
        el('h3', {textContent: 'Log'}), d.log_complete ? null : el('p', {class: 'muted', textContent: 'Bản worker này không ghi tên bot ở mọi dòng, nên chỉ lọc được các dòng có tên hoặc role của bot này.'}), logBox(d.log)].flat();
    }
    if (detail === now && now.skillsBox && pickingSkill(now)) return;
    if (detail === now) keepFocus($('detail-body'), () => $('detail-body').replaceChildren(...body.filter(Boolean)));
    if (detail === now && now.journal) loadJournal(now);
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
api('/api/agents/events').then(() => { $('agents-link').hidden = false; }).catch(() => {});
api('/api/client-releases').then(x => { $('client-link').hidden = !x.configured; }).catch(() => {});
api('/api/videos').then(x => { $('videos-link').hidden = !x.configured; }).catch(() => {});
setInterval(refresh, 2000); setInterval(() => { if (form) age(); }, 1000);
open();
