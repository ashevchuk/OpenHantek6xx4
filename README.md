# OpenHantek6xx4

Linux oscilloscope application for the Hantek 6254BD (USB 04b5:6cde):
live display of four channels, hardware trigger, measurements, FFT,
cursors, autoset, frame files and zero-offset calibration.

Status: early development; see `docs/plans/`.

## Build

Dependencies: CMake >= 3.21, a C++17 compiler, Qt 6.2 or newer (Widgets),
libusb-1.0, FFTW3.

```
cmake -B build
cmake --build build
ctest --test-dir build
```

## Tests

`ctest` runs the protocol tests: `protocol_cases` replays the recorded
vendor SDK traffic in `tests/data/cases.txt`, and `protocol_differential`
compares the C++ protocol layer with the C original of the libsigrok
driver (`tests/reference`) on generated settings. `tests/SOURCE` names the
commits both were taken from; `tests/update-reference.sh` refreshes them.

## USB access

Install the udev rule so the device is accessible without root:

```
sudo cp 70-hantek6254.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
```

Then replug the device.

## License

GPL-3.0-or-later, see `LICENSE`.
