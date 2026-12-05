#include "loudness_meter.h"
#include <ebur128.h>

#include <algorithm>
#include <cmath>

namespace {
constexpr unsigned long sampleRate = 48000;
constexpr unsigned int channels = 2;
}

struct LoudnessMeter::State {
    ebur128_state *meter = ebur128_init(channels, sampleRate, EBUR128_MODE_I | EBUR128_MODE_S
                                      | EBUR128_MODE_TRUE_PEAK | EBUR128_MODE_HISTOGRAM);
    ~State() { if (meter) ebur128_destroy(&meter); }
};

LoudnessMeter::LoudnessMeter()
{
    reset();
}

LoudnessMeter::~LoudnessMeter() = default;

void LoudnessMeter::reset()
{
    std::lock_guard lock(mutex_);
    state_ = std::make_unique<State>();
    frames_ = 0;
}

void LoudnessMeter::add(const float *samples, size_t frames)
{
    std::lock_guard lock(mutex_);
    if (state_->meter && ebur128_add_frames_float(state_->meter, samples, frames) == EBUR128_SUCCESS)
        frames_ += frames;
}

QVariantMap LoudnessMeter::values() const
{
    std::lock_guard lock(mutex_);
    QVariantMap result;
    if (!state_->meter)
        return result;

    double value = 0.0;
    if (frames_ >= sampleRate * 4 / 10
        && ebur128_loudness_global(state_->meter, &value) == EBUR128_SUCCESS && std::isfinite(value))
        result.insert("integrated", value);
    if (frames_ >= sampleRate * 3
        && ebur128_loudness_shortterm(state_->meter, &value) == EBUR128_SUCCESS && std::isfinite(value))
        result.insert("shortTerm", value);
    double left = 0.0;
    double right = 0.0;
    if (ebur128_true_peak(state_->meter, 0, &left) == EBUR128_SUCCESS
        && ebur128_true_peak(state_->meter, 1, &right) == EBUR128_SUCCESS) {
        const double peak = std::max(left, right);
        if (peak > 0.0 && std::isfinite(peak))
            result.insert("truePeak", 20.0 * std::log10(peak));
    }
    return result;
}
