'use strict';
const $ = id => document.getElementById(id);
// Dữ liệu chỉ đi qua text node, không ghép HTML.
const el = (tag, props = {}, ...children) => {
  const node = Object.assign(document.createElement(tag), props);
  node.append(...children.flat().filter(Boolean));
  return node;
};
const PANELS = {'bang-tui-do': 'Bảng túi đồ', 'bang-ky-nang': 'Bảng kỹ năng', 'bang-nhiem-vu': 'Bảng nhiệm vụ', 'bang-nhan-vat': 'Bảng nhân vật'};
const label = name => PANELS[name] || name;
const when = id => `${id.slice(6, 8)}/${id.slice(4, 6)}/${id.slice(0, 4)} lúc ${id.slice(9, 11)}:${id.slice(11, 13)}`;
const clock = s => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, '0')}`;
let runs = [], current = '';

// Địa chỉ dạng /videos#<lượt>/<tên>/<giây>, mở là tới đúng chỗ.
function show() {
  const [run, name, second] = location.hash.slice(1).split('/');
  const found = runs.find(r => r.id === run)?.clips.some(c => c.name === name);
  $('player').hidden = !found;
  if (!found) { $('video').pause(); current = ''; return run ? $('runs').scrollIntoView() : undefined; }
  $('title').textContent = `${label(name)}, ${when(run)}`;
  const video = $('video'), jump = () => { if (second) video.currentTime = Number(second) || 0; };
  if (current !== run + '/' + name) {
    current = run + '/' + name;
    video.src = `/videos/${run}/${name}.mp4`;
    video.addEventListener('loadedmetadata', jump, {once: true});
  } else jump();
  for (const a of document.querySelectorAll('a.clip')) a.toggleAttribute('aria-current', a.hash === `#${run}/${name}`);
  $('player').scrollIntoView();
}
function draw() {
  $('runs').replaceChildren(...runs.map(run => el('section', {}, el('h2', {}, 'Lượt ' + when(run.id)),
    el('div', {className: 'bar clips'}, run.clips.map(c => el('a', {className: 'button clip', href: `#${run.id}/${c.name}`}, label(c.name)))),
    run.report && el('details', {}, el('summary', {}, 'Báo cáo của lượt này'), el('pre', {}, run.report)))));
  if (!runs.length) $('runs').replaceChildren(el('section', {}, el('h2', {}, 'Chưa có video'), el('p', {}, 'Video hiện ở đây sau lượt quay bot kế tiếp.')));
}
$('video').addEventListener('timeupdate', () => { $('at').textContent = clock($('video').currentTime); });
$('video').addEventListener('error', () => { $('at').textContent = 'Không tải được video, có thể đã quá 7 ngày'; });
$('copy').onclick = async () => {
  $('video').pause();
  const link = `${location.origin}/videos#${current}/${Math.floor($('video').currentTime)}`;
  try { await navigator.clipboard.writeText(link); $('copy').textContent = 'Đã chép'; }
  catch { prompt('Chép link này:', link); }
  setTimeout(() => { $('copy').textContent = 'Chép link tới giây này'; }, 2000);
};
addEventListener('hashchange', show);
fetch('/api/videos').then(r => r.ok ? r.json() : Promise.reject()).then(x => { runs = x.runs; draw(); show(); })
  .catch(() => $('runs').replaceChildren(el('section', {}, el('h2', {}, 'Không tải được danh sách'), el('p', {}, 'Hãy tải lại trang.'))));
