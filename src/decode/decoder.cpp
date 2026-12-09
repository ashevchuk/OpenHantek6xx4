// SPDX-License-Identifier: GPL-3.0-or-later

#include "decoder.h"

#include "ascii.h"

#include <libsigrokdecode/libsigrokdecode.h>

#include <mutex>
#include <set>

namespace decode {

namespace {

struct Stack {
    const char *id;
    const char *name;
    std::vector<const char *> decoders; // bottom first
};

const Stack STACKS[] = {
    {"uart", "UART", {"uart"}},
    {"i2c", "I2C", {"i2c"}},
    {"spi", "SPI", {"spi"}},
    {"can", "CAN", {"can"}},
    {"onewire", "1-Wire", {"onewire_link", "onewire_network"}},
};

std::mutex lock; // libsigrokdecode and its Python interpreter are used by one thread at a time
bool started = false;
std::string startError;
std::vector<Protocol> loaded;

std::string variantText(GVariant *v)
{
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
        return g_variant_get_string(v, nullptr);
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64))
        return std::to_string(g_variant_get_int64(v));
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_DOUBLE)) {
        char buf[G_ASCII_DTOSTR_BUF_SIZE];
        return g_ascii_dtostr(buf, sizeof(buf), g_variant_get_double(v));
    }
    gchar *s = g_variant_print(v, FALSE);
    std::string text = s;
    g_free(s);
    return text;
}

// A value of the default's type from text; nullptr when it does not parse.
GVariant *variantFrom(GVariant *def, const std::string &text)
{
    if (g_variant_is_of_type(def, G_VARIANT_TYPE_STRING))
        return g_variant_new_string(text.c_str());
    char *end = nullptr;
    if (g_variant_is_of_type(def, G_VARIANT_TYPE_INT64)) {
        gint64 v = g_ascii_strtoll(text.c_str(), &end, 10);
        return end && *end == 0 && !text.empty() ? g_variant_new_int64(v) : nullptr;
    }
    if (g_variant_is_of_type(def, G_VARIANT_TYPE_DOUBLE)) {
        double v = g_ascii_strtod(text.c_str(), &end);
        return end && *end == 0 && !text.empty() ? g_variant_new_double(v) : nullptr;
    }
    return nullptr;
}

std::vector<Channel> channels(const srd_decoder *d)
{
    std::vector<Channel> out;
    for (auto *list : {d->channels, d->opt_channels})
        for (GSList *l = list; l; l = l->next) {
            auto *c = static_cast<srd_channel *>(l->data);
            out.push_back({c->id, c->name, c->desc, list == d->opt_channels});
        }
    return out;
}

// Row descriptions of a decoder; one row named after it when it has none.
std::vector<std::string> rows(const srd_decoder *d)
{
    std::vector<std::string> out;
    for (GSList *l = d->annotation_rows; l; l = l->next)
        out.push_back(static_cast<srd_decoder_annotation_row *>(l->data)->desc);
    if (out.empty())
        out.push_back(d->name);
    return out;
}

// The row of an annotation class within its decoder.
int rowOf(const srd_decoder *d, int annClass)
{
    int row = 0;
    for (GSList *l = d->annotation_rows; l; l = l->next, row++)
        for (GSList *c = static_cast<srd_decoder_annotation_row *>(l->data)->ann_classes; c; c = c->next)
            if (GPOINTER_TO_INT(c->data) == annClass)
                return row;
    return 0;
}

void start()
{
    if (started)
        return;
    started = true;
    if (srd_init(nullptr) != SRD_OK) {
        startError = "libsigrokdecode could not start (its Python decoders were not found)";
        return;
    }
    for (const auto &stack : STACKS) {
        Protocol p{stack.id, stack.name, {}, {}, {}};
        bool ok = true;
        for (const char *id : stack.decoders) {
            if (srd_decoder_load(id) != SRD_OK || !srd_decoder_get_by_id(id)) {
                ok = false;
                break;
            }
            const srd_decoder *d = srd_decoder_get_by_id(id);
            auto r = rows(d);
            p.rows.insert(p.rows.end(), r.begin(), r.end());
        }
        if (!ok)
            continue;
        const srd_decoder *bottom = srd_decoder_get_by_id(stack.decoders.front());
        p.channels = channels(bottom);
        for (GSList *l = bottom->options; l; l = l->next) {
            auto *o = static_cast<srd_decoder_option *>(l->data);
            Option option{o->id, o->desc, variantText(o->def), {}};
            for (GSList *v = o->values; v; v = v->next)
                option.values.push_back(variantText(static_cast<GVariant *>(v->data)));
            p.options.push_back(option);
        }
        loaded.push_back(p);
    }
    if (loaded.empty())
        startError = "no protocol decoder could be loaded";
}

// Annotation classes that carry one data byte each.
const std::set<std::string> DATA_CLASSES = {"rx-data", "tx-data", "miso-data", "mosi-data", "data-read", "data-write",
                                            "data"};

struct Collector {
    std::map<const srd_decoder *, int> rowOffset;
    std::vector<Annotation> *out;
    bool hexData; // data bytes are written in hex, so they can show their character
};

const char *className(const srd_decoder *d, int annClass)
{
    auto *names = static_cast<char **>(g_slist_nth_data(d->annotations, annClass));
    return names ? names[0] : "";
}

void annotation(srd_proto_data *pdata, void *data)
{
    auto *c = static_cast<Collector *>(data);
    auto *a = static_cast<srd_proto_data_annotation *>(pdata->data);
    const srd_decoder *d = pdata->pdo->di->decoder;
    Annotation ann;
    ann.start = pdata->start_sample;
    ann.end = pdata->end_sample;
    ann.row = c->rowOffset[d] + rowOf(d, a->ann_class);
    if (a->ann_text && a->ann_text[0]) {
        ann.text = a->ann_text[0];
        int last = 0;
        while (a->ann_text[last + 1])
            last++;
        ann.shortText = a->ann_text[last];
        if (c->hexData && DATA_CLASSES.count(className(d, a->ann_class))) {
            ann.text = withAscii(ann.text);
            ann.shortText = withAscii(ann.shortText);
        }
    }
    c->out->push_back(std::move(ann));
}

GHashTable *variantTable()
{
    return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, reinterpret_cast<GDestroyNotify>(g_variant_unref));
}

} // namespace

const std::vector<Protocol> &protocols()
{
    std::lock_guard<std::mutex> guard(lock);
    start();
    return loaded;
}

std::string initError()
{
    std::lock_guard<std::mutex> guard(lock);
    start();
    return startError;
}

const Protocol *findProtocol(const std::string &id)
{
    for (const auto &p : protocols())
        if (p.id == id)
            return &p;
    return nullptr;
}

Result run(const std::string &protocol, const std::map<std::string, int> &channelBits,
           const std::map<std::string, std::string> &options, const std::vector<uint8_t> &logic, double sampleRate)
{
    Result result;
    const Stack *stack = nullptr;
    for (const auto &s : STACKS)
        if (protocol == s.id)
            stack = &s;
    std::lock_guard<std::mutex> guard(lock);
    start();
    if (!startError.empty()) {
        result.error = startError;
        return result;
    }
    if (!stack || !srd_decoder_get_by_id(stack->decoders.front())) {
        result.error = "unknown protocol " + protocol;
        return result;
    }
    if (logic.empty() || !(sampleRate > 0)) {
        result.error = "no samples to decode";
        return result;
    }
    srd_session *session = nullptr;
    if (srd_session_new(&session) != SRD_OK) {
        result.error = "cannot start a decoder session";
        return result;
    }
    auto format = options.find("format");
    // UART writes its data as the user chose (hex, dec, ascii...); the others always in hex.
    const bool hexData = protocol != "uart" || format == options.end() || format->second == "hex";
    Collector collector{{}, &result.annotations, hexData};
    srd_decoder_inst *below = nullptr;
    int offset = 0;
    for (const char *id : stack->decoders) {
        const srd_decoder *d = srd_decoder_get_by_id(id);
        GHashTable *opts = variantTable();
        if (!below) // the options are those of the bottom decoder
            for (GSList *l = d->options; l; l = l->next) {
                auto *o = static_cast<srd_decoder_option *>(l->data);
                auto it = options.find(o->id);
                if (it == options.end())
                    continue;
                GVariant *v = variantFrom(o->def, it->second);
                if (!v) {
                    result.error = std::string("invalid value \"") + it->second + "\" for " + o->desc;
                    break;
                }
                g_hash_table_insert(opts, g_strdup(o->id), g_variant_ref_sink(v));
            }
        srd_decoder_inst *di = result.error.empty() ? srd_inst_new(session, id, opts) : nullptr;
        g_hash_table_destroy(opts);
        if (!di) {
            if (result.error.empty())
                result.error = std::string("cannot start the decoder ") + id;
            break;
        }
        if (below && srd_inst_stack(session, below, di) != SRD_OK) {
            result.error = std::string("cannot stack the decoder ") + id;
            break;
        }
        if (!below) {
            GHashTable *chans = variantTable();
            for (const auto &[name, bit] : channelBits)
                g_hash_table_insert(chans, g_strdup(name.c_str()), g_variant_ref_sink(g_variant_new_int32(bit)));
            int r = srd_inst_channel_set_all(di, chans);
            g_hash_table_destroy(chans);
            if (r != SRD_OK) {
                result.error = "the decoder's channels could not be set";
                break;
            }
        }
        collector.rowOffset[d] = offset;
        offset += int(rows(d).size());
        below = di;
    }
    if (result.error.empty()) {
        srd_session_metadata_set(session, SRD_CONF_SAMPLERATE, g_variant_new_uint64(uint64_t(sampleRate + 0.5)));
        srd_pd_output_callback_add(session, SRD_OUTPUT_ANN, annotation, &collector);
        if (srd_session_start(session) != SRD_OK)
            result.error = "the decoder did not start (missing channels?)";
        else if (srd_session_send(session, 0, logic.size(), logic.data(), logic.size(), 1) != SRD_OK)
            result.error = "the decoder failed on these samples";
    }
    srd_session_destroy(session);
    return result;
}

} // namespace decode
