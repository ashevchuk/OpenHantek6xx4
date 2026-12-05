// SPDX-License-Identifier: GPL-3.0-or-later

#include "recording.h"

#include "framefile.h"

#include <QDir>
#include <QRegularExpression>

#include <stdexcept>

namespace storage {

namespace {

constexpr int NUMBER_DIGITS = 6;

} // namespace

QString recordingFramePath(const QString &dir, int number)
{
    return QDir(dir).filePath(QStringLiteral("frame-%1.%2")
                                  .arg(number, NUMBER_DIGITS, 10, QLatin1Char('0'))
                                  .arg(QString::fromLatin1(FRAME_FILE_SUFFIX)));
}

QStringList recordingFrames(const QString &dir)
{
    const QRegularExpression name(
        QStringLiteral("^frame-\\d{%1}\\.%2$").arg(NUMBER_DIGITS).arg(QString::fromLatin1(FRAME_FILE_SUFFIX)));
    QDir d(dir);
    QStringList paths;
    // Zero-padded numbers sort in recording order by name.
    for (const QString &file : d.entryList(QDir::Files, QDir::Name))
        if (name.match(file).hasMatch())
            paths << d.filePath(file);
    return paths;
}

QString createRecordingDirectory(const QString &base, const QDateTime &time)
{
    QDir d(base);
    const QString stem = time.toString(QStringLiteral("'recording-'yyyyMMdd-HHmmss"));
    QString name = stem;
    for (int n = 2; d.exists(name); n++)
        name = QStringLiteral("%1-%2").arg(stem).arg(n);
    if (!d.mkpath(name))
        throw std::runtime_error(QStringLiteral("Cannot create the directory %1").arg(d.filePath(name)).toStdString());
    return d.filePath(name);
}

} // namespace storage
