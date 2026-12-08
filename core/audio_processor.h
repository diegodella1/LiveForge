#pragma once
#include <QVariantMap>
#include <gst/gst.h>
#include <memory>

#if defined(Q_OS_LINUX)
namespace PluginAudio { class Transport; }
#endif

namespace AudioProcessing {
// Bit order is L→L, R→L, L→R, R→R.
inline constexpr int identityMatrix = 9;
inline constexpr int matrixMask = 15;
// Stereo-linked processing at the engine's fixed 48 kHz rate. Values are dB,
// milliseconds, Hz and Q; defaults leave the signal untouched.
QVariantMap defaults();
bool validate(const QVariantMap &values);
bool registerElement();
void configure(GstElement *element, const QVariantMap &values);
void setChannelMatrix(GstElement *element, int matrix);
#if defined(Q_OS_LINUX)
void setPlugin(GstElement *element, std::shared_ptr<PluginAudio::Transport> transport);
#endif
QVariantMap reduction(GstElement *element);
}
