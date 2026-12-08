#include <lv2/core/lv2.h>
#include <stdlib.h>

typedef struct {
    float *ports[5];
} Gain;

static LV2_Handle instantiate(const LV2_Descriptor *descriptor, double rate, const char *path,
                             const LV2_Feature *const *features)
{
    (void)descriptor;
    (void)rate;
    (void)path;
    (void)features;
    return calloc(1, sizeof(Gain));
}

static void connect(LV2_Handle handle, uint32_t port, void *buffer)
{
    ((Gain *)handle)->ports[port] = buffer;
}

static void run(LV2_Handle handle, uint32_t frames)
{
    Gain *gain = handle;
    for (uint32_t i = 0; i < frames; ++i) {
        gain->ports[2][i] = gain->ports[0][i] * *gain->ports[4];
        gain->ports[3][i] = gain->ports[1][i] * *gain->ports[4] * 0.5f;
    }
}

LV2_SYMBOL_EXPORT
const LV2_Descriptor *lv2_descriptor(uint32_t index)
{
    static const LV2_Descriptor descriptor = {
        "urn:liveforge:test:stereo-gain", instantiate, connect, NULL, run, NULL, free, NULL
    };
    return index == 0 ? &descriptor : NULL;
}
