// BuddyGuard counselor page: offline cache.
// Page + Leaflet: network first (so updates arrive), cache when offline.
// Map tiles: cache first; every tile looked at while online stays available offline.
const VERSION = "web-1.7";
const SHELL = "bg-shell-" + VERSION;
const TILES = "bg-tiles-v1";
const MAX_TILES = 4000;
const SHELL_URLS = [
  "./", "./index.html", "./manifest.webmanifest", "./icon-192.png", "./icon-512.png",
  "https://unpkg.com/leaflet@1.9.4/dist/leaflet.css",
  "https://unpkg.com/leaflet@1.9.4/dist/leaflet.js",
];

self.addEventListener("install", (e) => {
  e.waitUntil(caches.open(SHELL).then((c) =>
    Promise.all(SHELL_URLS.map((u) => c.add(new Request(u, { cache: "reload" })).catch(() => {})))));
  self.skipWaiting();
});

self.addEventListener("activate", (e) => {
  e.waitUntil(caches.keys()
    .then((keys) => Promise.all(keys.filter((k) => k.startsWith("bg-shell-") && k !== SHELL).map((k) => caches.delete(k))))
    .then(() => self.clients.claim()));
});

self.addEventListener("fetch", (e) => {
  const req = e.request;
  if (req.method !== "GET") return;
  const url = new URL(req.url);
  if (url.hostname.endsWith("tile.openstreetmap.org")) { e.respondWith(tile(req)); return; }
  if (url.hostname === "unpkg.com") { e.respondWith(networkFirst(req, false)); return; }
  if (url.origin === self.location.origin) { e.respondWith(networkFirst(req, req.mode === "navigate")); return; }
});

function timeout(p, ms) {
  return new Promise((ok, fail) => { const t = setTimeout(() => fail(new Error("timeout")), ms); p.then((v) => { clearTimeout(t); ok(v); }, (err) => { clearTimeout(t); fail(err); }); });
}

async function networkFirst(req, isPage) {
  const c = await caches.open(SHELL);
  try {
    const res = await timeout(fetch(req), 4000);
    if (res.ok) c.put(req, res.clone());
    return res;
  } catch (err) {
    const hit = await c.match(req, { ignoreSearch: true }) ||
                (isPage ? (await c.match("./index.html")) || (await c.match("./")) : null);
    if (hit) return hit;
    throw err;
  }
}

let puts = 0;
async function tile(req) {
  const c = await caches.open(TILES);
  const hit = await c.match(req.url);
  if (hit) return hit;
  const res = await fetch(req);
  if (res.ok) {
    await c.put(req.url, res.clone());
    if (++puts % 50 === 0) {
      const keys = await c.keys();
      for (const k of keys.slice(0, Math.max(0, keys.length - MAX_TILES))) await c.delete(k);
    }
  }
  return res;
}
