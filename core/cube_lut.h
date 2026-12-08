#pragma once
#include <QString>
#include <array>
#include <memory>
#include <vector>
#include <gst/gst.h>

namespace ColorLut {
struct Cube {
    struct Component {
        int offset = 0;
        float fraction = 0;
    };
    int size = 0;
    std::array<float, 3> minimum{0,0,0}, maximum{1,1,1};
    std::vector<std::array<float, 3>> values;
    std::array<std::array<Component, 256>, 3> components;
    std::array<float, 3> sample(float r, float g, float b) const;
    std::array<guint8, 3> sampleBytes(guint8 r, guint8 g, guint8 b) const;
};
std::shared_ptr<const Cube> load(const QString &path, QString &error);
bool registerElement();
void configure(GstElement *element, std::shared_ptr<const Cube> cube);
}
