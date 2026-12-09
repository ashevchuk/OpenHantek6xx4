// SPDX-License-Identifier: GPL-3.0-or-later

#include "generator.h"

#include "acquisition.h"
#include "settingsstore.h"

#include <h6xx4/device.h>

#include <thread>

namespace dds = h6xx4::dds;
using processing::GeneratorMode;
using processing::GeneratorSettings;

GeneratorController::GeneratorController(Acquisition *acquisition, QObject *parent)
    : QObject(parent), acquisition_(acquisition), rng_(std::random_device{}())
{
    sweepTimer_.setTimerType(Qt::PreciseTimer);
    connect(&sweepTimer_, &QTimer::timeout, this, &GeneratorController::sweepStep);
    connect(acquisition_, &Acquisition::generatorReady, this, &GeneratorController::onGeneratorReady);
    connect(acquisition_, &Acquisition::disconnected, this, [this] {
        available_ = false;
        applied_.reset();
        settings_.output = false;
        sweepTimer_.stop();
        emit changed();
    });
}

void GeneratorController::load(QSettings &store)
{
    settings_ = loadGeneratorSettings(store);
    emit changed();
}

void GeneratorController::save(QSettings &store) const
{
    saveGeneratorSettings(store, settings_);
}

std::optional<double> GeneratorController::sweepFrequency() const
{
    if (!sweepTimer_.isActive() || sweepFrequencies_.empty())
        return {};
    return sweepFrequencies_[sweepIndex_];
}

void GeneratorController::edit(const std::function<void(GeneratorSettings &)> &change)
{
    change(settings_);
    apply();
}

void GeneratorController::setArbitrary(processing::ArbitraryWave wave, double frequency)
{
    arbitrary_ = std::move(wave);
    arbitraryChanged_ = true;
    settings_.mode = GeneratorMode::Arbitrary;
    settings_.frequency = frequency;
    apply();
}

void GeneratorController::triggerBurst()
{
    if (!available_ || !settings_.output || !settings_.burst || settings_.mode != GeneratorMode::Shape
        || !error_.isEmpty())
        return;
    auto sequence = dds::trigger_sequence(processing::generatorFlags(settings_), processing::generatorSource(settings_));
    acquisition_->runGenerator([sequence](h6xx4::Device &d) {
        d.send({sequence[0]});
        std::this_thread::sleep_for(dds::TRIGGER_HOLD);
        d.send({sequence[1]});
    });
}

void GeneratorController::onGeneratorReady(bool available, float calibration)
{
    available_ = available;
    calibration_ = calibration;
    settings_.output = false;
    sweepTimer_.stop();
    // Acquisition switched the output off with the connection.
    applied_ = settings_;
    emit changed();
}

bool GeneratorController::sweeping() const
{
    return settings_.output && settings_.sweep && settings_.mode == GeneratorMode::Shape && error_.isEmpty();
}

void GeneratorController::apply()
{
    error_ = QString::fromStdString(processing::generatorError(settings_, arbitrary_));
    GeneratorSettings target = settings_;
    if (sweeping()) {
        auto frequencies = dds::sweep_frequencies(settings_.sweep_start, settings_.sweep_stop, settings_.sweep_steps,
                                                  settings_.sweep_log);
        if (frequencies != sweepFrequencies_ || !sweepTimer_.isActive()) {
            sweepFrequencies_ = std::move(frequencies);
            sweepIndex_ = 0;
        }
        sweepTimer_.start(static_cast<int>(settings_.sweep_step_ms));
        target.frequency = sweepFrequencies_[sweepIndex_];
    } else {
        sweepTimer_.stop();
    }
    if (error_.isEmpty() && available_) {
        send(processing::applyPackets(applied_, target, arbitrary_, arbitraryChanged_, calibration_, rng_));
        applied_ = target;
        arbitraryChanged_ = false;
    }
    emit changed();
}

void GeneratorController::sweepStep()
{
    if (!sweeping() || sweepFrequencies_.empty()) {
        sweepTimer_.stop();
        return;
    }
    sweepIndex_ = (sweepIndex_ + 1) % sweepFrequencies_.size();
    if (!available_)
        return;
    GeneratorSettings target = settings_;
    target.frequency = sweepFrequencies_[sweepIndex_];
    send(processing::applyPackets(applied_, target, arbitrary_, false, calibration_, rng_));
    applied_ = target;
}

void GeneratorController::send(dds::Packets packets)
{
    if (packets.empty())
        return;
    acquisition_->runGenerator([packets = std::move(packets)](h6xx4::Device &d) { d.send(packets); });
}
