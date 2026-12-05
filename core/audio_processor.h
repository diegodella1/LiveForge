#pragma once
#include <QVariantMap>
#include <gst/gst.h>

namespace AudioProcessing {
// Stereo-linked processing at the engine's fixed 48 kHz rate. Values are dB,
// milliseconds, Hz and Q; defaults leave the signal untouched.
QVariantMap defaults();
bool validate(const QVariantMap &values);
bool registerElement();
void configure(GstElement *element, const QVariantMap &values);
QVariantMap reduction(GstElement *element);
}
