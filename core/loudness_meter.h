#pragma once

#include <QVariantMap>
#include <memory>
#include <mutex>

class LoudnessMeter {
public:
    LoudnessMeter();
    ~LoudnessMeter();
    void reset();
    void add(const float *samples, size_t frames);
    QVariantMap values() const;

private:
    mutable std::mutex mutex_;
    struct State;
    std::unique_ptr<State> state_;
    size_t frames_ = 0;
};
