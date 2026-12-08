#include "video_delay.h"

#include <atomic>
#include <deque>
#include <mutex>

namespace {
constexpr gsize sourceLimit = 96 * 1024 * 1024;
constexpr gsize studioLimit = 256 * 1024 * 1024;
std::atomic<gsize> studioBytes = 0;

class History {
public:
    ~History() { clear(); }

    void configure(int milliseconds)
    {
        std::lock_guard lock(mutex_);
        if (milliseconds == delayMs_)
            return;
        clear();
        delayMs_ = milliseconds;
        ready_ = false;
        memoryLimited_ = false;
    }

    void reset()
    {
        std::lock_guard lock(mutex_);
        loseHistory();
        memoryLimited_ = false;
    }

    void read(int &milliseconds, bool &ready, guint64 &losses, bool &memoryLimited)
    {
        std::lock_guard lock(mutex_);
        milliseconds = delayMs_;
        ready = ready_;
        losses = losses_;
        memoryLimited = memoryLimited_;
    }

    // Owns incoming and returns an owned, retimestamped frame when history is ready.
    GstBuffer *push(GstBuffer *incoming)
    {
        std::lock_guard lock(mutex_);
        if (delayMs_ == 0)
            return incoming;
        const auto pts = GST_BUFFER_PTS(incoming);
        if (!GST_CLOCK_TIME_IS_VALID(pts)) {
            loseHistory();
            gst_buffer_unref(incoming);
            return nullptr;
        }
        if (GST_BUFFER_FLAG_IS_SET(incoming, GST_BUFFER_FLAG_DISCONT)
            || (GST_CLOCK_TIME_IS_VALID(lastPts_) && (pts <= lastPts_ || pts - lastPts_ > 100 * GST_MSECOND)))
            loseHistory();
        lastPts_ = pts;
        const auto delay = GstClockTime(delayMs_) * GST_MSECOND;
        GstBuffer *delayed = nullptr;
        if (pts >= delay) {
            const auto target = pts - delay;
            while (frames_.size() > 1 && GST_BUFFER_PTS(frames_[1]) <= target)
                gst_buffer_unref(pop());
            if (!frames_.empty() && GST_BUFFER_PTS(frames_.front()) <= target)
                delayed = pop();
        }

        // Copying the pixels avoids pinning the upstream element's buffer pool.
        const auto bytes = gst_buffer_get_size(incoming);
        memoryLimited_ = !reserve(bytes);
        if (!memoryLimited_) {
            if (auto *copy = gst_buffer_copy_deep(incoming)) {
                frames_.push_back(copy);
            } else {
                memoryLimited_ = true;
                bytes_ -= bytes;
                studioBytes.fetch_sub(bytes, std::memory_order_relaxed);
                loseHistory();
            }
        } else {
            loseHistory();
        }
        if (delayed) {
            const bool firstAfterFill = !ready_;
            ready_ = !frames_.empty();
            GST_BUFFER_PTS(delayed) = pts;
            GST_BUFFER_DTS(delayed) = GST_CLOCK_TIME_NONE;
            GST_BUFFER_DURATION(delayed) = GST_BUFFER_DURATION(incoming);
            GST_BUFFER_OFFSET(delayed) = GST_BUFFER_OFFSET(incoming);
            GST_BUFFER_OFFSET_END(delayed) = GST_BUFFER_OFFSET_END(incoming);
            GST_BUFFER_FLAG_UNSET(delayed, GST_BUFFER_FLAG_DISCONT);
            if (firstAfterFill)
                GST_BUFFER_FLAG_SET(delayed, GST_BUFFER_FLAG_DISCONT);
        }
        gst_buffer_unref(incoming);
        return delayed;
    }

private:
    bool reserve(gsize bytes)
    {
        auto total = studioBytes.load(std::memory_order_relaxed);
        if (bytes == 0 || bytes > sourceLimit - bytes_)
            return false;
        while (bytes <= studioLimit - total) {
            if (studioBytes.compare_exchange_weak(total, total + bytes, std::memory_order_relaxed)) {
                bytes_ += bytes;
                return true;
            }
        }
        return false;
    }

    GstBuffer *pop()
    {
        auto *buffer = frames_.front();
        frames_.pop_front();
        const auto size = gst_buffer_get_size(buffer);
        bytes_ -= size;
        studioBytes.fetch_sub(size, std::memory_order_relaxed);
        return buffer;
    }

    void clear()
    {
        while (!frames_.empty())
            gst_buffer_unref(pop());
        lastPts_ = GST_CLOCK_TIME_NONE;
    }

    void loseHistory()
    {
        if (!frames_.empty() || ready_)
            ++losses_;
        clear();
        ready_ = false;
    }

    std::mutex mutex_;
    std::deque<GstBuffer *> frames_;
    gsize bytes_ = 0;
    GstClockTime lastPts_ = GST_CLOCK_TIME_NONE;
    guint64 losses_ = 0;
    int delayMs_ = 0;
    bool ready_ = false;
    bool memoryLimited_ = false;
};
}

struct LfVideoDelay {
    GstElement parent;
    GstPad *source;
    History *history;
};

struct LfVideoDelayClass { GstElementClass parent; };

G_DEFINE_TYPE(LfVideoDelay, lf_video_delay, GST_TYPE_ELEMENT)

namespace {
enum Property { Delay = 1, Ready, HistoryLosses, MemoryLimited };
static GstStaticPadTemplate sinkTemplate = GST_STATIC_PAD_TEMPLATE("sink", GST_PAD_SINK, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-raw"));
static GstStaticPadTemplate sourceTemplate = GST_STATIC_PAD_TEMPLATE("src", GST_PAD_SRC, GST_PAD_ALWAYS,
    GST_STATIC_CAPS("video/x-raw"));
}

static void lf_video_delay_class_init(LfVideoDelayClass *type)
{
    auto *object = G_OBJECT_CLASS(type);
    object->finalize = +[](GObject *self) {
        delete reinterpret_cast<LfVideoDelay *>(self)->history;
        G_OBJECT_CLASS(lf_video_delay_parent_class)->finalize(self);
    };
    object->set_property = +[](GObject *self, guint property, const GValue *value, GParamSpec *spec) {
        if (property == Delay)
            reinterpret_cast<LfVideoDelay *>(self)->history->configure(g_value_get_int(value));
        else
            G_OBJECT_WARN_INVALID_PROPERTY_ID(self, property, spec);
    };
    object->get_property = +[](GObject *self, guint property, GValue *value, GParamSpec *spec) {
        int milliseconds;
        bool ready;
        guint64 losses;
        bool memoryLimited;
        reinterpret_cast<LfVideoDelay *>(self)->history->read(milliseconds, ready, losses, memoryLimited);
        switch (property) {
        case Delay: g_value_set_int(value, milliseconds); break;
        case Ready: g_value_set_boolean(value, ready); break;
        case HistoryLosses: g_value_set_uint64(value, losses); break;
        case MemoryLimited: g_value_set_boolean(value, memoryLimited); break;
        default: G_OBJECT_WARN_INVALID_PROPERTY_ID(self, property, spec); break;
        }
    };
    g_object_class_install_property(object, Delay,
        g_param_spec_int("delay-ms", "Delay", "Picture delay in milliseconds", 0, VideoDelay::maximumMilliseconds(false), 0, G_PARAM_READWRITE));
    g_object_class_install_property(object, Ready,
        g_param_spec_boolean("ready", "Ready", "The delayed frame stream is available", FALSE, G_PARAM_READABLE));
    g_object_class_install_property(object, HistoryLosses,
        g_param_spec_uint64("history-losses", "History losses", "Unexpected losses of buffered history", 0, G_MAXUINT64, 0, G_PARAM_READABLE));
    g_object_class_install_property(object, MemoryLimited,
        g_param_spec_boolean("memory-limited", "Memory limited", "The latest frame could not fit in the delay budget", FALSE, G_PARAM_READABLE));
    auto *element = GST_ELEMENT_CLASS(type);
    gst_element_class_set_static_metadata(element, "LiveForge video delay", "Filter/Video", "Delays raw pictures in bounded memory", "LiveForge");
    gst_element_class_add_static_pad_template(element, &sinkTemplate);
    gst_element_class_add_static_pad_template(element, &sourceTemplate);
}

static void lf_video_delay_init(LfVideoDelay *self)
{
    self->history = new History;
    self->source = gst_pad_new_from_static_template(&sourceTemplate, "src");
    auto *sink = gst_pad_new_from_static_template(&sinkTemplate, "sink");
    GST_PAD_SET_PROXY_CAPS(self->source);
    GST_PAD_SET_PROXY_CAPS(sink);
    GST_PAD_SET_PROXY_ALLOCATION(sink);
    GST_PAD_SET_PROXY_SCHEDULING(self->source);
    gst_pad_set_chain_function(sink, +[](GstPad *, GstObject *parent, GstBuffer *incoming) {
        auto *delay = reinterpret_cast<LfVideoDelay *>(parent);
        if (auto *result = delay->history->push(incoming))
            return gst_pad_push(delay->source, result);
        return GST_FLOW_OK;
    });
    gst_pad_set_event_function(sink, +[](GstPad *, GstObject *parent, GstEvent *event) -> gboolean {
        auto *delay = reinterpret_cast<LfVideoDelay *>(parent);
        switch (GST_EVENT_TYPE(event)) {
        case GST_EVENT_FLUSH_START:
        case GST_EVENT_SEGMENT:
        case GST_EVENT_CAPS:
        case GST_EVENT_EOS:
            delay->history->reset();
            break;
        default: break;
        }
        return gst_pad_push_event(delay->source, event);
    });
    gst_element_add_pad(GST_ELEMENT(self), self->source);
    gst_element_add_pad(GST_ELEMENT(self), sink);
}

bool VideoDelay::registerElement()
{
    return gst_element_register(nullptr, "lfvideodelay", GST_RANK_NONE, lf_video_delay_get_type());
}

void VideoDelay::resetHistory(GstElement *element)
{
    reinterpret_cast<LfVideoDelay *>(element)->history->reset();
}
