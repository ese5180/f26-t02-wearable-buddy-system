#!/usr/bin/env python3
"""BuddyGuard IMU live view + fall capture checked against the detector thresholds.

Run with the team venv (it has pyserial):
  .venv/bin/python tools/bg_imu_watch.py            # T02 (default)
  .venv/bin/python tools/bg_imu_watch.py --tag T01

While it runs, type a key and press Return:
  (empty)  capture the last ~5 s of 104 Hz data now (works even below 2.5 g)
  n        normal profile - use this for drop tests  (bg fall test off, saved)
  t        desk demo profile: a light tap triggers  (bg fall test on, saved)
  t 2500   demo profile with a higher impact threshold in mg (1050-7000): taps/shakes ignored
  v        motor test (bg vibrate)
  r        LoRa counters (bg radio): tx_attempts should grow every ~10 s
  s        version / status (bg status)
  q        quit
Every fall decision on the board (POSSIBLE_FALL, NO_SUPPORTING_CUE, NOT_STILL) is
dumped automatically: 2 s before + 3 s after the impact, checked step by step
against the thresholds, saved as CSV (and a PNG when matplotlib exists) in
~/Downloads/bg-imu/.
After each on-board decision, exports the raw data from 2 s before to 3 s after the impact and checks it against every threshold.
"""
import argparse
import math
import re
import select
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path

import serial
import serial.tools.list_ports

BOARDS = {"T01": "D9:84:08", "T02": "D8:3D:60", "C01": "F8:01:B0"}
OUT = Path.home() / "Downloads" / "bg-imu"
ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
STAT_RE = re.compile(r"available=(\d+) .*age_ms=(-?\d+) error=(-?\d+)")
ERR_RE = re.compile(r"fifo_errors=(\d+) overflows=(\d+)")
PROF_RE = re.compile(r"fall profile=(test|normal) impact_mg=(\d+)")
STATUS_PROF_RE = re.compile(r"fall_profile=(TEST|normal)")
IMU_RE = re.compile(r"accel_mg=\((-?\d+),(-?\d+),(-?\d+)\) gyro_mrad_s=\((-?\d+),(-?\d+),(-?\d+)\)")
ROW_RE = re.compile(r"^(\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+),(-?\d+)$")
CFG_RE = re.compile(r"(\w+)=(\d+)")
HDR_RE = re.compile(r"# capture samples=(\d+) decision=(\S+) impact_ms=(\d+)(?: restarts=(\d+))?")
SHOW = ("radio tx_attempts", "FALL", "Fall profile", "profile=", "USER", "SOS", "type=3", "Delivery unconfirmed", "INCIDENT", "LSM6DSO", "FIFO verified", "vibrat", "version=", "No available", "drv2605", "haptic", "<err>", "<wrn>")
# Defaults from firmware/Kconfig; replaced by the board's own "# config" line on dump.
DEFAULTS = dict(pre_ms=2000, post_ms=4000, impact_mg=2500, low_mg=800, cue_ms=30,
                rotation_dps=150, settling_ms=500, still_ms=2000, still_band_mg=250,
                still_dps=30, cooldown_ms=5000, require_cue=1, test=0)
CUE_BEFORE_MS, ROTATION_AFTER_MS = 1000, 500  # fixed in fall_detection.c
DPS = 180.0 / math.pi / 1000.0                 # mrad/s -> deg/s


def out(text=""):
    """Print a full line, clearing the live status line first."""
    sys.stdout.write("\r\x1b[K" + text + "\n")
    sys.stdout.flush()


class Board:
    def __init__(self, port):
        self.port = port
        self.buf = b""
        self.s = serial.Serial()
        self.s.port, self.s.baudrate, self.s.timeout = port, 115200, 0
        self.s.dtr, self.s.rts = True, False  # same as tools/bg_serial.py: no reset
        self.s.open()

    def send(self, command):
        try:
            self.s.write(("\x03" + command + "\r\n").encode())
            self.s.flush()
        except (serial.SerialException, OSError):
            self.reopen()

    def reopen(self):
        out("Serial lost, reconnecting...")
        try:
            self.s.close()
        except Exception:
            pass
        while True:
            time.sleep(0.5)
            try:
                self.s.open()
                out("Reconnected")
                return
            except (serial.SerialException, OSError):
                continue

    def lines(self):
        try:
            waiting = self.s.in_waiting
            if waiting:
                self.buf += self.s.read(waiting)
        except (serial.SerialException, OSError):
            self.reopen()
            return []
        *done, self.buf = self.buf.split(b"\n")
        result = []
        for raw in done:
            line = ANSI.sub("", raw.decode(errors="replace")).replace("\r", "").strip()
            line = line.replace("uart:~$", "").strip()
            if line:
                result.append(line)
        return result


def find_port(suffix):
    for p in serial.tools.list_ports.comports():
        if (p.serial_number or "").upper().endswith(suffix):
            return p.device
    return None


def longest_run(t, ok, lo, hi):
    """Longest continuous run (last - first sample time, ms) of ok samples in [lo, hi]."""
    best, start = 0, None
    for ti, k in zip(t, ok):
        if ti < lo or ti > hi or not k:
            start = None
            continue
        if start is None:
            start = ti
        best = max(best, ti - start)
    return best


def mark(ok):
    return "✓" if ok else "✗"


def analyse(rows, cfg, decision, impact_ms):
    """Return report lines for one capture, using the board's own thresholds."""
    c = dict(DEFAULTS, **cfg)
    t = [r[0] for r in rows]
    a = [math.sqrt(r[1] ** 2 + r[2] ** 2 + r[3] ** 2) for r in rows]
    w = [math.sqrt(r[4] ** 2 + r[5] ** 2 + r[6] ** 2) * DPS for r in rows]
    detected = decision not in ("NONE", "UNKNOWN") and t[0] <= impact_ms <= t[-1]
    if detected:
        imp = impact_ms
    else:  # manual capture: centre the checks on the hardest hit in the window
        imp = t[max(range(len(a)), key=a.__getitem__)]
    i_imp = min(range(len(t)), key=lambda i: abs(t[i] - imp))
    L = []
    span = (t[-1] - t[0]) / 1000
    L.append(f"{len(rows)} samples, {span:.1f} s, {len(rows) / max(span, 1e-3):.0f} Hz"
             + ("" if detected else " (manual capture: the moment of peak |a| is used as the impact)"))

    # 1. impact
    i_pk = max(range(len(a)), key=a.__getitem__)
    pk = a[i_pk]
    ax_, ay_, az_ = rows[i_pk][1:4]
    diff = pk - c["impact_mg"]
    L.append(f"1 impact   peak |a| = {pk:.0f} mg  (ax,ay,az = {ax_},{ay_},{az_})  "
             f"threshold >= {c['impact_mg']}  {mark(diff >= 0)} "
             + (f"over by {diff:.0f} mg ({pk / c['impact_mg']:.2f}×)" if diff >= 0
                else f"short by {-diff:.0f} mg"))
    if max(abs(v) for r in rows for v in r[1:4]) >= 7800:
        L.append("         note: an axis is near the ±8 g range limit; the real peak may be higher")

    # 2a. free fall in the second before impact
    lo = imp - CUE_BEFORE_MS
    pre = [i for i in range(len(t)) if lo <= t[i] <= imp]
    amin = min((a[i] for i in pre), default=float("nan"))
    tmin = t[min(pre, key=a.__getitem__)] - imp if pre else 0
    run_low = longest_run(t, [v < c["low_mg"] for v in a], lo, imp)
    low_ok = run_low >= c["cue_ms"]
    L.append(f"2a free fall  min |a| in the 1 s before impact = {amin:.0f} mg (at {tmin:+d} ms)  "
             f"longest run < {c['low_mg']} mg: {run_low} ms  threshold >= {c['cue_ms']} ms  {mark(low_ok)}")

    # 2b. rotation from 1 s before to 0.5 s after impact
    hi = imp + ROTATION_AFTER_MS
    win = [i for i in range(len(t)) if lo <= t[i] <= hi]
    wmax = max((w[i] for i in win), default=0.0)
    gx_, gy_, gz_ = (round(v * DPS) for v in rows[max(win, key=w.__getitem__)][4:7]) if win else (0, 0, 0)
    run_rot = longest_run(t, [v > c["rotation_dps"] for v in w], lo, hi)
    rot_ok = run_rot >= c["cue_ms"]
    L.append(f"2b rotation  peak |ω| = {wmax:.0f} °/s  (gx,gy,gz = {gx_},{gy_},{gz_} °/s)  "
             f"longest run > {c['rotation_dps']} °/s: {run_rot} ms  threshold >= {c['cue_ms']} ms  {mark(rot_ok)}")
    if c["require_cue"]:
        L.append(f"   -> either 2a or 2b is enough  {mark(low_ok or rot_ok)}")
    else:
        L.append("   -> test mode: 2a/2b are logged, not required")

    # 3. stillness at the decision point (impact + post_ms)
    t_end = imp + c["post_ms"]
    band = c["still_band_mg"]
    still = [abs(a[i] - 1000) <= band and w[i] < c["still_dps"] for i in range(len(t))]
    idx = [i for i in range(len(t)) if imp + c["settling_ms"] <= t[i] <= t_end]
    if idx and t[idx[-1]] < t_end - 20:
        L.append(f"3 still   data ends {(t[idx[-1]] - imp) / 1000:.1f} s after impact, too short to decide")
    elif idx:
        j = idx[-1]
        start = None
        while j >= idx[0] and still[j]:
            start = t[j]
            j -= 1
        dur = t[idx[-1]] - start if start is not None else 0
        L.append(f"3 still   still for {dur / 1000:.2f} s at decision  threshold >= {c['still_ms'] / 1000:.1f} s  "
                 f"{mark(dur >= c['still_ms'])}")
        last = [i for i in idx if t[i] >= t_end - c["still_ms"]]
        dev = max(abs(a[i] - 1000) for i in last)
        wl = max(w[i] for i in last)
        L.append(f"         last {c['still_ms'] / 1000:.0f} s: max ||a|-1g| {dev:.0f} mg (allowed {band})  "
                 f"{mark(dev <= band)}   max |ω| {wl:.0f} °/s (allowed < {c['still_dps']})  "
                 f"{mark(wl < c['still_dps'])}")
    # per-axis ranges, for the 3-axis view
    for label, axes, unit, scale in (("acceleration", ((1, "ax"), (2, "ay"), (3, "az")), "mg", 1),
                                     ("angular rate", ((4, "gx"), (5, "gy"), (6, "gz")), "°/s", DPS)):
        parts = []
        for k, name in axes:
            vals = [r[k] * scale for r in rows]
            parts.append(f"{name} {min(vals):.0f}…{max(vals):.0f}")
        L.append(f"   3-axis {label} range ({unit}): " + "   ".join(parts))
    return L, t, a, w, imp, c


def plot(png, rows, t, a, w, imp, c):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except Exception:
        return False
    x = [(ti - imp) / 1000 for ti in t]
    fig, (p1, p2) = plt.subplots(2, 1, figsize=(11, 7), sharex=True)
    for k, lab in ((1, "ax"), (2, "ay"), (3, "az")):
        p1.plot(x, [r[k] for r in rows], lw=0.8, label=lab)
    p1.plot(x, a, color="k", lw=1.6, label="|a|")
    p1.axhline(c["impact_mg"], color="tab:red", ls="--", label=f"impact {c['impact_mg']} mg")
    p1.axhline(c["low_mg"], color="tab:purple", ls="--", label=f"free fall {c['low_mg']} mg")
    p1.axhspan(1000 - c["still_band_mg"], 1000 + c["still_band_mg"], color="tab:green",
               alpha=0.15, label="still band")
    p1.set_ylabel("acceleration (mg)")
    for k, lab in ((4, "gx"), (5, "gy"), (6, "gz")):
        p2.plot(x, [r[k] * DPS for r in rows], lw=0.8, label=lab)
    p2.plot(x, w, color="k", lw=1.6, label="|ω|")
    p2.axhline(c["rotation_dps"], color="tab:red", ls="--", label=f"rotation {c['rotation_dps']} °/s")
    p2.axhline(c["still_dps"], color="tab:green", ls="--", label=f"still < {c['still_dps']} °/s")
    p2.set_ylabel("angular rate (°/s)")
    p2.set_xlabel("time from impact (s)")
    for p in (p1, p2):
        p.axvline(0, color="tab:red", lw=0.8)
        p.axvspan(-CUE_BEFORE_MS / 1000, 0, color="tab:purple", alpha=0.06)
        p.axvspan((c["post_ms"] - c["still_ms"]) / 1000, c["post_ms"] / 1000, color="tab:green", alpha=0.08)
        p.legend(loc="upper right", fontsize=8, ncol=3)
        p.grid(alpha=0.3)
    fig.suptitle(png.stem)
    fig.tight_layout()
    fig.savefig(png, dpi=110)
    plt.close(fig)
    return True


def dump(board, tag):
    board.send("bg fall dump")
    deadline = time.monotonic() + 8
    cfg, hdr, rows = {}, None, []
    while time.monotonic() < deadline:
        for line in board.lines():
            if line.startswith("# config"):
                cfg = {k: int(v) for k, v in CFG_RE.findall(line)}
            elif HDR_RE.search(line):
                m = HDR_RE.search(line)
                hdr = (int(m[1]), m[2], int(m[3]), int(m[4] or 0))
            elif ROW_RE.match(line):
                rows.append(tuple(int(x) for x in ROW_RE.match(line).groups()))
            elif "# end capture" in line:
                deadline = 0
            elif "No available capture" in line:
                out("No data on the board to export (no impact yet, or it just booted)")
                return
            elif "FALL" in line:
                out(line)
        time.sleep(0.01)
    if not rows or not hdr:
        out("Export failed: incomplete data, try again")
        return
    decision, impact_ms = hdr[1], hdr[2]
    report, t, a, w, imp, c = analyse(rows, cfg, decision, impact_ms)
    OUT.mkdir(parents=True, exist_ok=True)
    stem = f"{tag}-{datetime.now():%H%M%S}-{decision}"
    csv = OUT / f"{stem}.csv"
    with csv.open("w") as f:
        f.write("# " + " ".join(f"{k}={v}" for k, v in dict(DEFAULTS, **cfg).items()) + "\n")
        f.write(f"# decision={decision} impact_ms={impact_ms}\n")
        f.write("time_ms,ax_mg,ay_mg,az_mg,gx_mrad_s,gy_mrad_s,gz_mrad_s,a_mg,w_dps\n")
        for r, ai, wi in zip(rows, a, w):
            f.write(",".join(map(str, r)) + f",{ai:.0f},{wi:.1f}\n")
    out()
    profile = "test mode" if not dict(DEFAULTS, **cfg)["require_cue"] else "normal mode"
    out(f"=== {tag} {datetime.now():%H:%M:%S}  {profile}  board decision: {decision} ===")
    if hdr[3]:
        out(f"(the impact window restarted {hdr[3]} times; the last impact counts, and the impact time below is that one)")
    for line in report:
        out(line)
    png = OUT / f"{stem}.png"
    out(f"CSV: {csv}")
    if plot(png, rows, t, a, w, imp, c):
        out(f"Plot: {png}")
        subprocess.run(["open", str(png)], check=False)
    out()


LIVE = {"mode": "mode?", "errors": None, "overflows": None, "available": 1, "age": 0, "error": 0, "warned": False,
        "reported": 0, "report_at": 0.0}


def show_live(v):
    ax_, ay_, az_, gx, gy, gz = v
    a = math.sqrt(ax_ ** 2 + ay_ ** 2 + az_ ** 2)
    w = math.sqrt(gx ** 2 + gy ** 2 + gz ** 2) * DPS
    err = "" if LIVE["errors"] is None else f" err={LIVE['errors']}"
    if not LIVE["available"] or LIVE["age"] > 1000:
        err += f" STALE {LIVE['age'] / 1000:.0f}s rc={LIVE['error']}"
    # Short enough for an 80-column window, so \r rewrites one row instead of wrapping.
    sys.stdout.write(f"\r\x1b[K[{LIVE['mode']}] a=({ax_:5d},{ay_:5d},{az_:5d}) |a|={a:5.0f}mg "
                     f"w=({gx * DPS:4.0f},{gy * DPS:4.0f},{gz * DPS:4.0f}) |w|={w:4.0f}dps{err}")
    sys.stdout.flush()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tag", default="T02", choices=sorted(BOARDS))
    ap.add_argument("--port")
    args = ap.parse_args()
    port = args.port or find_port(BOARDS[args.tag])
    if not port:
        out(f"Cannot find {args.tag} (USB serial ending {BOARDS[args.tag]}). Boards connected now:")
        for p in serial.tools.list_ports.comports():
            if p.vid == 0x303A:
                out(f"  {p.device}  serial={p.serial_number}")
        sys.exit(1)
    try:
        board = Board(port)
    except serial.SerialException as e:
        out(f"Cannot open {port}: {e}\nIf another serial program (Serial Terminal etc.) is open, close it first.")
        sys.exit(1)
    out(f"{args.tag} on {port}. Enter = capture the last few seconds   n = normal mode (use for drop tests)   t = tap demo mode (one tap alarms)   t 2500 = demo mode with impact >= 2500 mg   v = test motor   r = LoRa counters   s = version   q = quit")
    out("Leave it alone after a drop: the board decides after 4 s in normal mode or 3 s in test mode (1.6.27) and the report appears automatically. Live line: acceleration mg / angular rate dps / err = total IMU read errors")
    board.send("bg status")
    time.sleep(0.3)
    board.send("bg fall test")
    next_poll, pending = 0.0, None
    asked = None  # time the last "bg imu" went out; the next one waits for its reply
    try:
        while True:
            now = time.monotonic()
            if select.select([sys.stdin], [], [], 0)[0]:
                key = sys.stdin.readline().strip().lower()
                if key == "q":
                    break
                if key == "v":
                    board.send("bg vibrate")
                elif key == "r":
                    board.send("bg radio")
                elif key == "t":
                    board.send("bg fall test on")
                elif key.startswith("t ") and key[2:].strip().isdigit() and 1050 <= int(key[2:]) <= 7000:
                    board.send(f"bg fall test on {int(key[2:])}")
                elif key.startswith("t "):
                    out("Usage: t 2500  (demo-mode impact threshold, 1050-7000 mg)")
                elif key == "n":
                    board.send("bg fall test off")
                elif key == "s":
                    board.send("bg status")
                    time.sleep(0.2)
                    board.send("bg fall test")
                else:
                    board.send("bg fall capture")
                    pending = now + 0.5
            for line in board.lines():
                pm = PROF_RE.search(line)
                if pm:
                    LIVE["mode"] = f"test >={pm[2]}mg" if pm[1] == "test" else "normal"
                elif STATUS_PROF_RE.search(line) and LIVE["mode"] == "mode?":
                    LIVE["mode"] = "test" if "TEST" in line else "normal"
                m = IMU_RE.search(line)
                if m:
                    show_live([int(x) for x in m.groups()])
                    continue
                st = STAT_RE.search(line)
                if st:
                    LIVE["available"], LIVE["age"], LIVE["error"] = int(st[1]), int(st[2]), int(st[3])
                    stale = not LIVE["available"] or LIVE["age"] > 1000
                    if stale and not LIVE["warned"]:
                        out(f"!! No new IMU data: available={st[1]}, last sample {LIVE['age']} ms ago, errors {st[3]}. The values below are stale")
                    if not stale and LIVE["warned"]:
                        out("IMU recovered, data is updating again")
                    LIVE["warned"] = stale
                    continue
                e = ERR_RE.search(line)
                if e:
                    asked = None
                    errors = int(e[1])
                    if LIVE["errors"] is None:
                        LIVE["reported"] = errors
                    # One line per new error while healthy; while stuck, one summary per 10 s.
                    quiet = LIVE["warned"] and time.monotonic() - LIVE["report_at"] < 10
                    if errors > LIVE["reported"] and not quiet:
                        out(f"IMU read errors +{errors - LIVE['reported']} (total {errors}, overflows {e[2]})")
                        LIVE["reported"], LIVE["report_at"] = errors, time.monotonic()
                    LIVE["errors"], LIVE["overflows"] = errors, int(e[2])
                    continue
                if "FALL decision=" in line:
                    pending = time.monotonic() + 0.3
                if any(k in line for k in SHOW):
                    out(line)
            if pending and time.monotonic() >= pending:
                pending = None
                dump(board, args.tag)
                asked, next_poll = None, 0.0
            now = time.monotonic()
            if asked and now - asked > 3:
                out("!! The board has not answered bg imu for 3 s (shell stuck or rebooting); pausing until it answers")
                asked, next_poll = None, now + 3
            if not asked and now >= next_poll:
                board.send("bg imu")  # never flood the board's 256-byte shell RX buffer
                asked, next_poll = now, now + 0.25
            time.sleep(0.01)
    except KeyboardInterrupt:
        pass
    finally:
        out("Quit")
        board.s.close()


if __name__ == "__main__":
    main()
