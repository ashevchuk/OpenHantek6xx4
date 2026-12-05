// SPDX-License-Identifier: GPL-3.0-or-later
//
// Recordings: a directory of frame files frame-000001.h6x4,
// frame-000002.h6x4, ... in recording order, so that every frame also opens
// on its own.

#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

namespace storage {

// Path of frame number (from 1) of the recording in dir.
QString recordingFramePath(const QString &dir, int number);
// Paths of the recording's frame files in recording order; other files are
// left out.
QStringList recordingFrames(const QString &dir);
// Creates base/recording-yyyyMMdd-HHmmss (with -2, -3, ... when it exists)
// and returns its path; throws std::runtime_error with a message for the
// user when it cannot.
QString createRecordingDirectory(const QString &base, const QDateTime &time);

} // namespace storage
