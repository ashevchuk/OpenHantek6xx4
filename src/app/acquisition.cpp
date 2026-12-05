// SPDX-License-Identifier: GPL-3.0-or-later

#include "acquisition.h"

#include "processing/logic.h"

#include <h6xx4/description.h>

#include <QMutexLocker>

#include <chrono>
#include <cmath>

namespace {

constexpr int RECONNECT_INTERVAL_MS = 1000;
constexpr int IDLE_POLL_MS = 20;
constexpr int STATUS_POLL_MS = 3; // the SDK polls every 3 ms
// Waits shorter than this are not reported, so that the state does not
// flicker between waiting and triggered on every frame of a frequent trigger.
constexpr auto WAIT_SHOWN_AFTER = std::chrono::milliseconds(300);
// After relays and offset DACs change the input drifts for a while; the
// capture armed by configure() records that drift and is discarded.
constexpr int FRONTEND_SETTLE_MS = 200;
constexpr int ROLL_INTERVAL_MS = h6xx4::ROLL_INTERVAL_US / 1000;

// The relays and offset DACs follow these settings (the offsets also
// depend on the sampling mode); while they stay the same the input does not
// drift after a configure and needs no settling time.
bool sameFrontEnd(const h6xx4::Settings &a, const h6xx4::Settings &b)
{
    return a.mask == b.mask && a.vdiv == b.vdiv && a.coupling == b.coupling && a.level == b.level
           && a.bandwidth_limit == b.bandwidth_limit
           && h6xx4::sampling_mode(a.mask, a.timebase) == h6xx4::sampling_mode(b.mask, b.timebase);
}

} // namespace

Acquisition::Acquisition(QObject *parent) : QThread(parent) {}

Acquisition::~Acquisition()
{
    requestInterruption();
    wait();
}

void Acquisition::setSettings(const processing::ScopeSettings &s)
{
    QMutexLocker lock(&settingsLock_);
    const bool device = !s.sameDeviceSettings(pending_);
    pending_ = s;
    if (device)
        dirty_ = true;
    else
        displayChanged_ = true;
}

void Acquisition::requestAutoset(const processing::ScopeSettings &s)
{
    QMutexLocker lock(&settingsLock_);
    autosetFrom_ = s;
    autosetRequested_ = true;
}

void Acquisition::runOnDevice(std::function<void(h6xx4::Device &)> job)
{
    QMutexLocker lock(&jobsLock_);
    jobs_.push_back(std::move(job));
    jobPending_ = true;
}

void Acquisition::runJobs()
{
    for (;;) {
        std::function<void(h6xx4::Device &)> job;
        {
            QMutexLocker lock(&jobsLock_);
            if (jobs_.empty()) {
                jobPending_ = false;
                break;
            }
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        try {
            job(*device_);
        } catch (const std::exception &e) {
            // Jobs report their own errors; one that escapes is a lost device.
            device_.reset();
            emit disconnected(QString::fromUtf8(e.what()));
            setState(QStringLiteral("Device lost: %1").arg(e.what()));
            break;
        }
    }
    // Jobs leave the device configured their own way.
    dirty_ = true;
}

bool Acquisition::interrupted() const
{
    return isInterruptionRequested() || dirty_ || !running_ || autosetRequested_ || jobPending_;
}

void Acquisition::setRunning(bool running)
{
    running_ = running;
    // A new run re-arms from fresh settings, which also discards a frame
    // the device may still hold from before.
    if (running)
        dirty_ = true;
}

std::shared_ptr<const Acquired> Acquisition::takeLatest()
{
    QMutexLocker lock(&latestLock_);
    signalled_ = false;
    return std::exchange(latest_, nullptr);
}

void Acquisition::setState(const QString &state)
{
    if (state == state_)
        return;
    state_ = state;
    emit stateChanged(state);
}

void Acquisition::pause(int ms)
{
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end) {
        if (interrupted())
            return;
        msleep(std::min<int>(IDLE_POLL_MS, ms));
    }
}

bool Acquisition::openDevice()
{
    try {
        auto transport = std::make_unique<h6xx4::LibusbTransport>(h6xx4::HANTEK_6254BD.usb_vendor,
                                                                    h6xx4::HANTEK_6254BD.usb_product);
        auto device = std::make_unique<h6xx4::Device>(std::move(transport));
        const auto &info = device->open();
        device_ = std::move(device);
        dirty_ = true;
        emit connected(QStringLiteral("Hantek 6254BD %1, FPGA 0x%2, PCB %3%4")
                           .arg(QString::fromStdString(info.serial))
                           .arg(info.fpga_version, 4, 16, QLatin1Char('0'))
                           .arg(QString::fromStdString(info.pcb_version))
                           .arg(device_->offsets_calibrated() ? "" : ", offsets uncalibrated"));
        return true;
    } catch (const std::exception &e) {
        setState(QStringLiteral("Not connected: %1").arg(e.what()));
        return false;
    }
}

void Acquisition::configure()
{
    {
        QMutexLocker lock(&settingsLock_);
        settings_ = pending_;
        dirty_ = false;
        displayChanged_ = false;
    }
    deviceSettings_ = settings_.to_device();
    averager_.reset();
    rollState_ = {};
    for (auto &b : rollBuffer_)
        b.clear();
    if (!deviceSettings_.mask)
        return;
    device_->configure(deviceSettings_);
    if (deviceSettings_.roll) {
        auto w = settings_.window(h6xx4::capture_rate(deviceSettings_));
        rollCapacity_ = static_cast<size_t>(std::ceil(w.samples_per_div * processing::DIVS_TIME)) + 1;
    } else {
        pause(FRONTEND_SETTLE_MS);
    }
}

namespace {

// Hysteresis of the logic threshold, in codes of the channel: above the
// noise of one or two codes.
constexpr double HYSTERESIS_CODES = 3;

void decodeFrame(const h6xx4::Frame &frame, const processing::ScopeSettings &settings, Acquired &a)
{
    const auto &d = settings.decode;
    const decode::Protocol *protocol = decode::findProtocol(d.protocol);
    if (!protocol) {
        a.decodeError = decode::initError().empty() ? "unknown protocol " + d.protocol : decode::initError();
        return;
    }
    a.decodeRows = protocol->rows;
    if (settings.roll()) {
        a.decodeError = "no decoding in roll mode";
        return;
    }
    std::vector<std::vector<uint8_t>> lines;
    std::map<std::string, int> bits;
    for (const auto &c : protocol->channels) {
        auto it = d.channels.find(c.id);
        if (it == d.channels.end() || frame.codes[it->second].empty()) {
            if (!c.optional) {
                a.decodeError = "set the channel " + c.name + (it == d.channels.end() ? "" : " (that channel is off)");
                return;
            }
            continue;
        }
        const int ch = it->second;
        const double lsb = h6xx4::volts_per_code(frame.settings.vdiv[ch], float(settings.channels[ch].probe));
        bits[c.id] = int(lines.size());
        lines.push_back(processing::toLogic(processing::volts(frame, ch, settings.signed_probe(ch)), d.threshold[ch],
                                            HYSTERESIS_CODES * std::fabs(lsb)));
    }
    if (lines.empty()) {
        a.decodeError = "set a channel to decode";
        return;
    }
    auto result = decode::run(d.protocol, bits, d.options, processing::packLogic(lines), frame.sample_rate);
    a.annotations = std::move(result.annotations);
    a.decodeError = result.error;
    const long n = long(lines.front().size());
    a.decodeX0 = processing::recordExtent(n, frame.settings.depth, frame.settings.trigger_position, frame.sample_rate,
                                          a.window)
                     .first
                 - a.window.offset_divs;
    a.decodeDx = 1.0 / a.window.samples_per_div;
}

} // namespace

std::shared_ptr<Acquired> analyse(h6xx4::Frame frame, const processing::ScopeSettings &settings,
                                  processing::Analyzer &analyzer)
{
    auto a = std::make_shared<Acquired>();
    a->settings = settings;
    a->window = settings.window(frame.sample_rate);
    a->traces = processing::traces(frame, a->window, settings.interpolation);
    auto in = settings.analysis_input(frame.sample_rate);
    a->measurements = analyzer.analyze(frame, in);
    auto [xChannel, yChannel] = settings.xy_channels();
    if (settings.format != processing::DisplayFormat::YT && xChannel >= 0)
        a->xyTrace = processing::xyTrace(frame, xChannel, yChannel, a->window);
    const auto math = settings.math_values(frame);
    if (!math.empty()) {
        a->mathTrace = processing::valueTrace(frame, math, settings.math.scale, settings.math.zero_divs, a->window,
                                              settings.interpolation);
        a->mathMeasurements = analyzer.analyzeValues(frame, math, in);
        a->mathMeasurements.clipped = a->measurements[settings.math.source_a].clipped
                                      || a->measurements[settings.math.source_b].clipped;
    }
    std::array<processing::Measurements, processing::TRACE_COUNT> all;
    std::copy(a->measurements.begin(), a->measurements.end(), all.begin());
    all[processing::MATH_TRACE] = a->mathMeasurements;
    for (int t = 0; t < processing::TRACE_COUNT; t++)
        if (settings.spectrum[t])
            a->spectrumTraces[t] = processing::spectrumTrace(all[t], settings.spectrum_db_per_div,
                                                             settings.spectrum_hz_per_div, settings.spectrum_zero_divs[t]);
    a->cursorScales = processing::cursorScales(frame, a->window, settings, all);
    if (!settings.decode.protocol.empty())
        decodeFrame(frame, settings, *a);
    a->frame = std::move(frame);
    return a;
}

void Acquisition::publish(h6xx4::Frame frame)
{
    auto a = analyse(std::move(frame), settings_, analyzer_);
    a->device = device_->info();
    a->offsetsCalibrated = device_->offsets_calibrated();
    {
        QMutexLocker lock(&latestLock_);
        latest_ = std::move(a);
    }
    if (!signalled_.exchange(true))
        emit acquired();
}

void Acquisition::captureFrame()
{
    device_->rearm(deviceSettings_);
    unsigned int status;
    bool waiting = false;
    const auto start = std::chrono::steady_clock::now();
    while (!((status = device_->read_status()) & h6xx4::STATUS_READY)) {
        if (interrupted())
            return;
        if (!waiting && !deviceSettings_.auto_sweep && std::chrono::steady_clock::now() - start >= WAIT_SHOWN_AFTER) {
            setState("Waiting for trigger");
            waiting = true;
        }
        msleep(STATUS_POLL_MS);
    }
    h6xx4::Frame frame = device_->read_frame(deviceSettings_, status);
    if (settings_.average > 1)
        frame = averager_.add(frame, settings_.average);
    publish(std::move(frame));
    setState(deviceSettings_.auto_sweep ? "Auto" : "Triggered");
    if (settings_.sweep == processing::Sweep::Single) {
        running_ = false;
        emit stoppedBySingle();
    }
}

void Acquisition::readRoll()
{
    setState("Roll");
    h6xx4::Frame block = device_->roll_read(deviceSettings_, rollState_);
    bool any = false;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        auto &buf = rollBuffer_[ch];
        for (uint8_t c : block.codes[ch])
            buf.push_back(c);
        while (buf.size() > rollCapacity_)
            buf.pop_front();
        any = any || !block.codes[ch].empty();
    }
    if (any) {
        h6xx4::Frame screen = block;
        for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
            screen.codes[ch].assign(rollBuffer_[ch].begin(), rollBuffer_[ch].end());
        publish(std::move(screen));
    }
    pause(ROLL_INTERVAL_MS);
}

bool Acquisition::captureOnce(const h6xx4::Settings &settings, const h6xx4::Settings *previous,
                              h6xx4::Frame &frame)
{
    device_->configure(settings);
    if (!previous || !sameFrontEnd(*previous, settings))
        msleep(FRONTEND_SETTLE_MS);
    device_->rearm(settings);
    unsigned int status;
    while (!((status = device_->read_status()) & h6xx4::STATUS_READY)) {
        if (isInterruptionRequested())
            return false;
        msleep(STATUS_POLL_MS);
    }
    frame = device_->read_frame(settings, status);
    return true;
}

void Acquisition::runAutoset()
{
    processing::ScopeSettings from;
    {
        QMutexLocker lock(&settingsLock_);
        from = autosetFrom_;
        autosetRequested_ = false;
    }
    setState("Autoset…");
    processing::Autoset autoset(from);
    h6xx4::Frame frame;
    h6xx4::Settings previous;
    bool first = true;
    while (!autoset.finished()) {
        auto settings = autoset.captureSettings().to_device();
        if (!captureOnce(settings, first ? nullptr : &previous, frame))
            return;
        previous = settings;
        first = false;
        autoset.next(frame);
    }
    // The device holds the last autoset capture's settings.
    dirty_ = true;
    emit autosetFinished(autoset.result(), autoset.outcome());
}

void Acquisition::run()
{
    while (!isInterruptionRequested()) {
        if (!device_ && !openDevice()) {
            msleep(RECONNECT_INTERVAL_MS);
            continue;
        }
        if (jobPending_) {
            setState("Device busy");
            runJobs();
            continue;
        }
        if (autosetRequested_) {
            try {
                runAutoset();
            } catch (const std::exception &e) {
                device_.reset();
                emit disconnected(QString::fromUtf8(e.what()));
                setState(QStringLiteral("Device lost: %1").arg(e.what()));
            }
            continue;
        }
        if (!running_) {
            setState("Stopped");
            msleep(IDLE_POLL_MS);
            continue;
        }
        try {
            if (dirty_)
                configure();
            if (displayChanged_) {
                QMutexLocker lock(&settingsLock_);
                settings_ = pending_;
                displayChanged_ = false;
            }
            if (dirty_ || !running_)
                continue;
            if (!deviceSettings_.mask) {
                setState("No channel enabled");
                msleep(IDLE_POLL_MS);
            } else if (deviceSettings_.roll) {
                readRoll();
            } else {
                captureFrame();
            }
        } catch (const std::exception &e) {
            device_.reset();
            emit disconnected(QString::fromUtf8(e.what()));
            setState(QStringLiteral("Device lost: %1").arg(e.what()));
        }
    }
}
