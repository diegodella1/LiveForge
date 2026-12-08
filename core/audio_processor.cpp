#include "audio_processor.h"
#if defined(Q_OS_LINUX)
#include "audio_plugin.h"
#endif
#include <gst/audio/gstaudiofilter.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>

namespace {
constexpr double rate = 48000;
constexpr double pi = 3.14159265358979323846;
double amplitude(double db) { return std::pow(10.0, db / 20.0); }
double decibels(double gain) { return 20 * std::log10(std::max(gain, 1e-9)); }
double coefficient(double ms) { return std::exp(-1.0 / (ms * rate / 1000)); }
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<double, 2> z1{}, z2{};
    void design(double hz, double gain, double q) {
        // Peaking EQ, RBJ/W3C Audio EQ Cookbook: https://www.w3.org/TR/audio-eq-cookbook/
        const double a = std::pow(10.0, gain / 40), w = 2 * pi * hz / rate;
        const double alpha = std::sin(w) / (2 * q), divisor = 1 + alpha / a;
        b0 = (1 + alpha * a) / divisor; b1 = -2 * std::cos(w) / divisor;
        b2 = (1 - alpha * a) / divisor; a1 = b1; a2 = (1 - alpha / a) / divisor;
        z1 = {}; z2 = {};
    }
    double process(double x, int channel) {
        const double y = b0 * x + z1[channel];
        z1[channel] = b1 * x - a1 * y + z2[channel];
        z2[channel] = b2 * x - a2 * y;
        // Avoid denormal slowdowns after long silence.
        if (std::abs(z1[channel]) < 1e-25) z1[channel] = 0;
        if (std::abs(z2[channel]) < 1e-25) z2[channel] = 0;
        return y;
    }
};
struct Processor {
    std::mutex mutex;
    QVariantMap settings = AudioProcessing::defaults();
    std::array<Biquad, 3> eq;
    bool bypass = true, eqOn = false, compOn = false, gateOn = false, limitOn = false;
    double threshold = -18, ratio = 4, makeup = 1, attack = coefficient(10), release = coefficient(150);
    double gateThreshold = amplitude(-50), gateAttack = coefficient(2), gateRelease = coefficient(100);
    double ceiling = amplitude(-1), limitRelease = coefficient(80);
    double envelope = 0, compression = 1, gateGain = 1, limitGain = 1, wet = 0;
    int gateHold = 0;
    std::atomic<double> compMeter{0}, gateMeter{0}, limitMeter{0};
    void reset() {
        envelope = 0; compression = gateGain = limitGain = 1; gateHold = 0;
        for (auto &band : eq) { band.z1 = {}; band.z2 = {}; }
    }
    void configure(const QVariantMap &v) {
        std::lock_guard lock(mutex);
        if (v == settings) return;
        for (int i = 0; i < 3; ++i) {
            const QString p = QStringLiteral("eq%1").arg(i + 1);
            if (settings[p + "Hz"] != v[p + "Hz"] || settings[p + "Db"] != v[p + "Db"] || settings[p + "Q"] != v[p + "Q"])
                eq[i].design(v[p + "Hz"].toDouble(), v[p + "Db"].toDouble(), v[p + "Q"].toDouble());
        }
        bypass = v["bypass"].toBool(); eqOn = v["eqEnabled"].toBool(); compOn = v["compressorEnabled"].toBool();
        gateOn = v["gateEnabled"].toBool(); limitOn = v["limiterEnabled"].toBool();
        threshold = v["thresholdDb"].toDouble(); ratio = v["ratio"].toDouble(); makeup = amplitude(v["makeupDb"].toDouble());
        attack = coefficient(v["attackMs"].toDouble()); release = coefficient(v["releaseMs"].toDouble());
        gateThreshold = amplitude(v["gateThresholdDb"].toDouble());
        gateRelease = coefficient(v["gateReleaseMs"].toDouble());
        ceiling = amplitude(v["ceilingDb"].toDouble()); limitRelease = coefficient(v["limiterReleaseMs"].toDouble());
        settings = v;
    }
#if defined(Q_OS_LINUX)
    std::mutex pluginMutex;
    std::shared_ptr<PluginAudio::Transport> plugin;
#endif
    std::atomic<int> channelMatrix{AudioProcessing::identityMatrix};

    void process(float *data, size_t frames, bool discontinuity) {
        std::lock_guard lock(mutex);
        if (discontinuity) reset();
        const int matrix = channelMatrix.load(std::memory_order_relaxed);
        if (matrix != AudioProcessing::identityMatrix) {
            const auto mix = [](int route, float left, float right) {
                const float l = std::isfinite(left) ? left : 0.0f;
                const float r = std::isfinite(right) ? right : 0.0f;
                switch (route) {
                case 1: return l;
                case 2: return r;
                case 3: return 0.5f * l + 0.5f * r;
                default: return 0.0f;
                }
            };
            for (size_t frame = 0; frame < frames; ++frame) {
                const float left = data[2 * frame];
                const float right = data[2 * frame + 1];
                data[2 * frame] = mix(matrix & 3, left, right);
                data[2 * frame + 1] = mix(matrix >> 2, left, right);
            }
        }
        if (bypass && wet == 0) { compMeter = gateMeter = limitMeter = 0; return; }
        double compPeak = 0, gatePeak = 0, limitPeak = 0;
        for (size_t frame = 0; frame < frames; ++frame) {
            std::array<double, 2> dry{data[frame*2], data[frame*2+1]}, x = dry;
            for (auto &v : dry) if (!std::isfinite(v)) v = 0;
            x = dry;
            if (eqOn) for (auto &band : eq) for (int ch = 0; ch < 2; ++ch) x[ch] = band.process(x[ch], ch);
            const double peak = std::max(std::abs(x[0]), std::abs(x[1]));
            if (gateOn) {
                if (peak >= gateThreshold) gateHold = 2400; // 50 ms hold prevents chatter at zero crossings.
                else if (gateHold > 0) --gateHold;
                const double target = gateHold > 0 ? 1 : 0;
                const double c = target > gateGain ? gateAttack : gateRelease;
                gateGain = target + c * (gateGain - target);
            } else gateGain = 1;
            if (compOn) {
                // Peak envelope, stereo linked; attack/release in the detector.
                const double c = peak > envelope ? attack : release;
                envelope = peak + c * (envelope - peak);
                const double above = std::max(0.0, decibels(envelope) - threshold);
                compression = amplitude(-above * (1 - 1 / ratio));
            } else { compression = 1; envelope = 0; }
            const double gain = gateGain * compression * (compOn ? makeup : 1);
            for (auto &v : x) v *= gain;
            wet = std::clamp(wet + (bypass ? -1.0 : 1.0) / 240, 0.0, 1.0);
            for (int ch = 0; ch < 2; ++ch) x[ch] = dry[ch] + (x[ch] - dry[ch]) * wet;
            if (limitOn && !bypass) {
                const double p = std::max(std::abs(x[0]), std::abs(x[1]));
                const double target = p > ceiling ? ceiling / p : 1;
                limitGain = target < limitGain ? target : target + limitRelease * (limitGain - target);
            } else limitGain = 1;
            for (int ch = 0; ch < 2; ++ch) data[frame*2+ch] = float(x[ch] * limitGain);
            compPeak = std::max(compPeak, -decibels(compression) * wet);
            gatePeak = std::max(gatePeak, -decibels(gateGain) * wet);
            limitPeak = std::max(limitPeak, -decibels(limitGain));
        }
        compMeter.store(compPeak); gateMeter.store(gatePeak); limitMeter.store(limitPeak);
    }
};
}

typedef struct { GstAudioFilter parent; Processor *processor; } LiveForgeAudio;
typedef struct { GstAudioFilterClass parent; } LiveForgeAudioClass;
G_DEFINE_TYPE(LiveForgeAudio, live_forge_audio, GST_TYPE_AUDIO_FILTER)
static gboolean setup(GstAudioFilter *, const GstAudioInfo *info) {
    return GST_AUDIO_INFO_RATE(info) == 48000 && GST_AUDIO_INFO_CHANNELS(info) == 2
        && GST_AUDIO_INFO_FORMAT(info) == GST_AUDIO_FORMAT_F32LE;
}
static GstFlowReturn transform(GstBaseTransform *base, GstBuffer *buffer) {
    auto *self = reinterpret_cast<LiveForgeAudio *>(base);
    GstMapInfo map{};
    if (!gst_buffer_map(buffer, &map, GST_MAP_READWRITE)) return GST_FLOW_ERROR;
    auto *samples = reinterpret_cast<float *>(map.data);
    const auto frames = map.size / (2 * sizeof(float));
#if defined(Q_OS_LINUX)
    if (std::unique_lock lock(self->processor->pluginMutex, std::try_to_lock); lock && self->processor->plugin)
        self->processor->plugin->process(samples, frames);
#endif
    self->processor->process(samples, frames,
                             GST_BUFFER_FLAG_IS_SET(buffer, GST_BUFFER_FLAG_DISCONT));
    gst_buffer_unmap(buffer, &map);
    return GST_FLOW_OK;
}
static void finalize(GObject *object) {
    delete reinterpret_cast<LiveForgeAudio *>(object)->processor;
    G_OBJECT_CLASS(live_forge_audio_parent_class)->finalize(object);
}
static void live_forge_audio_class_init(LiveForgeAudioClass *klass) {
    G_OBJECT_CLASS(klass)->finalize = finalize;
    auto *audio = GST_AUDIO_FILTER_CLASS(klass);
    audio->setup = setup;
    auto *caps = gst_caps_from_string("audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
    gst_audio_filter_class_add_pad_templates(audio, caps); gst_caps_unref(caps);
    GST_BASE_TRANSFORM_CLASS(klass)->transform_ip = transform;
    gst_element_class_set_static_metadata(GST_ELEMENT_CLASS(klass), "LiveForge production audio", "Filter/Effect/Audio",
        "Three-band parametric EQ, stereo-linked gate/compressor and sample-peak limiter", "LiveForge contributors");
}
static void live_forge_audio_init(LiveForgeAudio *self) {
    self->processor = new Processor;
    gst_base_transform_set_in_place(GST_BASE_TRANSFORM(self), TRUE);
    gst_base_transform_set_gap_aware(GST_BASE_TRANSFORM(self), FALSE);
}
namespace AudioProcessing {
QVariantMap defaults() {
    return {{"bypass", true}, {"eqEnabled", false}, {"compressorEnabled", false}, {"gateEnabled", false}, {"limiterEnabled", false},
        {"eq1Hz", 100.0}, {"eq1Db", 0.0}, {"eq1Q", 1.0}, {"eq2Hz", 1000.0}, {"eq2Db", 0.0}, {"eq2Q", 1.0},
        {"eq3Hz", 8000.0}, {"eq3Db", 0.0}, {"eq3Q", 1.0}, {"thresholdDb", -18.0}, {"ratio", 4.0}, {"makeupDb", 0.0},
        {"attackMs", 10.0}, {"releaseMs", 150.0}, {"gateThresholdDb", -50.0}, {"gateReleaseMs", 100.0},
        {"ceilingDb", -1.0}, {"limiterReleaseMs", 80.0}};
}
bool validate(const QVariantMap &v) {
    const auto d = defaults();
    if (v.size() != d.size()) return false;
    for (auto i = d.cbegin(); i != d.cend(); ++i) {
        if (!v.contains(i.key())) return false;
        if (i.value().metaType().id() == QMetaType::Bool) {
            if (v[i.key()].metaType().id() != QMetaType::Bool) return false;
            continue;
        }
        const auto &field = v[i.key()];
        if (field.metaType().id() == QMetaType::Bool || field.metaType().id() == QMetaType::QString) return false;
        bool ok = false; const double n = field.toDouble(&ok);
        double low = -60, high = 0;
        if (i.key().endsWith("Hz")) { low = 20; high = 20000; }
        else if (i.key().endsWith("Q")) { low = .1; high = 10; }
        else if (i.key().startsWith("eq")) { low = -18; high = 18; }
        else if (i.key() == "ratio") { low = 1; high = 20; }
        else if (i.key() == "makeupDb") { low = 0; high = 24; }
        else if (i.key() == "attackMs") { low = .1; high = 200; }
        else if (i.key().endsWith("Ms")) { low = 10; high = 2000; }
        else if (i.key() == "gateThresholdDb") { low = -90; high = -6; }
        else if (i.key() == "ceilingDb") { low = -24; high = 0; }
        if (!ok || !std::isfinite(n) || n < low || n > high) return false;
    }
    return true;
}
bool registerElement() { return gst_element_register(nullptr, "lfaudioprocessor", GST_RANK_NONE, live_forge_audio_get_type()); }
void configure(GstElement *element, const QVariantMap &v) {
    if (element && G_TYPE_CHECK_INSTANCE_TYPE(element, live_forge_audio_get_type()) && validate(v))
        reinterpret_cast<LiveForgeAudio *>(element)->processor->configure(v);
}
void setChannelMatrix(GstElement *element, int matrix) {
    if (element && matrix >= 0 && matrix <= matrixMask
        && G_TYPE_CHECK_INSTANCE_TYPE(element, live_forge_audio_get_type()))
        reinterpret_cast<LiveForgeAudio *>(element)->processor->channelMatrix.store(matrix, std::memory_order_relaxed);
}
#if defined(Q_OS_LINUX)
void setPlugin(GstElement *element, std::shared_ptr<PluginAudio::Transport> transport)
{
    if (element && G_TYPE_CHECK_INSTANCE_TYPE(element, live_forge_audio_get_type())) {
        auto *processor = reinterpret_cast<LiveForgeAudio *>(element)->processor;
        std::lock_guard lock(processor->pluginMutex);
        processor->plugin = std::move(transport);
    }
}
#endif
QVariantMap reduction(GstElement *element) {
    if (!element || !G_TYPE_CHECK_INSTANCE_TYPE(element, live_forge_audio_get_type())) return {};
    const auto *p = reinterpret_cast<LiveForgeAudio *>(element)->processor;
    return {{"compressor", p->compMeter.load()}, {"gate", p->gateMeter.load()}, {"limiter", p->limitMeter.load()}};
}
}
