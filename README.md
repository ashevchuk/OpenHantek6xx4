# OpenHantek6xx4

Linux oscilloscope application for the Hantek 6254BD (USB 04b5:6cde):
four channels up to 1 GSa/s, edge and pulse-width hardware trigger, roll
mode, measurements, spectrum (FFT), cursors, autoset, a math channel, X-Y
display, a reference trace, averaging, sin(x)/x interpolation, frame
files, CSV and PNG/SVG export, a recorder, protocol decoding (UART, I2C,
SPI, CAN, 1-Wire), the signal generator (DDS) and zero-offset calibration.

![OpenHantek6xx4 with I2C on CH1 and CH3 decoded, UART on CH2 and the 1 kHz probe compensation signal on CH4](docs/screenshot.png)

## Install

An AppImage of each release runs on Ubuntu 24.04 and newer systems (and
other distributions of that age): download
`OpenHantek6xx4-<version>-x86_64.AppImage` from the
[releases](https://github.com/ashevchuk/OpenHantek6xx4/releases), make it
executable and run it. It brings Qt, FFTW, libusb and, for protocol
decoding, libsigrokdecode with its Python and decoders; `h6xx4-cli` is
inside as well (`./OpenHantek6xx4-*.AppImage --appimage-extract` unpacks it
to `squashfs-root/usr/bin`). Without the udev rule below, the application
offers to install it (see USB access).

`openhantek6xx4 --version` prints the version; *About* in the toolbar
shows it as well. Changes per version are in `CHANGELOG.md`.

## Build

Dependencies: CMake >= 3.21, a C++17 compiler, Qt 6.4 or newer (Widgets, OpenGL, OpenGLWidgets, Svg),
libusb-1.0, FFTW3. Optional: libsigrokdecode (0.5.3 or newer, with its
Python decoders) for protocol decoding; without it, or with
`-DOH6XX4_DECODE=OFF`, the application is built without decoding.

```
cmake -B build
cmake --build build
ctest --test-dir build
sudo cmake --install build   # optional: binaries, desktop entry, icon, udev rule
```

`packaging/appimage/build-appimage.sh` builds the AppImage in a podman
container (Ubuntu 24.04) into `dist/`; the version comes from
`project(... VERSION ...)` in `CMakeLists.txt`.

Releases are built by GitHub Actions (`.github/workflows/release.yml`):
set the version in `CMakeLists.txt`, give it a section `## X.Y.Z - date`
in `CHANGELOG.md`, commit, and push a tag `vX.Y.Z`. The workflow refuses a
tag that differs from the project version or has no changelog section,
builds the AppImage with the script above and publishes the release with
the AppImage, its SHA-256 and that section as text.

## Use

Start `openhantek6xx4` with the device connected (see USB access below);
it reconnects when the device is replugged. The screen shows the channels
with their 0 V handles on the left, the trigger level on the right, the
trigger position and the overview of the record on top, and the markers 1
and 2 below; the line under the screen lists the settings of the frame on
screen. The docks on the right hold the channel, horizontal, trigger,
spectrum, math, decode and generator settings; measurements, cursors and
the recorder are below the screen.

Keys: Space run/stop, Z zoom between the markers, L labels under the
screen, Ctrl+O open a frame, Ctrl+S save it, Ctrl+E export CSV, Ctrl+I
export the screen as PNG or SVG.

Settings that only change the display (view offset, interpolation,
inversion, spectra, math, X-Y) also apply to a stopped or opened frame.
From 500 ms/div the device streams in roll mode.

## Protocol decoding

The *Decode* tab chooses a protocol (UART, I2C, SPI, CAN or 1-Wire, the
decoders of sigrok), the scope channel of each of its lines with the
logic threshold of that channel, and the decoder's options. The whole
record of each frame is turned into logic levels (threshold with a
hysteresis of three codes) and decoded; the annotations appear in lanes
under the screen and in the *Decoded* tab as a table from the trigger.
Data bytes written in hex show their ASCII character beside them when it
is printable (`55 'U'`); UART only with its data format set to hex.
Decoding is a display setting, so it also works on stopped, opened and
recorded frames; not in roll mode.

## Signal generator

The *Generator* tab drives the DDS output. Every change is sent at once;
the output is switched off whenever the scope connects and when the
application exits.

- Shapes: sine, square and ramp with a duty cycle, trapezoid, exponent and
  two kinds of noise, with phase, amplitude (peak, up to 3.5 V into a high
  impedance) and offset (up to ±3.5 V).
- Burst: N cycles per press of *Trigger*.
- AM; the envelope follows the shape of the waveform table (a sine gives
  a sine envelope). Modulation from a scope input is offered as the vendor
  software sends it, but on the tested unit the amplitude then stays at
  about 1 - depth/2 whatever the input carries, with the vendor software
  as well.
- FM is offered as the vendor software sends it; on the tested unit the
  output is then an unmodulated sine at half the frequency, with the
  vendor software as well.
- Sweep: the application steps the frequency, linearly or
  logarithmically, as the vendor software does.
- Arbitrary waveforms: one period from a text file (samples in -1..1 of
  full scale, ±3.5 V, separated by spaces, commas or newlines; `#`
  comments), from a channel between markers 1 and 2, or from the reference
  trace. Taken from the screen, the samples keep their volts and their
  pace: the frequency is set so that the period lasts as long as it did on
  screen. The sample clock divides 200 MHz by an integer, so frequencies
  below 200 kHz are approximate.

The commands, and the two places where they differ from the vendor
software (offsets corrected by the generator calibration, a 10 ms hold of
the burst trigger), are described in hantek6254-linux's
[protocol notes](https://github.com/ashevchuk/hantek6254-linux/blob/main/docs/protocol.md#signal-generator-dds).

## Files

- Frame files (`.h6x4`): one frame with its settings; format in
  `docs/frame-file-format.md`.
- CSV: volts per enabled channel against the time from the trigger.
- Recordings: a directory of numbered frame files, written by the
  recorder at a chosen interval and played back frame by frame.
- Images: the screen with its labels at 80 pixels per division, PNG or
  SVG.

## Calibration

*Calibration* runs the zero-offset calibration with all inputs at 0 V
(probes shorted). It backs up the EEPROM table first
(`~/.local/share/OpenHantek6xx4/calibration/`), shows the new values
against the stored ones, refuses implausible results and writes only after
confirmation; *Restore from backup* writes a saved table back.

A wrong table makes every zero level wrong until a good table is written
back. Keep the first backup, which holds the vendor's calibration.

## Tests

`ctest` runs:
- `protocol_cases`: the command encoding against the recorded vendor SDK
  traffic in `tests/data/cases.txt`;
- `protocol_differential`: the C++ protocol layer against the C original
  of the libsigrok driver (`tests/reference`) on generated settings;
- `protocol_pulse`: the pulse-width trigger commands;
- `protocol_dds`: the generator commands against commands recorded from
  the vendor's Scope.exe and values of the hardware-checked Python tool
  (`tests/data/dds_cases.txt`, written by `tests/tools/gen_dds.py`);
- `device_replay`: the whole transfer sequence of `Device` (open,
  configure, capture, roll) against the recorded SDK traffic in
  `tests/data/replay.tar.xz`, including the samples read;
- `device_layout`: the buffer layout for every channel mask;
- `calibration`: the zero-offset algorithm and the EEPROM write path
  (backup first, marker and size checks, read-back verification);
- `processing_*`: screen traces and interpolation, settings, measurements
  and spectrum, cursors, autoset (against a simulated device), averaging
  and the math channel;
- `processing_generator`: generator settings to commands (only what
  changed is sent), arbitrary-waveform sources and the waveform file
  format;
- `storage_framefile`, `storage_recording`, `storage_generator`: frame
  files, CSV, recording directories and the stored generator settings;
- `processing_logic`, `decode_protocols` (with libsigrokdecode): logic
  levels, and UART, I2C, SPI and 1-Wire decoded from synthesised signals.

### Hardware regression

`tools/hw-regression.py` checks a connected device through `h6xx4-cli`:
levels per V/div, couplings, channel combinations, frequency per timebase
and sample rate, trigger position, slope, level and source, sweep modes,
record lengths, peak detect, bandwidth limit and roll mode. It expects a
GPS PPS on CH1 and the 1 kHz probe compensation output on CH4, both
through x10 probes, and reports PASS or FAIL per check:

```
tools/hw-regression.py --cli build/tools/h6xx4-cli/h6xx4-cli
tools/hw-regression.py --frames ~/Documents/recording-20261205-204602
```

The second form reads frame files of CH4 written by the application. The
EEPROM is only read.

`tests/SOURCE` names the commits the test data was taken from;
`tests/update-reference.sh` refreshes it.

## Command-line tool

`h6xx4-cli` drives the device without the GUI, for hardware tests; its
options and CSV output match the `hantek6254` tool of hantek6254-linux:

```
h6xx4-cli info
h6xx4-cli capture -o ch4.csv --channels 4 --probe 10 --vdiv 100mV --zero 64 \
    --timebase 200us --trigger-source 4 --trigger-level 1.0 --sweep normal
h6xx4-cli roll -o roll.csv --duration 10 --channels 1,4 --timebase 500ms
```

Zero-offset calibration needs all inputs at 0 V (probes shorted).
`calibrate` only writes a table image file; `write-calibration` puts an
image into the device EEPROM after saving the current one, and the same
command with that backup as `--image` restores it:

```
h6xx4-cli backup-calibration -o original.bin
h6xx4-cli calibrate -o new.bin
h6xx4-cli write-calibration --image new.bin --backup before-new.bin
h6xx4-cli write-calibration --image before-new.bin --backup new-again.bin
```

Writing a wrong table makes the zero levels wrong until a good table is
written back; keep the first backup.

## USB access

When the device is plugged in but this user may not open it, the
application shows the commands that install the udev rule and offers to
run them itself with pkexec (the administrator password is asked once);
the scope then connects without being replugged. By hand, install the
rule so the device is accessible without root:

```
sudo cp 70-hantek6254.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
```

Then replug the device.

## Credits

Parts of the user interface come from OpenHantek6022
(https://github.com/OpenHantek/OpenHantek6022): the OpenGL scope drawing
(`src/app/scopeview.*`, derived from its `glscope`), the window functions,
spectrum and frequency estimate (`src/processing/analysis.*`, from its
`spectrumgenerator`) and the `LevelSlider`
and `ColorBox` widgets (`src/app/widgets/`, with their original copyright
headers).

## Research

Background and the driver's reverse engineering: https://github.com/ashevchuk/hantek6254-linux

The same device in sigrok: [libsigrok-hantek6xx4](https://github.com/ashevchuk/libsigrok-hantek6xx4)
(libsigrok with the `hantek-6xx4` driver) and
[pulseview-hantek6xx4](https://github.com/ashevchuk/pulseview-hantek6xx4/releases)
(PulseView with that driver as an AppImage).

## License

GPL-3.0-or-later, see `LICENSE`.
