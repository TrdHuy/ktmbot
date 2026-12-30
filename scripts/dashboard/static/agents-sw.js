'use strict';
// Tin push không mang nội dung; service worker hỏi dashboard qua Tailscale để biết việc gì.
const kinds = new URL(self.location).searchParams.get('kinds') || '';
self.addEventListener('push', event => event.waitUntil((async () => {
  let events = [];
  try {
    const reply = await fetch('/api/agents/events?kinds=' + encodeURIComponent(kinds), {signal: AbortSignal.timeout(8000)});
    if (reply.ok) events = (await reply.json()).events;
  } catch { /* điện thoại chưa bật Tailscale */ }
  const one = events.length === 1;
  await self.registration.showNotification(
    one ? events[0].title : events.length ? `${events.length} việc mới chờ anh` : 'Có việc mới chờ anh',
    {body: one ? '' : events.length ? events.slice(0, 5).map(e => e.title).join('\n') : 'Bật Tailscale rồi mở trang để xem.',
     tag: 'ktm-agents', renotify: true, data: one ? events[0].anchor : ''});
})()));
self.addEventListener('notificationclick', event => {
  event.notification.close();
  event.waitUntil((async () => {
    const url = '/agents' + (event.notification.data ? '#' + event.notification.data : '');
    for (const page of await clients.matchAll({type: 'window'})) {
      if (new URL(page.url).pathname === '/agents') { await page.navigate(url); return page.focus(); }
    }
    return clients.openWindow(url);
  })());
});
