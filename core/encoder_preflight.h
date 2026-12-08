#pragma once

#include "media_caps.h"
#include <QVariantMap>
#include <atomic>

namespace LiveForgeMedia {
inline constexpr int encoderPreflightLimit = recordingDestinationCount + srtDestinationCount + 1;
QVariantMap measureH264Encoding(int fps, int profile, int encoders,
                                const std::atomic_bool *cancelled = nullptr);
}
