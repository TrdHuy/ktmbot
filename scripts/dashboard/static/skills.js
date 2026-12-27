'use strict';
// Bảng kỹ năng của một bot (KiemTheMobile#340; README mục cùng tên). Dùng el, api, toast, clock, message của app.js.
// Tên bốn khóa tới từ data.keys, tên và loại chiêu từ data.rows: không có mã chiêu hay tên khóa nào viết ở đây.
const SKILL_KINDS = {attack: 'Tấn công', aura: 'Vòng sáng', support: 'Bổ trợ', passive: 'Bị động', other: 'Bot không tự dùng'};
const SKILL_SLOTS = 10;
const pairs = list => { const out = new Map(); for (const x of list) { const [a, b] = x.split(':'); if (!out.has(a)) out.set(a, b); } return out; };

function skillState(row) {
  if (!row.level) return [row.cap ? 'Chưa học' : 'Chưa đủ cấp', 'muted'];
  if (row.kind === 'passive') return ['Luôn có tác dụng', 'muted'];
  if (row.kind === 'other') return ['Bot không tự dùng', 'muted'];
  return {use: ['Đang dùng', 'state ok'], on: ['Đang bật', 'state ok'], off: ['Đã tắt', 'state warn']}[row.state] ||
    [row.kind === 'aura' || row.kind === 'support' ? 'Chưa bật' : 'Lúc này không dùng', 'muted'];
}
// Cài đặt đang sửa. Thứ tự trong points là thứ tự cộng điểm.
function skillDraft(form, keys) {
  const value = name => form.values[keys[name]]?.value || [];
  return {off: new Set(value('off')), priority: [...value('priority')], points: pairs(value('points')), bar: pairs(value('bar'))};
}
const skillLists = d => ({off: [...d.off], priority: d.priority, points: [...d.points].map(x => x.join(':')),
  bar: [...d.bar].sort((a, b) => a[0] - b[0]).map(x => x.join(':'))});

function skillsPanel(now, data, form, bot) {
  const box = now.skillsBox ||= el('section', {class: 'skills', ariaLabel: 'Kỹ năng'});
  if (now.skillsSaving) return box;
  now.skills = {data, form, bot};
  const edit = now.skillsEdit;
  if (edit && form && data.keys) {
    // Khóa khác của bot vừa đổi thì sửa tiếp trên file mới; chính bốn khóa này đổi thì giữ sha cũ để manager báo có người vừa sửa.
    if (JSON.stringify(ownSkills(form, data.keys)) === edit.own) edit.base = form.files.bot.sha;
  }
  // Đang gõ số hoặc đang mở danh sách chọn thì không vẽ lại dưới tay người dùng.
  if (!(box.contains(document.activeElement) && document.activeElement.matches('input[type=number],select'))) paintSkills(now);
  return box;
}
const ownSkills = (form, keys) => Object.values(keys).map(k => form.files.bot.json[k] ?? null);
// Đang mở danh sách chọn ô: trang chi tiết đợi, vì chèn lại nút sẽ đóng danh sách.
const pickingSkill = now => Boolean(now.skillsPick) && Date.now() - now.skillsPick < 20000 && now.skillsBox.contains(document.activeElement);

function paintSkills(now) {
  const box = now.skillsBox, {data, form, bot} = now.skills, keys = data.keys;
  const active = box.contains(document.activeElement) ? document.activeElement.dataset.key : null;
  const editable = Boolean(now.cluster && form && keys);
  const load = () => form && keys ? skillDraft(form, keys) : {off: new Set(), priority: [], points: new Map(), bar: new Map()};
  const saved = load(), draft = now.skillsEdit?.draft || load();   // hai bản riêng: draft bị sửa tại chỗ
  const own = editable && ownSkills(form, keys).some(v => v !== null);
  const change = (fn, quiet) => {
    if (!now.skillsEdit) now.skillsEdit = {draft, base: form.files.bot.sha, own: JSON.stringify(ownSkills(form, keys))};
    fn(now.skillsEdit.draft);
    if (quiet) foot(); else paintSkills(now);
  };
  const names = {...data.names, ...Object.fromEntries(data.rows.map(r => [r.id, r.name]))};
  const name = id => names[id] || `Chiêu ${id}`;

  // Chiêu tấn công theo thứ tự sẽ dùng: đã chỉ định trước, còn lại theo thứ tự bot đang xếp.
  const fights = r => r.kind === 'attack' || !r.kind;
  const first = draft.priority.map(id => data.rows.find(r => fights(r) && String(r.id) === id)).filter(Boolean);
  const attacks = [...first, ...data.rows.filter(r => fights(r) && !first.includes(r))];
  const rows = [...attacks, ...['aura', 'support', 'passive', 'other'].flatMap(k => data.rows.filter(r => r.kind === k))];
  const move = (i, step) => change(d => {
    const order = attacks.map(r => String(r.id)), known = new Set(order);
    [order[i], order[i + step]] = [order[i + step], order[i]];
    d.priority = [...order.slice(0, Math.max(first.length, Math.min(i, i + step) + 1)), ...d.priority.filter(id => !known.has(id))];
  });
  const line = r => {
    const id = String(r.id), i = attacks.indexOf(r), [text, tone] = skillState(r), most = r.max ?? 99;
    const arrow = (step, sign, title) => el('button', {textContent: sign, title, ariaLabel: `${title}: ${r.name}`, data: {key: `move${step}-${id}`},
      disabled: !editable || !attacks[i + step], on: {click: () => move(i, step)}});
    const target = el('input', {type: 'number', min: 0, max: most, step: 1, placeholder: 'Tự chọn', value: draft.points.get(id) ?? '', disabled: !editable,
      ariaLabel: `Cộng tới cấp: ${r.name}`, title: `0 là không cộng, tối đa ${most}`, data: {key: 'points-' + id},
      on: {input: e => change(d => { const v = e.target.value.trim(); if (v === '' && e.target.validity.valid) d.points.delete(id); else d.points.set(id, v); }, true),
        change: e => { if (e.target.validity.valid && e.target.value !== '') e.target.value = Number(e.target.value); }}});
    return el('tr', {class: r.kind === 'passive' || r.kind === 'other' ? 's-plain' : '', data: {skill: id}},
      el('td', {class: 's-name'}, el('b', {textContent: r.name}),
        el('span', {class: 'muted', textContent: [SKILL_KINDS[r.kind], r.require !== null && `cần cấp ${r.require}`].filter(Boolean).join(' · ')})),
      el('td', {class: 's-level num', data: {l: 'Cấp / tối đa hiện tại'}, textContent: `${r.level} / ${r.cap}`}),
      el('td', {class: 's-damage num', data: {l: 'Sát thương mỗi đòn'}, title: r.damage === null ? 'Chưa đo' : `Trung bình ${r.hits} đòn gần nhất`,
        textContent: r.damage === null ? '–' : r.damage.toLocaleString('vi-VN')}),
      el('td', {class: 's-state', data: {l: 'Trạng thái'}}, el('span', {class: tone, textContent: text})),
      el('td', {class: 's-use'}, r.kind === 'passive' || r.kind === 'other' ? null : el('label', {}, el('span', {class: 's-hint', textContent: 'Dùng'}),
        el('input', {type: 'checkbox', checked: !draft.off.has(id), disabled: !editable, ariaLabel: `Dùng ${r.name}`, data: {key: 'use-' + id},
          on: {change: e => change(d => { d.off[e.target.checked ? 'delete' : 'add'](id); })}}))),
      el('td', {class: 's-order'}, i < 0 ? null : el('span', {class: 'bar'}, arrow(-1, '↑', 'Đưa lên trước'), arrow(1, '↓', 'Đưa xuống sau'),
        el('span', {class: 'muted', textContent: i < first.length ? `Thứ ${i + 1}` : 'Tự chọn'}))),
      el('td', {class: 's-points'}, el('label', {}, el('span', {class: 's-hint', textContent: 'Cộng tới cấp'}), target)));
  };
  const usable = rows.filter(r => r.level > 0 && r.kind !== 'passive');
  const slot = n => {
    const key = String(n), pinned = draft.bar.get(key) || '';
    const options = usable.map(r => [String(r.id), r.name]);
    if (pinned && !options.some(o => o[0] === pinned)) options.push([pinned, `${name(pinned)} (chưa học)`]);
    return el('label', {}, el('span', {class: 'muted', textContent: `Ô ${n}`}),
      el('select', {disabled: !editable, data: {key: 'slot-' + n}, title: pinned ? name(pinned) : 'Tự xếp', on: {
        focus: () => { now.skillsPick = Date.now(); }, mousedown: () => { now.skillsPick = Date.now(); }, blur: () => { now.skillsPick = 0; },
        change: e => { const id = e.target.value; e.target.blur(); change(d => { if (id) d.bar.set(key, id); else d.bar.delete(key); }); }}},
        [['', 'Tự xếp'], ...options].map(([value, textContent]) => el('option', {value, textContent, selected: value === pinned}))));
  };

  const save = el('button', {class: 'primary', textContent: 'Lưu', data: {key: 'save'}, on: {click: () => sendSkills(now, 'Đã lưu; bot áp dụng từ đòn kế tiếp')}});
  const undo = el('button', {textContent: 'Bỏ thay đổi', data: {key: 'undo'}, on: {click: () => { now.skillsEdit = null; paintSkills(now); }}});
  const auto = el('button', {textContent: 'Để bot tự chọn', title: 'Bỏ mọi chỉ định của bot này', disabled: !own, data: {key: 'auto'},
    on: {click: () => sendSkills(now, 'Bot tự chọn kỹ năng từ đòn kế tiếp', true)}});
  const plan = el('p', {class: 'muted'}), wrong = el('p', {class: 'bad', role: 'alert'});
  // Phần đổi theo từng phím gõ: nút Lưu, câu nói thứ tự cộng điểm, lỗi ô nhập.
  const foot = () => {
    const d = now.skillsEdit?.draft || saved;
    const bad = [...d.points].find(([id, v]) => { const r = data.rows.find(x => String(x.id) === id); return !/^\d{1,2}$/.test(v) || Number(v) > (r?.max ?? 99); });
    const dirty = JSON.stringify(skillLists(d)) !== JSON.stringify(skillLists(saved));
    const up = [...d.points].filter(([, v]) => Number(v) > 0), none = [...d.points].filter(([, v]) => v !== '' && Number(v) === 0);
    save.disabled = !editable || !dirty || Boolean(bad); undo.hidden = !dirty;
    wrong.textContent = bad ? `${name(bad[0])}: cấp phải là số nguyên từ 0 đến ${data.rows.find(x => String(x.id) === bad[0])?.max ?? 99}` : now.skillsError || '';
    wrong.hidden = !wrong.textContent;
    plan.textContent = bad ? '' : [up.length ? `Điểm mới cộng lần lượt: ${up.map(([id, v]) => `${name(id)} tới cấp ${v}`).join(', ')}, rồi tới các chiêu để trống.` : '',
      none.length ? `Không cộng: ${none.map(([id]) => name(id)).join(', ')}.` : ''].filter(Boolean).join(' ');
    plan.hidden = !plan.textContent;
  };
  foot();

  const layer = form && keys && Object.values(keys).map(k => form.values[k]?.origin || '').find(o => /^(group|world):/.test(o));
  const about = !data.rows.length ? null : [
    `${data.faction_name || `Phái ${data.faction}`}, nhánh ${data.route_name || data.route}${bot.level ? `, cấp ${bot.level}` : ''}.`,
    data.points > 0 ? `Còn ${data.points} điểm kỹ năng chưa cộng.` : '',
    bot.state === 'online' ? '' : `Bot không ở trong game, số liệu lúc ${clock(data.at)}.`].filter(Boolean).join(' ');
  const empty = data.rows.length ? null : data.at && !data.faction ? 'Bot chưa vào phái nên chưa có bảng kỹ năng.' :
    data.at ? 'Chưa có dữ liệu chiêu của phái và nhánh này.' :
      bot.state === 'online' ? 'Chưa có dữ liệu: đang chờ bot gửi bảng kỹ năng.' : 'Chưa có dữ liệu: bot chưa online lần nào có gửi bảng kỹ năng. Bấm Chạy để bot vào game.';
  const note = !now.cluster ? 'Lượt chạy chỉ xem, không sửa được.' : !form ? 'Manager đang tắt: bật cụm để sửa.' :
    !keys ? 'Bản manager đang chạy chưa có cài đặt chọn kỹ năng, chỉ xem được.' : empty ? '' : 'Ô để trống hoặc "Tự chọn" thì bot tự quyết. Sửa xong bấm Lưu.';
  box.replaceChildren(...[
    el('div', {class: 'bar'}, el('h3', {textContent: 'Kỹ năng'}), editable && (own || !empty) ? auto : null, editable && !empty ? [undo, save] : null),
    about ? el('p', {textContent: about}) : null, empty ? el('p', {class: 'warn', textContent: empty}) : null,
    note ? el('p', {class: 'muted', textContent: note}) : null,
    layer ? el('p', {class: 'muted', textContent: `Một phần cài đặt đang theo ${ORIGIN(layer).replace('theo ', '')}.`}) : null, wrong,
    empty ? null : el('table', {}, el('thead', {}, el('tr', {}, ['Chiêu', 'Cấp / tối đa hiện tại', 'Sát thương mỗi đòn', 'Trạng thái', 'Dùng', 'Ưu tiên', 'Cộng tới cấp']
      .map(h => el('th', {textContent: h})))), el('tbody', {}, rows.map(line))),
    empty ? null : plan,
    empty ? null : el('h3', {textContent: 'Thanh kỹ năng'}),
    empty ? null : el('div', {class: 'slots'}, Array.from({length: SKILL_SLOTS}, (_, i) => slot(i + 1)))].filter(Boolean));
  if (active) box.querySelector(`[data-key="${active}"]`)?.focus({preventScroll: true});
}
// Gửi một lần cả bốn khóa. Khóa không đổi thì gửi lại đúng giá trị riêng đang có (hoặc null), để không đè cài đặt của nhóm, world.
async function sendSkills(now, done, reset) {
  const {data: {keys}, form} = now.skills, edit = now.skillsEdit;
  const files = form.files, was = skillLists(skillDraft(form, keys)), want = edit && skillLists(edit.draft), patch = {};
  for (const [what, key] of Object.entries(keys)) {
    const lower = files.group.json[key] ?? files.world.json[key] ?? [];
    patch[key] = reset ? null : JSON.stringify(want[what]) === JSON.stringify(was[what]) ? files.bot.json[key] ?? null :
      want[what].length || lower.length ? want[what] : null;
  }
  now.skillsSaving = true; now.skillsError = '';
  try {
    await api('/api/bot-behavior', {cluster: now.cluster, bot: now.id, scope: 'bot', patch, base: reset ? files.bot.sha : edit.base});
    now.skillsEdit = null; toast(done);
  } catch (e) {
    if (e.status === 409) { now.skillsEdit = null; toast('Có người vừa sửa, tải lại'); }
    else { now.skillsError = e.problems?.map(p => p.reason).join('; ') || message(e); toast(message(e)); }
  } finally { now.skillsSaving = false; document.activeElement?.blur(); refresh(true); }
}
