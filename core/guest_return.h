#pragma once

#include <QElapsedTimer>
#include <QMap>
#include <QString>
#include <gst/gst.h>

class GuestReturn {
public:
    enum class State { Idle, Starting, Sending, Error };

    GuestReturn() = default;
    ~GuestReturn();
    Q_DISABLE_COPY_MOVE(GuestReturn)
    bool start(GstDevice *device, const QString &probePath = {});
    void stop(State state = State::Idle);
    void updateSources(const QMap<int, GstElement *> &sources);
    bool poll();
    State state() const { return state_; }
    bool active() const { return pipeline_ != nullptr; }

private:
    struct Input {
        GstElement *source = nullptr;
        GstElement *converter = nullptr;
        GstPad *mixerPad = nullptr;
        GstPad *tap = nullptr;
        gulong probe = 0;
    };

    bool addInput(int slot, GstPad *tap);
    void removeInput(Input &input);

    GstElement *pipeline_ = nullptr;
    GstElement *mixer_ = nullptr;
    QMap<int, Input> inputs_;
    QElapsedTimer opening_;
    State state_ = State::Idle;
};
