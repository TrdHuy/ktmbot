'use strict';
const $ = id => document.getElementById(id);
// Dữ liệu chỉ đi qua text node, không ghép HTML.
const el = (tag, props = {}, ...children) => {
  const node = Object.assign(document.createElement(tag), props);
  node.append(...children.flat(Infinity).filter(x => x || x === 0));
  return node;
};
const link = (text, url, props = {}) => el('a', {href: url, target: '_blank', rel: 'noopener', ...props}, text);
const tag = (text, kind = '') => el('span', {className: 'tag ' + kind}, text);
const short = repo => repo.split('/')[1].split('.').pop();
const GITHUB = 'https://github.com/', API = 'https://api.github.com', TOKEN = 'ktm-github-token';
const CI = {SUCCESS: ['CI đạt', 'ok'], FAILURE: ['CI đỏ', 'bad'], ERROR: ['CI đỏ', 'bad'], PENDING: ['CI đang chạy', 'warn'], EXPECTED: ['CI đang chạy', 'warn']};
const STATUS = {busy: ['Đang làm', ''], waiting: ['Chờ anh trả lời', 'warn'], failed: ['Lỗi, đã dừng', 'bad'], idle: ['Đang rảnh', 'muted'], done: ['Đã xong việc', 'muted']};
const TABS = [['wait', 'Chờ anh'], ['agent', 'Agent'], ['ticket', 'Ticket'], ['news', 'Thông báo'], ['rule', 'Rule'], ['setup', 'Cài đặt']];
// Nhóm rule theo từ có trong mã và mô tả; không khớp thì vào "Khác".
const GROUPS = [
  ['Duyệt, PR và merge', /\bpr\b|duyệt|merge|contract|review|gate|approve|ticket|nghiệm thu/i],
  ['Server 175 và bot', /\b175\b|server|restart|\bbot\b|dashboard|ktmbot/i],
  ['Tài nguyên máy', /\bram\b|cpu|dọn dẹp|worktree|subagent|hạn mức|máy/i],
  ['Hình ảnh và animation', /dáng|sprite|animation|adapter|blender|legacy|a3|camera|\bui\b/i],
];
let state = null, form = '', tab = 'wait', shown = '', filter = {text: '', free: false}, target = '', marked = '';

const ago = at => {
  if (!at) return 'chưa rõ';
  const s = Math.max(0, Date.now() / 1000 - at);
  return s < 60 ? 'vừa xong' : s < 3600 ? `${Math.floor(s / 60)} phút` : s < 86400 ? `${Math.floor(s / 3600)} giờ` : `${Math.floor(s / 86400)} ngày`;
};
const before = at => ago(at) + (at && Date.now() / 1000 - at >= 60 ? ' trước' : '');
const when = at => new Date(at * 1000).toLocaleString('vi-VN', {hour12: false, dateStyle: 'short', timeStyle: 'short'});
function toast(text) {
  $('toast').textContent = text; $('toast').classList.add('show');
  clearTimeout(toast.timer); toast.timer = setTimeout(() => $('toast').classList.remove('show'), 5000);
}
async function api(path, body) {
  const send = () => fetch(path, body && {method: 'POST', headers: {'Content-Type': 'application/json', 'X-Form-Token': form}, body: JSON.stringify(body)});
  let reply = await send();
  if (body && reply.status === 403) { form = (await (await fetch('/api/session')).json()).form; reply = await send(); }
  const data = await reply.json();
  if (!reply.ok) throw new Error(data.error || 'Dashboard báo lỗi');
  return data;
}
function dialog(title, ...body) {
  $('dialog-title').textContent = title; $('dialog-body').replaceChildren(el('div', {}, body));
  if (!$('dialog').open) $('dialog').showModal();
}
$('dialog-close').onclick = () => $('dialog').close();
const section = (title, count, ...body) => el('section', {}, el('h2', {}, title, count != null && el('span', {className: 'muted'}, String(count))), ...body);
const empty = text => el('p', {className: 'muted'}, text);
const ticketLinks = numbers => numbers.map(n => link('#' + n, `${GITHUB}${state.tickets_repo}/issues/${n}`));

// Approve: trình duyệt gọi thẳng GitHub, token không đi qua dashboard.
async function github(path, options = {}) {
  const reply = await fetch(API + path, {...options, cache: 'no-store', headers: {Accept: 'application/vnd.github+json', Authorization: 'Bearer ' + localStorage.getItem(TOKEN)}});
  if (reply.status === 401) throw new Error('Token GitHub sai hoặc hết hạn. Vào Cài đặt để dán token mới.');
  const data = await reply.json().catch(() => ({}));
  if (reply.status === 403 || reply.status === 404) {
    const repo = (path.match(/^\/repos\/([^/]+\/[^/]+)/) || [])[1];
    throw new Error(`${repo ? short(repo) + ': ' : ''}token ${reply.status === 404 ? 'không thấy repo này. Sửa token: Repository access phải có repo này' : 'chỉ đọc được. Sửa token: Pull requests phải là Read and write, Repository access phải có repo này'} (GitHub: ${data.message || reply.status}).`);
  }
  if (!reply.ok) throw new Error([data.message, ...(data.errors || [])].filter(x => typeof x === 'string').join(': ') || 'GitHub báo lỗi');
  return data;
}
async function approve(p) {
  if (!localStorage.getItem(TOKEN)) { go('setup'); return toast('Dán token GitHub trước rồi mới approve được.'); }
  dialog(`Approve ${short(p.repo)} #${p.number}`, empty('Đang hỏi GitHub bản mới nhất…'));
  const path = `/repos/${p.repo}/pulls/${p.number}`;
  try {
    const live = await github(path);
    const changed = live.head.sha !== p.head;
    const problem = live.state !== 'open' ? 'PR này đã đóng.' : live.draft ? 'PR này đang là bản nháp.' : changed ? 'PR có commit mới sau lúc trang này cập nhật. Hãy mở GitHub xem lại bản mới; trang sẽ cập nhật trong 2 phút.' : '';
    const yes = el('button', {className: 'primary', disabled: !!problem}, 'Approve bản này');
    yes.onclick = async () => {
      yes.disabled = true;
      try {
        // commit_id buộc approve đúng commit vừa xem.
        await github(path + '/reviews', {method: 'POST', body: JSON.stringify({commit_id: p.head, event: 'APPROVE'})});
        approvals.set(pullId(p), p.head); keepApprovals(); $('dialog').close(); draw(true); toast(`Đã approve ${short(p.repo)} #${p.number}`);
      } catch (error) { yes.disabled = false; toast(error.message); }
    };
    dialog(`Approve ${short(p.repo)} #${p.number}`, el('p', {}, el('b', {}, live.title)),
      el('p', {}, 'Commit ', el('span', {className: 'sha'}, live.head.sha.slice(0, 10)), ` · ${live.changed_files} file · +${live.additions} −${live.deletions}`),
      el('p', {className: (CI[p.ci] || [])[1] || 'warn'}, (CI[p.ci] || ['Không có CI'])[0]), problem && el('p', {className: 'bad'}, problem),
      el('div', {className: 'bar end'}, link('Mở GitHub', p.url + '/files', {className: 'button'}), yes));
  } catch (error) { dialog(`Approve ${short(p.repo)} #${p.number}`, el('p', {className: 'bad'}, error.message)); }
}

// Vừa approve trên trang này thì giữ trạng thái đó tới khi dữ liệu GitHub của dashboard (2 phút một lần) theo kịp.
const approvals = new Map();
function keepApprovals() {
  for (const p of state.pulls) {
    const mine = approvals.get(pullId(p));
    if (!mine) continue;
    if (p.approved || p.head !== mine) approvals.delete(pullId(p)); else { p.approved = true; p.group = 'merge'; }
  }
}
const TOLD = {queued: 'agent đang bận, sẽ biết ở lượt kế tiếp', sending: 'đang báo cho agent', delivered: 'agent đã được báo', failed: 'chưa báo được cho agent'};
const toldText = t => t.state === 'queued' && t.wake_at ? `sẽ báo agent lúc ${new Date(t.wake_at * 1000).toLocaleTimeString('vi-VN', {hour: '2-digit', minute: '2-digit'})}` : TOLD[t.state];
const pullId = p => `pr-${p.repo.split('/')[1]}-${p.number}`;
// Chữ của agent luôn là chữ thường; chỉ đoạn http(s) thành link bấm được.
const linked = text => text.split(/(https?:\/\/[^\s)]+)/).map((x, i) => i % 2 ? link(x.replace(/^https?:\/\/[^/]+\//, '…/'), x) : x);
const refs = rows => rows.flatMap((r, i) => [i ? ', ' : '', link(r.label, r.url)]);
const ciText = p => p.pending ? 'Đang chạy' : p.red.length ? 'Đỏ: ' + p.red.join(', ') : (CI[p.ci] || ['Không có'])[0].replace('CI đạt', 'Đạt').replace('CI đỏ', 'Đỏ');
const ciKind = p => (CI[p.ci] || [])[1] || 'muted';
const agentsOf = p => p.agents.length ? p.agents.map(a => a.name).join(' hoặc ') : 'chưa rõ';
const action = p => p.stale_approval && !p.approved ? 'Duyệt lại: có commit mới sau khi anh approve' : p.report?.ask || (p.contract ? 'Duyệt contract' : p.own ? 'Merge' : 'Duyệt');
// Bảng: trên điện thoại chỉ giữ cột có `keep`, phần còn lại xem khi bấm vào dòng.
function table(columns, rows, open) {
  return el('table', {className: 'grid'}, el('thead', {}, el('tr', {}, columns.map(c => el('th', {className: c.keep ? '' : 'wide', scope: 'col'}, c.name)))),
    el('tbody', {}, rows.map(row => {
      const line = el('tr', {id: row.id || '', className: 'item-row'}, columns.map(c => el('td', {className: c.keep ? '' : 'wide'}, c.cell(row))));
      if (open) line.onclick = event => { if (!event.target.closest('a,button')) open(row); };
      return line;
    })));
}
function approveButton(p) {
  if (p.approved || p.draft) return null;
  return p.own ? link('Mở để merge', p.url, {className: 'button'}) : el('button', {className: 'primary', onclick: () => approve(p)}, 'Approve');
}
function pullDialog(p) {
  const r = p.report, line = (name, ...value) => [el('dt', {}, name), el('dd', {}, ...value)];
  dialog(`${short(p.repo)} #${p.number}`, el('p', {}, el('b', {}, link(p.title, p.url))), p.warnings.map(w => el('p', {className: 'warn'}, w)),
    el('dl', {}, line('Cần anh', linked(action(p))), line('Đang chặn', p.blocks.length ? el('ul', {}, p.blocks.map(b => el('li', {}, link(b.label, b.url), ` ${b.text}`, b.agents.length > 0 && ` (${b.agents.join(', ')})`))) : r ? 'Không chặn việc gì' : 'Chưa rõ, chưa có báo cáo'),
      p.after.length > 0 && line('Duyệt sau', refs(p.after)), line('Agent', agentsOf(p)), p.tickets.length > 0 && line('Ticket', ticketLinks(p.tickets).flatMap((x, i) => i ? [' ', x] : [x])),
      line('CI', el('span', {className: ciKind(p)}, ciText(p)), r?.ci_note && ` · ${r.ci_note}`), p.conflict && line('Xung đột', el('span', {className: 'bad'}, 'Có xung đột với nhánh gốc')),
      r && [line('Đã làm', linked(r.done)), line('Đã kiểm', linked(r.checked)), line('Báo cáo', `${r.name}, ${before(r.at)}`)], line('Chờ', ago(p.since))),
    p.own && p.group === 'owner' && el('p', {className: 'muted'}, 'PR này mang tên anh nên GitHub không cho tự approve.'),
    el('div', {className: 'bar end'}, link('Mở GitHub', p.url, {className: 'button'}), approveButton(p)));
}
const PULLS = [
  {name: 'PR', keep: true, cell: p => [el('button', {className: 'link', onclick: () => pullDialog(p)}, `${short(p.repo)} #${p.number}`), p.contract && tag('Contract', 'warn')]},
  {name: 'Cần anh làm gì', keep: true, cell: p => [el('div', {className: p.stale_approval ? 'warn' : ''}, linked(action(p))), p.stale_approval && p.report?.ask && el('div', {className: 'muted'}, linked(p.report.ask)), !p.report ? el('div', {className: 'muted'}, p.title, el('b', {}, ' · Chưa có báo cáo')) : p.warnings.length > 0 && el('div', {className: 'warn small'}, p.warnings.join('. '))]},
  {name: 'Đang chặn', keep: true, cell: p => [el('b', {className: p.weight ? 'warn' : 'muted'}, p.weight ? `${p.weight} việc` : p.report ? 'Không' : '–'), p.blocks.length > 0 && el('div', {className: 'wide small'}, refs(p.blocks.slice(0, 4)), p.blocks.length > 4 && '…')]},
  {name: 'Duyệt sau', cell: p => p.after.length ? refs(p.after) : '–'},
  {name: 'Agent', cell: p => agentsOf(p)},
  {name: 'CI', cell: p => [el('span', {className: ciKind(p)}, ciText(p)), p.report?.ci_note && el('div', {className: 'muted'}, p.report.ci_note)]},
  {name: 'Chờ', cell: p => ago(p.since)},
  {name: '', cell: p => approveButton(p)},
];
const STATE = {owner: 'chờ anh duyệt', merge: 'đã approve, chờ merge', agent: 'chờ agent merge', hold: 'đang khoan merge', notready: 'chưa sẵn sàng'};
const BLOCKED = [
  {name: 'Agent', keep: true, cell: r => el('b', {}, r.agent)},
  {name: 'Việc đang dừng', keep: true, cell: r => r.items.length ? [`${r.items.length} việc: `, refs(r.items.slice(0, 6)), r.items.length > 6 && '…'] : 'Đang dừng chờ câu trả lời'},
  {name: 'Chờ', keep: true, cell: r => r.wait ? [link(r.wait.label, r.wait.url), el('div', {className: 'muted'}, STATE[r.group])] : el('span', {className: 'warn'}, 'Anh trả lời')},
  {name: 'Từ lúc', cell: r => ago(r.at)},
];
const pullTable = rows => table(PULLS, rows.map(p => Object.assign(p, {id: pullId(p)})), pullDialog);
function blockedDialog(r) {
  if (!r.wait) return dialog(r.agent + ' đang hỏi', el('p', {className: 'question text'}, r.question), empty('Trả lời ở mục "Agent đang hỏi anh".'));
  dialog(`${r.agent} đang chờ ${r.wait.label}`, el('p', {}, link(r.wait.title, r.wait.url), ` (${STATE[r.group]}, ${ago(r.at)})`), el('ul', {}, r.items.map(i => el('li', {}, link(i.label, i.url), ' ' + i.text))));
}
function pullItem(p) {
  const [ci, kind] = CI[p.ci] || ['Không có CI', ''];
  const button = el('button', {onclick: () => pullDialog(p)}, 'Chi tiết');
  return el('div', {className: 'item', id: pullId(p)}, el('div', {className: 'row stack'}, el('div', {},
    el('h3', {}, p.contract && tag('Contract', 'warn'), p.generated && tag('CI tạo', 'muted'), link(p.title, p.url)),
    el('div', {className: 'meta'}, el('span', {}, `${short(p.repo)} #${p.number}`),
      el('span', {}, 'Phiên: ', p.agents.length ? p.agents.map(a => a.name).join(' hoặc ') : 'chưa rõ'),
      el('span', {}, 'Ticket: ', p.tickets.length ? ticketLinks(p.tickets).flatMap((x, i) => i ? [' ', x] : [x]) : 'không ghi'),
      el('span', {className: kind}, ci), el('span', {}, `chờ ${ago(p.since)}`),
      p.approved && el('span', {className: p.told?.state === 'failed' ? 'bad' : 'ok'}, `Anh đã approve${p.told ? ', ' + toldText(p.told) : ''}`), p.draft && el('span', {}, 'PR nháp'), p.conflict && el('span', {className: 'bad'}, 'Có xung đột'), !p.report && !p.draft && el('span', {className: 'warn'}, 'Chưa có báo cáo'),
      p.stale_approval && el('span', {className: 'warn'}, 'Có commit mới sau khi anh approve')),
    p.report?.ask && el('p', {}, linked(p.report.ask))), button));
}
const folded = (title, rows, note) => rows.length > 0 && el('section', {}, el('details', {}, el('summary', {}, `${title} (${rows.length})`), note && empty(note), rows));

const REPLY = {queued: ['Đang chờ gửi: phiên nhận ở lượt kế tiếp, hoặc ngay khi nó dừng', 'warn'], sending: ['Đang gửi…', 'warn'], delivered: ['Phiên đã nhận', 'ok'], failed: ['Chưa gửi được', 'bad']};
const drafts = new Map();     // nội dung đang gõ, giữ qua các lần trang tự vẽ lại
const sending = s => s.reply && ['queued', 'sending'].includes(s.reply.state);
// Vừa giao xong thì file trạng thái của phiên còn trễ vài giây, đừng hiện lại câu đã trả lời.
const waiting = s => s.status === 'waiting' && !sending(s) && !(s.reply?.state === 'delivered' && s.reply.question === s.question && s.at <= s.reply.done_at);
function replyState(r) {
  const [label, kind] = REPLY[r.state];
  return el('div', {}, el('p', {className: 'muted text'}, 'Anh: ' + r.text), el('p', {className: kind}, `${label}${r.error ? ': ' + r.error : ''} (${before(r.done_at || r.at)})`),
    r.state === 'failed' && state.owner && el('button', {onclick: async () => {
      try { await api('/api/agents/reply-retry', {id: r.id}); await refresh(true); } catch (error) { toast(error.message); }
    }}, 'Gửi lại'));
}
function replyForm(s) {
  if (sending(s)) return replyState(s.reply);
  if (!state.owner || !s.can_reply) return null;
  const text = el('textarea', {value: drafts.get(s.id) || '', maxLength: 8000, placeholder: s.question ? 'Trả lời câu hỏi này' : 'Nhắn cho phiên này', ariaLabel: 'Tin cho ' + s.name});
  const send = el('button', {className: 'primary'}, 'Gửi');
  text.oninput = () => drafts.set(s.id, text.value);
  send.onclick = async () => {
    if (!text.value.trim()) return text.focus();
    send.disabled = true;
    try { await api('/api/agents/reply', {session: s.id, question: s.question, text: text.value}); drafts.delete(s.id); toast(`Đã nhận tin, đang giao cho ${s.name}.`); } catch (error) { toast(error.message); }
    send.disabled = false;
    await refresh(true).catch(() => {});
  };
  return el('div', {}, s.reply?.state === 'failed' && replyState(s.reply), el('div', {className: 'form'}, text, el('div', {className: 'bar end'}, send)));
}

function viewWait() {
  const group = name => state.pulls.filter(p => p.group === name);
  const questions = state.sessions.filter(waiting).sort((a, b) => (a.at || 0) - (b.at || 0));
  const mine = group('owner');
  return [questions.length > 0 && section('Agent đang hỏi anh', questions.length, questions.map(s => el('div', {className: 'item'},
      el('h3', {}, s.name), el('p', {className: 'question text'}, s.question || s.doing), el('div', {className: 'meta'}, `chờ ${ago(s.at)}`), replyForm(s)))),
    state.sessions.some(sending) && section('Đang gửi cho agent', null, state.sessions.filter(sending).map(s => el('div', {className: 'item'}, el('h3', {}, s.name), replyState(s.reply)))),
    section('Cần anh duyệt', mine.length, mine.length ? [empty('PR đang chặn nhiều việc nhất nằm trên cùng. Bấm vào dòng để xem đủ.'), pullTable(mine)] : empty('Không có PR nào chờ anh.')),
    section('Agent đang bị chặn', state.blocked.length, state.blocked.length ? table(BLOCKED, state.blocked, blockedDialog) : empty('Không có agent nào bị chặn.')),
    group('hold').length > 0 && section('Khoan merge, chờ agent báo', group('hold').length, group('hold').map(pullItem)),
    group('merge').length > 0 && section('Anh đã approve, chờ agent merge', group('merge').length, group('merge').map(pullItem)),
    folded('Agent tự merge khi test đạt', group('agent').map(pullItem), 'Agent báo không cần anh duyệt, hoặc PR của ktmcli và ktmbot không đổi contract.'),
    folded('Chưa sẵn sàng', group('notready').map(pullItem), 'PR nháp; PR chưa có báo cáo mà CI đang chạy hoặc có xung đột.')];
}
function agentItem(s) {
  const [label, kind] = STATUS[s.status];
  const stale = s.loaded_at && state.rules.filter(r => r.at > s.loaded_at).length;
  return el('div', {className: 'item', id: 'agent-' + s.id}, el('h3', {}, tag(label, kind), s.name),
    s.question ? el('p', {className: 'question text'}, s.question) : s.doing && el('p', {}, s.doing),
    el('div', {className: 'meta'}, el('span', {}, `cập nhật ${before(s.at)}`),
      s.tickets.length > 0 && el('span', {}, 'Ticket: ', ticketLinks(s.tickets).flatMap((x, i) => i ? [' ', x] : [x])),
      s.open.length > 0 && el('span', {}, 'PR đang mở: ', s.open.flatMap((p, i) => [i ? ', ' : '', link(`${short(p.repo)} #${p.number}`, p.url)]))),
    s.claim ? el('details', {}, el('summary', {}, `Tự khai theo ${s.claim.rules.length} rule, ${before(s.claim.at)}`),
      el('p', {}, 'Việc: ' + s.claim.work), el('ul', {}, s.claim.rules.map(k => el('li', {}, (state.rules.find(r => r.key === k) || {title: k + ' (rule đã bỏ)'}).title))))
      : !s.terminal && s.status !== 'done' && el('p', {className: 'muted'}, 'Chưa khai rule đang theo.'),
    stale ? el('p', {className: 'warn'}, `Có ${stale} rule sửa sau lần phiên này nạp rule.`) : '',
    s.report && el('details', {className: 'report'}, el('summary', {}, `Báo cáo gần nhất, ${before(s.report.at)}`), el('p', {}, 'Đã làm: ' + s.report.done), el('p', {}, 'Đã kiểm: ' + s.report.checked), s.report.ask && el('p', {}, 'Cần anh: ' + s.report.ask)),
    s.reply?.state === 'delivered' && replyState(s.reply),
    s.can_reply && (sending(s) ? replyState(s.reply) : state.owner && el('details', {className: 'talk'}, el('summary', {}, s.question ? 'Trả lời' : 'Nhắn cho phiên này'), replyForm(s))));
}
function viewAgent() {
  const active = state.sessions.filter(s => !s.terminal && !['done', 'failed'].includes(s.status));
  const rest = state.sessions.filter(s => !s.terminal && ['done', 'failed'].includes(s.status));
  const terminals = state.sessions.filter(s => s.terminal);
  return [section('Đang hoạt động', active.length, active.length ? active.map(agentItem) : empty('Không có phiên nào đang chạy.')),
    folded('Đã xong hoặc đã dừng', rest.map(agentItem)), folded('Cửa sổ terminal đang mở', terminals.map(agentItem))];
}
function viewTicket() {
  const list = el('div');
  const fill = () => {
    const needle = filter.text.toLowerCase();
    const rows = state.issues.map(t => ({...t, pulls: state.pulls.filter(p => p.tickets.includes(t.number)), agents: state.sessions.filter(s => s.tickets.includes(t.number))}))
      .filter(t => (`#${t.number} ${t.title}`.toLowerCase().includes(needle)) && !(filter.free && (t.pulls.length || t.agents.length)));
    const order = ['VOC', 'Bug', 'Feature', 'Agent', 'Todo', 'Asset', 'Research', 'Todo-legacy', 'Resolved', 'Done'];
    const names = [...new Set(rows.map(t => t.status || 'Chưa xếp cột'))].sort((a, b) => (order.indexOf(a) + 1 || 99) - (order.indexOf(b) + 1 || 99));
    list.replaceChildren(...names.map(name => {
      const part = rows.filter(t => (t.status || 'Chưa xếp cột') === name);
      return el('section', {}, el('details', {open: name === 'VOC' || !!needle}, el('summary', {}, `${name} (${part.length})`), part.map(t => el('div', {className: 'item'},
        el('h3', {}, link(`#${t.number} ${t.title}`, t.url)), el('div', {className: 'meta'}, el('span', {}, `mở ${before(t.at)}`),
          t.agents.length > 0 && el('span', {}, 'Phiên: ' + t.agents.map(a => a.name).join(', ')),
          t.pulls.length > 0 && el('span', {}, 'PR: ', t.pulls.flatMap((p, i) => [i ? ', ' : '', link(`${short(p.repo)} #${p.number}`, p.url)])),
          !t.pulls.length && !t.agents.length && el('span', {}, 'Chưa có PR mở hay agent khai'))))));
    }));
    if (!names.length) list.replaceChildren(section('Ticket', 0, empty('Không có ticket khớp.')));
  };
  const text = el('input', {type: 'search', placeholder: 'Tìm số hoặc tên ticket', value: filter.text, ariaLabel: 'Tìm ticket'});
  text.oninput = () => { filter.text = text.value; fill(); };
  const free = el('input', {type: 'checkbox', checked: filter.free});
  free.onchange = () => { filter.free = free.checked; fill(); };
  fill();
  return [el('div', {className: 'bar filters'}, text, el('label', {className: 'bar'}, free, 'Chưa ai làm')), list];
}
function noticeItem(n) {
  const kind = n.kind === 'owner' ? tag('Thông báo của anh', 'warn') : tag(n.author, 'muted');
  const stop = n.active && state.owner && el('button', {onclick: async () => {
    try { await api('/api/agents/notice-end', {id: n.id}); await refresh(true); } catch (error) { toast(error.message); }
  }}, 'Dừng');
  return el('div', {className: 'item'}, el('div', {className: 'row'}, el('div', {}, el('p', {}, n.pinned === 1 && tag('Ghim'), kind), el('p', {className: 'text'}, n.text),
    el('div', {className: 'meta'}, el('span', {}, when(n.at)), n.expires && el('span', {}, (n.active ? 'hết hiệu lực ' : 'đã hết hiệu lực ') + when(n.expires)),
      el('span', {}, n.seen.length ? 'Đã nhận: ' + n.seen.join(', ') : 'Chưa phiên nào nhận'))), stop));
}
function viewNews() {
  const active = state.notices.filter(n => n.active), old = state.notices.filter(n => !n.active);
  let write;
  if (state.owner) {
    const text = el('textarea', {placeholder: 'Ví dụ: tối nay không restart 175', maxLength: 2000, ariaLabel: 'Nội dung thông báo'});
    const hours = el('select', {ariaLabel: 'Thời hạn'}, [['4', '4 giờ'], ['24', '1 ngày'], ['168', '7 ngày'], ['', 'Đến khi anh dừng']].map(([value, name]) => el('option', {value}, name)));
    hours.value = '24';
    const pin = el('input', {type: 'checkbox'}), send = el('button', {className: 'primary'}, 'Đăng cho mọi agent');
    send.onclick = async () => {
      if (!text.value.trim()) return text.focus();
      send.disabled = true;
      try { await api('/api/agents/notice', {text: text.value, hours: hours.value ? Number(hours.value) : null, pinned: pin.checked}); text.value = ''; await refresh(true); toast('Đã đăng. Mỗi phiên nhận ở đầu lượt kế tiếp.'); } catch (error) { toast(error.message); }
      send.disabled = false;
    };
    write = section('Đăng thông báo', null, el('div', {className: 'form'}, text, el('div', {className: 'bar'}, el('label', {}, 'Hiệu lực', hours), el('label', {}, pin, 'Ghim'), send),
      empty('Mọi agent phải làm theo. Phiên đang chạy dở nhận ở lượt kế tiếp; việc gấp thì nhắn thẳng phiên đó.')));
  } else write = section('Đăng thông báo', null, empty('Địa chỉ này chỉ để xem, không đăng được.'));
  return [write, section('Đang có hiệu lực', active.length, active.length ? active.map(noticeItem) : empty('Chưa có tin nào.')), folded('Tin cũ', old.map(noticeItem)),
    folded('Tin anh đã gửi riêng', state.replies.map(r => el('div', {className: 'item'}, el('h3', {}, r.name), r.question && el('p', {className: 'question text'}, r.question), replyState(r))))];
}
function ruleItem(r) {
  const running = state.sessions.filter(s => !s.terminal && s.status !== 'done');
  const follow = running.filter(s => s.claim && s.claim.rules.includes(r.key)).map(s => s.name);
  const stale = running.filter(s => s.loaded_at && s.loaded_at < r.at).map(s => s.name);
  return el('div', {className: 'item'}, el('h3', {}, r.top && tag('Quan trọng', 'warn'), r.title), el('p', {}, r.text),
    el('div', {className: 'meta'}, el('span', {}, `sửa ${before(r.at)}`), follow.length > 0 && el('span', {className: 'ok'}, 'Tự khai đang theo: ' + follow.join(', ')),
      stale.length > 0 && el('span', {className: 'warn'}, 'Chưa nạp bản mới: ' + stale.join(', '))));
}
function viewRule() {
  const parts = new Map([...GROUPS.map(([name]) => [name, []]), ['Khác', []]]);
  const guide = state.rules.filter(r => r.key.includes('/')), memory = state.rules.filter(r => !r.key.includes('/'));
  for (const r of memory) parts.get((GROUPS.find(([, words]) => words.test(`${r.key} ${r.title} ${r.text}`)) || ['Khác'])[0]).push(r);
  const top = memory.filter(r => r.top);
  return [el('p', {className: 'muted'}, '"Tự khai" là điều agent nói mình theo, chưa phải bằng chứng đã làm đúng. "Chưa nạp bản mới" do hệ thống tự ghi. Muốn sửa rule thì nhắn một phiên.'),
    section('Quan trọng', top.length, top.map(ruleItem)),
    folded('Hướng dẫn trong repo (AGENTS.md)', guide.map(r => ruleItem({...r, top: false}))),
    ...[...parts].map(([name, rows]) => folded(name, rows.filter(r => !r.top).map(ruleItem)))];
}

// Cài đặt trên từng máy: token GitHub và thông báo.
function viewSetup() {
  if (!state.owner) return [section('Cài đặt', null, empty('Địa chỉ này chỉ để xem, nên không bật được approve và thông báo.'))];
  const saved = localStorage.getItem(TOKEN), field = el('input', {type: 'password', placeholder: 'github_pat_…', autocomplete: 'off', ariaLabel: 'Token GitHub'});
  const save = el('button', {className: 'primary'}, 'Lưu và kiểm tra');
  save.onclick = async () => {
    const old = localStorage.getItem(TOKEN), value = field.value.trim();
    if (!value) return field.focus();
    if (!value.startsWith('github_pat_')) return toast('Hãy dùng fine-grained token, bắt đầu bằng github_pat_.');
    localStorage.setItem(TOKEN, value);
    try { const me = await github('/user'); toast(`Đã lưu token của ${me.login}.`); draw(true); }
    catch (error) { old ? localStorage.setItem(TOKEN, old) : localStorage.removeItem(TOKEN); toast(error.message); }
  };
  const token = section('Approve bằng GitHub', null, saved ? el('p', {className: 'ok'}, 'Trình duyệt này đã có token.') : null,
    el('ol', {}, el('li', {}, link('Mở trang tạo token của GitHub', GITHUB + 'settings/personal-access-tokens/new'), ' bằng tài khoản của anh.'),
      el('li', {}, 'Đặt hạn 90 ngày hoặc ngắn hơn. Repository access: chọn đúng các repo của dự án.'),
      el('li', {}, 'Permissions: chỉ thêm Pull requests, mức Read and write. Không thêm quyền nào khác.'), el('li', {}, 'Tạo xong thì dán vào đây.')),
    el('div', {className: 'form'}, field, el('div', {className: 'bar'}, saved && el('button', {className: 'danger', onclick: () => { localStorage.removeItem(TOKEN); draw(true); toast('Đã xóa token khỏi trình duyệt này.'); }}, 'Xóa token'), save)),
    empty('Token nằm trong trình duyệt này và chỉ gửi tới GitHub, không gửi về dashboard.'));
  const box = el('div'); drawPush(box);
  return [token, section('Báo về điện thoại', null, box)];
}
const PUSH = [['pr', 'PR mới chờ anh duyệt'], ['question', 'Agent hỏi và chờ anh trả lời'], ['failed', 'Phiên bị lỗi, đã dừng']];
const keyBytes = text => Uint8Array.from(atob(text.replace(/-/g, '+').replace(/_/g, '/')), c => c.charCodeAt(0));
async function drawPush(box) {
  if (!state.push_key) return box.replaceChildren(empty('Dashboard chưa có khóa để gửi thông báo.'));
  if (!('serviceWorker' in navigator) || !('PushManager' in window)) return box.replaceChildren(empty('Trình duyệt này không hỗ trợ thông báo. Hãy dùng Chrome.'));
  const worker = await navigator.serviceWorker.getRegistration('/agents');
  const current = worker && await worker.pushManager.getSubscription();
  const kinds = (localStorage.getItem('ktm-push-kinds') || 'pr,question,failed').split(',');
  const boxes = PUSH.map(([key, name]) => { const input = el('input', {type: 'checkbox', value: key, checked: kinds.includes(key)}); return [input, el('label', {}, input, name)]; });
  const on = el('button', {className: 'primary'}, current ? 'Lưu lựa chọn' : 'Bật thông báo');
  on.onclick = async () => {
    const wants = boxes.filter(([input]) => input.checked).map(([input]) => input.value);
    if (!wants.length) return toast('Chọn ít nhất một loại, hoặc bấm Tắt.');
    try {
      if (await Notification.requestPermission() !== 'granted') throw new Error('Trình duyệt đang chặn thông báo của trang này. Hãy cho phép trong cài đặt trang.');
      await navigator.serviceWorker.register('/agents-sw.js?kinds=' + wants.join(','), {scope: '/agents'});
      const ready = await navigator.serviceWorker.getRegistration('/agents');
      await new Promise(done => { const w = ready.installing || ready.waiting; if (!w || ready.active && !w) return done(); w.onstatechange = () => w.state === 'activated' && done(); setTimeout(done, 5000); });
      const sub = await ready.pushManager.getSubscription() || await ready.pushManager.subscribe({userVisibleOnly: true, applicationServerKey: keyBytes(state.push_key)});
      await api('/api/agents/subscribe', {endpoint: sub.endpoint, kinds: wants});
      localStorage.setItem('ktm-push-kinds', wants.join(',')); toast('Đã bật thông báo trên máy này.');
    } catch (error) { toast(error.message); }
    drawPush(box);
  };
  const off = current && el('button', {onclick: async () => {
    try { await api('/api/agents/unsubscribe', {endpoint: current.endpoint}); await current.unsubscribe(); toast('Đã tắt thông báo trên máy này.'); } catch (error) { toast(error.message); }
    drawPush(box);
  }}, 'Tắt');
  box.replaceChildren(el('div', {className: 'form'}, current && el('p', {className: 'ok'}, 'Máy này đang nhận thông báo.'), boxes.map(([, label]) => label), el('div', {className: 'bar'}, on, off)),
    empty('Tín hiệu đi qua dịch vụ của trình duyệt nhưng không kèm nội dung. Điện thoại cần bật Tailscale để hiện rõ việc gì.'));
}

const VIEWS = {wait: viewWait, agent: viewAgent, ticket: viewTicket, news: viewNews, rule: viewRule, setup: viewSetup};
function drawTabs() {
  const count = state ? state.pulls.filter(p => p.group === 'owner').length + state.sessions.filter(waiting).length : 0;
  $('tabs').replaceChildren(...TABS.map(([key, name]) => {
    const button = el('button', {onclick: () => go(key)}, name + (key === 'wait' && count ? ` (${count})` : ''));
    if (key === tab) button.setAttribute('aria-current', 'true');
    return button;
  }));
}
const foldKey = s => (s.closest('.item')?.id || '') + (s.parentElement.className || s.textContent).replace(/\(\d+\)$/, '');
function draw(force) {
  const text = JSON.stringify([tab, state, Math.floor(Date.now() / 60000)].map((x, i) => i === 1 ? {...x, now: 0, sessions_at: 0, pulls_at: 0, issues_at: 0} : x));
  // Không vẽ lại khi người dùng đang nhập, hoặc khi không có gì đổi.
  if (!force && (text === shown || $('view').contains(document.activeElement) && /INPUT|TEXTAREA|SELECT/.test(document.activeElement.tagName) || tab === 'news' && $('view').querySelector('textarea')?.value || tab === 'setup' && shown)) return drawTabs();
  shown = text;
  const open = new Set([...$('view').querySelectorAll('details[open]>summary')].map(foldKey));
  $('view').replaceChildren(...VIEWS[tab]().flat().filter(Boolean));
  for (const s of $('view').querySelectorAll('details>summary')) if (open.has(foldKey(s))) s.parentElement.open = true;
  drawTabs(); jump();
}
function jump() {
  // Trang tự vẽ lại thì mục đang tô vẫn giữ dấu, nhưng chỉ cuộn tới một lần.
  if (marked) document.getElementById(marked)?.classList.add('target');
  const item = target && document.getElementById(target);
  if (!item) return;
  marked = target; target = '';
  for (let d = item.closest('details'); d; d = d.parentElement.closest('details')) d.open = true;
  item.classList.add('target'); item.scrollIntoView({block: 'center'});
}
function go(key) { tab = key; target = marked = ''; history.replaceState(null, '', '#' + key); $('view').replaceChildren(); draw(true); scrollTo(0, 0); }
function route() {
  const hash = decodeURIComponent(location.hash.slice(1));
  if (VIEWS[hash]) tab = hash;
  else if (/^(pr|agent)-/.test(hash)) { target = hash; tab = hash.startsWith('pr-') ? 'wait' : 'agent'; }
  if (state) draw(true);
}
async function refresh(force) {
  const data = await api('/api/agents');
  if (!data.configured) { $('view').replaceChildren(section('Chưa cấu hình', null, empty('Dashboard này chưa bật trang agent.'))); $('fresh').textContent = ''; return; }
  state = data; keepApprovals();
  const errors = Object.keys(data.errors).map(k => k === 'ticket' ? 'ticket' : short(k));
  const notes = [errors.length && `Chưa lấy được số liệu mới từ GitHub: ${errors.join(', ')}. Phần đó đang là số liệu cũ.`,
    data.truncated.length && `Có hơn 50 PR đang mở ở ${data.truncated.map(short).join(', ')}, trang chỉ hiện 50 PR mới nhất.`].filter(Boolean);
  $('problems').replaceChildren(...notes.map(n => el('p', {}, n)));
  $('readonly').hidden = data.owner;
  if (!data.owner) $('readonly').replaceChildren('Địa chỉ này chỉ để xem. ', data.owner_url ? link('Mở trang này để trả lời và approve', data.owner_url) : '');
  draw(force);
}
function fresh() {
  if (!state) return;
  const late = !fresh.ok || !state.pulls_at || Date.now() / 1000 - state.pulls_at > 600;
  $('fresh').classList.toggle('stale', late);
  $('fresh').textContent = !fresh.ok ? 'Mất kết nối dashboard' : state.pulls_at ? `GitHub ${before(state.pulls_at)}` : 'Đang lấy số liệu GitHub…';
}
async function tick() {
  if (!document.hidden) {
    try { await refresh(); fresh.ok = true; } catch { fresh.ok = false; if (!state) $('fresh').textContent = 'Không tải được dữ liệu'; }
    fresh();
  }
}
addEventListener('hashchange', route);
document.addEventListener('visibilitychange', tick);
route(); drawTabs(); tick(); setInterval(tick, 10000);
