#pragma once

#include <QColor>
#include <QMargins>
#include <QVariantMap>
#include <gst/gst.h>

struct CanvasFinish {
    double radius = 0;
    double border = 0;
    QColor color{Qt::white};
    double shadowOpacity = 0;
    double shadowX = 3;
    double shadowY = 3;

    static CanvasFinish fromLayer(const QVariantMap &layer);
    static bool anyEnabled(const QVariantMap &canvases);
    bool valid() const;
    bool enabled() const;
    QMargins shadowMargins(int width, int height) const;
    void apply(GstElement *picture, const QMargins &margins = {}) const;
};
