import asyncio, sys
from playwright.async_api import async_playwright

from pathlib import Path
WEB_DIR = Path(__file__).resolve().parents[2] / "web"
PAGE = (WEB_DIR / "index.html").as_uri()

# Fake C01 behind navigator.bluetooth: answers SYNC and GATHER like README §5–§6, then streams TAG_POSITION.
MOCK = r"""
(() => {
  const SVC = "39c2ae25-c509-4902-bad6-fa7d52cbbb86";
  const CTRL = "7f3f8d94-cb46-46a7-ac11-91d75bacf707";
  const EVT = "8ed898b1-50a1-4dad-8779-2bfa73ed78b9";
  window.__written = [];
  function frame(kind, tag, value, ev, req, data) {
    const b = new Uint8Array(20), v = new DataView(b.buffer);
    b[0]=1; b[1]=kind; b[2]=tag; b[3]=value;
    v.setUint32(4, ev, true); v.setUint32(8, req >>> 0, true); v.setUint32(12, data >>> 0, true); v.setUint32(16, curBoot, true);
    return b;
  }
  let curBoot = 0x01020304, subscribed = false, synced = false;
  const openAlerts = new Set();
  window.__rejected = [];
  window.__setBoot = (b) => { curBoot = b; openAlerts.clear(); };
  const evt = new EventTarget();
  evt.uuid = EVT; evt.properties = { notify: false, indicate: true };
  let tries = 0; evt.startNotifications = async () => { if (tries++ === 0) throw new Error("GATT operation failed for unknown reason."); subscribed = true; return evt; };
  evt.push = (b) => {
    const v = new DataView(b.buffer);
    if ((b[1] === 2 || b[1] === 6) && v.getUint32(4, true)) openAlerts.add(v.getUint32(4, true));
    evt.value = v; evt.dispatchEvent(new Event("characteristicvaluechanged"));
  };
  let nextEv = 5;
  const ctrl = { uuid: CTRL, properties: { write: true },
    writeValueWithResponse: async (bytes) => {
      window.__written.push(Array.from(bytes));
      const v = new DataView(bytes.buffer, bytes.byteOffset, 16), op = bytes[1], tag = bytes[2], req = v.getUint32(4, true);
      const reject = (why) => { window.__rejected.push([op, why]); throw new Error("GATT operation failed: " + why); };
      if (bytes.length !== 16) reject("length");
      if (bytes[0] !== 1 || op < 1 || op > 6 || !req || bytes[3] !== 0 || (op !== 2 && tag !== 0)) reject("invalid frame");
      if (op === 6 && (v.getUint32(8, true) < 1 || v.getUint32(8, true) > 60 || v.getUint32(12, true) !== 0)) reject("invalid window");
      if (!subscribed) reject("subscribe to Event first");
      if (op !== 1 && !synced) reject("SYNC first");
      if (op === 4 || op === 5) {
        const alertId = v.getUint32(8, true), alertBoot = v.getUint32(12, true);
        if (alertBoot !== curBoot || !openAlerts.has(alertId)) reject("unknown alert");
        if (op === 5) openAlerts.delete(alertId);
      }
      if (op === 1) {
        synced = true;
        const lastBoot = v.getUint32(8, true);
        window.__syncResult = lastBoot && lastBoot !== curBoot ? 2 : 0;
      }
      setTimeout(() => {
        if (op === 1) {
          evt.push(frame(1, 1, 1, 0, req, 800));
          evt.push(frame(1, 2, 1, 0, req, 800));
          evt.push(frame(1, 3, 0, 0, req, 0xFFFFFFFF));
          evt.push(frame(4, 0, window.__syncResult || 0, 0, req, 0));
        } else if (op === 3) {
          if (tag === 0 || tag === 1) setTimeout(() => evt.push(frame(5, 1, 0, 0, Math.round(39.955 * 1e7), Math.round(-75.19 * 1e7))), 300);
        } else if (op === 6) {
          const min = v.getUint32(8, true);
          if (window.__wifiReject) { evt.push(frame(10, 0, 3, 0, req, min)); return; }
          evt.push(frame(10, 0, 1, 0, req, min));
          evt.push(frame(10, 1, 0, 0, req, min));
          evt.push(frame(10, 2, 0, 0, req, min));
          setTimeout(() => evt.push(frame(10, 1, 1, 0, req, min)), 300);
          setTimeout(() => evt.push(frame(10, 2, 2, 0, req, min)), 600);
        } else if (op === 2) {
          evt.push(frame(3, tag, 0, 0, req, 3));
          setTimeout(() => evt.push(frame(3, tag, 1, nextEv++, req, 120)), 300);
        }
      }, 50);
    } };
  const svc = { uuid: SVC, getCharacteristics: async () => [ctrl, evt] };
  const dev = new EventTarget();
  dev.name = "C01";
  dev.gatt = { connected: false,
    connect: async () => {
      window.__connects = (window.__connects || 0) + 1;
      if (window.__cacheMiss) throw new Error("Bluetooth Device is no longer in range.");
      dev.gatt.connected = true; return { getPrimaryServices: async () => [svc] };
    },
    disconnect: () => { dev.gatt.connected = false; subscribed = false; synced = false; dev.dispatchEvent(new Event("gattserverdisconnected")); } };
  dev.dropLink = () => dev.gatt.disconnect();   // C01 reboot / out of range
  window.__evt = evt; window.__frame = frame; window.__dev = dev;
  window.__nextEv = () => nextEv++;
  window.__notes = [];
  window.Notification = class {
    constructor(title, opts) { window.__notes.push({ title, body: (opts && opts.body) || "" }); this.close = () => {}; }
    static get permission() { return "granted"; }
    static requestPermission() { return Promise.resolve("granted"); }
  };
  window.__choosers = 0;
  Object.defineProperty(navigator, "bluetooth", { value: {
    requestDevice: async (o) => { window.__opts = o; window.__choosers++; window.__cacheMiss = false; return dev; },
    getDevices: async () => [dev],
  } });
})();
"""

LEAFLET_STUB = r"""
window.L = (() => {
  const calls = window.__lcalls = [];
  const chain = (name) => new Proxy(function(){}, { get: (t, k) => (...a) => { calls.push(name + "." + String(k)); return k === "getZoom" ? 17 : chain(name); } });
  return {
    map: () => { calls.push("map"); return chain("map"); },
    tileLayer: () => chain("tile"),
    marker: (ll) => { calls.push("marker " + ll.join(",")); return chain("marker"); },
    divIcon: (o) => ({ o }),
    polyline: () => chain("polyline"),
    circle: () => chain("circle"),
  };
})();
"""

async def run(stub_leaflet):
    errors = []
    async with async_playwright() as p:
        b = await p.chromium.launch()
        pg = await b.new_page(viewport={"width": 1280, "height": 900})
        pg.on("pageerror", lambda e: errors.append(str(e)))
        await pg.add_init_script(MOCK)
        async def route(r):
            if stub_leaflet and r.request.url.endswith("leaflet.js"):
                await r.fulfill(body=LEAFLET_STUB, content_type="application/javascript")
            else:
                await r.abort()
        await pg.route("https://unpkg.com/**", route)
        await pg.route("**/*tile.openstreetmap.org/**", lambda r: r.abort())
        await pg.goto(PAGE)
        assert await pg.inner_text("#noFix") == "No fix yet"
        await pg.click("#btnConnect")
        await pg.wait_for_timeout(2200)
        st = await pg.inner_text("#statusText")
        assert st == "Connected", st
        w = await pg.evaluate("window.__written")
        assert w[0][:4] == [1, 1, 0, 0] and len(w[0]) == 16, w
        assert w[0][8:] == [0]*8, "first SYNC cursor 0,0"
        tags = await pg.inner_text("#tags")
        assert "T01" in tags and "Online" in tags and "Not seen" in tags and "No fix yet" in tags, tags

        # README T02 position + T01 no-fix
        await pg.evaluate("""() => {
          const b = new Uint8Array([1,5,2,3, 0,0,0,0, 0xD8,0x9E,0xD0,0x17, 0x50,0xA4,0x2E,0xD3, 4,3,2,1]);
          __evt.push(b);
          __evt.push(__frame(5, 1, 255, 0, 0, 0));
        }""")
        await pg.wait_for_timeout(200)
        tags = await pg.inner_text("#tags")
        assert "39.954812, -75.191800" in tags, tags
        assert "No fix yet · GPS searching" in tags, tags
        assert await pg.is_hidden("#noFix")

        # SOS T01 history event, then replay must be ignored
        await pg.evaluate("() => { const f = __frame(2, 1, 0, 9, 0, 250); __evt.push(f); __evt.push(f); }")
        await pg.wait_for_timeout(500)
        assert await pg.is_visible("#alarm"), "SOS opens the full-screen alarm"
        assert "T01 sent SOS" in await pg.inner_text("#alarmTitle")
        alerts = await pg.inner_text("#alerts")
        assert alerts.count("SOS") == 1, alerts
        notes = await pg.evaluate("window.__notes")
        assert len(notes) == 1 and "T01" in notes[0]["title"], notes
        assert await pg.evaluate("siren !== null"), "siren is ringing"
        await pg.click("#alarmAck")
        await pg.wait_for_timeout(50)
        assert await pg.is_hidden("#alarm")
        seen = (await pg.evaluate("window.__written"))[-1]
        assert seen[:4] == [1, 4, 0, 0] and seen[8:] == [9, 0, 0, 0, 4, 3, 2, 1], ("op 4 SEEN for SOS #9", seen)
        assert await pg.evaluate("siren === null")
        assert "handled" in await pg.inner_text("#alerts")

        # Fall = SOS value 1: alarm with T02's last fix, notification, map link, title flash
        await pg.evaluate("() => __evt.push(__frame(2, 2, 1, 10, 0, 300))")
        await pg.wait_for_timeout(900)
        assert "T02 fell" in await pg.inner_text("#alarmTitle")
        assert "detected an impact" in await pg.inner_text("#alarmSub")
        loc = await pg.inner_text("#alarmLoc")
        assert "39.954812, -75.191800" in loc, loc
        assert "39.954812" in await pg.get_attribute("#alarmGmaps", "href")
        notes = await pg.evaluate("window.__notes")
        assert len(notes) == 2 and "fell" in notes[1]["title"] and "39.954812" in notes[1]["body"], notes
        assert "FALL" in await pg.inner_text("#tags")
        titles = set()
        for _ in range(4):
            titles.add(await pg.title()); await pg.wait_for_timeout(450)
        assert any("fell" in t for t in titles), titles
        await pg.click("#alarmMap")
        assert await pg.is_hidden("#alarm") and await pg.is_visible("#alarmBar")
        assert await pg.evaluate("siren === null"), "map view mutes the siren"
        await pg.click("#alarmBarAck")
        assert await pg.is_hidden("#alarmBar")
        assert "fell" not in await pg.title()
        assert "FALL" not in await pg.inner_text("#tags")

        # Simulated fall while connected: alarm, but no real ROLL_CALL and the sync cursor stays C01's
        before_w = len(await pg.evaluate("window.__written"))
        cur = await pg.evaluate("[cursor.boot, cursor.event]")
        await pg.keyboard.press("F")
        await pg.wait_for_timeout(200)
        assert "T01 fell" in await pg.inner_text("#alarmTitle") and "simulated" in await pg.inner_text("#alarmSub")
        assert len(await pg.evaluate("window.__written")) == before_w, "simulation writes nothing to C01"
        assert await pg.evaluate("[cursor.boot, cursor.event]") == cur
        await pg.click("#alarmAck")
        await pg.wait_for_timeout(1700)
        assert len(await pg.evaluate("window.__written")) == before_w, "acking a simulated alarm writes nothing"

        # Possible Fall = kind 6 (team doc): alarm, kind 7 position status, op 4 seen, op 5 resolved, kind 9
        await pg.evaluate("() => __evt.push(__frame(6, 1, 0, 30, 0, 500))")
        await pg.wait_for_timeout(150)
        assert "T01 fell" in await pg.inner_text("#alarmTitle")
        await pg.evaluate("() => __evt.push(__frame(7, 1, 0, 0, 30, 2 | (0xFFFF << 8)))")
        await pg.wait_for_timeout(100)
        assert "getting" in (await pg.inner_text("#alarmLoc")).lower()
        await pg.evaluate("() => { __evt.push(__frame(5, 1, 1, 0, Math.round(39.9551 * 1e7), Math.round(-75.1905 * 1e7))); __evt.push(__frame(7, 1, 1, 0, 30, 2 | (1 << 8))); }")
        await pg.wait_for_timeout(100)
        loc = await pg.inner_text("#alarmLoc")
        assert "39.955100, -75.190500" in loc and "getting" not in loc.lower(), loc
        await pg.click("#alarmAck")
        await pg.wait_for_timeout(50)
        seen = (await pg.evaluate("window.__written"))[-1]
        assert seen[:4] == [1, 4, 0, 0] and seen[8:] == [30, 0, 0, 0, 4, 3, 2, 1], seen
        await pg.evaluate("() => __evt.push(__frame(9, 1, 1, 31, 30, 100))")
        await pg.wait_for_timeout(100)
        assert "C01: seen" in await pg.inner_text("#alerts")
        await pg.click("[data-resolve]")
        await pg.wait_for_timeout(50)
        res = (await pg.evaluate("window.__written"))[-1]
        assert res[:4] == [1, 5, 0, 0] and res[8:] == [30, 0, 0, 0, 4, 3, 2, 1], res
        await pg.evaluate("() => __evt.push(__frame(9, 1, 2, 32, 30, 100))")
        await pg.wait_for_timeout(100)
        al = await pg.inner_text("#alerts")
        assert "C01: resolved" in al, al
        rid = await pg.evaluate("alarms.find((a) => a.eventId === 30).id")
        assert await pg.locator(f'[data-resolve="{rid}"]').count() == 0, "the resolved fall has no button any more"

        # The same fall event again (replay) is ignored
        await pg.evaluate("() => __evt.push(__frame(2, 2, 1, 10, 0, 300))")
        await pg.wait_for_timeout(200)
        assert await pg.is_hidden("#alarm")

        # Gather T01: Sending -> Short vibration started
        await pg.click(".tag[data-key=T01]")
        await pg.click("#btnGather")
        await pg.wait_for_timeout(20)
        g1 = await pg.inner_text("#gatherText")
        assert g1.startswith("Sending"), g1
        await pg.wait_for_timeout(600)
        g2 = await pg.inner_text("#gatherText")
        assert "Short vibration started" in g2, g2
        w = await pg.evaluate("window.__written")
        assert w[-1][:3] == [1, 2, 1], w[-1]

        # Roll call: always 01 03 00 00 (C01 rejects a tag byte), fresh request_id; T01 answers, T02 does not
        await pg.click("#btnRollCall")
        await pg.wait_for_timeout(30)
        rt0 = await pg.inner_text("#rcText")
        assert "Roll call…" in rt0, (rt0, await pg.evaluate("window.__rejected"))
        w = await pg.evaluate("window.__written")
        rc1 = w[-1]
        assert len(rc1) == 16 and rc1[:4] == [1, 3, 0, 0] and rc1[8:] == [0]*8 and rc1[4:8] != [0,0,0,0], rc1
        await pg.wait_for_timeout(500)
        tags = await pg.inner_text("#tags")
        assert "39.955000, -75.190000" in tags and "Roll call: ✅" in tags, tags
        rt = await pg.inner_text("#rcText")
        assert "replied 1/2" in rt, rt
        assert "Roll call: waiting" in await pg.inner_text("#tags")
        await pg.click("#btnRollCall")
        await pg.wait_for_timeout(50)
        rc2 = (await pg.evaluate("window.__written"))[-1]
        assert rc2[:4] == [1, 3, 0, 0] and rc2[4:8] != rc1[4:8], (rc1, rc2)
        await pg.wait_for_timeout(450)
        # C01 reports T02 did not answer the roll call (kind 7 value 4, ref = request ID)
        req = int.from_bytes(bytes(rc2[4:8]), "little")
        await pg.evaluate(f"() => __evt.push(__frame(7, 2, 4, 0, {req}, 0 | (0xFFFF << 8)))")
        await pg.wait_for_timeout(100)
        assert "Roll call done: no reply from T02" in await pg.inner_text("#rcText")
        assert "Roll call: tag did not reply" in await pg.inner_text("#tags")

        # The user's real C01 sends TAG_STATE value 4 = maintenance: keep the heartbeat, show "Maintenance", no alarm
        await pg.evaluate("() => __evt.push(new Uint8Array([1,1,1,4, 0,0,0,0, 0,0,0,0, 0xE2,4,0,0, 0xC4,0x6D,0x07,0xE2]))")
        await pg.evaluate("() => __evt.push(new Uint8Array([1,1,1,4, 21,0,0,0, 0,0,0,0, 0xE2,4,0,0, 0xC4,0x6D,0x07,0xE2]))")
        await pg.wait_for_timeout(200)
        row = await pg.inner_text(".tag[data-key=T01]")
        assert "Maintenance" in row and "Last heartbeat" in row and "No heartbeat yet" not in row, row
        assert await pg.is_hidden("#alarm"), "maintenance never rings"
        # Other unknown values are shown, not dropped
        await pg.evaluate("() => __evt.push(new Uint8Array([1,1,2,7, 0,0,0,0, 0,0,0,0, 0xE2,4,0,0, 0xC4,0x6D,0x07,0xE2]))")
        await pg.wait_for_timeout(100)
        assert "State 7" in await pg.inner_text(".tag[data-key=T02]")

        # Text GPS (NUS style) is decoded too
        await pg.evaluate("() => __evt.push(new TextEncoder().encode('$GPGGA,021500.00,3957.2840,N,07511.5150,W,1,07,1.2,20.0,M,,,,*47'))")
        await pg.wait_for_timeout(200)
        tags = await pg.inner_text("#tags")
        assert "Text GPS" in tags and "39.954733" in tags, tags

        log = await pg.inner_text("#log")
        assert "ROLL_CALL" in log and "roll call reply" in log and "retrying in 1.5 s" in log and "④ Subscribed to Event" in log and "TAG_POSITION T02" in log and "Duplicate event" in log and "SYNC_DONE OK" in log, log[:500]
        await pg.check("#onlyGps")
        only = await pg.inner_text("#log")
        assert "SYNC_DONE" not in only and "TAG_POSITION" in only

        # Disconnect
        await pg.evaluate("() => __dev.gatt.disconnect()")
        await pg.wait_for_timeout(100)
        assert "Disconnected" in await pg.inner_text("#statusText")
        assert await pg.is_disabled("#btnGather")

        if stub_leaflet:
            calls = await pg.evaluate("window.__lcalls")
            assert any(c.startswith("marker 39.954812") for c in calls), calls[:20]
        else:
            assert await pg.is_visible("#fallback")

        # Demo mode on a fresh page
        pg2 = await b.new_page(viewport={"width": 1280, "height": 900})
        pg2.on("pageerror", lambda e: errors.append("demo: " + str(e)))
        await pg2.route("https://unpkg.com/**", route)
        await pg2.goto(PAGE)
        await pg2.click("#btnSimFall")
        await pg2.wait_for_timeout(200)
        assert "T01 fell" in await pg2.inner_text("#alarmTitle")
        assert "simulated" in await pg2.inner_text("#alarmSub")
        assert "Getting position" in await pg2.inner_text("#alarmLoc")
        await pg2.wait_for_timeout(1600)
        loc = await pg2.inner_text("#alarmLoc")
        assert "39.95" in loc and "-75.19" in loc and "simulated position" in loc, loc
        assert "simulated position" in await pg2.inner_text("#tags")
        await pg2.click("#alarmAck")
        assert await pg2.is_hidden("#alarm")
        await pg2.keyboard.press("f")          # F key does the same
        await pg2.wait_for_timeout(200)
        assert await pg2.is_visible("#alarm")
        await pg2.click("#alarmAck")
        await pg2.click("#btnDemo")
        await pg2.wait_for_timeout(5000)
        await pg2.wait_for_timeout(2500)   # demo: T02 SOS at ~2 s, T01 fall at 7 s
        assert "T01 fell" in await pg2.inner_text("#alarmTitle")
        assert "1 more open alarm" in await pg2.inner_text("#alarmMore")
        t2 = await pg2.inner_text("#tags")
        assert "39.95" in t2 and "Missing" in t2, t2
        await b.close()
    assert not errors, errors
    print("ok", "stub" if stub_leaflet else "fallback")

async def run_fail():
    async with async_playwright() as p:
        b = await p.chromium.launch(); pg = await b.new_page()
        await pg.add_init_script(MOCK.replace('if (tries++ === 0) throw', 'if (true) throw'))
        await pg.route("https://unpkg.com/**", lambda r: r.abort())
        await pg.goto(PAGE); await pg.click("#btnConnect"); await pg.wait_for_timeout(2500)
        assert await pg.evaluate("__dev.gatt.connected") is False, "failed subscribe must drop the link"
        assert "Not connected (subscription failed)" in await pg.inner_text("#statusText")
        assert "bg_ble forget all" in await pg.inner_text("#warn")
        await b.close()
    print("ok subscribe-fail disconnects")

async def run_session():
    errors = []
    async with async_playwright() as p:
        b = await p.chromium.launch(); pg = await b.new_page(viewport={"width": 1280, "height": 900})
        pg.on("pageerror", lambda e: errors.append(str(e)))
        await pg.add_init_script(MOCK)
        await pg.route("https://unpkg.com/**", lambda r: r.abort())
        await pg.goto(PAGE)
        assert "web 1.7" in await pg.inner_text("#webVer")
        await pg.click("#btnConnect"); await pg.wait_for_timeout(2300)
        assert await pg.evaluate("synced") is True
        assert await pg.is_enabled("#btnRollCall"), "roll call enabled after SYNC_DONE"
        # history so the cursor moves
        await pg.evaluate("() => __evt.push(__frame(1, 2, 2, 12, 0, 6000))")      # T02 Missing, event 12
        await pg.wait_for_timeout(100)
        notes = await pg.evaluate("window.__notes")
        assert any("T02 missing" in n["title"] for n in notes), notes
        await pg.evaluate("() => { __evt.push(__frame(8, 2, 1, 13, 12, 500)); __evt.push(__frame(7, 2, 0, 14, 12, 3 | (0xFFFF << 8))); }")
        await pg.wait_for_timeout(100)
        row = await pg.inner_text(".tag[data-key=T02]")
        assert "reachable over LoRa" in row and "Position after missing: Waiting" in row, row

        # Unexpected drop -> automatic reconnect: discovery + subscribe + SYNC with the cursor, no chooser
        await pg.evaluate("() => __dev.dropLink()")
        await pg.wait_for_timeout(200)
        assert "reconnecting" in await pg.inner_text("#statusText")
        assert await pg.evaluate("synced") is False and await pg.is_disabled("#btnRollCall")
        await pg.wait_for_timeout(2500)
        assert "Connected" in await pg.inner_text("#statusText"), await pg.inner_text("#statusText")
        w = await pg.evaluate("window.__written")
        sync = [f for f in w if f[1] == 1][-1]
        assert sync[8:] == [4, 3, 2, 1, 14, 0, 0, 0], ("SYNC carries boot + last event", sync)
        assert await pg.evaluate("window.__choosers") == 1, "no chooser on reconnect"
        # exactly one listener after reconnect
        await pg.evaluate("() => __evt.push(__frame(1, 3, 0, 0, 0, 4321))")
        await pg.wait_for_timeout(100)
        rows = await pg.evaluate("logRows.filter((r) => (r.text || '').includes('4321 ms')).length")
        assert rows == 1, rows

        # User disconnect: no auto reconnect; "reconnect" button reconnects without the chooser
        await pg.click("#btnDisconnect"); await pg.wait_for_timeout(2500)
        assert await pg.evaluate("__dev.gatt.connected") is False
        assert await pg.is_enabled("#btnReconnect")
        await pg.click("#btnReconnect"); await pg.wait_for_timeout(2300)
        assert await pg.evaluate("__dev.gatt.connected") is True and await pg.evaluate("synced") is True
        assert await pg.evaluate("window.__choosers") == 1

        # C01 restarted (new boot): SYNC_DONE 2 -> explicit gap banner
        await pg.evaluate("() => { __setBoot(0x0A0B0C0D); __dev.dropLink(); }")
        await pg.wait_for_timeout(2700)
        assert await pg.is_visible("#gapBar"), "gap banner"
        assert "C01 restarted" in await pg.inner_text("#gapText")

        # macOS Chrome: after a drop the cached device is gone -> no retry storm, red bar, chooser on click
        await pg.evaluate("() => { window.__cacheMiss = true; __dev.dropLink(); }")
        await pg.wait_for_timeout(1600)
        assert await pg.is_visible("#linkBar")
        assert "scan again" in await pg.inner_text("#linkText"), await pg.inner_text("#linkText")
        n1 = await pg.evaluate("window.__connects")
        await pg.wait_for_timeout(2500)
        assert await pg.evaluate("window.__connects") == n1, "stops retrying after a cache miss"
        notes = await pg.evaluate("window.__notes")
        assert any("C01 Bluetooth lost" in n["title"] for n in notes), notes
        ch = await pg.evaluate("window.__choosers")
        await pg.click("#linkBtn"); await pg.wait_for_timeout(2300)
        assert await pg.evaluate("window.__choosers") == ch + 1, "reconnect opens the chooser"
        assert await pg.evaluate("synced") is True and await pg.is_hidden("#linkBar")

        # op 4 for an alert from the old boot is refused by C01 (firmware checks the boot ID)
        assert not errors, errors
        await b.close()
    print("ok session: reconnect, gating, missing, gap")

async def run_wifi():
    errors = []
    async with async_playwright() as p:
        b = await p.chromium.launch(); pg = await b.new_page(viewport={"width": 1280, "height": 900})
        pg.on("pageerror", lambda e: errors.append(str(e)))
        await pg.add_init_script(MOCK)
        await pg.route("https://unpkg.com/**", lambda r: r.abort())
        await pg.goto(PAGE)
        assert await pg.is_disabled("#btnWifi")
        await pg.click("#btnConnect"); await pg.wait_for_timeout(2300)
        assert await pg.is_enabled("#btnWifi")
        # Old firmware / no Wi-Fi: C01 answers "rejected" -> page stays connected
        await pg.evaluate("window.__wifiReject = true")
        await pg.click("#btnWifi"); await pg.wait_for_timeout(400)
        assert "has no Wi-Fi window" in await pg.inner_text("#wifiText"), await pg.inner_text("#wifiText")
        assert await pg.evaluate("__dev.gatt.connected") is True
        await pg.evaluate("window.__wifiReject = false")
        # Normal: 10 minutes; C01 started, T01 ACK, T02 no ACK -> page disconnects on purpose
        await pg.select_option("#wifiMin", "10")
        n_conn = await pg.evaluate("window.__connects")
        await pg.click("#btnWifi"); await pg.wait_for_timeout(1800)
        w = await pg.evaluate("window.__written")
        f = [x for x in w if x[1] == 6][-1]
        assert f[:4] == [1, 6, 0, 0] and f[8:] == [10, 0, 0, 0, 0, 0, 0, 0] and f[4:8] != [0, 0, 0, 0], f
        assert await pg.evaluate("window.__rejected") == [], await pg.evaluate("window.__rejected")
        assert await pg.is_visible("#otaBar")
        ota = await pg.inner_text("#otaText")
        assert "T01 ✅" in ota and "T02 ❌" in ota and "Base OTA mode until" in ota, ota
        assert await pg.evaluate("__dev.gatt.connected") is False
        await pg.wait_for_timeout(3000)
        assert await pg.evaluate("window.__connects") == n_conn, "no auto-reconnect after base OTA mode"
        assert not await pg.is_visible("#linkBar"), "no link-lost bar for an intended disconnect"
        logs = await pg.evaluate("logRows.map(r => r.text).join('|')")
        assert "WIFI_WINDOW C01 Wi-Fi window started" in logs and "WIFI_WINDOW T02 No LoRa ACK" in logs
        assert not errors, errors
        await b.close()
    print("ok wifi window: op 6, kind 10, intended disconnect")


import threading, http.server, functools, socketserver
def serve(port=8799):
    h = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(WEB_DIR))
    class Q(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *a): pass
    socketserver.ThreadingTCPServer.allow_reuse_address = True
    httpd = socketserver.ThreadingTCPServer(("127.0.0.1", port), functools.partial(Q, directory=str(WEB_DIR)))
    httpd.daemon_threads = True
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    return httpd
URL = "http://localhost:8799/"
ME = {"latitude": 39.9520, "longitude": -75.1910, "accuracy": 8}

async def run_geo_mobile(stub_leaflet):
    errors = []
    async with async_playwright() as p:
        b = await p.chromium.launch()
        ctx = await b.new_context(viewport={"width": 412, "height": 915}, device_scale_factor=2, is_mobile=True,
                                  has_touch=True, geolocation=ME, permissions=["geolocation"], service_workers="block")
        pg = await ctx.new_page()
        pg.on("pageerror", lambda e: errors.append(str(e)))
        await pg.add_init_script(MOCK)
        async def route(r):
            if stub_leaflet and r.request.url.endswith("leaflet.js"):
                await r.fulfill(body=LEAFLET_STUB, content_type="application/javascript")
            else:
                await r.abort()
        await pg.route("https://unpkg.com/**", route)
        await pg.route("**/*tile.openstreetmap.org/**", lambda r: r.abort())
        await pg.goto(URL)
        assert await pg.title() == "BuddyGuard · Counselor"
        assert not await pg.is_visible("#btnDemo"), "secondary buttons folded on phones"
        await pg.click("#moreBtn"); assert await pg.is_visible("#btnDemo"); await pg.click("#moreBtn")
        await pg.wait_for_timeout(800)
        assert await pg.is_visible("#meBox"), "permission already granted: my location starts by itself"
        await pg.click("#btnMe"); await pg.wait_for_timeout(200)
        assert not await pg.is_visible("#meBox")
        await pg.click("#btnMe"); await pg.wait_for_timeout(800)
        mt = await pg.inner_text("#meText")
        assert "My location ±8 m" in mt, mt
        assert "· on" in await pg.inner_text("#btnMe")
        assert await pg.evaluate("localStorage.getItem('bg.me')") == "1"
        await pg.click("#btnConnect"); await pg.wait_for_timeout(2200)
        assert await pg.inner_text("#statusText") == "Connected"
        await pg.click("#btnRollCall"); await pg.wait_for_timeout(900)
        tags = await pg.inner_text("#tags")
        import re as _re
        assert _re.search(r"34\d m away · to your north", tags), tags
        # Fall alarm card shows distance + direction from the counselor
        await pg.click("#moreBtn"); await pg.click("#btnSimFall"); await pg.wait_for_timeout(1900)
        loc = await pg.inner_text("#alarmLoc")
        assert "🧭 " in loc and "away · to your" in loc, loc
        assert not await pg.is_visible("#btnDemo"), "more menu closes after a button in it is used"
        await pg.click("#alarmMap"); await pg.wait_for_timeout(400)
        if stub_leaflet:
            calls = await pg.evaluate("window.__lcalls")
            assert any(c.startswith("marker 39.952,-75.191") for c in calls), [c for c in calls if c.startswith("marker")]
            assert "map.fitBounds" in calls, "alarm view fits counselor + tag"
        sw = await pg.evaluate("[document.documentElement.scrollWidth, innerWidth]")
        assert sw[0] <= sw[1], f"horizontal overflow on phone: {sw}"
        # Leaflet's +/- control (z-index 1000) must scroll under the sticky header, not float over it
        hit = await pg.evaluate("""() => {
            const w = document.getElementById('mapWrap'), c = document.createElement('div');
            c.style.cssText = 'position:absolute;left:10px;top:10px;width:40px;height:80px;z-index:1000;background:#fff';
            w.appendChild(c);
            const h = document.querySelector('header').getBoundingClientRect().height;
            window.scrollTo(0, w.getBoundingClientRect().top + scrollY + 50 - h / 2);
            const r = c.getBoundingClientRect(), e = document.elementFromPoint(r.left + 20, h / 2);
            c.remove(); window.scrollTo(0, 0);
            return [!!(e && e.closest('header')), e && (e.id || e.tagName)];
        }""")
        assert hit[0], f"map control painted over the header: {hit}"
        # Turning it off forgets the position
        await pg.click("#alarmBarAck") if await pg.is_visible("#alarmBarAck") else None
        await pg.click("#btnMe"); await pg.wait_for_timeout(200)
        assert not await pg.is_visible("#meBox") and await pg.evaluate("localStorage.getItem('bg.me')") == "0"
        assert "away · to your" not in await pg.inner_text("#tags")
        assert not errors, errors
        await b.close()
    print("ok geo + phone layout", "stub" if stub_leaflet else "fallback")

async def run_geo_denied():
    async with async_playwright() as p:
        b = await p.chromium.launch()
        ctx = await b.new_context(viewport={"width": 412, "height": 915}, is_mobile=True, service_workers="block")
        pg = await ctx.new_page()
        await pg.add_init_script(MOCK)
        await pg.add_init_script("navigator.geolocation.watchPosition = (ok, fail) => { setTimeout(() => fail({code: 1, message: 'User denied Geolocation'}), 50); return 7; }; navigator.geolocation.clearWatch = () => {};")
        await pg.route("https://unpkg.com/**", lambda r: r.abort())
        await pg.goto(URL)
        await pg.click("#btnMe"); await pg.wait_for_timeout(300)
        assert "No location permission" in await pg.inner_text("#meText")
        assert "· on" not in await pg.inner_text("#btnMe")
        await b.close()
    print("ok geo denied message")

async def run_offline():
    async with async_playwright() as p:
        b = await p.chromium.launch()
        ctx = await b.new_context(viewport={"width": 412, "height": 915}, is_mobile=True)
        pg = await ctx.new_page()
        await pg.add_init_script(MOCK)
        await pg.goto(URL)
        await pg.evaluate("navigator.serviceWorker.ready.then(() => true)")
        await pg.wait_for_timeout(800)
        await pg.reload(); await pg.wait_for_timeout(500)
        assert await pg.evaluate("!!navigator.serviceWorker.controller"), "page controlled by the service worker"
        keys = await pg.evaluate("caches.open('bg-shell-web-1.7').then(c => c.keys()).then(k => k.map(r => new URL(r.url).pathname))")
        assert "/" in keys and "/manifest.webmanifest" in keys, keys
        await ctx.set_offline(True)
        await pg.reload(); await pg.wait_for_timeout(800)
        assert await pg.title() == "BuddyGuard · Counselor"
        assert await pg.is_visible("#btnConnect")
        assert "offline" in await pg.inner_text("#mapNote")
        await pg.goto(URL + "index.html")
        assert await pg.title() == "BuddyGuard · Counselor"
        await b.close()
    print("ok offline reload from service worker")

srv = serve()
asyncio.run(run_geo_mobile(True))
asyncio.run(run_geo_mobile(False))
asyncio.run(run_geo_denied())
asyncio.run(run_offline())
asyncio.run(run_wifi())
asyncio.run(run_session())
asyncio.run(run_fail())
asyncio.run(run(False))
asyncio.run(run(True))
