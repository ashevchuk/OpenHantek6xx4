// SPDX-License-Identifier: GPL-3.0-or-later
//
// The recorder: writes the frames shown while acquisition runs into a new
// recording directory (storage/recording.h), at most one per interval and
// up to a number of frames, and plays recordings back frame by frame.

#pragma once

#include <QDockWidget>
#include <QElapsedTimer>
#include <QStringList>
#include <QTimer>

namespace storage {
struct FrameFile;
}

class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;

class RecorderDock : public QDockWidget {
    Q_OBJECT

public:
    explicit RecorderDock(QWidget *parent = nullptr);
    ~RecorderDock() override;

    bool recording() const { return !recordingDir_.isEmpty(); }
    // A frame shown while acquisition runs; written when recording and the
    // interval since the last written frame has passed.
    void addFrame(const storage::FrameFile &file);
    // Stops playing (acquisition runs again); the recording stays open.
    void pausePlayback();

signals:
    // A recording was opened: acquisition is to stop.
    void playbackOpened();
    // Frame number (from 1) of count of the open recording is to be shown.
    void frameSelected(const QString &path, int number, int count);

private:
    void setRecording(bool on);
    void stopRecording(const QString &reason);
    void chooseFolder();
    void openRecording();
    void select(int index);
    void setPlaying(bool playing);
    void updateControls();

    QPushButton *record_;
    QPushButton *folder_;
    QDoubleSpinBox *interval_;
    QSpinBox *maxFrames_;
    QLabel *recordStatus_;
    QPushButton *open_;
    QToolButton *first_;
    QToolButton *previous_;
    QToolButton *play_;
    QToolButton *next_;
    QToolButton *last_;
    QSlider *position_;
    QLabel *positionLabel_;
    QSpinBox *speed_;
    QTimer playTimer_;

    QString baseDir_;      // where new recordings are created
    QString recordingDir_; // empty when not recording
    int written_ = 0;
    QElapsedTimer sinceWritten_;
    QStringList frames_; // of the open recording
    int index_ = -1;
};
