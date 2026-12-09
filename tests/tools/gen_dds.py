#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Write tests/data/dds_cases.txt for test_dds.

Usage: gen_dds.py <hantek6254-linux checkout> <output file>

Expected values come from two sources: commands recorded from the vendor's
Scope.exe (hantek6254/tests/vectors/dds/scope_exe.json.gz) and the Python
tool's dds.py, which was checked on hardware. One case per line:

  K <4 EEPROM words> = <calibration>
  C <frequency> <amplitude_mv> <offset_mv> <cycles> <am_depth> <fm_index|-> <cal> = <hex>
  M <flags> <source> = <hex>
  T <flags> = <hex> <hex>
  O <0|1> = <hex>
  F <frequency> = <hex>
  X <offset_mv> <cal> = <offset command mv>
  A <frequency> = <divider> <points> <periods>
  Q <frequency> <cal> <n> <n values> = <hex>...
  W <shape> <phase> <duty> <rise> <high> <fall> <exponent_rise> <tolerance> = <4096 codes>
  S <start> <stop> <steps> <log> = <frequencies>
"""

import gzip
import json
import math
import sys
from pathlib import Path


def num(x) -> str:
    return repr(float(x))


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    root = Path(sys.argv[1])
    sys.path.insert(0, str(root / "hantek6254"))
    import dds  # noqa: E402

    vectors = json.loads(gzip.decompress((root / "hantek6254/tests/vectors/dds/scope_exe.json.gz").read_bytes()))
    cases = vectors["cases"]
    raw = bytes.fromhex(vectors["calibration"]["eeprom_15e0"])
    words = [int.from_bytes(raw[2 * i:2 * i + 2], "little") for i in range(4)]
    cal = dds.calibration(raw)
    out = []

    def calib_line(ws):
        b = b"".join(w.to_bytes(2, "little") for w in ws)
        out.append(f"K {' '.join(map(str, ws))} = {num(dds.calibration(b))}")

    calib_line(words)
    for w in (0x0000, 0x0333, 0x0334, 0x04CC, 0x04CD, 0x0400):
        calib_line([0, w, 0xFFFF, 0xFFFF])

    def carrier_line(c: dds.Carrier, cal_value: float, expected_hex: str = None):
        got = dds.cmd_carrier(c, cal_value).hex()
        if expected_hex is not None and got != expected_hex:
            sys.exit(f"dds.py disagrees with Scope.exe: {got} != {expected_hex}")
        fm = "-" if c.fm_index is None else num(c.fm_index)
        out.append(f"C {num(c.frequency)} {c.amplitude_mv} {c.offset_mv} {c.cycles} {num(c.am_depth)} {fm} "
                   f"{num(cal_value)} = {got}")

    fields = ("frequency", "amplitude_mv", "offset_mv", "cycles", "am_depth", "fm_index")
    for case in cases["carrier"]:
        carrier_line(dds.Carrier(**{k: case[k] for k in fields if k in case}), cal, case["packets"][0])
    for f, a, o, n, d, fm in ((0.05, 1000, 0, 0, 0.5, None), (75e6, 3500, -3500, 0, 0.5, None),
                              (12345.678, 9000, 9000, 1, 0.0, None), (1e6, 250, -919, 65535, 0.73, None),
                              (5e5, 1200, 321, 7, 0.5, 31.99), (100.5, 0, 0, 2, 1.0, 0.0)):
        for cv in (cal, 1.0):
            carrier_line(dds.Carrier(f, a, o, n, d, fm), cv)

    for case in cases["mode"]:
        out.append(f"M {case['flags']} {case['source']} = {dds.cmd_mode(case['flags'], case['source']).hex()}")
    for case in cases["trigger"]:
        out.append(f"T {case['flags']} = {' '.join(p.hex() for p in dds.trigger_sequence(case['flags']))}")
    for case in cases["output"]:
        out.append(f"O {int(case['on'])} = {dds.cmd_output(case['on']).hex()}")
    for f in [c["frequency"] for c in cases["modulation_frequency"]] + [0.5, 257.4673, 1e5]:
        out.append(f"F {num(f)} = {dds.cmd_modulation_frequency(f).hex()}")
    for o in (1000, -3500, 500, 3500, 1, -1, 0.5):
        out.append(f"X {num(o)} {num(cal)} = {dds.offset_command_mv(o, cal)}")
    for f in (0.01, 1, 100, 1000, 47683.7, 97656.25, 97657, 150e3, 200e3, 200001, 1e6, 3.3e6, 50e6, 75e6):
        d, n, p = dds.arb_clock(f)
        out.append(f"A {num(f)} = {d} {n} {p}")

    tri = [1 - abs(4 * i / 64 - 2) for i in range(64)]
    sine = [math.sin(2 * math.pi * i / 7) for i in range(7)]
    for values, f in ((tri, 1000), (tri, 1e6), (sine, 2000), ([0.5], 100)):
        seq = dds.arb_sequence(values, f, cal)
        out.append(f"Q {num(f)} {num(cal)} {len(values)} {' '.join(num(v) for v in values)} = "
                   f"{' '.join(p.hex() for p in seq)}")

    def wave_line(shape: dds.Shape, tolerance: int, codes: list):
        out.append(f"W {shape.name} {num(shape.phase)} {num(shape.duty)} {num(shape.rise)} {num(shape.high)} "
                   f"{num(shape.fall)} {int(shape.exponent_rise)} {tolerance} = {' '.join(map(str, codes))}")

    shape_fields = ("phase", "duty", "rise", "high", "fall", "exponent_rise")
    for case in cases["waveform"]:
        if case["shape"] in ("noise", "gauss"):
            continue
        samples = []
        for p in case["packets"][1:]:
            b = bytes.fromhex(p)
            samples += [int.from_bytes(b[2 + 2 * i:4 + 2 * i], "little") for i in range(b[1])]
        codes = [(s + dds.CODE_MID) & 0xFFFF if s < 0x8000 else s - 0x10000 + dds.CODE_MID for s in samples]
        wave_line(dds.Shape(case["shape"], **{k: case[k] for k in shape_fields if k in case}), 1, codes)
    for shape in (dds.Shape("sine", phase=0.6), dds.Shape("square", duty=0.1), dds.Shape("ramp", duty=0.9),
                  dds.Shape("trapezoid", rise=0.1, high=0.2, fall=0.3, phase=0.5),
                  dds.Shape("exponent", exponent_rise=False)):
        wave_line(shape, 0, dds.shape_codes(shape))

    for start, stop, steps, log in ((20, 100e3, 50, False), (20, 100e3, 50, True), (1e6, 1e3, 7, True),
                                    (5, 5, 1, False)):
        freqs = dds.sweep_frequencies(start, stop, steps, log)
        out.append(f"S {num(start)} {num(stop)} {steps} {int(log)} = {' '.join(num(f) for f in freqs)}")

    Path(sys.argv[2]).write_text("\n".join(out) + "\n")
    print(f"{sys.argv[2]}: {len(out)} cases")


if __name__ == "__main__":
    main()
