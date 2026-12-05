#include "studio.h"
#include <QFileInfo>
#include <QtConcurrent>
#include <gst/app/gstappsrc.h>
#include <algorithm>
#include <cmath>
#include <cstring>

QVariantMap Studio::stinger() const {
    return {{"file",stingerPath_},{"state",stingerState_},{"error",stingerError_},
        {"ready",bool(stingerAsset_ && stingerBin_)},{"durationMs",stingerAsset_?stingerAsset_->durationMs:0},
        {"cutMs",stingerCutMs_},{"volume",stingerVolume_},{"hasAudio",stingerAsset_ && !stingerAsset_->audio.isEmpty()},
        {"cacheMiB",stingerAsset_?double(stingerAsset_->bytes)/1048576:0}};
}

bool Studio::prepareStinger(const QUrl &file,int cutMilliseconds,double volume) {
    if(transitioning() || !file.isLocalFile() || !QFileInfo(file.toLocalFile()).isFile()
        || cutMilliseconds<0 || cutMilliseconds>=10000 || !std::isfinite(volume) || volume<0 || volume>1) return false;
    const auto path=QFileInfo(file.toLocalFile()).absoluteFilePath();
    if(stingerLoader_.isRunning()) {
        stingerCancel_->store(true);stingerPath_=path;stingerCutMs_=cutMilliseconds;stingerVolume_=volume;
        stingerState_="Preparing";stingerError_.clear();emit statusChanged();return true;
    }
    if(path==stingerPath_ && stingerAsset_) {
        if(cutMilliseconds>=stingerAsset_->durationMs) {stingerError_=tr("The cut point must be before the end of the stinger.");emit statusChanged();return false;}
        stingerCutMs_=cutMilliseconds;stingerVolume_=volume;stingerError_.clear();emit statusChanged();return true;
    }
    closeStinger(); stingerAsset_.reset(); stingerPath_=path; stingerCutMs_=cutMilliseconds;stingerVolume_=volume;
    stingerState_="Preparing";stingerError_.clear(); stingerCancel_=std::make_shared<std::atomic_bool>(false);
    disconnect(&stingerLoader_,nullptr,this,nullptr);
    connect(&stingerLoader_,&QFutureWatcher<std::shared_ptr<const StingerAsset>>::finished,this,[this] {
        const auto asset=stingerLoader_.result();
        if(stingerCancel_->load()) {
            if(!stingerPath_.isEmpty()) prepareStinger(QUrl::fromLocalFile(stingerPath_),stingerCutMs_,stingerVolume_);
            return;
        }
        if(!asset->error.isEmpty() || stingerCutMs_>=asset->durationMs) {
            stingerState_="Error";stingerError_=asset->error.isEmpty()?tr("The cut point must be before the end of the stinger."):asset->error;
        } else {
            stingerAsset_=asset;
            if(attachStinger()) stingerState_="Ready";
            else {stingerState_="Error";stingerError_=tr("Could not prepare the stinger output.");stingerAsset_.reset();}
        }
        emit statusChanged();
    });
    stingerLoader_.setFuture(QtConcurrent::run(decodeStinger,path,stingerCancel_));
    emit statusChanged();return true;
}

void Studio::clearStinger() {
    if(transitioning()) return;
    if(stingerCancel_) stingerCancel_->store(true);
    closeStinger();stingerAsset_.reset();stingerPath_.clear();stingerState_="Empty";stingerError_.clear();emit statusChanged();
}

GstClockTime Studio::engineTime() const {
    auto *clock=pipeline_?gst_element_get_clock(pipeline_):nullptr;
    if(!clock) return 0;
    const auto now=gst_clock_get_time(clock),base=gst_element_get_base_time(pipeline_);gst_object_unref(clock);
    return now>=base?now-base:0;
}

void Studio::closeStinger() {
    stingerPlaying_=false;
    if(!stingerBin_) return;
    gst_element_set_state(stingerBin_,GST_STATE_NULL);
    for(auto **pad:{&stingerVideoPad_,&stingerAudioPad_}) {
        if(!*pad) continue;
        auto *owner=gst_pad_get_parent_element(*pad);auto *peer=gst_pad_get_peer(*pad);
        if(peer) {gst_pad_unlink(peer,*pad);gst_object_unref(peer);}
        if(owner){gst_element_release_request_pad(owner,*pad);gst_object_unref(owner);}
        gst_object_unref(*pad);*pad=nullptr;
    }
    if(stingerVideo_) gst_object_unref(stingerVideo_);
    if(stingerAudio_) gst_object_unref(stingerAudio_);
    stingerVideo_=stingerAudio_=nullptr;
    gst_bin_remove(GST_BIN(pipeline_),stingerBin_);stingerBin_=nullptr;
}

bool Studio::attachStinger() {
    if(!pipeline_ || !stingerAsset_ || stingerAsset_->frames.isEmpty()) return false;
    GError *error=nullptr;
    auto *bin=gst_parse_bin_from_description(
        "appsrc name=stinger_video is-live=true format=time max-buffers=6 leaky-type=downstream "
        "! videoscale ! video/x-raw,width=1920,height=1080,pixel-aspect-ratio=1/1 "
        "! queue name=video_out max-size-buffers=6 max-size-time=0 max-size-bytes=0 leaky=downstream "
        "appsrc name=stinger_audio is-live=true format=time max-buffers=24 leaky-type=downstream "
        "! queue name=audio_out max-size-buffers=24 max-size-time=0 max-size-bytes=0 leaky=downstream",FALSE,&error);
    if(error || !bin) {g_clear_error(&error);if(bin)gst_object_unref(bin);return false;}
    for(const auto *name:{"video","audio"}) {
        auto *output=gst_bin_get_by_name(GST_BIN(bin),(QByteArray(name)+"_out").constData());
        auto *pad=gst_element_get_static_pad(output,"src");gst_object_unref(output);
        gst_element_add_pad(bin,gst_ghost_pad_new(name,pad));gst_object_unref(pad);
    }
    gst_bin_add(GST_BIN(pipeline_),bin);stingerBin_=bin;
    stingerVideo_=gst_bin_get_by_name(GST_BIN(bin),"stinger_video");stingerAudio_=gst_bin_get_by_name(GST_BIN(bin),"stinger_audio");
    const auto size=stingerAsset_->frames.first().size();
    auto *caps=gst_caps_new_simple("video/x-raw","format",G_TYPE_STRING,"BGRA","width",G_TYPE_INT,size.width(),"height",G_TYPE_INT,size.height(),"framerate",GST_TYPE_FRACTION,30,1,nullptr);
    gst_app_src_set_caps(GST_APP_SRC(stingerVideo_),caps);gst_caps_unref(caps);
    caps=gst_caps_from_string("audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved");
    gst_app_src_set_caps(GST_APP_SRC(stingerAudio_),caps);gst_caps_unref(caps);
    auto *mix=gst_bin_get_by_name(GST_BIN(pipeline_),"mix"),*audio=gst_bin_get_by_name(GST_BIN(pipeline_),"audio_mix");
    stingerVideoPad_=gst_element_request_pad_simple(mix,"sink_%u");stingerAudioPad_=gst_element_request_pad_simple(audio,"sink_%u");
    gst_object_unref(mix);gst_object_unref(audio);
    auto *videoPad=gst_element_get_static_pad(bin,"video"),*audioPad=gst_element_get_static_pad(bin,"audio");
    const bool linked=stingerVideoPad_ && stingerAudioPad_ && gst_pad_link(videoPad,stingerVideoPad_)==GST_PAD_LINK_OK && gst_pad_link(audioPad,stingerAudioPad_)==GST_PAD_LINK_OK;
    gst_object_unref(videoPad);gst_object_unref(audioPad);
    if(!linked){closeStinger();return false;}
    g_object_set(stingerVideoPad_,"alpha",0.0,"zorder",150u,nullptr);
    if(!gst_element_sync_state_with_parent(bin)){closeStinger();return false;}
    return true;
}

bool Studio::startStinger() {
    if(!stingerAsset_ || !stingerBin_) return false;
    stingerPlaying_=true;stingerCut_=false;stingerFrame_=0;stingerAudioFrame_=0;
    stingerOrigin_=engineTime()+100*GST_MSECOND;
    fade_.start();fadeDuration_=stingerAsset_->durationMs+100;
    // Keep the prior last buffer hidden until the first newly timestamped frame is due.
    g_object_set(stingerVideoPad_,"alpha",0.0,nullptr);
    tickStinger();emit selectionChanged();return true;
}

void Studio::tickStinger() {
    if(!stingerPlaying_ || !stingerAsset_) return;
    const qint64 elapsed=(qint64(engineTime())-qint64(stingerOrigin_))/qint64(GST_MSECOND);
    if(elapsed>=stingerAsset_->durationMs){finishTake();return;}
    const int through=int(std::max<qint64>(0,elapsed+100)*30/1000);
    while(stingerFrame_<stingerAsset_->frames.size() && stingerFrame_<=through) {
        const auto &frame=stingerAsset_->frames[stingerFrame_];auto *buffer=gst_buffer_new_allocate(nullptr,frame.sizeInBytes(),nullptr);
        gst_buffer_fill(buffer,0,frame.constBits(),frame.sizeInBytes());
        GST_BUFFER_PTS(buffer)=stingerOrigin_+gst_util_uint64_scale(stingerFrame_,GST_SECOND,30);GST_BUFFER_DURATION(buffer)=GST_SECOND/30;
        if(stingerFrame_==0) GST_BUFFER_FLAG_SET(buffer,GST_BUFFER_FLAG_DISCONT);
        gst_app_src_push_buffer(GST_APP_SRC(stingerVideo_),buffer);++stingerFrame_;
    }
    const auto audioThrough=std::min<qint64>(stingerAsset_->audio.size()/8,std::max<qint64>(0,elapsed+100)*48);
    while(stingerAudioFrame_<audioThrough) {
        const auto frames=std::min<qint64>(480,audioThrough-stingerAudioFrame_);
        auto *buffer=gst_buffer_new_allocate(nullptr,frames*8,nullptr);GstMapInfo map;
        gst_buffer_map(buffer,&map,GST_MAP_WRITE);
        std::memcpy(map.data,stingerAsset_->audio.constData()+stingerAudioFrame_*8,size_t(frames*8));
        auto *samples=reinterpret_cast<float *>(map.data);for(qint64 i=0;i<frames*2;++i) samples[i]*=float(stingerVolume_);
        gst_buffer_unmap(buffer,&map);
        GST_BUFFER_PTS(buffer)=stingerOrigin_+gst_util_uint64_scale(stingerAudioFrame_,GST_SECOND,48000);
        GST_BUFFER_DURATION(buffer)=gst_util_uint64_scale(frames,GST_SECOND,48000);
        if(stingerAudioFrame_==0) GST_BUFFER_FLAG_SET(buffer,GST_BUFFER_FLAG_DISCONT);
        gst_app_src_push_buffer(GST_APP_SRC(stingerAudio_),buffer);stingerAudioFrame_+=frames;
    }
    if(elapsed>=0) g_object_set(stingerVideoPad_,"alpha",1.0,nullptr);
    if(elapsed>=stingerCutMs_ && !stingerCut_){stingerCut_=true;cueProgramInputs(fadeTarget_);}
    updateMix(stingerCut_?1:0);
}
