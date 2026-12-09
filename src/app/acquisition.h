// SPDX-License-Identifier: GPL-3.0-or-later
//
// The acquisition thread: the only owner of the device. It (re)opens the
// device, applies settings between frames, captures frames or roll data and
// publishes only the latest result; frames the GUI has not taken yet are
// replaced, never queued.

#pragma once

#include "processing/analysis.h"
#include "processing/autoset.h"
#include "processing/averager.h"
#include "processing/cursors.h"
#include "processing/scopesettings.h"
#include "processing/traces.h"

#include <h6xx4/device.h>

#include <QMutex>
#include <QString>
#include <QThread>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>

struct Acquired {
    h6xx4::Frame frame;
    processing::ScopeSettings settings; // the settings the frame was captured with
    h6xx4::DeviceInfo device;
    bool offsetsCalibrated = false;
    processing::ScreenWindow window;
    std::array<processing::Trace, h6xx4::CHANNELS> traces;
    std::array<processing::Measurements, h6xx4::CHANNELS> measurements;
    std::array<processing::Trace, processing::TRACE_COUNT> spectrumTraces; // empty unless shown
    processing::Trace mathTrace; // empty when the math channel is off
    processing::Trace xyTrace; // empty in Y-T or without two channels
    processing::Measurements mathMeasurements; // not valid when it is off
    processing::CursorScales cursorScales;
};

// Everything shown of a frame captured with these settings.
std::shared_ptr<Acquired> analyse(h6xx4::Frame frame, const processing::ScopeSettings &settings,
                                  processing::Analyzer &analyzer);

class Acquisition : public QThread {
    Q_OBJECT

public:
    explicit Acquisition(QObject *parent = nullptr);
    ~Acquisition() override;

    // Settings that leave the device settings alone (view offset, spectrum)
    // apply from the next frame without configuring the device.
    void setSettings(const processing::ScopeSettings &s);
    // Run captures continuously (single sweep: until one frame arrived).
    void setRunning(bool running);
    bool isRunning() const { return running_; }
    // Runs autoset from these settings between captures; autosetFinished()
    // carries the result.
    void requestAutoset(const processing::ScopeSettings &s);
    // Runs job with the device in this thread between captures, as soon as
    // a device is open; acquisition then continues from fresh settings. The
    // job reports back itself (queued calls into the GUI thread).
    void runOnDevice(std::function<void(h6xx4::Device &)> job);
    // Runs job with the device between status polls, without interrupting a
    // capture or configuring the device again: for generator commands, which
    // leave the acquisition settings alone. Jobs still queued when the device
    // is lost are dropped.
    void runGenerator(std::function<void(h6xx4::Device &)> job);
    // The most recent result, or nullptr when none arrived since the last call.
    std::shared_ptr<const Acquired> takeLatest();

signals:
    void acquired();
    void connected(QString description);
    void disconnected(QString reason);
    void stateChanged(QString state);
    void stoppedBySingle();
    void autosetFinished(processing::ScopeSettings result, processing::AutosetOutcome outcome);
    // After each connection, with the generator output switched off: whether
    // the device has a generator this application drives, and its calibration.
    void generatorReady(bool available, float calibration);
    // The device is plugged in but this user may not open it (no udev rule);
    // once until a connection succeeds.
    void deviceAccessDenied();

protected:
    void run() override;

private:
    bool openDevice();
    void configure();
    void captureFrame();
    void readRoll();
    void runAutoset();
    void runJobs();
    // Throws when the device fails, as the captures it runs between.
    void runGeneratorJobs();
    // Whether a wait for the device should end for other work.
    bool interrupted() const;
    // Configures, lets the front end settle unless it is the same as with
    // the previous settings, and captures one frame; false when interrupted.
    bool captureOnce(const h6xx4::Settings &settings, const h6xx4::Settings *previous, h6xx4::Frame &frame);
    void publish(h6xx4::Frame frame);
    void setState(const QString &state);
    // Sleeps up to ms; returns early when settings change, acquisition stops
    // or the thread is asked to quit.
    void pause(int ms);

    std::unique_ptr<h6xx4::Device> device_;
    QMutex settingsLock_;
    processing::ScopeSettings pending_;
    std::atomic<bool> dirty_{true};
    std::atomic<bool> displayChanged_{false}; // settings changed, the device settings did not
    std::atomic<bool> running_{true};
    std::atomic<bool> autosetRequested_{false};
    QMutex jobsLock_;
    std::deque<std::function<void(h6xx4::Device &)>> jobs_;
    std::atomic<bool> jobPending_{false};
    bool accessDeniedReported_ = false;
    QMutex generatorLock_;
    std::deque<std::function<void(h6xx4::Device &)>> generatorJobs_;
    processing::ScopeSettings autosetFrom_;

    processing::ScopeSettings settings_;
    processing::Analyzer analyzer_;
    processing::Averager averager_;
    h6xx4::Settings deviceSettings_;
    h6xx4::RollState rollState_;
    std::array<std::deque<uint8_t>, h6xx4::CHANNELS> rollBuffer_;
    size_t rollCapacity_ = 0;
    QString state_;

    QMutex latestLock_;
    std::shared_ptr<const Acquired> latest_;
    std::atomic<bool> signalled_{false};
};
