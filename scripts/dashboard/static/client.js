'use strict';
const $ = id => document.getElementById(id);
// Dữ liệu chỉ đi qua text node, không ghép HTML.
const el = (tag, props = {}, ...children) => {
  const node = Object.assign(document.createElement(tag), props);
  node.append(...children.flat().filter(Boolean));
  return node;
};
const TICKETS = 'https://github.com/TrdHuy/KiemTheMobile/issues/';
const size = bytes => (bytes / 1e6).toLocaleString('vi-VN', {maximumFractionDigits: 1}) + ' MB';
const when = text => new Date(text).toLocaleString('vi-VN', {hour12: false, dateStyle: 'short', timeStyle: 'short'});

function facts(row) {
  return [
    el('p', {className: 'muted'}, `Đăng ${when(row.published_at)} · ${size(row.size)} · Server: ${row.server}`),
    row.withdrawn && el('p', {className: 'bad'}, el('b', {}, 'Ngừng dùng: '), row.withdrawn),
    el('h3', {}, 'Cần thử'), el('p', {className: 'notes'}, row.notes),
    row.tickets.length > 0 && el('p', {}, 'Ticket: ', row.tickets.map(n =>
      el('a', {href: TICKETS + n, target: '_blank', rel: 'noopener'}, '#' + n))),
    !row.withdrawn && el('a', {className: 'button download', href: '/client/apk/' + row.id}, 'Tải APK'),
    el('details', {}, el('summary', {}, 'Thông tin kỹ thuật'),
      el('p', {}, 'Mã bản: ' + row.id), el('p', {}, 'Commit: ' + row.commit), el('p', {}, 'SHA-256: ' + row.sha256)),
  ];
}
function drawQr({size: side, path}) {
  const make = (tag, values) => {
    const node = document.createElementNS('http://www.w3.org/2000/svg', tag);
    for (const [k, v] of Object.entries(values)) node.setAttribute(k, v);
    return node;
  };
  // Viền trắng 4 ô, luôn đen trên trắng kể cả giao diện tối.
  const svg = make('svg', {viewBox: `-4 -4 ${side + 8} ${side + 8}`, role: 'img', 'aria-label': 'Mã QR của trang này', 'shape-rendering': 'crispEdges'});
  svg.append(make('rect', {x: -4, y: -4, width: side + 8, height: side + 8, fill: '#fff'}), make('path', {d: path, fill: '#000'}));
  $('qr').replaceChildren(svg);
}
const notice = (title, text) => $('latest').replaceChildren(el('section', {}, el('h2', {}, title), el('p', {}, text)));

async function load() {
  const reply = await fetch('/api/client-releases', {signal: AbortSignal.timeout(10000)});
  if (!reply.ok) throw new Error();
  const {configured, releases, page, qr} = await reply.json();
  if (!configured) return notice('Chưa cấu hình', 'Dashboard này chưa bật trang tải bản client. Hãy báo người quản lý dashboard.');
  $('share').hidden = !qr;
  if (qr) { drawQr(qr); $('address').textContent = page; }
  const latest = releases.find(row => !row.withdrawn);
  const others = releases.filter(row => row !== latest);
  if (latest) $('latest').replaceChildren(el('section', {}, el('p', {className: 'ok'}, el('b', {}, 'Bản mới nhất')), el('h2', {}, latest.version), facts(latest)));
  else if (releases.length) notice('Chưa có bản nào dùng được', 'Các bản đã đăng đều ngừng dùng. Hãy quay lại sau.');
  else notice('Chưa có bản nào', 'Khi có bản mới, nút tải sẽ hiện ở đây.');
  $('help').hidden = !latest;
  $('older').hidden = !others.length;
  $('list').replaceChildren(...others.map(row => el('details', {className: 'group'},
    el('summary', {}, el('b', {}, row.version), el('span', {className: row.withdrawn ? 'bad' : 'muted'}, row.withdrawn ? ' Ngừng dùng' : when(row.published_at))), facts(row))));
}
load().catch(() => notice('Không tải được danh sách', 'Kiểm tra mạng rồi tải lại trang.'));
