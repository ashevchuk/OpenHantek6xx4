#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Hardware regression of the Hantek 6254BD through h6xx4-cli, and a check
of frame files written by the application.

Signals: CH1 a GPS PPS (about 3.5 V, 1 Hz, 100 ms high), CH4 the 1 kHz
probe compensation output (0 / 2 V); both through x10 probes.

    tools/hw-regression.py --cli build/tools/h6xx4-cli/h6xx4-cli [--only SECTION ...]
    tools/hw-regression.py --frames DIR    # .h6x4 files of CH4 1 kHz frames

Every check prints PASS or FAIL with the values; the exit status is 1 when
any check failed. The EEPROM is only read by the CLI, never written."""

import argparse
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

CODES_PER_DIV = 31.0
CH4_LOW, CH4_HIGH, CH4_HZ = 0.0, 2.03, 1000.0
PPS_HIGH = 3.55

results = []


def check(ok, what):
    results.append((ok, what))
    print(f"  {'PASS' if ok else 'FAIL'}  {what}", flush=True)
    return ok


def section(title):
    print(f"\n== {title}", flush=True)


def volts_value(name):
    """'100mV' -> 0.1"""
    for suffix, scale in (("mV", 1e-3), ("V", 1.0)):
        if name.endswith(suffix):
            return float(name[: -len(suffix)]) * scale
    raise ValueError(name)


class Capture:
    """A CSV of h6xx4-cli: time and volts per channel, rate, trigger flag."""

    def __init__(self, path):
        text = Path(path).read_text()
        comments = [l for l in text.splitlines() if l.startswith("#")]
        rows = [l for l in text.splitlines() if l and not l.startswith("#")]
        if not rows or not rows[0].startswith("time_s,"):
            raise RuntimeError(f"{path}: no CSV header line: {text[:200]!r}")
        self.channels = [int(c[2]) for c in rows[0].split(",")[1:]]  # ch1_v -> 1
        self.time = []
        self.volts = {ch: [] for ch in self.channels}
        for line in rows[1:]:
            parts = line.split(",")
            self.time.append(float(parts[0]))
            for ch, v in zip(self.channels, parts[1:]):
                self.volts[ch].append(float(v))
        self.rate = None
        self.triggered = None
        for c in comments:
            if c.startswith("# sample rate:"):
                self.rate = float(c.split(":")[1].split()[0])
            if "triggered:" in c:
                self.triggered = c.split("triggered:")[1].strip().split(",")[0].lower() == "yes"
        if not self.rate or not self.time:
            raise RuntimeError(f"{path}: no sample rate or no samples")


class Cli:
    def __init__(self, exe, workdir):
        self.exe = exe
        self.workdir = Path(workdir)
        self.n = 0

    def run(self, args, timeout=60):
        p = subprocess.run([self.exe] + args, capture_output=True, text=True, timeout=timeout)
        return p.returncode, p.stdout + p.stderr

    def capture(self, args, timeout=60, count=1):
        self.n += 1
        out = self.workdir / f"c{self.n:04d}.csv"
        code, text = self.run(["capture", "-o", str(out)] + args + (["--count", str(count)] if count > 1 else []),
                              timeout)
        if code != 0:
            raise RuntimeError(f"h6xx4-cli capture {' '.join(args)} failed ({code}): {text.strip()[-300:]}")
        if count > 1:
            files = sorted(self.workdir.glob(f"c{self.n:04d}_*.csv"))
            if len(files) != count:
                raise RuntimeError(f"expected {count} files, found {[f.name for f in files]}")
            return [Capture(f) for f in files]
        return Capture(out)


def levels(v):
    s = sorted(v)
    return s[len(s) // 20], s[len(s) * 19 // 20]


def rising(v, level):
    """Interpolated sample positions of rising crossings of level."""
    return [i - 1 + (level - v[i - 1]) / (v[i] - v[i - 1]) for i in range(1, len(v)) if v[i - 1] < level <= v[i]]


def falling(v, level):
    return [i - 1 + (v[i - 1] - level) / (v[i - 1] - v[i]) for i in range(1, len(v)) if v[i - 1] >= level > v[i]]


def frequency(v, rate, level):
    e = rising(v, level)
    if len(e) < 3:
        return None
    return (len(e) - 1) / ((e[-1] - e[0]) / rate)


def lsb(vdiv_input, probe=10):
    return volts_value(vdiv_input) * probe / CODES_PER_DIV


def near(got, want, tol):
    return got is not None and abs(got - want) <= tol


def trigger_offset(c, ch, level, slope):
    """Samples between t = 0 and the nearest crossing of level on the slope."""
    zero = min(range(len(c.time)), key=lambda i: abs(c.time[i]))
    edges = (rising if slope == "rising" else falling)(c.volts[ch], level)
    return min((e - zero for e in edges), key=abs) if edges else None


CH4_BASE = ["--channels", "4", "--probe", "10"]


def sec_vdiv(cli):
    section("CH4 1 kHz square, x10: low and high level per V/div (zero code 64)")
    for vd in ["2mV", "5mV", "10mV", "20mV", "50mV", "100mV", "200mV", "500mV", "1V", "2V", "5V", "10V"]:
        tip = volts_value(vd) * 10
        trig = min(1.0, tip * 2)
        c = cli.capture(CH4_BASE + ["--vdiv", vd, "--zero", "64", "--timebase", "200us", "--sweep", "auto",
                                    "--trigger-source", "4", "--trigger-level", str(trig)])
        lo, hi = levels(c.volts[4])
        tol = 4 * lsb(vd)
        top = (255 - 64) * lsb(vd)  # the highest volts the screen codes reach
        ok_lo = near(lo, CH4_LOW, tol + 0.05)
        if CH4_HIGH < 2 * lsb(vd):
            ok_hi = near(hi, CH4_HIGH, tol)
            want = "the square is below 2 codes: shape not checked"
        elif CH4_HIGH < top * 0.95:
            ok_hi = near(hi, CH4_HIGH, tol + 0.06)
            want = f"high {CH4_HIGH}"
        else:
            ok_hi = hi >= top * 0.95
            want = "high clipped"
        check(ok_lo and ok_hi, f"{vd:>6}: low {lo:+.3f} high {hi:+.3f} V ({want}, ±{tol:.3f} V)")


def sec_coupling(cli):
    section("CH4 coupling at 50 mV/div input (500 mV/div at the tip), zero in the middle")
    for coupling, lo_want, hi_want in [("DC", CH4_LOW, CH4_HIGH), ("AC", -1.0, 1.0), ("GND", 0.0, 0.0)]:
        c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "128", "--coupling", coupling, "--timebase", "200us",
                                    "--sweep", "auto", "--trigger-source", "4", "--trigger-level", "0"])
        lo, hi = levels(c.volts[4])
        tol = 4 * lsb("50mV") + (0.15 if coupling == "AC" else 0.03)
        check(near(lo, lo_want, tol) and near(hi, hi_want, tol),
              f"{coupling}: low {lo:+.3f} high {hi:+.3f} V (want {lo_want:+.2f}/{hi_want:+.2f} ±{tol:.2f})")


def sec_channels(cli):
    section("channel combinations: CH4 levels, 1 kHz, record length per channel")
    for chans in ("4", "1,4", "1,2,3,4", "3,4"):
        c = cli.capture(["--channels", chans, "--probe", "10", "--vdiv", "50mV", "--zero", "64", "--timebase", "200us",
                         "--sweep", "normal", "--trigger-source", "4", "--trigger-level", "1.0"])
        lo, hi = levels(c.volts[4])
        f = frequency(c.volts[4], c.rate, 1.0)
        n_ok = all(len(c.volts[ch]) == 4096 for ch in c.channels)
        check(near(lo, CH4_LOW, 0.07) and near(hi, CH4_HIGH, 0.08) and near(f, CH4_HZ, 5) and n_ok
              and c.channels == [int(x) for x in chans.split(",")],
              f"{chans:8s}: CH4 {lo:+.3f}/{hi:+.3f} V, {f if f else 0:.2f} Hz, "
              f"{[len(c.volts[ch]) for ch in c.channels]} samples")


def sec_timebase(cli):
    # From 200 ms/div (1250 Sa/s) 1 kHz is beyond the Nyquist frequency.
    section("CH4 frequency per timebase and fixed sample rate (1 kHz)")
    for tb in ["200us", "1ms", "5ms", "20ms", "100ms"]:
        c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "64", "--timebase", tb, "--sweep", "auto",
                                    "--trigger-source", "4", "--trigger-level", "1.0"])
        f = frequency(c.volts[4], c.rate, 1.0)
        check(near(f, CH4_HZ, 5), f"{tb:>6}: {c.rate:>12g} Sa/s, {f if f else 0:9.2f} Hz")
    for rate in ["1000000", "125000", "37000"]:
        c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "64", "--sample-rate", rate, "--sweep", "auto",
                                    "--trigger-source", "4", "--trigger-level", "1.0"])
        f = frequency(c.volts[4], c.rate, 1.0)
        check(near(f, CH4_HZ, 5), f"--sample-rate {rate}: {c.rate:g} Sa/s, {f if f else 0:9.2f} Hz")


def sec_trigger(cli):
    section("trigger position and slope (CH4, 10 us/div, normal): edge at t = 0 within 2 samples")
    for slope in ["rising", "falling"]:
        for pos in ["10", "50", "90"]:
            c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "64", "--timebase", "10us", "--sweep", "normal",
                                        "--trigger-source", "4", "--trigger-level", "1.0", "--slope", slope,
                                        "--position", pos])
            zero = min(range(len(c.time)), key=lambda i: abs(c.time[i]))
            off = trigger_offset(c, 4, 1.0, slope)
            check(near(off, 0, 2) and near(zero, len(c.time) * int(pos) / 100, 2),
                  f"{slope} at {pos} %: t = 0 at sample {zero} of {len(c.time)}, edge {off:+.2f} samples"
                  if off is not None else f"{slope} at {pos} %: no edge")
    for level in [0.5, 1.5]:
        c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "64", "--timebase", "10us", "--sweep", "normal",
                                    "--trigger-source", "4", "--trigger-level", str(level)])
        off = trigger_offset(c, 4, level, "rising")
        check(near(off, 0, 2), f"level {level} V: crossing {off if off is None else round(off, 2)} samples from t = 0")


def sec_sources(cli):
    section("trigger sources in channel sets (CH1 PPS 1.5 V, CH4 1.0 V; 1 V/div at the tip, 10 us/div)")
    for src, chans, level in [(4, "4", 1.0), (1, "1", 1.5), (1, "1,4", 1.5), (4, "1,4", 1.0), (1, "1,2,3,4", 1.5)]:
        for slope in ["rising", "falling"]:
            t0 = time.monotonic()
            c = cli.capture(["--channels", chans, "--probe", "10", "--vdiv", "100mV", "--zero", "64", "--timebase",
                             "10us", "--sweep", "normal", "--trigger-source", str(src), "--trigger-level", str(level),
                             "--slope", slope, "--timeout", "12"], timeout=30)
            off = trigger_offset(c, src, level, slope)
            check(near(off, 0, 2) and c.triggered,
                  f"CH{src} in {chans:8s} {slope:8s}: edge {off if off is None else round(off, 2)} samples, "
                  f"{time.monotonic() - t0:.1f} s")


def sec_sweep(cli):
    section("sweep: a level beyond the signal; PPS frame rate")
    for level in [3.0, -1.0]:
        code, text = cli.run(["capture", "-o", str(cli.workdir / f"beyond{level}.csv")] + CH4_BASE
                             + ["--vdiv", "50mV", "--zero", "64", "--timebase", "10us", "--sweep", "normal",
                                "--trigger-source", "4", "--trigger-level", str(level), "--timeout", "3"], 30)
        check(code != 0 and "no capture within" in text, f"normal, level {level:+.1f} V: no frame "
              f"(exit {code}: {text.strip().splitlines()[-1] if text.strip() else ''})")
        t0 = time.monotonic()
        c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "64", "--timebase", "10us", "--sweep", "auto",
                                    "--trigger-source", "4", "--trigger-level", str(level), "--timeout", "10"])
        check(len(c.volts[4]) > 0, f"auto, level {level:+.1f} V: frame in {time.monotonic() - t0:.1f} s, "
              f"triggered: {c.triggered}")
    t0 = time.monotonic()
    frames = cli.capture(["--channels", "1", "--probe", "10", "--vdiv", "100mV", "--zero", "64", "--timebase", "10us",
                          "--sweep", "normal", "--trigger-source", "1", "--trigger-level", "1.5", "--timeout", "5"],
                         timeout=30, count=3)
    dt = time.monotonic() - t0
    check(1.5 <= dt <= 4.5 and all(f.triggered for f in frames), f"PPS, 3 frames: {dt:.1f} s (about 2-3 s)")


def sec_depth(cli):
    section("record lengths (CH4 alone, CH1+CH4, four channels)")
    for chans, depths in [("4", [4096, 8192, 15872, 32256, 65024]), ("1,4", [32256]), ("1,2,3,4", [15872])]:
        for depth in depths:
            c = cli.capture(["--channels", chans, "--probe", "10", "--vdiv", "50mV", "--zero", "64", "--timebase",
                             "200us", "--sweep", "normal", "--trigger-source", "4", "--trigger-level", "1.0",
                             "--depth", str(depth)])
            lo, hi = levels(c.volts[4])
            f = frequency(c.volts[4], c.rate, 1.0)
            ok = all(len(c.volts[ch]) == depth for ch in c.channels)
            check(ok and near(lo, CH4_LOW, 0.07) and near(hi, CH4_HIGH, 0.08) and near(f, CH4_HZ, 5),
                  f"{chans:8s} {depth:6d}: {[len(c.volts[ch]) for ch in c.channels]} samples, "
                  f"{lo:+.3f}/{hi:+.3f} V, {f if f else 0:.2f} Hz")
    code, text = cli.run(["capture", "-o", str(cli.workdir / "toolong.csv"), "--channels", "1,4", "--depth", "65024"])
    check(code != 0 and "record length" in text, f"65024 samples on two channels refused (exit {code})")


def sec_frontend(cli):
    section("peak detect and bandwidth limit (CH4)")
    # At 200 ms/div a pair of maximum and minimum covers 0.8 ms, so nearly every
    # pair holds an edge of the 1 kHz square; plain samples rarely span it.
    def spread(extra):
        c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "64", "--timebase", "200ms", "--sweep", "auto",
                                    "--trigger-source", "4", "--trigger-level", "1.0"] + extra)
        v = c.volts[4]
        pairs = len(v) // 2
        return sum(1 for i in range(0, 2 * pairs, 2) if abs(v[i] - v[i + 1]) > 1.5) / pairs

    with_peak, without = spread(["--peak-detect"]), spread([])
    check(with_peak > 0.95 and without < 0.6,
          f"peak detect at 200 ms/div: {with_peak * 100:.0f} % of max/min pairs span the square "
          f"(plain samples: {without * 100:.0f} %)")
    c = cli.capture(CH4_BASE + ["--vdiv", "50mV", "--zero", "64", "--timebase", "200us", "--sweep", "auto",
                                "--trigger-source", "4", "--trigger-level", "1.0", "--bandwidth-limit", "on"])
    lo, hi = levels(c.volts[4])
    check(near(lo, CH4_LOW, 0.07) and near(hi, CH4_HIGH, 0.08), f"bandwidth limit: {lo:+.3f}/{hi:+.3f} V")


def sec_roll(cli):
    section("roll mode, 500 ms/div, CH1 PPS and CH4, 6 s")
    out = cli.workdir / "roll.csv"
    code, text = cli.run(["roll", "-o", str(out), "--duration", "6", "--channels", "1,4", "--probe", "10", "--vdiv",
                          "100mV", "--zero", "64", "--timebase", "500ms"], 30)
    if not check(code == 0, f"roll recording (exit {code})"):
        print(text[-300:])
        return
    c = Capture(out)
    e = rising(c.volts[1], 1.5)
    gaps = [(b - a) / c.rate for a, b in zip(e, e[1:])]
    check(5 <= len(e) <= 7 and gaps and all(near(g, 1.0, 0.02) for g in gaps),
          f"{len(c.volts[1])} samples at {c.rate:g} Sa/s, {len(e)} PPS edges, gaps {[round(g, 3) for g in gaps]} s")
    lo, hi = min(c.volts[4]), max(c.volts[4])
    check(-0.15 <= lo and hi <= CH4_HIGH + 0.15, f"CH4 within the square's range: {lo:+.3f}..{hi:+.3f} V")


def check_frame_files(directory):
    """Reads the frame files independently of the application (see
    docs/frame-file-format.md) and checks their structure and CH4."""
    section(f"frame files in {directory}")
    files = sorted(Path(directory).glob("*.h6x4"))
    if not check(len(files) > 0, f"{len(files)} frame files"):
        return
    for path in files:
        data = path.read_bytes()
        end = data.find(b"\n")
        try:
            header = json.loads(data[:end])
        except (ValueError, json.JSONDecodeError) as e:
            check(False, f"{path.name}: header is no JSON: {e}")
            continue
        frame, settings = header.get("frame", {}), header.get("settings", {})
        counts = frame.get("samples", [])
        ok = (header.get("format") == "OpenHantek6xx4 frame" and header.get("version") == 1 and len(counts) == 4
              and end + 1 + sum(counts) == len(data))
        if not check(ok, f"{path.name}: format, version, {counts} samples, file size {len(data)}"):
            continue
        offset = end + 1
        codes = []
        for n in counts:
            codes.append(data[offset:offset + n])
            offset += n
        if not counts[3]:
            continue
        vdiv = volts_value(frame["vdiv"][3])
        probe = float(settings.get("channel4/probe", 1))
        if settings.get("channel4/invert"):
            probe = -probe
        volts = [(c - frame["level"][3]) * vdiv * probe / CODES_PER_DIV for c in codes[3]]
        lo, hi = levels(volts)
        f = frequency(volts, frame["sampleRate"], 1.0)
        tol = 4 * vdiv * abs(probe) / CODES_PER_DIV + 0.05
        check(near(lo, CH4_LOW, tol) and near(hi, CH4_HIGH, tol) and (f is None or near(f, CH4_HZ, 5)),
              f"{path.name}: CH4 {lo:+.3f}/{hi:+.3f} V, {f if f else 0:.2f} Hz, {frame['sampleRate']:g} Sa/s")


SECTIONS = {"vdiv": sec_vdiv, "coupling": sec_coupling, "channels": sec_channels, "timebase": sec_timebase,
            "trigger": sec_trigger, "sources": sec_sources, "sweep": sec_sweep, "depth": sec_depth,
            "frontend": sec_frontend, "roll": sec_roll}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cli", help="path of h6xx4-cli")
    ap.add_argument("--only", nargs="+", choices=sorted(SECTIONS), help="run these sections")
    ap.add_argument("--frames", help="check the .h6x4 files in this directory instead")
    a = ap.parse_args()
    if a.frames:
        check_frame_files(a.frames)
    else:
        if not a.cli or not os.access(a.cli, os.X_OK):
            ap.error("--cli must name the h6xx4-cli executable")
        with tempfile.TemporaryDirectory(prefix="h6xx4-regression-") as work:
            cli = Cli(a.cli, work)
            for name in a.only or SECTIONS:
                try:
                    SECTIONS[name](cli)
                except (RuntimeError, subprocess.TimeoutExpired) as e:
                    check(False, f"section {name} aborted: {e}")
    failed = [w for ok, w in results if not ok]
    print(f"\n{len(results) - len(failed)} of {len(results)} checks passed")
    return 1 if failed or not results else 0


if __name__ == "__main__":
    sys.exit(main())
