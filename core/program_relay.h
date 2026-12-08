#pragma once

#include "media_caps.h"
#include "loudness_meter.h"

#include <array>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>

// Shares Program video per profile and routes audio to each destination on the Program clock.
// Studio owns encoder lifetime on its control thread. Streaming callbacks acquire the relay mutex.
class ProgramRelay {
public:
    explicit ProgramRelay(int fps) : fps_(fps) {}

    // Counts are scoped to one output route and its Program clock origin.
    // A successful appsrc push does not guarantee that a leaky queue will retain the buffer.
    struct VideoCounts {
        std::atomic<quint64> rawAtTap{0};
        std::atomic<quint64> acceptedByEncoderInput{0};
        std::atomic<quint64> encodedAtTap{0};
        std::atomic<quint64> acceptedByOutputInput{0};
    };

    void attach(GstElement *program);
    void attachVideoRoute(int slot, GstAppSink *sink);
    bool start(int slot, GstElement *destination, GstClockTime origin, int audioBus, int profile,
               bool receiverReady, GstClockTime audioDelay, bool sharedAac, bool paceAudioWithVideo,
               std::shared_ptr<VideoCounts> counts = {}, int routedVideo = -1);
    void setReceiverReady(int slot, bool ready);
    void stop(int slot, bool drain);
    enum class RawDestination { DeckLink, VirtualCamera, Ndi, Count };
    void startRaw(RawDestination destination, GstAppSrc *video, GstAppSrc *audio,
                  GstClockTime origin, GstClockTime audioDelay, int audioBus = 0, int routedVideo = -1);
    void stopRaw(RawDestination destination);
    void startRecordingAudio(int slot, GstElement *destination, GstClockTime origin, int videoRoute,
                             int audioBuses, GstClockTime programDelay);
    void stopRecordingAudio(int slot, bool drain);
    void poll();
    QVariantMap loudness() const { return loudness_.values(); }
    void resetLoudness() { loudness_.reset(); }

private:
    struct Route {
        GstAppSrc *video = nullptr;
        GstAppSrc *audio = nullptr;
        GstClockTime origin = 0;
        GstClockTime firstVideoPts = GST_CLOCK_TIME_NONE;
        int videoEncoder = -1;
        int audioBus = 0;
        bool receiverReady = true;
        GstClockTime audioDelay = 0;
        bool needsKeyframe = true;
        bool requestedKeyframe = false;
        std::deque<GstBuffer *> pendingAudio;
        guint64 videoQueueLimit = 0;
        guint64 audioQueueLimit = 0;
        std::shared_ptr<VideoCounts> videoCounts;
        bool sharedAac = false;
        bool audioCapsSet = false;
        bool paceAudioWithVideo = false;
        GstClockTime lastVideoPts = GST_CLOCK_TIME_NONE;
        bool droppedPendingAudio = false;
        int rawPicture = -1;
    };

    enum class Track { RawVideo, EncodedVideo, Audio, EncodedAudio };
    struct Encoder {
        GstElement *pipeline = nullptr;
        GstAppSrc *input = nullptr;
        ProgramRelay *relay = nullptr;
        GstClockTime startPts = GST_CLOCK_TIME_NONE;
        int index = -1;
        bool requestKeyframe = false;
        Track track = Track::EncodedVideo;
    };
    struct RecordingAudio {
        std::vector<Route> tracks;
        int videoRoute = -1;
    };

    bool prepareEncoder(int encoderIndex, int profile);
    bool prepareAudioEncoder(int bus);
    bool openEncoder(Encoder &encoder, const QString &graph, const QString &caps, int index, Track track);
    Encoder detachEncoder(Encoder &encoder);
    static void closeEncoder(Encoder encoder);
    void pollEncoderFailure(const Encoder &encoder);
    GstFlowReturn forward(GstAppSink *sink, Track track, int index = -1);
    void forwardEncoded(Route &route, GstBuffer *buffer, GstClockTime pts, GstClockTime dts);
    void forwardAudio(Route &route, GstBuffer *buffer, GstClockTime pts, GstClockTime dts);
    static void flushPendingAudio(Route &route, GstClockTime through);

    const int fps_;
    LoudnessMeter loudness_;
    std::mutex mutex_;
    std::array<Route, static_cast<std::size_t>(RawDestination::Count)> rawRoutes_{};
    std::array<Route, 2 + LiveForgeMedia::srtDestinationCount + LiveForgeMedia::rtmpDestinationCount> routes_{};
    std::array<RecordingAudio, LiveForgeMedia::recordingDestinationCount> recordingAudio_{};
    static constexpr int programEncoderCount = int(LiveForgeMedia::recordingProfiles.size());
    std::array<Encoder, programEncoderCount + LiveForgeMedia::routedPictureCount> encoders_{};
    std::array<Encoder, 1 + LiveForgeMedia::auxiliaryBusCount> audioEncoders_{};
};
