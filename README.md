# OpenHantek6xx4

Linux oscilloscope application for the Hantek 6254BD (USB 04b5:6cde):
live display of four channels, hardware trigger, measurements, FFT,
cursors, autoset, frame files and zero-offset calibration.

Status: early development; see `docs/plans/`.

## Build

Dependencies: CMake >= 3.21, a C++17 compiler, Qt 6.2 or newer (Widgets, OpenGL, OpenGLWidgets, Svg),
libusb-1.0, FFTW3.

```
cmake -B build
cmake --build build
ctest --test-dir build
```

## Tests

`ctest` runs:
- `protocol_cases`: the command encoding against the recorded vendor SDK
  traffic in `tests/data/cases.txt`;
- `protocol_differential`: the C++ protocol layer against the C original
  of the libsigrok driver (`tests/reference`) on generated settings;
- `device_replay`: the whole transfer sequence of `Device` (open,
  configure, capture, roll) against the recorded SDK traffic in
  `tests/data/replay.tar.xz`, including the samples read;
- `device_layout`: the buffer layout for every channel mask.
- `calibration`: the zero-offset algorithm and the EEPROM write path
  (backup first, marker and size checks, read-back verification).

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

Install the udev rule so the device is accessible without root:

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

## License

GPL-3.0-or-later, see `LICENSE`.
