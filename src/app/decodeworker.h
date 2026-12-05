// SPDX-License-Identifier: GPL-3.0-or-later
//
// Protocol decoding in its own thread, so that decoding a record does not
// slow down acquisition: the worker decodes the latest requested frame and
// drops the ones it had no time for. Decoding a frame again only for a
// change of its display (view offset) reuses the annotations.

#pragma once

#include "acquisition.h"

#include <decode/decoder.h>

#include <QMutex>
#include <QThread>
#include <QWaitCondition>

#include <memory>

struct Decoded {
    std::vector<std::string> rows;
    std::vector<decode::Annotation> annotations;
    std::string error;
    // Screen x in divisions of sample 0 and per sample; time 0 at sample
    // triggerIndex.
    double x0 = 0;
    double dx = 0;
    double sampleRate = 0;
    double triggerIndex = 0;
};

class DecodeWorker : public QThread {
    Q_OBJECT

public:
    explicit DecodeWorker(QObject *parent = nullptr);
    ~DecodeWorker() override;

    // Decodes a with its settings' decode settings, after the request
    // before it unless that one has not started yet.
    void request(std::shared_ptr<const Acquired> a);
    // The latest result, or nullptr when none arrived since the last call.
    std::shared_ptr<const Decoded> takeResult();

signals:
    void decoded();

protected:
    void run() override;

private:
    // What the annotations depend on: the samples, their volts and the
    // decode settings.
    struct Key {
        std::array<std::vector<uint8_t>, h6xx4::CHANNELS> codes;
        std::array<uint8_t, h6xx4::CHANNELS> vdiv{};
        std::array<uint8_t, h6xx4::CHANNELS> level{};
        std::array<double, h6xx4::CHANNELS> probe{};
        double sampleRate = 0;
        processing::DecodeSettings decode;
        bool operator==(const Key &o) const;
    };
    static Key keyOf(const Acquired &a);
    std::shared_ptr<Decoded> decodeFrame(const Acquired &a);

    QMutex lock_;
    QWaitCondition wake_;
    std::shared_ptr<const Acquired> pending_;
    std::shared_ptr<const Decoded> result_;
    bool stop_ = false;
    // In the worker thread only.
    bool cached_ = false;
    Key cacheKey_;
    std::shared_ptr<const Decoded> cache_;
};
