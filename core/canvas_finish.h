#pragma once

#include <QColor>
#include <QVariantMap>
#include <gst/gst.h>

struct CanvasFinish {
    double radius = 0;
    double border = 0;
    QColor color{Qt::white};

    static CanvasFinish fromLayer(const QVariantMap &layer);
    static bool anyEnabled(const QVariantMap &canvases);
    bool valid() const;
    bool enabled() const;
    void apply(GstElement *crop) const;
};
