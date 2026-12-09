// SPDX-License-Identifier: GPL-3.0-or-later
//
// The signal generator's settings and their way to the device: every edit is
// sent at once through the acquisition thread, as the vendor software does;
// the frequency sweep is stepped here by a timer. The output starts switched
// off with every connection.

#pragma once

#include "processing/generator.h"

#include <QObject>
#include <QTimer>

#include <functional>
#include <optional>
#include <random>

class Acquisition;
class QSettings;

class GeneratorController : public QObject {
    Q_OBJECT

public:
    explicit GeneratorController(Acquisition *acquisition, QObject *parent = nullptr);

    void load(QSettings &store);
    void save(QSettings &store) const;

    const processing::GeneratorSettings &settings() const { return settings_; }
    const processing::ArbitraryWave &arbitrary() const { return arbitrary_; }
    // Whether a device with a generator is connected.
    bool available() const { return available_; }
    // Why the settings are not sent, or empty.
    const QString &error() const { return error_; }
    // The frequency the sweep is at, while it runs.
    std::optional<double> sweepFrequency() const;

    void edit(const std::function<void(processing::GeneratorSettings &)> &change);
    // Selects the arbitrary mode with one period of wave, repeated at frequency.
    void setArbitrary(processing::ArbitraryWave wave, double frequency);
    // Fires one burst; only in the burst mode with the output on.
    void triggerBurst();

signals:
    void changed();

private:
    void onGeneratorReady(bool available, float calibration);
    void apply();
    void sweepStep();
    bool sweeping() const;
    void send(h6xx4::dds::Packets packets);

    Acquisition *acquisition_;
    processing::GeneratorSettings settings_;
    processing::ArbitraryWave arbitrary_;
    bool arbitraryChanged_ = false;
    bool available_ = false;
    float calibration_ = 1.0f;
    // What the device was last set to, frequency included; empty when unknown.
    std::optional<processing::GeneratorSettings> applied_;
    QString error_;
    QTimer sweepTimer_;
    std::vector<double> sweepFrequencies_;
    size_t sweepIndex_ = 0;
    std::mt19937 rng_;
};
