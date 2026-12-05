#!/usr/bin/env python3
"""Write the recorded vendor SDK traffic of hantek6254-linux as a plain text replay file.

Usage: gen_replay.py <hantek6254-linux tree>  (writes to stdout)

Lines:
  V <name> <mask> <vdiv x4> <coupling x4> <level x4> <timebase> <auto> <slope>
    <source> <trigger level> <position> <depth> <roll>
  G <289 x uint16>   gain table as the SDK used it (sanitized), for configure
  M <phase>          open, configure, capture or roll_read
  T co <req> <val> <hex>          control OUT
  T ci <req> <val> <len> <hex>    control IN and the recorded reply
  T bo <hex>                      bulk OUT
  T bi <len> <hex>                bulk IN and the recorded data
  K <last> <count>   SDK roll state after the preceding roll read
  E <status> <received>           SDK result of a capture (received < 0: dropped)
  X <channel> <hex>               SDK samples of a channel (0..255 codes)
"""

import sys
from pathlib import Path

ROOT = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(ROOT / "hantek6254"))
sys.path.insert(0, str(ROOT / "hantek6254" / "tests"))

from device import Hantek6254  # noqa: E402
from replay import ReplayTransport, load_vector, transfers  # noqa: E402
from test_configure import settings_from_args, vector_names  # noqa: E402

PHASES = {"open", "configure", "capture", "roll_read"}


def transfer_line(r: dict) -> str:
    if r["op"] == "ctrl_out":
        return f"T co {r['req']} {r['val']} {r['data']}"
    if r["op"] == "ctrl_in":
        return f"T ci {r['req']} {r['val']} {r['len']} {r['data']}"
    if r["op"] == "bulk_out":
        return f"T bo {r['data']}"
    if r["op"] == "bulk_in":
        return f"T bi {r['len']} {r['data']}"
    raise ValueError(f"unknown transfer {r['op']}")


def main() -> None:
    out = []
    for name in vector_names():
        vector = load_vector(name)
        s = settings_from_args(vector["args"])
        out.append(" ".join(str(x) for x in [
            "V", name, s.mask, *s.vdiv, *s.coupling, *s.level, s.timebase, int(s.auto_sweep), s.slope,
            s.trigger_source, s.trigger_level, s.trigger_position, s.depth, int(s.roll)]))
        device = Hantek6254(ReplayTransport(transfers(vector, "open")), pause=lambda ms: None,
                            full_gain_calibration=False)
        device.open()
        out.append("G " + " ".join(str(v) for v in device.cal_gains))
        for record in vector["records"]:
            if "phase" in record:
                if record["phase"] in PHASES:
                    out.append(f"M {record['phase']}")
                else:
                    out.append("M other")
            elif "op" in record:
                out.append(transfer_line(record))
            elif "roll" in record:
                out.append(f"K {record['roll']['last']} {record['roll']['count']}")
            elif "result" in record:
                result = record["result"]
                out.append(f"E {result['status']} {result['received']}")
                for ch in range(4):
                    samples = result.get(f"ch{ch}")
                    if samples:
                        out.append(f"X {ch} {samples['samples']}")
    sys.stdout.write("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
