#include "stinger.h"
#include <QElapsedTimer>
#include <QThread>
#include <QUrl>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <algorithm>
#include <cstring>

std::shared_ptr<const StingerAsset> decodeStinger(const QString &path, const std::shared_ptr<std::atomic_bool> &cancel) {
    auto result=std::make_shared<StingerAsset>();
    GError *error=nullptr;
    auto *pipeline=gst_parse_launch(
        "uridecodebin name=decoder force-sw-decoders=true "
        "decoder. ! queue name=video_queue ! videoconvert ! videorate ! video/x-raw,format=BGRA,framerate=30/1 "
        "! appsink name=video sync=false async=false max-buffers=3 "
        "decoder. ! queue name=audio_queue ! audioconvert ! audioresample ! audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved "
        "! appsink name=audio sync=false async=false max-buffers=8",&error);
    if(!pipeline || error) {
        result->error=error?QString::fromUtf8(error->message):QStringLiteral("Cannot create the stinger decoder.");
        if(error) g_error_free(error); if(pipeline) gst_object_unref(pipeline); return result;
    }
    auto *decoder=gst_bin_get_by_name(GST_BIN(pipeline),"decoder");
    auto uri=QUrl::fromLocalFile(path).toEncoded(); g_object_set(decoder,"uri",uri.constData(),nullptr); gst_object_unref(decoder);
    auto *video=gst_bin_get_by_name(GST_BIN(pipeline),"video"), *audio=gst_bin_get_by_name(GST_BIN(pipeline),"audio");
    auto *audioQueue=gst_bin_get_by_name(GST_BIN(pipeline),"audio_queue");
    auto *audioPad=gst_element_get_static_pad(audioQueue,"sink"); gst_object_unref(audioQueue);
    auto *bus=gst_element_get_bus(pipeline);
    gst_element_set_state(pipeline,GST_STATE_PLAYING);
    QElapsedTimer timer; timer.start(); bool finished=false;
    constexpr qint64 cacheLimit=512ll*1024*1024;
    while(!cancel->load() && timer.elapsed()<30000 && result->error.isEmpty()) {
        bool received=false;
        if(auto *sample=gst_app_sink_try_pull_sample(GST_APP_SINK(video),0)) {
            received=true; GstVideoInfo info; GstVideoFrame frame;
            if(!gst_video_info_from_caps(&info,gst_sample_get_caps(sample)) || info.width>1920 || info.height>1080
                || !gst_video_frame_map(&frame,&info,gst_sample_get_buffer(sample),GST_MAP_READ)) {
                result->error="Use a decodable stinger no larger than 1920 x 1080.";
            } else {
                const qint64 bytes=qint64(info.width)*info.height*4;
                if(result->bytes+bytes>cacheLimit || result->frames.size()>=300) result->error="Stinger exceeds the 512 MiB decoded cache or 10 second limit. Use a shorter or smaller file.";
                else {
                    QImage image(static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame,0)), info.width,info.height,
                                 GST_VIDEO_FRAME_PLANE_STRIDE(&frame,0),QImage::Format_ARGB32);
                    if(!result->frames.isEmpty() && image.size()!=result->frames.first().size()) result->error="Stinger resolution must remain constant.";
                    else {result->frames.append(image.copy());result->bytes+=bytes;}
                }
                gst_video_frame_unmap(&frame);
            }
            gst_sample_unref(sample);
        }
        if(auto *sample=gst_app_sink_try_pull_sample(GST_APP_SINK(audio),0)) {
            received=true; GstMapInfo map; auto *buffer=gst_sample_get_buffer(sample);
            if(gst_buffer_map(buffer,&map,GST_MAP_READ)) {
                const auto time=gst_segment_to_running_time(gst_sample_get_segment(sample),GST_FORMAT_TIME,GST_BUFFER_PTS(buffer));
                const qint64 offset=GST_CLOCK_TIME_IS_VALID(time)?qint64(gst_util_uint64_scale(time,48000,GST_SECOND))*8:result->audio.size();
                if(offset<0 || offset+qint64(map.size)>48000*8*10) result->error="Stinger audio exceeds 10 seconds.";
                else {
                    const auto before=result->audio.size(); const qint64 end=offset+qint64(map.size);
                    if(end>before) { result->audio.resize(end); std::memset(result->audio.data()+before,0,size_t(end-before)); }
                    std::memcpy(result->audio.data()+offset,map.data,map.size);
                }
                gst_buffer_unmap(buffer,&map);
            }
            gst_sample_unref(sample);
        }
        if(auto *message=gst_bus_pop_filtered(bus,GST_MESSAGE_ERROR)) {
            GError *failure=nullptr; gst_message_parse_error(message,&failure,nullptr);
            result->error=failure?QString::fromUtf8(failure->message):QStringLiteral("Stinger decoding failed.");
            g_clear_error(&failure); gst_message_unref(message);
        }
        if(!result->frames.isEmpty() && gst_app_sink_is_eos(GST_APP_SINK(video)) && (!gst_pad_is_linked(audioPad) || gst_app_sink_is_eos(GST_APP_SINK(audio)))) {finished=true;break;}
        if(!received) QThread::msleep(1);
    }
    gst_element_set_state(pipeline,GST_STATE_NULL);
    for(auto *object:{GST_OBJECT(video),GST_OBJECT(audio),GST_OBJECT(audioPad),GST_OBJECT(bus),GST_OBJECT(pipeline)}) gst_object_unref(object);
    if(cancel->load()) result->error="Preparation cancelled.";
    else if(result->error.isEmpty() && (!finished || result->frames.isEmpty())) result->error="Stinger preparation timed out or contains no video.";
    if(result->error.isEmpty()) {
        result->durationMs=int(result->frames.size()*1000/30);
        // Audio may contain an encoder tail; trim to the visible transition.
        const auto bytes=qint64(result->durationMs)*48*8;
        if(result->audio.size()>bytes) result->audio.truncate(bytes);
    } else {result->frames.clear();result->audio.clear();}
    return result;
}
