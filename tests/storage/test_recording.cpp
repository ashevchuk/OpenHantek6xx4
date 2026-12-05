// SPDX-License-Identifier: GPL-3.0-or-later
//
// Recording directories: names, creation and the order of their frames.

#include "framefile.h"
#include "recording.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdio>
#include <string>

using namespace storage;

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

void touch(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        check(false, "cannot write " + path.toStdString());
}

} // namespace

int main()
{
    QTemporaryDir tmp;
    check(tmp.isValid(), "temporary directory");
    const QDateTime time = QDateTime::fromString("2026-12-05T14:15:16", Qt::ISODate);

    QString dir = createRecordingDirectory(tmp.path(), time);
    check(QFileInfo(dir).isDir() && QFileInfo(dir).fileName() == "recording-20261205-141516", "named after the time");
    QString again = createRecordingDirectory(tmp.path(), time);
    check(QFileInfo(again).fileName() == "recording-20261205-141516-2" && QFileInfo(again).isDir(),
          "an existing name gets a number");

    check(QFileInfo(recordingFramePath(dir, 7)).fileName() == "frame-000007.h6x4", "frame file name");
    check(recordingFrames(dir).isEmpty(), "a new recording has no frames");

    // Written out of order, with files that are no frames of the recording.
    for (int n : {10, 2, 1, 123456})
        touch(recordingFramePath(dir, n));
    touch(QDir(dir).filePath("notes.txt"));
    touch(QDir(dir).filePath("frame-1.h6x4"));
    touch(QDir(dir).filePath("frame-000003.csv"));
    QStringList frames = recordingFrames(dir);
    QStringList names;
    for (const QString &p : frames)
        names << QFileInfo(p).fileName();
    check(names == QStringList{"frame-000001.h6x4", "frame-000002.h6x4", "frame-000010.h6x4", "frame-123456.h6x4"},
          "frames in recording order, other files left out: " + names.join(' ').toStdString());
    check(frames.first() == recordingFramePath(dir, 1), "listed paths are the frame paths");

    // A directory that cannot be created.
    touch(QDir(tmp.path()).filePath("plainfile"));
    bool threw = false;
    try {
        createRecordingDirectory(QDir(tmp.path()).filePath("plainfile"), time);
    } catch (const std::runtime_error &) {
        threw = true;
    }
    check(threw, "failure to create the directory throws");

    if (failures)
        std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
