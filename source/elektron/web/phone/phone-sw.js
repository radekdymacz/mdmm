/* The phone page without a network: the newest page while there is one, else the last one seen. For a site that serves this
   file beside the page (its policy must allow worker-src 'self' and connect-src 'self'). */
const STORE = "mdmm-phone";
const ours = u => /\/phone(\.html)?$/.test(new URL(u).pathname);
addEventListener("install", e => { skipWaiting(); e.waitUntil(caches.open(STORE).then(c => c.add("phone")).catch(() => {})); });
addEventListener("activate", e => e.waitUntil(clients.claim()));
addEventListener("fetch", e => {
	if (e.request.method !== "GET" || !ours(e.request.url)) return;
	e.respondWith((async () => {
		const c = await caches.open(STORE);
		try { const r = await fetch(e.request); if (r.ok) c.put("phone", r.clone()); return r; }
		catch (x) { return (await c.match("phone")) || Response.error(); }
	})());
});
