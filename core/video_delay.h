#pragma once

#include <gst/gst.h>

namespace VideoDelay {
constexpr int maximumMilliseconds(bool alpha) { return alpha ? 180 : 400; }
bool registerElement();
void resetHistory(GstElement *element);
}
