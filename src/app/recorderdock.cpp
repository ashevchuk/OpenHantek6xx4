// SPDX-License-Identifier: GPL-3.0-or-later

#include "recorderdock.h"

#include "framefile.h"
#include "recording.h"

#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyle>
#include <QToolButton>

#include <algorithm>

namespace {

constexpr int DEFAULT_MAX_FRAMES = 1000;
constexpr int MAX_FRAMES_LIMIT = 1000000;
constexpr double MAX_INTERVAL_S = 3600;
constexpr int DEFAULT_SPEED_MS = 200;
constexpr int MIN_SPEED_MS = 10;
constexpr int MAX_SPEED_MS = 10000;

QToolButton *toolButton(QStyle::StandardPixmap icon, const QString &tip)
{
    auto *b = new QToolButton;
    b->setIcon(b->style()->standardIcon(icon));
    b->setToolTip(tip);
    return b;
}

} // namespace

RecorderDock::RecorderDock(QWidget *parent) : QDockWidget(tr("Recorder"), parent)
{
    setObjectName("recorderDock");
    QSettings store;
    baseDir_ = store.value("recorder/directory", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                   .toString();

    record_ = new QPushButton(tr("Record"));
    record_->setCheckable(true);
    record_->setToolTip(tr("Write the frames shown while running into a new folder in the recordings folder"));
    folder_ = new QPushButton;
    folder_->setToolTip(tr("Folder in which new recordings are created"));
    interval_ = new QDoubleSpinBox;
    interval_->setRange(0, MAX_INTERVAL_S);
    interval_->setDecimals(1);
    interval_->setSuffix(tr(" s"));
    interval_->setSpecialValueText(tr("every frame"));
    interval_->setValue(store.value("recorder/interval", 0.0).toDouble());
    interval_->setToolTip(tr("Least time between recorded frames"));
    maxFrames_ = new QSpinBox;
    maxFrames_->setRange(1, MAX_FRAMES_LIMIT);
    maxFrames_->setValue(store.value("recorder/maxFrames", DEFAULT_MAX_FRAMES).toInt());
    maxFrames_->setToolTip(tr("Recording stops after this many frames"));
    recordStatus_ = new QLabel;

    open_ = new QPushButton(tr("Open recording…"));
    first_ = toolButton(QStyle::SP_MediaSkipBackward, tr("First frame"));
    previous_ = toolButton(QStyle::SP_MediaSeekBackward, tr("Previous frame"));
    play_ = toolButton(QStyle::SP_MediaPlay, tr("Play"));
    play_->setCheckable(true);
    next_ = toolButton(QStyle::SP_MediaSeekForward, tr("Next frame"));
    last_ = toolButton(QStyle::SP_MediaSkipForward, tr("Last frame"));
    position_ = new QSlider(Qt::Horizontal);
    positionLabel_ = new QLabel;
    speed_ = new QSpinBox;
    speed_->setRange(MIN_SPEED_MS, MAX_SPEED_MS);
    speed_->setSuffix(tr(" ms/frame"));
    speed_->setValue(store.value("recorder/speed", DEFAULT_SPEED_MS).toInt());
    speed_->setToolTip(tr("Playback speed"));

    auto *layout = new QGridLayout;
    auto *recordRow = new QHBoxLayout;
    recordRow->addWidget(record_);
    recordRow->addWidget(folder_);
    recordRow->addWidget(new QLabel(tr("Interval")));
    recordRow->addWidget(interval_);
    recordRow->addWidget(new QLabel(tr("Max frames")));
    recordRow->addWidget(maxFrames_);
    recordRow->addStretch(1);
    auto *playRow = new QHBoxLayout;
    playRow->addWidget(open_);
    for (auto *b : {first_, previous_, play_, next_, last_})
        playRow->addWidget(b);
    playRow->addWidget(position_, 1);
    playRow->addWidget(positionLabel_);
    playRow->addWidget(speed_);
    layout->addLayout(recordRow, 0, 0);
    layout->addLayout(playRow, 1, 0);
    layout->addWidget(recordStatus_, 2, 0);
    layout->setRowStretch(3, 1);
    auto *body = new QWidget(this);
    body->setLayout(layout);
    setWidget(body);

    connect(record_, &QPushButton::toggled, this, &RecorderDock::setRecording);
    connect(folder_, &QPushButton::clicked, this, &RecorderDock::chooseFolder);
    connect(open_, &QPushButton::clicked, this, &RecorderDock::openRecording);
    connect(first_, &QToolButton::clicked, this, [this] { select(0); });
    connect(previous_, &QToolButton::clicked, this, [this] { select(index_ - 1); });
    connect(next_, &QToolButton::clicked, this, [this] { select(index_ + 1); });
    connect(last_, &QToolButton::clicked, this, [this] { select(int(frames_.size()) - 1); });
    connect(play_, &QToolButton::toggled, this, &RecorderDock::setPlaying);
    connect(position_, &QSlider::valueChanged, this, [this](int i) {
        if (i != index_)
            select(i);
    });
    connect(speed_, &QSpinBox::valueChanged, this, [this](int ms) { playTimer_.setInterval(ms); });
    connect(&playTimer_, &QTimer::timeout, this, [this] {
        if (index_ + 1 < int(frames_.size()))
            select(index_ + 1);
        else
            play_->setChecked(false);
    });
    updateControls();
}

RecorderDock::~RecorderDock()
{
    QSettings store;
    store.setValue("recorder/directory", baseDir_);
    store.setValue("recorder/interval", interval_->value());
    store.setValue("recorder/maxFrames", maxFrames_->value());
    store.setValue("recorder/speed", speed_->value());
}

void RecorderDock::addFrame(const storage::FrameFile &file)
{
    if (!recording())
        return;
    if (written_ > 0 && sinceWritten_.elapsed() < qint64(interval_->value() * 1000))
        return;
    try {
        storage::saveFrameFile(storage::recordingFramePath(recordingDir_, written_ + 1), file);
    } catch (const std::exception &e) {
        stopRecording(tr("Recording stopped: %1").arg(QString::fromUtf8(e.what())));
        return;
    }
    written_++;
    sinceWritten_.start();
    if (written_ >= maxFrames_->value())
        stopRecording(tr("%1 frames recorded (the maximum) in %2").arg(written_).arg(recordingDir_));
    else
        updateControls();
}

void RecorderDock::setRecording(bool on)
{
    if (!on) {
        if (recording())
            stopRecording(tr("%1 frames recorded in %2").arg(written_).arg(recordingDir_));
        return;
    }
    try {
        recordingDir_ = storage::createRecordingDirectory(baseDir_, QDateTime::currentDateTime());
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Record"), QString::fromUtf8(e.what()));
        QSignalBlocker block(record_);
        record_->setChecked(false);
        return;
    }
    written_ = 0;
    updateControls();
}

void RecorderDock::stopRecording(const QString &reason)
{
    recordingDir_.clear();
    {
        QSignalBlocker block(record_);
        record_->setChecked(false);
    }
    updateControls();
    recordStatus_->setText(reason);
}

void RecorderDock::chooseFolder()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Recordings folder"), baseDir_);
    if (dir.isEmpty())
        return;
    baseDir_ = dir;
    updateControls();
}

void RecorderDock::openRecording()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Open recording"), baseDir_);
    if (dir.isEmpty())
        return;
    QStringList frames = storage::recordingFrames(dir);
    if (frames.isEmpty()) {
        QMessageBox::warning(this, tr("Open recording"), tr("%1 holds no recorded frames.").arg(dir));
        return;
    }
    play_->setChecked(false);
    frames_ = frames;
    index_ = -1;
    emit playbackOpened();
    select(0);
}

void RecorderDock::select(int index)
{
    if (frames_.isEmpty())
        return;
    index = std::clamp(index, 0, int(frames_.size()) - 1);
    if (index == index_)
        return;
    index_ = index;
    updateControls();
    emit frameSelected(frames_[index_], index_ + 1, int(frames_.size()));
}

void RecorderDock::setPlaying(bool playing)
{
    if (playing && index_ + 1 >= int(frames_.size()))
        select(0); // from the start again
    if (playing)
        playTimer_.start(speed_->value());
    else
        playTimer_.stop();
    play_->setIcon(style()->standardIcon(playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    play_->setToolTip(playing ? tr("Pause") : tr("Play"));
}

void RecorderDock::pausePlayback()
{
    play_->setChecked(false);
}

void RecorderDock::updateControls()
{
    folder_->setText(QDir::toNativeSeparators(baseDir_));
    folder_->setEnabled(!recording());
    if (recording())
        recordStatus_->setText(tr("Recording: %1 frames in %2").arg(written_).arg(recordingDir_));
    const bool open = !frames_.isEmpty();
    for (QWidget *w : {static_cast<QWidget *>(first_), static_cast<QWidget *>(previous_),
                       static_cast<QWidget *>(play_), static_cast<QWidget *>(next_), static_cast<QWidget *>(last_),
                       static_cast<QWidget *>(position_)})
        w->setEnabled(open);
    QSignalBlocker block(position_);
    position_->setRange(0, std::max(0, int(frames_.size()) - 1));
    position_->setValue(std::max(0, index_));
    positionLabel_->setText(open ? tr("%1 / %2").arg(index_ + 1).arg(frames_.size()) : tr("no recording open"));
}
