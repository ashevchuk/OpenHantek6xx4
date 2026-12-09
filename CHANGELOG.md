# Changelog

Versions follow [Semantic Versioning](https://semver.org/); the version is
set by `project(... VERSION ...)` in `CMakeLists.txt` and tagged `vX.Y.Z`.
A pushed tag is released by `.github/workflows/release.yml` with its
section below as the release text.

## 0.1.1 - 2026-12-09

- A device that is plugged in but may not be opened (no udev rule) is told
  apart from a missing one; the application then shows the commands that
  install the rule and offers to run them with pkexec.
- Releases are built and published by GitHub Actions from a version tag.

## 0.1.0 - 2026-12-09

First release.

- Acquisition: four channels up to 1 GSa/s (1 channel), 500 MSa/s (2) and
  250 MSa/s (3-4); records up to 65024 samples; roll mode from 500 ms/div;
  fixed sample rates; peak detect; bandwidth limit; averaging.
- Trigger: edge and pulse width, auto, normal and single sweep, position.
- Display: OpenGL screen with step, linear and sin(x)/x interpolation,
  view offset within the record, overview bar, X-Y format, channel
  inversion, a reference trace, a math channel (+, −, ×, ÷), labels under
  the screen.
- Analysis: measurements, spectrum (FFT) per channel, cursors and zoom
  markers, autoset.
- Files: frame files, CSV export, PNG/SVG export of the screen, a recorder
  of frame sequences.
- Protocol decoding with libsigrokdecode: UART, I2C, SPI, CAN, 1-Wire, in a
  thread of its own; data bytes show their ASCII character beside the hex.
- Signal generator (DDS): standard shapes, burst, AM, sweep, arbitrary
  waveforms from a file, the screen or the reference trace. FM and
  modulation from a scope input are offered but do not work on the tested
  unit, also with the vendor software.
- Zero-offset calibration wizard with EEPROM backup and restore.
- A dark theme of its own (Fusion style), the same on every desktop.
- `h6xx4-cli` for captures, roll recordings and calibration without the GUI.
- AppImage for Ubuntu 24.04 and newer systems.
