# Frame files (`.h6x4`)

A frame file holds one captured frame with everything needed to show it
again. The application writes it with *Save* and the recorder writes one
per recorded frame (`recording-<time>/frame-000001.h6x4`, ...);
`tools/hw-regression.py --frames DIR` reads them independently of the
application.

## Layout

1. One line of compact JSON (UTF-8), the header, ended by `\n`.
2. The raw samples: one byte (screen code 0..255) per sample, all samples
   of CH1, then CH2, CH3 and CH4. A channel that was off has no samples.
   Nothing follows the samples.

## Header

| Key | Meaning |
|---|---|
| `format` | always `"OpenHantek6xx4 frame"` |
| `version` | `1`; readers refuse other versions |
| `time` | when the file was written, ISO 8601 UTC with milliseconds |
| `device` | `model`, `serial`, `fpgaVersion` (number), `pcbVersion`, `offsetsCalibrated` (whether the zero offsets came from the EEPROM table) |
| `settings` | the application's settings when the frame was captured, with the keys of its settings file (`channel1/vdiv`, `trigger/level`, `math/operation`, ...) |
| `frame` | the device settings of the frame and the sample counts, below |

`frame`:

| Key | Meaning |
|---|---|
| `samples` | four sample counts, CH1..CH4, in the order of the data |
| `sampleRate` | samples per second per channel |
| `mask` | enabled channels, bit 0 = CH1 |
| `vdiv` | four V/div names at the scope input (`"2mV"` .. `"10V"`), without the probe |
| `level` | four screen codes of 0 V |
| `coupling` | four of `"DC"`, `"AC"`, `"GND"` |
| `bandwidthLimit` | four booleans |
| `timebase` | timebase name (`"2ns"` .. `"1000s"`) |
| `divider` | sample clock divider of a fixed sample rate; 0 when the timebase sets the rate |
| `depth` | samples per channel requested from the device |
| `triggerSource` | 1..4 |
| `triggerLevel` | screen code of the trigger level on the source |
| `triggerPosition` | percent of the record before the trigger |
| `slope` | `"rising"` or `"falling"` |
| `autoSweep` | true for auto sweep |
| `triggered` | whether the trigger fired (auto sweep also returns untriggered frames) |
| `roll` | true for a roll-mode frame |
| `peakDetect` | true when samples alternate maximum and minimum |
| `pulseWidthNs`, `pulseCondition`, `pulsePositive` | the pulse-width trigger; `pulseWidthNs` 0 for an edge trigger |

## Volts and time

Volts at the probe tip of sample code `c` of channel `n` (0-based):

    volts = (c - level[n]) * vdiv_volts[n] * probe / 31

where `vdiv_volts` is the value of `vdiv[n]` (`"100mV"` = 0.1) and `probe`
is `settings["channelN/probe"]`, negated when `settings["channelN/invert"]`
is true (N = n + 1). The device has 31 codes per division.

Time of sample `i`: in roll mode the last sample is the newest. Otherwise
the application places the trigger at sample

    trigger = floor(depth * triggerPosition / 100) - round(8e-9 * sampleRate)

(the device triggers about 8 ns after the level is crossed) and sample `i`
is at `(i - trigger) / sampleRate` seconds from the trigger. *Export CSV*
writes this time column.
