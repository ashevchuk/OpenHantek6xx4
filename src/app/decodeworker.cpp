// SPDX-License-Identifier: GPL-3.0-or-later

#include "decodeworker.h"

#include "processing/logic.h"

#include <QMutexLocker>

#include <cmath>

namespace {

// Hysteresis of the logic threshold, in codes of the channel: above the
// noise of one or two codes.
constexpr double HYSTERESIS_CODES = 3;

} // namespace

bool DecodeWorker::Key::operator==(const Key &o) const
{
    return codes == o.codes && vdiv == o.vdiv && level == o.level && probe == o.probe && sampleRate == o.sampleRate
           && decode == o.decode;
}

DecodeWorker::DecodeWorker(QObject *parent) : QThread(parent) {}

DecodeWorker::~DecodeWorker()
{
    {
        QMutexLocker lock(&lock_);
        stop_ = true;
        wake_.wakeAll();
    }
    wait();
}

void DecodeWorker::request(std::shared_ptr<const Acquired> a)
{
    QMutexLocker lock(&lock_);
    pending_ = std::move(a);
    wake_.wakeAll();
}

std::shared_ptr<const Decoded> DecodeWorker::takeResult()
{
    QMutexLocker lock(&lock_);
    return std::exchange(result_, nullptr);
}

void DecodeWorker::run()
{
    while (true) {
        std::shared_ptr<const Acquired> a;
        {
            QMutexLocker lock(&lock_);
            while (!stop_ && !pending_)
                wake_.wait(&lock_);
            if (stop_)
                return;
            a = std::exchange(pending_, nullptr);
        }
        auto d = decodeFrame(*a);
        {
            QMutexLocker lock(&lock_);
            result_ = std::move(d);
        }
        emit decoded();
    }
}

DecodeWorker::Key DecodeWorker::keyOf(const Acquired &a)
{
    Key k;
    k.codes = a.frame.codes;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        k.vdiv[ch] = a.frame.settings.vdiv[ch];
        k.level[ch] = a.frame.settings.level[ch];
        k.probe[ch] = a.settings.signed_probe(ch);
    }
    k.sampleRate = a.frame.sample_rate;
    k.decode = a.settings.decode;
    return k;
}

std::shared_ptr<Decoded> DecodeWorker::decodeFrame(const Acquired &a)
{
    auto d = std::make_shared<Decoded>();
    const auto &frame = a.frame;
    const auto &settings = a.settings;
    d->sampleRate = frame.sample_rate;
    d->triggerIndex =
        double(processing::trigger_index(frame.settings.depth, frame.settings.trigger_position, frame.sample_rate));
    long n = 0;
    for (const auto &codes : frame.codes)
        n = std::max(n, long(codes.size()));
    d->x0 = processing::recordExtent(n, frame.settings.depth, frame.settings.trigger_position, frame.sample_rate,
                                     a.window)
                .first
            - a.window.offset_divs;
    d->dx = a.window.samples_per_div > 0 ? 1.0 / a.window.samples_per_div : 0;

    Key key = keyOf(a);
    if (cached_ && key == cacheKey_) {
        d->rows = cache_->rows;
        d->annotations = cache_->annotations;
        d->error = cache_->error;
        return d;
    }
    const auto &dec = settings.decode;
    const decode::Protocol *protocol = decode::findProtocol(dec.protocol);
    auto finish = [&] {
        cached_ = true;
        cacheKey_ = std::move(key);
        cache_ = d;
        return d;
    };
    if (!protocol) {
        d->error = decode::initError().empty() ? "unknown protocol " + dec.protocol : decode::initError();
        return finish();
    }
    d->rows = protocol->rows;
    if (settings.roll()) {
        d->error = "no decoding in roll mode";
        return finish();
    }
    std::vector<std::vector<uint8_t>> lines;
    std::map<std::string, int> bits;
    for (const auto &c : protocol->channels) {
        auto it = dec.channels.find(c.id);
        if (it == dec.channels.end() || frame.codes[it->second].empty()) {
            if (!c.optional) {
                d->error = "set the channel " + c.name + (it == dec.channels.end() ? "" : " (that channel is off)");
                return finish();
            }
            continue;
        }
        const int ch = it->second;
        const double lsb = h6xx4::volts_per_code(frame.settings.vdiv[ch], float(settings.channels[ch].probe));
        bits[c.id] = int(lines.size());
        lines.push_back(processing::toLogic(processing::volts(frame, ch, settings.signed_probe(ch)),
                                            dec.threshold[ch], HYSTERESIS_CODES * std::fabs(lsb)));
    }
    if (lines.empty()) {
        d->error = "set a channel to decode";
        return finish();
    }
    auto result = decode::run(dec.protocol, bits, dec.options, processing::packLogic(lines), frame.sample_rate);
    d->annotations = std::move(result.annotations);
    d->error = result.error;
    return finish();
}
