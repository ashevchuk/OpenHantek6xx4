// SPDX-License-Identifier: GPL-3.0-or-later
//
// The acquisition thread: the only owner of the device. It (re)opens the
// device, applies settings between frames, captures frames or roll data and
// publishes only the latest result; frames the GUI has not taken yet are
// replaced, never queued.

#pragma once

#include "processing/analysis.h"
#include "processing/cursors.h"
#include "processing/scopesettings.h"
#include "processing/traces.h"

#include <h6xx4/device.h>

#include <QMutex>
#include <QString>
#include <QThread>

#include <atomic>
#include <deque>
#include <memory>

struct Acquired {
    h6xx4::Frame frame;
    processing::ScreenWindow window;
    std::array<processing::Trace, h6xx4::CHANNELS> traces;
    std::array<processing::Measurements, h6xx4::CHANNELS> measurements;
    std::array<processing::Trace, h6xx4::CHANNELS> spectrumTraces; // empty unless shown
    std::array<processing::CursorScale, h6xx4::CHANNELS> cursorScales;
};

class Acquisition : public QThread {
    Q_OBJECT

public:
    explicit Acquisition(QObject *parent = nullptr);
    ~Acquisition() override;

    void setSettings(const processing::ScopeSettings &s);
    // Run captures continuously (single sweep: until one frame arrived).
    void setRunning(bool running);
    bool isRunning() const { return running_; }
    // The most recent result, or nullptr when none arrived since the last call.
    std::shared_ptr<const Acquired> takeLatest();

signals:
    void acquired();
    void connected(QString description);
    void disconnected(QString reason);
    void stateChanged(QString state);
    void stoppedBySingle();

protected:
    void run() override;

private:
    bool openDevice();
    void configure();
    void captureFrame();
    void readRoll();
    void publish(h6xx4::Frame frame);
    void setState(const QString &state);
    // Sleeps up to ms; returns early when settings change, acquisition stops
    // or the thread is asked to quit.
    void pause(int ms);

    std::unique_ptr<h6xx4::Device> device_;
    QMutex settingsLock_;
    processing::ScopeSettings pending_;
    std::atomic<bool> dirty_{true};
    std::atomic<bool> running_{true};

    processing::ScopeSettings settings_;
    processing::Analyzer analyzer_;
    h6xx4::Settings deviceSettings_;
    h6xx4::RollState rollState_;
    std::array<std::deque<uint8_t>, h6xx4::CHANNELS> rollBuffer_;
    size_t rollCapacity_ = 0;
    QString state_;

    QMutex latestLock_;
    std::shared_ptr<const Acquired> latest_;
    std::atomic<bool> signalled_{false};
};
