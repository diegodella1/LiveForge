#include "production_checks.h"
#include "core/studio.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <gst/app/gstappsink.h>
#include <gst/app/gstappsrc.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace {
bool wait(const std::function<bool()> &ready, int ms) {
    QElapsedTimer timer; timer.start();
    do { QCoreApplication::processEvents(); if (ready()) return true; QThread::msleep(10); } while (timer.elapsed() < ms);
    return ready();
}
void hold(int ms) { wait([] { return false; }, ms); }
std::vector<float> render(const QVariantMap &changes, double hz, double left, double right, const QString &file) {
    GError *error = nullptr;
    auto *pipeline = gst_parse_launch("appsrc name=source format=time caps=\"audio/x-raw,format=F32LE,rate=48000,channels=2,layout=interleaved\" ! lfaudioprocessor name=processor ! appsink name=sink sync=false", &error);
    if (!pipeline || error) { if (error) g_error_free(error); if (pipeline) gst_object_unref(pipeline); return {}; }
    auto *processor = gst_bin_get_by_name(GST_BIN(pipeline), "processor");
    auto values = AudioProcessing::defaults();
    for (auto i = changes.cbegin(); i != changes.cend(); ++i) values[i.key()] = i.value();
    AudioProcessing::configure(processor, values);
    auto *source = gst_bin_get_by_name(GST_BIN(pipeline), "source");
    auto *sink = gst_bin_get_by_name(GST_BIN(pipeline), "sink");
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    constexpr int frames = 96000;
    auto *buffer = gst_buffer_new_allocate(nullptr, frames * 2 * sizeof(float), nullptr);
    GstMapInfo map; gst_buffer_map(buffer, &map, GST_MAP_WRITE);
    auto *data = reinterpret_cast<float *>(map.data);
    for (int i = 0; i < frames; ++i) {
        const double sine = std::sin(2 * 3.14159265358979323846 * hz * i / 48000);
        data[2*i] = float(left * sine); data[2*i+1] = float(right * sine);
    }
    gst_buffer_unmap(buffer, &map);
    GST_BUFFER_PTS(buffer) = 0; GST_BUFFER_DURATION(buffer) = 2 * GST_SECOND;
    gst_app_src_push_buffer(GST_APP_SRC(source), buffer);
    gst_app_src_end_of_stream(GST_APP_SRC(source));
    std::vector<float> result;
    if (auto *sample = gst_app_sink_try_pull_sample(GST_APP_SINK(sink), 5 * GST_SECOND)) {
        auto *output = gst_sample_get_buffer(sample);
        if (gst_buffer_map(output, &map, GST_MAP_READ)) {
            const auto *start = reinterpret_cast<const float *>(map.data);
            result.assign(start, start + map.size / sizeof(float));
            QFile saved(file); if (saved.open(QIODevice::WriteOnly)) saved.write(reinterpret_cast<const char *>(map.data), qint64(map.size));
            gst_buffer_unmap(output, &map);
        }
        gst_sample_unref(sample);
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(source); gst_object_unref(sink); gst_object_unref(processor); gst_object_unref(pipeline);
    return result;
}
double peak(const std::vector<float> &v, int channel) {
    double p = 0;
    for (size_t i = 48000; i < v.size(); i += 2) p = std::max(p, double(std::abs(v[i + channel])));
    return p;
}
}

bool verifyProductionAudio(Studio &studio, const QString &directory, const QString &media) {
    QDir().mkpath(directory); QDir out(directory);
    const auto check = [](bool ok, const char *name) { qInfo("%s %s", ok ? "PASS" : "FAIL", name); return ok; };
    auto dry = render({}, 1000, .8, .2, out.filePath("bypass.f32"));
    auto eq = render({{"bypass", false}, {"eqEnabled", true}, {"eq2Db", -12.0}}, 1000, .8, .2, out.filePath("eq.f32"));
    auto comp = render({{"bypass", false}, {"compressorEnabled", true}, {"thresholdDb", -24.0}, {"ratio", 4.0}}, 1000, .8, .2, out.filePath("compressor.f32"));
    auto limit = render({{"bypass", false}, {"limiterEnabled", true}, {"ceilingDb", -6.0}}, 1000, 1.8, .45, out.filePath("limiter.f32"));
    auto gate = render({{"bypass", false}, {"gateEnabled", true}, {"gateThresholdDb", -20.0}}, 1000, .01, .0025, out.filePath("gate.f32"));
    auto bypass = render({{"bypass", true}, {"eqEnabled", true}, {"eq2Db", -12.0}, {"compressorEnabled", true}, {"limiterEnabled", true}}, 1000, .8, .2, out.filePath("bypass-all.f32"));
    if (!check(dry.size() == 192000 && peak(dry,0) > .79 && dry == bypass, "bit-exact initial bypass")) return false;
    if (!check(std::abs(20*std::log10(peak(eq,0)/peak(dry,0)) + 12) < .15, "parametric EQ center response")) return false;
    const double expected = -24 + (20*std::log10(.8) + 24) / 4;
    if (!check(std::abs(20*std::log10(peak(comp,0)) - expected) < 1.1 && std::abs(peak(comp,0)/peak(comp,1)-4) < .001, "compressor transfer and linked stereo")) return false;
    if (!check(limit.size() == dry.size() && *std::max_element(limit.begin(),limit.end()) <= std::pow(10,-6.0/20)+1e-6 && peak(limit,0) > .45, "limiter sample ceiling including attack")) return false;
    if (!check(gate.size() == dry.size() && peak(gate,0) < .0001, "gate attenuates quiet input")) return false;
    const int slot = studio.addAudioInput(QUrl::fromLocalFile(media));
    if (!check(slot >= 0, "audio source created")) return false;
    studio.configureInputAudio(slot, 1, false, false); studio.setInputLoop(slot, true); studio.playInput(slot, true);
    if (!check(wait([&] { return studio.audioLevels().value(QString::number(slot)).toDouble() > .01; }, 6000), "audio source receiving")) return false;
    const auto project = QUrl::fromLocalFile(out.filePath("processing.lfproject"));
    const auto original = studio.audioSettings();
    if (!check(!studio.configureAudioProcessing(slot, {{"ratio", 0}}) && !studio.configureAudioProcessing(slot, {{"eq2Hz", 24000}})
        && !studio.configureAudioProcessing(slot, {{"bypass", "false"}}) && studio.audioSettings() == original, "invalid changes rejected atomically")) return false;
    studio.configureAudioProcessing(slot, {{"bypass", false}, {"eqEnabled", true}, {"eq2Hz", 1000.0}, {"eq2Db", -12.0}});
    studio.configureAudioProcessing(-100, {{"bypass", false}, {"limiterEnabled", true}, {"ceilingDb", -12.0}});
    studio.saveProject(project);
    studio.configureAudioProcessing(slot, {{"bypass", true}});
    studio.configureAudioProcessing(-100, {{"bypass", true}});
    studio.openProject(project);
    if (!check(!studio.audioSettings().value(QString::number(slot)).toMap().value("processing").toMap().value("bypass").toBool()
        && studio.audioSettings().value("-100").toMap().value("processing").toMap().value("ceilingDb").toDouble() == -12, "source/master project restore")) return false;
    // A real Program recording verifies graph insertion and live changes across routes.
    studio.configureAudioProcessing(slot, {{"bypass", true}});
    studio.configureAudioProcessing(-100, {{"bypass", true}});
    studio.playInput(slot, true); hold(800);
    studio.recordTo(QUrl::fromLocalFile(out.filePath("processed-program.mkv")));
    if (!wait([&] { return studio.recordState() == "Recording"; }, 5000)) return false;
    hold(2000);
    studio.configureAudioProcessing(slot, {{"bypass", false}}); hold(2000);
    studio.configureAudioProcessing(slot, {{"bypass", true}});
    studio.configureAudioProcessing(-100, {{"bypass", false}, {"ceilingDb", -24.0}}); hold(2000);
    studio.configureAudioProcessing(-100, {{"bypass", true}}); hold(2000);
    studio.stopRecording();
    if (!wait([&] { return studio.recordState() == "Idle"; }, 8000)) return false;
    qInfo("PASS production audio graph and persistence; analyze processed-program-00000.mkv");
    return true;
}

bool verifyProductionComposition(Studio &studio, const QString &directory) {
    QDir().mkpath(directory); QDir out(directory);
    const auto check = [](bool ok, const char *name) { qInfo("%s %s", ok ? "PASS" : "FAIL", name); return ok; };
    const auto local = [](const QString &path) { return QUrl::fromLocalFile(path); };
    QFile file(out.filePath("swap.cube")); if (!file.open(QIODevice::WriteOnly)) return false;
    file.write("TITLE \"Red blue swap\"\nLUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n");
    for (int b = 0; b < 2; ++b) for (int g = 0; g < 2; ++g) for (int r = 0; r < 2; ++r)
        file.write(QStringLiteral("%1 %2 %3\n").arg(b).arg(g).arg(r).toUtf8());
    file.close(); QString error; const auto cube = ColorLut::load(file.fileName(), error);
    if (!check(cube && std::abs(cube->sample(.2f,.4f,.6f)[0]-.6f)<1e-5f && std::abs(cube->sample(.2f,.4f,.6f)[2]-.2f)<1e-5f, "LUT axis order and trilinear interpolation")) return false;
    QFile bad(out.filePath("invalid.cube")); if (!bad.open(QIODevice::WriteOnly)) return false; bad.write("LUT_3D_SIZE 999\n0 0 0\n"); bad.close();
    if (!check(!ColorLut::load(bad.fileName(),error), "invalid LUT rejected")) return false;
    // Send an alpha gradient through the real GstVideoFilter, preserving stride and alpha.
    auto *pipeline = gst_parse_launch("appsrc name=source format=time caps=\"video/x-raw,format=BGRA,width=64,height=32,framerate=30/1\" ! lfcubelut name=lut ! appsink name=sink sync=false",nullptr);
    if (!pipeline) return false;
    auto *source = gst_bin_get_by_name(GST_BIN(pipeline),"source"), *sink = gst_bin_get_by_name(GST_BIN(pipeline),"sink"), *lut = gst_bin_get_by_name(GST_BIN(pipeline),"lut");
    ColorLut::configure(lut,cube); gst_element_set_state(pipeline,GST_STATE_PLAYING);
    auto *buffer = gst_buffer_new_allocate(nullptr,64*32*4,nullptr); GstMapInfo map;
    gst_buffer_map(buffer,&map,GST_MAP_WRITE);
    for (int i=0;i<64*32;++i) { map.data[4*i]=0; map.data[4*i+1]=0; map.data[4*i+2]=255; map.data[4*i+3]=guint8(i%256); }
    gst_buffer_unmap(buffer,&map); GST_BUFFER_PTS(buffer)=0; GST_BUFFER_DURATION(buffer)=GST_SECOND/30;
    gst_app_src_push_buffer(GST_APP_SRC(source),buffer); gst_app_src_end_of_stream(GST_APP_SRC(source));
    bool alpha = false;
    if (auto *sample=gst_app_sink_try_pull_sample(GST_APP_SINK(sink),3*GST_SECOND)) {
        if (gst_buffer_map(gst_sample_get_buffer(sample),&map,GST_MAP_READ)) {
            alpha=map.size==64*32*4;
            for (int i=0;i<64*32 && alpha;++i) alpha=map.data[4*i]==255 && map.data[4*i+2]==0 && map.data[4*i+3]==guint8(i%256);
            gst_buffer_unmap(gst_sample_get_buffer(sample),&map);
        }
        gst_sample_unref(sample);
    }
    gst_element_set_state(pipeline,GST_STATE_NULL); gst_object_unref(source); gst_object_unref(sink); gst_object_unref(lut); gst_object_unref(pipeline);
    if (!check(alpha,"LUT output pixels and exact alpha preservation")) return false;
    QImage red(640,360,QImage::Format_ARGB32); red.fill(Qt::red); red.save(out.filePath("red.png"));
    const int image=studio.addMediaInput(local(out.filePath("red.png")));
    if (image<0) return false;
    studio.editScene(0); studio.configureScene(image,-1,40,0,0,100);
    QImage preview, program;
    auto connection=QObject::connect(&studio,&Studio::monitorFrame,&studio,[&](bool live,const QImage &frame){ (live?program:preview)=frame; });
    struct Disconnect { QMetaObject::Connection c; ~Disconnect(){QObject::disconnect(c);} } cleanup{connection};
    const auto blue=[](const QImage &frame){ if(frame.isNull()) return false; auto p=frame.pixelColor(frame.width()/2,frame.height()/2); return p.blue()>200 && p.red()<30; };
    if (!check(studio.configureLayerLut(0,local(file.fileName())) && wait([&]{return blue(preview);},6000),"scene LUT in Preview")) return false;
    if (!check(!studio.configureLayerLut(0,local(bad.fileName())) && studio.layerColors()[0].toMap().value("lutPath").toString()==QFileInfo(file).absoluteFilePath(),"invalid LUT keeps previous grade")) return false;
    studio.configureLayerLut(0,local(file.fileName()),true); hold(250); studio.undoSceneEdit();
    if (!check(!studio.layerColors()[0].toMap().value("lutBypass").toBool(),"LUT undo")) return false;
    const auto project=local(out.filePath("lut.lfproject")); studio.saveProject(project);
    studio.configureLayerLut(0,{},false); studio.openProject(project);
    if (!check(wait([&]{return blue(preview);},6000) && !studio.layerColors()[0].toMap().value("lutPath").toString().isEmpty(),"relative LUT path and project restore")) return false;
    studio.recordTo(local(out.filePath("graded-program.mkv")));
    if (!wait([&]{return studio.recordState()=="Recording";},5000)) return false;
    studio.take();
    if (!check(!studio.configureLayerLut(0,{},false) && wait([&]{return blue(program);},6000),"LUT output and on-air edit protection")) return false;
    hold(1600); studio.stopRecording();
    if (!wait([&]{return studio.recordState()=="Idle";},8000)) return false;
    studio.select(1); studio.take(); studio.editScene(0);
    studio.configureLayerLut(0,{},false); studio.configureScene(1,image,30,0,50,100);
    const int original=studio.sceneEditorSlot();
    const int target=studio.createScene(original);
    if (target<0) return false;
    studio.configureScene(1,image,30,100,50,100);
    studio.setTransitionStyle("merge"); studio.select(original); studio.take();
    studio.select(target);
    studio.recordTo(local(out.filePath("merge-program.mkv")));
    if (!wait([&]{return studio.recordState()=="Recording";},5000)) return false;
    hold(600); studio.take(2000); hold(1000);
    const auto center=program.isNull()?QColor{}:program.pixelColor(program.width()/2,program.height()/2);
    if (!check(studio.transitioning() && center.red()>200 && center.blue()<30,"merge moves corresponding layer through center")) return false;
    studio.take(); // Repeated TAKE must not disturb the transition.
    if (!check(studio.transitioning(),"repeated TAKE ignored during merge")) return false;
    if (!check(wait([&]{return !studio.transitioning();},3000) && studio.program()==target && studio.preview()==original,"merge completion swaps Preview and Program")) return false;
    hold(800); studio.stopRecording();
    if (!wait([&]{return studio.recordState()=="Idle";},8000)) return false;
    studio.saveProject(local(out.filePath("merge.lfproject")));
    studio.setTransitionStyle("fade"); studio.openProject(local(out.filePath("merge.lfproject")));
    if (!check(studio.transitionStyle()=="merge","merge preference and layer identities persist")) return false;
    return true;
}

bool verifyAudioRoutes(Studio &studio, const QString &directory, const QStringList &media) {
    if (media.size()!=2) return false;
    QDir().mkpath(directory); QDir out(directory);
    const auto check=[](bool ok,const char *step){qInfo("%s %s",ok?"PASS":"FAIL",step);return ok;};
    const int first=studio.addMediaInput(QUrl::fromLocalFile(media[0]));
    const int second=studio.addMediaInput(QUrl::fromLocalFile(media[1]));
    if (first<0 || second<0) return false;
    studio.setInputLoop(first,true); studio.setInputLoop(second,true);
    studio.configureInputAudio(second,.5,false,false);
    studio.setAuxiliarySend(first,true); studio.setAuxiliarySend(second,true); studio.setAuxiliaryExcludedSource(first);
    const auto project=QUrl::fromLocalFile(out.filePath("mix.liveforge"));
    studio.saveProject(project); studio.openProject(project);
    if (!check(studio.auxiliaryExcludedSource()==first && studio.audioSettings().value(QString::number(second)).toMap().value("gain").toDouble()==.5,"audio routing project restore")) return false;
    studio.select(first); studio.take();
    if (!check(wait([&]{return studio.audioLevels().value(QString::number(first)).toDouble()>.2 && studio.audioLevels().value(QString::number(second)).toDouble()>.2;},6000),"both source meters")) return false;
    const auto recordPhase=[&](int phase){
        studio.recordTo(QUrl::fromLocalFile(out.filePath(QStringLiteral("mix-%1.mkv").arg(phase))));
        studio.recordBackupTo(QUrl::fromLocalFile(out.filePath(QStringLiteral("aux-%1.mkv").arg(phase))),true,0);
        if (!wait([&]{return studio.recordState()=="Recording" && studio.backupRecordState()=="Recording";},7000)) return false;
        hold(1500); studio.stopRecording(); studio.stopBackupRecording();
        return wait([&]{return studio.recordState()=="Idle" && studio.backupRecordState()=="Idle";},9000);
    };
    if (!check(recordPhase(0),"Program and Aux baseline")) return false;
    studio.configureInputAudio(second,.5,true,false);
    if (!check(studio.probeMonitor(second) && wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()>.3;},3000),"PFL hears muted source")) return false;
    if (!check(studio.probeMonitor(second,true) && wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()<.01;},3000),"AFL respects mute")) return false;
    if (!check(recordPhase(1),"muted Program and Aux")) return false;
    studio.configureInputAudio(first,.25,false,true); studio.configureInputAudio(second,.5,false,false);
    if (!check(wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()>.3;},3000),"AFL follows unmute")) return false;
    if (!check(studio.probeAuxiliaryMonitor() && wait([&]{return studio.monitorState()=="Listening" && studio.monitorPeak()>.2;},3000),"Aux monitor")) return false;
    studio.stopListening();
    if (!check(recordPhase(2),"changed fader levels")) return false;
    studio.select(1); studio.take();
    return check(recordPhase(3),"Follow video cut");
}
