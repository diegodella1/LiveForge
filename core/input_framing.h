#pragma once
#include <gst/gst.h>

namespace InputFraming {
bool registerElement();
void setCrop(GstElement *element, int left, int top, int width, int height);
}
