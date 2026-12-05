// SPDX-License-Identifier: GPL-3.0-or-later
//
// Frame files: one captured frame with everything needed to show it again.
// The file starts with a one-line JSON header (format name and version,
// time, device, the scope settings by name as in the settings file, and
// the device settings of the frame), followed by the raw screen codes of
// the channels in channel order, as many per channel as the header says.
// Loading throws std::runtime_error with a message for the user.

#pragma once

#include "processing/scopesettings.h"

#include <h6xx4/device.h>

#include <QDateTime>
#include <QString>

namespace storage {

constexpr int FRAME_FILE_VERSION = 1;
const char *const FRAME_FILE_SUFFIX = "h6x4";

struct FrameFile {
    h6xx4::Frame frame;
    processing::ScopeSettings settings; // the settings the frame was captured with
    QString serial;
    unsigned int fpgaVersion = 0;
    QString pcbVersion;
    bool offsetsCalibrated = false;
    QDateTime time;
};

void saveFrameFile(const QString &path, const FrameFile &file);
FrameFile loadFrameFile(const QString &path);

// Volts at the probe tip per enabled channel against the time from the
// trigger (roll frames: from the newest sample), as comma-separated values
// with a header line, numbers with a decimal point.
void exportCsv(const QString &path, const h6xx4::Frame &frame, const processing::ScopeSettings &settings);

} // namespace storage
