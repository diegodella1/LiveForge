# Development validation

## M5 rehearsal without hardware

The published M6.13 Windows and Ubuntu packages are ready for the software rehearsal. Extract the kit and follow its README for the Channel, Mixed Cue and PTZ projects. Use a fresh copy for each schedule test so previous decisions do not affect the run. [M6.13 release](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.13) [Camera-free kit](https://github.com/diegodella1/LiveForge/releases/download/v0.36.0-m6.13/LiveForge-M5-camera-free-test-kit.zip)

| Workflow | Software verification |
| --- | --- |
| PTZ | ONVIF and Sony VISCA position, jog, Stop, preset storage and recall, and Program movement protection. Additional loopback checks cover ONVIF authentication and recovery from a lost VISCA Stop response. |
| Events and scheduling | Dry runs, transition and overlay cues, gain changes, waits, future-cue edits, Hard and Soft priority, startup hold, missing-media fallback and restart without replaying confirmed cues. |
| Remote control and graphics | Authenticated browser controls, macros and event triggers, TSL tally over UDP loopback, simulated MIDI feedback and reconnect, and local or HTTP title data and HTML graphics. |

The 8 h 40 min Channel recording supplies the long-run evidence. A short recorded rehearsal verifies the final fallback and clearing of the rundown cursor. End-to-end A/V drift was unmeasured in the long recording. Physical PTZ models, MIDI surfaces, tally receivers, and native NDI tally need separate interoperability checks. [Channel evidence](plan-continuidad-m6.md#agenda-y-recuperación) [Windows and Ubuntu release verification](https://github.com/diegodella1/LiveForge/actions/runs/48022425091) [Camera-free operator steps](../examples/m5-rehearsal/README.md)

## Chroma spill reduction

`python3 tools/verify_scene.py LIVEFORGE OUTPUT_DIRECTORY --chroma-only` records a pair of color-contaminated foreground patches over a yellow backdrop. The local run verified 29 consecutive green-key frames with the original colors, 23 with green spill suppressed, 13 with blue spill suppressed, and 54 with the key disabled. The backdrop remained visible through keyed pixels, the red subject stayed red, and each setting affected only the selected color. The probe also reopened a legacy chroma project, restored the despill amount from schema 24 and checked that the on-air scene rejected a key edit. [Scene controls](operations.md#scene-editing-in-preview)

The same check opens the scene inspector and samples black, white and intermediate alpha in the green, blue and soft luma matte views. It verifies that selecting an unkeyed layer clears the display and that taking the keyed scene hides the matte while Program shows the colored backdrop and subject. The local UI probe passed with an ordinary project and saved a workspace screenshot. [Matte controls](operations.md#scene-editing-in-preview)

A looping Clip project could stall on open when the mixer meter read tried to search the rebuilding GStreamer pipeline. The meter now reads processors retained when the pipeline or input is created. The same looping project reopened and passed the matte view, layer selection and Program output checks.

## Multitrack recording

`python3 tools/verify_multitrack_recording.py LIVEFORGE OUTPUT_DIRECTORY` records four Matroska outputs from distinct audio fixtures. It checks track order and codecs, decodes identifying tones, and verifies track boundaries across segmented Program A, Recorder B, a source ISO and an ISO with bus audio only. It also checks the shared recording clock and confirms that renaming a bus mid-session preserves the recorded track label. Local tests inspected 15 segments at 30 fps and 11 at 60 fps. The largest absolute differences between first audio and video timestamps were 19 ms and 15 ms respectively. The largest end differences were 107 ms and 114 ms. These measurements compare packet boundaries. [Recording controls and timeline](operations.md#recording) [GStreamer segment muxer](https://gstreamer.freedesktop.org/documentation/multifile/splitmuxsink.html)

Both CI platforms passed the 30 fps multitrack test at `ceabcd0`. The Windows job reported the multitrack result separately from its SRT shutdown failure. [Ubuntu and Windows reports](https://github.com/diegodella1/LiveForge/actions/runs/48019920040)

On a later Windows run the multitrack probe asked for the library ISO after the built-in Clip began playing and before the independent library decoder returned a picture. The probe now waits for both sources. Both local trials started and finalized all four recordings. One recorded a brief Aux 7 dropout and phase change in the second Recorder B segment. The simultaneous Program and Clip ISO tracks carried the tone through that window. The repeat passed the original 30 fps timing and audio checks. [Windows verification](https://github.com/diegodella1/LiveForge/actions/runs/48031638131/job/147357856252)

## Recording storage and fault isolation

The clean Ubuntu and Windows installers from `a1350db` ran the storage write probe and passed the cleanup check. The Ubuntu runner measured 182.42 MiB/s for the temporary 16 MiB sample. The Ubuntu package also returned an error for an absent directory in a separate container probe and left that path absent. Windows CI passed the two-recorder test, including continued 1080p video and audio on Recorder A after Recorder B could not open its destination. [Ubuntu installer log](https://github.com/diegodella1/LiveForge/actions/runs/47586107905/job/145881386790) [Windows recorder log](https://github.com/diegodella1/LiveForge/actions/runs/47586107905/job/145881386532) [Windows installer log](https://github.com/diegodella1/LiveForge/actions/runs/47586107905/job/145884669589)

Ubuntu CI for `aa61bb7` filled a dedicated 2 MiB temporary filesystem after Recorder B had started writing. Recorder B reported an error, its partial file remained on disk, and Recorder A finalized at least 18.5 seconds with audio still present at second 18. The Windows source suite and Windows installer verification both passed in that run. [Ubuntu disk-full test](https://github.com/diegodella1/LiveForge/actions/runs/47586803505/job/145883620651) [Windows source suite and installer](https://github.com/diegodella1/LiveForge/actions/runs/47586803505)

The expanded test on `2323f08` also verified loopback RTMP before the volume filled and decoded its audio and video at second 17. Recorder A finalized and Recorder B's partial file survived the fault. [Ubuntu disk-full and RTMP test](https://github.com/diegodella1/LiveForge/actions/runs/47587770599/job/145886751837)

## Program drawing

The local telestrator check opened the panel from the Graphics menu and captured it offscreen. The Program recording showed the colored stroke with the expected width, partial erase, hide, restore and clear in order, with the existing corner graphic preserved throughout. The original independent-graphics and Program audio/video checks also passed. Local files are at `build/local/m6-telestrator-panel.png` and `build/local/m6-telestrator-final/`. [Telestrator CI](https://github.com/diegodella1/LiveForge/actions/runs/47592335347)

Windows CI at `6ed1ffa` passed the same Program recording drawing check. [Windows result](https://github.com/diegodella1/LiveForge/actions/runs/47592335347/job/145901345439)

## Installed HTML graphics

`python3 tools/verify_installed_graphics.py LIVEFORGE GRAPHICS_DIRECTORY OUTPUT_DIRECTORY` records the installed lower third, ticker, clock and scoreboard over a synthetic magenta clip. The verifier checks that the expected graphic is visible and the clip stays visible at five points outside it. The clock and lower third must change over time, and the scoreboard must remain steady. A separate recording measures the browser's reduced-motion preference to determine whether the ticker should animate. Use a new output directory. Each platform's clean-install CI job retains its measurements, recordings and app logs. Windows selects the native Qt platform and keeps the FFmpeg tools off the application PATH. [HTML graphics controls](operations.md#html-graphics-templates) [Reduced-motion preference](https://developer.mozilla.org/en-US/docs/Web/CSS/Reference/At-rules/%40media/prefers-reduced-motion)

The published M6.12 packages from `771f1d7` both passed. The local Ubuntu 24.04 installation rendered the scrolling ticker and the Windows Server 2025 installer retest verified that the ticker stayed still under the runner's reduced-motion setting. The Windows run also passed clean installation, Program recording, upgrade and removal. [Windows retest](https://github.com/diegodella1/LiveForge/actions/runs/48013523851) [Windows playback evidence](https://github.com/diegodella1/LiveForge/actions/runs/48013523851/artifacts/16146866441)

## Legacy file playback

The software playback path took a synthetic unencrypted 720×480 MPEG-2/AC-3 VOB from Clip to Program. The saved Program showed the expected magenta picture and the 750 Hz tone at second four. The same probe passed with the `7cebfb6` DEB extracted in Ubuntu 24.04. The Windows installer now stages the MPEG Program Stream demuxer and checks for the playback components. Optical devices, disc menus and chapter navigation still require dedicated validation. Local evidence is in `build/local/m6-legacy-vob/` and `build/local/m6-legacy-ubuntu-package/`. [Ubuntu fixture package](https://github.com/diegodella1/LiveForge/actions/runs/47590087158/artifacts/15962133404) [GStreamer file demuxer](https://gstreamer.freedesktop.org/documentation/mpegpsdemux/index.html) [MSYS2 package contents](https://packages.msys2.org/packages/mingw-w64-ucrt-x86_64-gst-plugins-bad)

The local PAL 720×576, 25 fps MPEG-2/MP2 Program Stream fixture also passed. Its Program recording showed the expected cyan picture and 1000 Hz tone at second four. See `build/local/m6-legacy-mpg/`.

Both source suites passed at `1309259`, including the independent Program drawing check. The authored VOB recorded with the Windows source build and with the clean Ubuntu installation. The clean Windows installer verified component availability. Both installer jobs passed recording, update and removal. [Ubuntu verification](https://github.com/diegodella1/LiveForge/actions/runs/47592750388/job/145902655277) [Windows file and drawing checks](https://github.com/diegodella1/LiveForge/actions/runs/47592750388/job/145902654953) [Windows installer](https://github.com/diegodella1/LiveForge/actions/runs/47592750388/job/145905142024)

## ISO continuity, Multiview and safe areas

On `5b87e5f`, CI passed the ISO probe on Ubuntu and Windows, including source audio and the common Program/ISO timeline after Take. Ubuntu also passed the input desktop and Multiview probe. The remaining Ubuntu source failure was a 100-second native stinger timeout. The remaining Windows failure was the Aux 7 level in the PCM device probe. The installer checks passed on both runners. [CI run and installer artifacts](https://github.com/diegodella1/LiveForge/actions/runs/47578411125)

The 90% action and 80% title guides rendered inside the letterboxed Preview picture in the Omarchy scene-inspector snapshot. The headless probe checked that toggling the guide setting hid and restored both guides while Program stayed on its previous source. See `build/local/frame-guides/scene.png`.

Windows CI for `fd276cf` passed the scene safe-area snapshot, stereo bus/PCM routing, transitions and ISO. The nested-scene recording showed both insets at one second. The 750 Hz amplitude was 955 at one second and 4093 at two seconds. FFmpeg detected a silent interval from 0.133 to 1.153 seconds relative to its input start. The recording manifest counted 138 video frames with zero estimated missing frames. [Windows diagnostics](https://github.com/diegodella1/LiveForge/actions/runs/47579553677/artifacts/15958360707)

Both platforms passed the dedicated input viewer guide probe at `f016e0a`. The Windows Aux 7 device sample in that run measured 2456 amplitude units on the right with no measurable signal on the left. The Aux 7 MKV measured 1046 at 0.8 seconds and 2455 at 1.2 seconds. The routing probe now uses tone clips that outlast its native timeout, leaving the signal assertions intact. The single-sink rewind trial at `5de945d` repeated the nested recording problem in Windows and was reverted. The nested probe now logs the clip and Program meters around Take to locate the interruption. [Windows input viewer and routing](https://github.com/diegodella1/LiveForge/actions/runs/47580620633/job/145863986946) [Ubuntu input viewer](https://github.com/diegodella1/LiveForge/actions/runs/47580620633/job/145863987215) [Windows rewind trial](https://github.com/diegodella1/LiveForge/actions/runs/47580815536/artifacts/15957798759)

In the sustained `9f408b0` run, `ffprobe` counted video packets in finalized segments on the shared recording clock between seconds 120 and 240. Program contained 2481 of the nominal 3600 packets and had gaps up to 300 ms. Clip ISO contained 3600 packets and had a largest interval of 34 ms. The benchmark continued after this sample. See `build/ubuntu-24.04/revision-9f408b0/sustained/closed-segments-120-240.json`.

Revision `a78fe91` adds per-recording counts at the raw Program tap, shared encoder input, encoded relay tap and recording input. The short A/V probe now checks that those counts survive recording finalization on both CI platforms. A repeat of the sustained benchmark with this instrumentation can show where the recorded frame count drops. [CI run for `a78fe91`](https://github.com/diegodella1/LiveForge/actions/runs/47579969291)

Windows and Ubuntu CI passed the short Program counter probe. Ubuntu measured 169 frames at each checkpoint and zero estimated missing frames. Reanalyzing the saved 70-second Ubuntu fixture with packet continuity reporting found 2085 timestamped Program packets and 2059 ISO packets, with a maximum 34 ms interval in both recordings. All nine flash and tone pairs remained within 1.5 ms. See `build/local/sync-packet-reanalysis/sync-report.json`. [Windows counter check](https://github.com/diegodella1/LiveForge/actions/runs/47579969291/job/145861966916) [Ubuntu logs](https://github.com/diegodella1/LiveForge/actions/runs/47579969291/artifacts/15958342262)

Ubuntu CI for `fd276cf` passed the scene guide snapshot, ISO, nested scenes and the full transition suite. The input-desk check reproduced the Multiview thumbnail failure with a GStreamer negotiation error. The broad operator-window probe failed after the viewer guide toggle had passed. A dedicated input viewer probe checks toggle state and geometry on both platforms. [Ubuntu diagnostics](https://github.com/diegodella1/LiveForge/actions/runs/47579553677/artifacts/15957134925)

The `fd276cf` packages passed clean installation, recording, upgrade and uninstall on their respective CI runners. In the subsequent Ubuntu source suite for `a78fe91`, input tiles, nested scenes and transitions passed. The chroma-key recording probe exceeded its 28-second native timeout. [Installer checks for `fd276cf`](https://github.com/diegodella1/LiveForge/actions/runs/47579553677) [Ubuntu source logs for `a78fe91`](https://github.com/diegodella1/LiveForge/actions/runs/47579969291/artifacts/15958342262)

The First Show rehearsal project opened from a portable folder with the executable extracted from the `9f408b0` DEB in an Ubuntu 24.04 container. The desktop capture at `build/local/first-show/ubuntu.png` showed Black on Program, the practice scene selected in Preview and the transparent graphic loaded. The clip was still loading at capture time. The installer workflows now open this same project during the clean-install check. The operator rehearsal in PRD §9.4 remains open.

CI opened First Show with the clean Ubuntu and Windows installations from `a882ba4`. Both passed recording, update and uninstall. The source suites in the same run reported failures, including Windows nested-scene audio and the stinger picture before its cut point. [First Show installer checks](https://github.com/diegodella1/LiveForge/actions/runs/47581404869)

Two later windows from the local `9f408b0` benchmark contained 3146 and 2761 of 3600 nominal Program packets. The largest Program interval was 534 ms. The ISO had 3600 packets and intervals up to 34 ms in each window. Some finalized Program segment markers reported the same start and end despite visible packets in the files. The sync verifier now includes marker errors and packet metrics together in its report and returns failure for invalid markers. See `build/ubuntu-24.04/revision-9f408b0/sustained/closed-packet-windows.json`.

The local `9f408b0` benchmark stopped after two hours and closed both recordings. Program contained 87,492 video packets through timestamp 3542.235 s, with a largest interval of 800 ms. ISO contained 121,577 packets through 4052.728 s, with a largest interval of 34 ms. Both fell short of their requested stop times near 7199 s. Forty-six Program segments reported equal start and end markers. The Linux ISO regression reproduced the hidden gap with the older `a1350db` binary, which reported 34 ms as its largest packet interval after a 900 ms process stall. See `build/ubuntu-24.04/revision-9f408b0/sustained/reanalysis/packet-summary.json`.

With the chroma recording probe restricted to two local CPU cores, the previous Program video ended 4.694 s and 3.811 s before the stop request in consecutive trials. Clock synchronization and QoS feedback on the Program video tap brought the measured tails to 174 and 345 ms. The two new recordings reported 135 and 130 missing frames, with packet gaps up to 333 and 367 ms. Under a controlled 900 ms process stall, Program reported a 1000 ms video gap and recovered within 111 ms of the requested stop. The control filled the stall on its packet timeline, with a 34 ms maximum interval. A normal 70-second recording matched all ten audio/video pulses at −3.9 to −2.2 ms and reported 11 missing Program frames. See `build/local/m6-program-lateness-comparison.json`, `build/local/m6-program-clock-qos/` and `build/local/m6-program-qos-sync/sync-report.json`.

The expanded Linux stall probe now asserts the pause and last-frame timing for both recordings. The new build reported a 1067 ms Program gap and a 922 ms ISO gap. The control failed the new Program assertion at 34 ms. The local source-framing probe also passed after changing zoom, resetting it and reopening the project with a visibly cropped image. See `build/local/m6-clock-stall-regression/`, `build/local/m6-clock-stall-negative.log` and `build/local/m6-framing-regression/`.

With the ISO clock correction, the same 900 ms stall produced a 923 ms video packet gap on Omarchy and 921 ms on Ubuntu CI. This preserves elapsed time and exposes dropped frames to the verifier. The regular isolated video, audio and shared clock checks passed on Ubuntu and Windows. This short probe covers ISO timestamps. The sustained Program and ISO test remains open. [Ubuntu ISO probes](https://github.com/diegodella1/LiveForge/actions/runs/47588344432/job/145888579170) [Windows ISO probe](https://github.com/diegodella1/LiveForge/actions/runs/47588344432/job/145888579392)

The Ubuntu 24.04 runner completed the instrumented 30-minute test at `f016e0a`. All 60 flash and tone pairs matched at −30 to −20 ms with the ISO aligned to the shared clock. Program and ISO both measured a largest video packet interval of 34 ms. The encoder input accepted 53,988 Program frames and 53,987 reached the recording. The manual workflow also offers a 120-minute recording for a longer comparison with the local benchmark. [Sustained runner report](https://github.com/diegodella1/LiveForge/actions/runs/47580698958/artifacts/15959592155)

The repeat at `7a74306` with the monitor conversion gated also matched 60 pulses at −30 to −20 ms. Each Program checkpoint and the saved MKV reported 54,005 frames. Both recordings had a largest packet interval of 34 ms and the Program segment markers passed. [Repeat report and recordings](https://github.com/diegodella1/LiveForge/actions/runs/47582611046/artifacts/15959968141)

## Stereo bus channel maps

Program and Aux 1–7 each have four independent stereo routes in Audio device outputs. An unchanged project uses identity routing. A project with custom bus matrices restores them with the existing source matrices. The Omarchy audio routing probe recorded the 600 Hz and 1000 Hz tones on Program left and muted Program right. Aux 7 carried its assigned tone on the right in Recorder B and in the PCM output probe while Aux 1 retained its routing. The operator panel rendered all eight controls. The same routing probe passed in Windows CI at `1878806`. The Windows Server 2025 installer job also passed installation, recording, upgrade from 0.34.0 and uninstall. Multichannel and physical-device validation remain open. [Windows routing tests](https://github.com/diegodella1/LiveForge/actions/runs/47576973339/job/145852415917) [Windows installer verification](https://github.com/diegodella1/LiveForge/actions/runs/47576973339/job/145854388171)

## Nested scenes and installer qualification

Local reproduction of the nested-scene recording showed video at 11 ms and the first AAC packet at 1431 ms. A clip seek trace found the decoder delivering the new segment within 18 ms while the audio sink still computed about seven seconds of lateness against the pre-seek base time. `f97c526` restarts the clip through PAUSED to reset its clock. With that change alone the live meters stayed active after the cut, while the recording still started audio at 1460 ms. `7cebfb6` retains more audio through recorder startup. With both changes, the first packets of both tracks had timestamp 14 ms and the 750 Hz tone at second one matched the input level. The local nested-scene recording probe and Program A/V smoke test passed. [Cross-platform validation run](https://github.com/diegodella1/LiveForge/actions/runs/47590087158)

Windows CI for `7cebfb6` recorded its first video and AAC packets at 23 and 27 ms. The clip and Program meters stayed active after the first sampled interval, while the recording contained 20–50 ms silences up to 1.20 s after its first video timestamp, following an initial 120 ms silence. The 750 Hz amplitude at second one was 2734 on a 4094 reference, below the 70% threshold. It recovered to 4094 by 1.7 s. The recorded audio check remains open. The local transport probe passed pause, stop, loop and restart on Take. [Windows recording and logs](https://github.com/diegodella1/LiveForge/actions/runs/47590087158/artifacts/15962805524)

The local nested-scene test with GStreamer warnings enabled passed on both revisions. The initial build logged four main-bus overflow warnings around project reload and shutdown. Filtering unused state-change messages from that bus reduced the count to zero in the repeat. Errors, latency changes and level reports continue to reach the existing Studio poll. See `build/local/m6-engine-bus-baseline.log` and `build/local/m6-engine-bus-filtered.log`.

The local playlist suite failed its trimmed clip duration check. It expects 21 to 26 lime samples at 10 samples per second. Focused repeats using the same fixture found 29 and 24 with the existing local package, and 26 and 30 with `7cebfb6`. All four showed zero red samples. The trim timing remains a reproducible intermittent failure. See `build/local/m6-program-audio-checks/playlist.log` and that directory's recordings.

The `7cebfb6` software production probe ran RTMP, SRT, two Program recorders and two source ISOs together for 60 seconds, then disconnected RTMP. All four recordings closed. Program A used 1080p30, the three secondary recordings used 720p30, and measured rates ranged from 29.98 to 30.01 fps. The clip ISO estimated four missing video frames. The other recordings estimated zero. The latest recorded video timestamps were within 73 ms of the stop request. See `build/local/m6-production-60s-retry/recorder-report.json`. The PRD Production profile at 1080p60 remains open.

On Omarchy, the `f74b71b` nested-scene probe passed once and failed on subsequent runs. Audio analysis now pads the leading interval from packet timestamps before comparing the 750 Hz tone with the picture at the same position. In three diagnostic captures, audio started 1.90–2.14 seconds into the file. The recorded video ended 4.59 seconds before the requested stop in one capture. An inactive LUT now passes the input pixel format through without requiring a round trip through BGRA. Two exploratory runs with that change recorded 94 and 110 frames, compared with 61 in an earlier failing capture. Both still failed the synchronized check. The standalone LUT assertions, including alpha preservation, live negotiation and project reload, passed. The wider composition suite still failed at the Merge midpoint.

The Omarchy rundown probe passed scheduling, ready cues, hard interruption, fallback and restart without replaying confirmed takes. A project saved using the binary extracted from the published 0.34.0 DEB opened in the current source build and retained its SHA-256. The snapshot command returned an error for a missing project, so the installer checks can detect a failed load. CI now exercises upgrade from that version and checks project retention after uninstall. The Windows and Ubuntu workflow changes require platform execution before they count as installer acceptance. [Published upgrade fixture](https://github.com/diegodella1/LiveForge/releases/tag/v0.34.0)

Revision `624d544` built in an Ubuntu 24.04 container with Qt 6.4.2 and GStreamer 1.24.2. The resulting `liveforge_0.36.0_amd64.deb` has SHA-256 `307719ea046774dd1dda3f1f5d6adc8cfa67b96520f3f26d8369161710bbac4b`. On that environment it installed, opened the offscreen desktop, recorded 5.200 seconds of H.264/AAC, and uninstalled while preserving the saved project. In a second container, APT upgraded the published 0.34.0 package to 0.36.0. The upgraded app opened the older project and rendered the workspace. Uninstall removed the binary and desktop entry while retaining the project checksum. The DEB, SPDX inventory, recordings and logs are in `build/ubuntu-24.04/`.

The Ubuntu container passed input tiles, Multiview and switcher controls. The nested probe saw the direct inset while the nested inset stayed black in Preview. The native stinger checks logged success through project reload and clearing, but the process exceeded its 100-second timeout. Platform qualification remains open. [GitHub Actions run for `624d544`](https://github.com/diegodella1/LiveForge/actions/runs/47575245351)

Ubuntu loopback passed simultaneous RTMP/SRT output with recording through RTMP loss, separation of Aux 7 for successive SRT callers, and the SRT input recovery probe. The RTSP input recovered the expected video but the recording had no audio samples in the later recovery window. See `rtmp.log`, `srt.log` and `rtsp.log` under `build/ubuntu-24.04/`.

After changing shutdown to stop the shared media graph before freeing dynamic source pads, the native Ubuntu stinger probe completed and exited within 45 seconds. The previous build logged the same native assertions but timed out on process exit. See `build/ubuntu-24.04/shutdown/run.log`.

Revision `9f408b0` passed the full Ubuntu stinger and motion-transition suite in `build/ubuntu-24.04/shutdown/`. The recorded 1700 Hz RMS-equivalent amplitude was 0.06247 after the 50% gain, with silence before and after and throughout the video-only stinger. The 70-second Program/ISO benchmark run alongside package tests failed before pulse analysis. The manifest reported 86 estimated missing frames and a 633 ms difference between adjacent segment markers. `ffprobe` showed contiguous video at the segment boundary and gaps of up to 267 ms within the first segment. The serial repeat detected all nine flashes and tones, matched the ISO pulses, and measured −1.5 to −1.1 ms A/V offset. The serial RTSP retry also passed video and audio recovery. The serial reports are in `build/ubuntu-24.04/revision-9f408b0/retry/`.

The `9f408b0` Ubuntu package is in `build/ubuntu-24.04/revision-9f408b0/` with SHA-256 `d8bd1c6afb001bbb0825006cafb3153c2fdf22b32f4f1fb03542716ff34141a2`. A recording check run alongside the synthetic sync benchmark failed at the picture before the fade. The repeat with no other local media check running passed with 5.371 seconds of H.264/AAC. The same repeat verified installation, upgrade from 0.34.0, project retention on uninstall, and generated an SPDX inventory. See `retry/run.log` and `SHA256SUMS`. [CI for `9f408b0`](https://github.com/diegodella1/LiveForge/actions/runs/47575706020)

CI for `624d544` passed the Windows build, production DSP/composition, transitions and the nested-scene recording. The independent Windows Server 2025 runner installed the package, ran the desktop and recording checks, upgraded the published 0.34.0 package, and preserved the saved project through uninstall. The Ubuntu runner passed 16 of its 18 source checks. Its ISO source-audio run missed the white flash, and its nested-scene recording played the shared tone below the expected level. [Windows installer verification](https://github.com/diegodella1/LiveForge/actions/runs/47575245351/job/145848875157) [Ubuntu source suite](https://github.com/diegodella1/LiveForge/actions/runs/47575245351/job/145846963847)

CI for `1878806` passed the nested recording on both runners. Ubuntu passed the ISO flash alignment assertion with the revised fixture, then measured 182 versus the required 500 amplitude units for the isolated 750 Hz source. The Multiview thumbnail failure also reproduced with a GStreamer internal stream error. Windows passed the source suite and the independent installer check. [Ubuntu source suite](https://github.com/diegodella1/LiveForge/actions/runs/47576973339/job/145852416164) [Windows installer verification](https://github.com/diegodella1/LiveForge/actions/runs/47576973339/job/145854388171)

## Independent SRT outputs

`python3 tools/verify_srt_routes.py LIVEFORGE OUTPUT_DIRECTORY` connects four FFmpeg receivers to separate LiveForge listeners at 1080p30 while Program records. It checks per-route traffic counters, H.264 Program video, and distinct AAC tones for Program and Aux 1, 2 and 7. The second route is interrupted and restarted on the same endpoint after an injected sender error. Its replacement receiver checks the original audio selection while the other routes and the recorder continue. The published M6.11 checks exercised one SRT listener with two consecutive callers. The four-route check runs on the Windows and Ubuntu build jobs. [SRT operator controls](operations.md#streaming)

The Windows job at `35090c2` reported live counters on four routes and restarted the second listener. The app then exceeded the process exit deadline after the receivers finished. The stats getter takes GStreamer's socket lock, so each route now reads it asynchronously and publishes the completed samples to Studio. The verifier records the replacement connection, receiver disconnection, recording finalization and app shutdown as separate milestones. The `output-regression` workflow option runs the SRT and multitrack checks on both platforms. [Windows timeout](https://github.com/diegodella1/LiveForge/actions/runs/48016379617/job/147306320352) [GStreamer stats implementation](https://github.com/GStreamer/gst-plugins-bad/blob/master/ext/srt/gstsrtobject.c)

Ubuntu passed the complete SRT regression at `ceabcd0`. The Windows recordings passed independent checks of the picture, selected audio on all four routes, the replacement receiver and uninterrupted Program audio before and after the failure. The timeline was closed and Studio logged completion before the process exceeded its exit deadline. [Two-platform regression and captured media](https://github.com/diegodella1/LiveForge/actions/runs/48019920040)

At `26aaa56`, both platforms passed the complete SRT and multitrack regression. On Windows the trace reached Studio, GStreamer and Qt shutdown in order, and the process exited normally. LiveForge now drains GStreamer before Windows DLL teardown. [Passing retest](https://github.com/diegodella1/LiveForge/actions/runs/48021317048)

## Streaming audio selection

The Omarchy loopback SRT listener delivered H.264 video and the 1250 Hz Aux 7 tone to two successive callers. The RTMP sender also delivered Aux 7 before and after a local receiver restart. The decoded network captures isolated the Aux 7 tone from the 440 Hz Program pilot. Recorder A isolated the Program pilot and finalized an 11.38-second recording during the RTMP reconnect test. Both RTMP captures and the local recording decoded successfully with increasing audio and video packet timestamps. Cancelling the RTMP retry prevented a second connection and finalized an 11.48-second Program recording.

## Scene compositor timing investigation

A follow-up Merge check animated scene duplicates with matching source/effect layouts on the Program compositor while Preview kept the target active. The isolated composition probe passed and the encoded Program recording showed the red layer at the left, center, and right in order. The production-wide run was interrupted after its audio checks, so it did not provide a complete composition result. The previously observed nested-scene recording defect remains open.

The three-level recording regression can be reproduced with `python tools/verify_scene.py <binary> <new-directory> --nested-only`. On Omarchy, after reopening the project and taking the parent to air, the direct magenta inset appeared in the Program recording while the nested inset sampled black. The GStreamer trace showed buffers reaching both downstream scene compositors and some being skipped by their aggregators. Increasing scene compositor latency by 100 ms left the recording black and less than one second long in the test, so that change was discarded. Keep the recorded pixel and shared audio checks open.

On Omarchy, a dynamically enabled scene compositor was observed producing frames near running time 0–2 seconds while its source inputs were already near 9 seconds. A live clock input aligns scene startup to the first received frame. Scene image branches and compositor output now use short leaky queues, and Merge animation avoids reconnecting inputs or reconfiguring effects each tick. The isolated LUT and Merge probe passed once, including the recorded Program scene, image restore, midpoint, and selection swap. The full production suite still failed at the Merge midpoint, and the nested-scene recording pixel check still failed, despite passing the structural and PiP checks. Keep composition acceptance open. [GStreamer aggregator start-time modes](https://gstreamer.freedesktop.org/documentation/base/gstaggregator.html#GstAggregatorStartTimeSelection)

## Program loudness and true peak

The Omarchy production audio probe measured a 997 Hz stereo reference at −20.01 LUFS integrated and −20.00 LUFS short-term. After eight seconds of silence, integrated loudness remained within 0.18 LU and short-term returned no reading. A 12 kHz inter-sample fixture measured −1.83 dBTP with sample peaks near −4.95 dBFS. The probe checked reset and confirmed readings from the live Program mix. Recorded source EQ, master limiting, and live bypass passed. The independent operator windows check passed. The full production processing suite remains open: the LUT path restored, but Preview intermittently stayed black on replay. An isolated run got through LUT restore and failed the Merge image check. Platform and sustained-load qualification remain open. [ITU-R BS.1770-5](https://www.itu.int/dms_pubrec/itu-r/rec/bs/R-REC-BS.1770-5-202311-I!!PDF-E.pdf)

## Video scopes

The Omarchy build verified all three views with color bars in Preview and black in Program. Preview showed peaks across the luma histogram, a waveform spanning more than 60% of the window width and chroma points in all four quadrants. Program showed one low histogram bin, a flat waveform at zero and a centered vectorscope trace. The six captures are in `build/local/m6-video-scope-sources/`. Reproduce each with `--show-video-scope <histogram|waveform|vectorscope> --ui-snapshot <path>`, adding `--scope-program` for Program. Each update takes at most 192×108 samples of the SDR monitor image, with at most five updates per second while the panel is visible. Reference-display calibration remains open. [ITU-R BT.709](https://www.itu.int/rec/R-REC-BT.709-6-201506-I/en)

## Program and Aux 1 send matrix

The Omarchy development build passed `tools/verify_input_audio.py` with synthetic 600 Hz and 1000 Hz inputs. The check restored an Aux-only source from a saved project, then measured simultaneous Program and Aux recordings with Program send disabled. The source remained present on Aux 1 and absent from Program. The earlier gain, mute, Follow video, monitoring, and Aux exclusion assertions also passed. A second run with the Audio buses panel verified that pre-fader Aux 1 retained its 1000 Hz signal at zero source fader, stayed silent when muted, and restored its saved tap mode. The independent operator windows check also passed. A subsequent stereo matrix check verified channel swap, duplication, averaging and silence on real buffers. Recorder B captured the pre-fader tone on the left channel only, and reopening the project restored the custom map. Recorder B also recorded a restored, renamed Aux 7. Its decoded audio contained the routed 600 Hz tone with no measurable 1000 Hz cross-feed, and its timeline identified aux7. A further run restored Aux 7 at 60% pre-fader and measured approximately 60% of the source tone while the channel fader was set to 25%. Aux 1 retained its own tap and level. The routing fixture measures within decoded audio because encoder startup offsets varied between runs. This does not establish startup synchronization or sustained timing. Two simultaneous bus device routes were exercised with PCM sinks. Aux 1 and Aux 7 delivered their own tones, opening a second route to the same sink was rejected, and stopping Aux 1 kept Aux 7 active. The device routing panel passed the operator window check. Physical devices and sustained load still require separate qualification.

## Interlaced file input

The Omarchy build recorded an authored progressive VOB with its AC-3 tone, plus MPEG-2 files with top-first and bottom-first interlacing. The test patterns alternate bright and dark fields. A two-second sample of the top-first Program recording included 29 dark and 31 bright frames. Bottom-first included 25 dark and 35 bright frames. A separate capture imported the top-first file through the library and recorded 29 dark frames and 31 bright ones. The samples had zero frames with combing in the measurement area. The earlier binary rejected the mixed interlaced caps at the Clip bridge. The logs and recordings are in `build/local/m6-mpeg-field-filter/` and `build/local/m6-interlaced-field-fixture/`. Camera adapters and field order on reference hardware remain open. [GStreamer deinterlace](https://gstreamer.freedesktop.org/documentation/deinterlace/)

The `83ba94b` candidate passed both field-order fixtures in Windows Server 2025 CI and through the installed package on Ubuntu 24.04. For each fixture, both platforms recorded 21 dark and 39 bright progressive frames in the sampled area and passed the combing check. The Windows installer passed detection of the MPEG Program Stream and deinterlacing components. Recording the field-order fixtures with the installed Windows binary remains open. [Installed Ubuntu run](https://github.com/diegodella1/LiveForge/actions/runs/47862400637/job/146779673781) [Windows field-order run](https://github.com/diegodella1/LiveForge/actions/runs/47862400637/job/146779674772) [Windows installer run](https://github.com/diegodella1/LiveForge/actions/runs/47862400637/job/146793164266)

## Video tally

`--video-tally-test` passed in Omarchy. It checks a source through a nested scene in Preview and Program, a hidden layer, both sides of the T-bar during a transition, cancellation and activation/removal of a live overlay. The First Show desktop capture in `build/local/m6-video-tally/monitor.png` shows Preview tally on the scene and both of its sources, and Program tally on Black. The local input desk suite still stopped at its initial thumbnail check. Reference platforms and external controller clients remain to be qualified.

## 0.36.0 input overlays, stingers and dual outputs

The final Windows installer is `LiveForge-0.36.0-windows-x64-setup.exe`, 129,433,857 bytes, SHA-256 `D0918FC618A78F213F47C6A4602AF807B4422F5BA287A5775F6C532A3C8080C6`. Its portable application matches the final source executable: `AC11218D3EB4CC0157F374635C99C60C160B510BB519BEFAD2E8372A39AB11EC`. The local build includes an SPDX dependency inventory; published releases and remote CI status are separate evidence.

The final portable payload passed production processing and direct overlays in `build/verified-036-package-engine-final/processing/`, with only Windows system directories in `PATH`, a fresh GStreamer registry and FFmpeg invoked by absolute path. Source EQ measured -12.005 dB, the -24 dBFS master limiter measured 0.063241 peak after AAC, and graded Program RGB was `(0, 0, 245)`. Overlay audio measured 0.503630 once, 0.502987 with the same source on two channels, and 0 after hiding both. Native DSP, LUT/alpha, Merge, project restore and on-air edit protection passed in the same run.

The final packaged transition suite also passed in `build/verified-036-package-engine-final/transitions/`, including an additional video-only stinger. The audio stinger measured 0.064145 peak at 50% gain, with 0 before/after; the complete silent-stinger recording measured 0. Directional motion, reuse and project restore passed with the package's own runtime.

The final packaged Windows interface suite passed in `build/verified-036-bus-canvas/`: startup, ten-layer canvas and project restore, playlist metadata/seek, stream errors, operator panels, overlay clicks/keys and independent fullscreen feeds. Operator/layout/Multiview and dual-output checks also passed separately in `build/verified-036-bus-ui/`. Earlier candidates intermittently returned an empty canvas or missing Multiview thumbnails during project rebuilding. The final code avoids redundant compositor geometry changes, bounds engine bus processing to 256 messages per tick and coalesces latency recalculation so UI events can run between batches. Both final UI runs passed after those changes; this is short-run regression evidence, not sustained-load or cold-start certification.

The Windows source build passed direct input-overlay checks in `build/verified-next-overlays/`: real Program pixels, transparent channel stacking, eight channels, preferred-channel persistence, pending-take cancellation, scene activation and on-air scene protection. Taking an overlay preserved the underlying Preview and Program selections. Recorded audio peaks were 0.502656 with one channel, 0.524514 with the same source on two channels, and 0 after hiding both. The AAC-tolerant comparison checks that Follow audio is routed once, including shared scene sources.

`tools/verify_stinger.py` passed in `build/verified-transitions-2/`. A two-second alpha MOV with a 1700 Hz tone exercised asynchronous preparation, refusal of an unprepared Take, transparent pixels before and after the cut point, repeated-Take protection, completion/swap, reuse, saved settings and clearing. The recorded peak at 50% stinger gain was 0.064761; the surrounding silent intervals measured 0. Motion checks inspected midpoint pixels for Slide, Wipe and Fly in four directions and centered Zoom, including Wipe versus Slide geometry, completed swaps and preference persistence. Stinger preparation is limited to 1080p, ten seconds and a 512 MiB decoded video cache; these tests do not qualify arbitrary codecs or sustained playback.

The final source build passed `tools/verify_windows_inputs.py --operator-only` in `build/verified-036-operators-4/`: actual numbered overlay-button clicks and focused-card number keys, input renaming, project/layout restore, Multiview, Cut/Fade/T-bar, timeline dragging and independent operator panels. The main window screenshot was inspected with all input transport, overlay and audio controls visible. UI fixtures use an isolated INI settings directory, leaving operator layouts and shortcuts independent of test state.

The same run captured independent 1920 x 1080 Program and Preview fullscreen windows and verified that closing the second kept the first receiving frames without changing Program. This is a software window/feed test on one host, not certification of two physical monitors, hotplug or display latency.

Existing scene regressions passed in `build/verified-036-scenes-final/`: nesting/cycle rejection, shared audio, composition, keying, color, undo and persistence. Routing passed in `build/verified-036-audio/`, including faders, mute, Follow, PFL/AFL and Aux exclusion. Four exclusive-tone Mix-Minus returns, independent Program recording and mute/removal isolation passed in `build/verified-036-guests/`. The legacy title/graphics recording passed in `build/verified-036-graphics-final/`, including live text replacement, preview isolation, removal, Cut, blackout and uninterrupted audio/video timestamps. Its preview assertion now waits for the expected opaque and transparent pixels rather than the new asynchronous composition tap's initial empty frame; the pixel assertions remain intact.

M2 remains open for complete bus/channel routing, loudness/true-peak metering, remaining key/color/scopes and transition/overlay options, auxiliary mixes and the two-hour Base profile. M3 remains open for NDI, expanded output routes, multitrack and the eight-hour 1080p60 Production profile. This revision does not establish clean-machine Windows/Ubuntu acceptance, provider guest calls or hardware qualification.

## 0.35.0 production processing and Merge

The final Windows portable payload also passed `tools/verify_production_processing.py` in `build/verified-m2-package-native/`, with a fresh GStreamer registry and only Windows system directories in `PATH`. FFmpeg was invoked by absolute path; no development DLL directory was exposed to the application. Use `--qt-platform windows` for the installer payload, which bundles the native Windows Qt plugin rather than the development offscreen plugin. Recorded source EQ measured −12.066 dB, the −24 dBFS master limiter measured 0.063250 peak after AAC encoding, and graded Program RGB was `(0, 0, 245)`.

The final `LiveForge-0.35.0-windows-x64-setup.exe` is 129,385,873 bytes; SHA-256: `E2B590C4CFBBA08658AF8366F5DF34A9E811512C51B2F16C69AF8E3759C63FCF`. Its application payload matches the final source build: `17151DDD78BD973F0B9CB30D09BDED1FB2AC50CAEC2009F325DA20625C9F2B26`. An SPDX dependency inventory accompanies the installer. These artifacts were built locally; publication and CI results must be checked separately.

The same final payload passed `tools/verify_windows_inputs.py --canvas-only` in `build/verified-m2-package-ui/`, also without development DLL paths: runtime inventory, startup, ten-layer canvas, project restore, metadata/seek, stream errors, timeline dragging and independent operator windows. The processing panel's Apply action reached the engine, and the rendered mixer controls were inspected.

The Windows source build passed `tools/verify_production_processing.py` in `build/verified-m2-processing-3/`. Real GStreamer float-buffer checks measured bit-exact initial bypass, the parametric EQ center response, compressor transfer/stereo linking, the limiter ceiling including attack, and gate attenuation. Recorded Program peaks were 0.500323 dry, 0.125844 with source EQ (−11.988 dB), 0.063206 with the master limiter set to −24 dBFS, and 0.500278 after bypass. The raw limiter test bounds samples exactly; the recorded check allows AAC overshoot. Invalid parameters were rejected without changing settings, and source/master settings survived project restore.

The same check passed `.cube` axis order/interpolation, invalid-table rejection, exact alpha preservation through the real video filter, graded Preview/Program pixels, LUT undo, relative project-path restore and on-air edit protection. Recorded graded RGB was `(0, 0, 245)` for a red-to-blue table. Merge moved a shared layer through the center between duplicated scenes, ignored a repeated Take, completed the Preview/Program swap, and restored its preference and persistent layer identities.

Existing scene regressions passed in `build/verified-m2-regression/scenes/`: PiP placement/opacity, Preview isolation, three-level nesting, cycle rejection, shared-source audio without duplication, color/alpha/bypass/undo/restore, and green/blue keying. Audio routing passed in `build/verified-m2-regression-3/audio/`: independent faders/mute/Follow video, PFL before the muted fader, AFL mute/unmute, Aux monitoring/exclusion and project restore. Measured 600/1000 Hz amplitudes were 4094.6/2045.6 at baseline, 4093.2/0.0 when muted, 1023.1/2048.9 with the first fader at 25%, and 0.0/2049.9 after cutting its picture away.

`tools/verify_guest_returns.py` passed on Windows in `build/verified-m2-guests-final/`, using four exclusive tones, four simultaneous returns and a Program recording. It checked each return's own-source exclusion, another source's mute, and removal isolation. These are local synthetic routes, not provider calls or physical output-device certification.

Windows startup, ten-layer input composition, project restore, playlist metadata/seek, stream-error handling, timeline dragging and independent panels passed in `build/verified-m2-ui-final/`. The panel test changes the processing form, clicks Apply and verifies the engine receives it; the rendered panel was inspected. Windows metadata discovery now excludes hardware video decoders from automatic selection, matching the existing CPU playback policy and avoiding the observed intermittent discovery timeout.

The legacy audio fixture used fixed timers that could expire together during cold Windows recorder startup. The routing fixture now waits for real states and records separate stable phases; guest-return fixtures start their PCM clocks after encoder initialization. No routing assertion was removed. Native buffer/filter tests are hardware independent; device calibration, Ubuntu execution of this revision, sustained two-hour Base acceptance, stingers, broader routing, loudness/true-peak metering and the remaining M2 requirements stay open.

## 0.34.4 input composition, timelines and stream diagnostics

The English repository documentation update preserved all 113 requirement IDs/priorities, all 116 matrix rows and the acceptance gates, and checked local Markdown links and package-version consistency. The Windows source was rebuilt after the English browser-input test-text update; browser interaction and operator-panel checks passed in `build/verified-english-repository/`. The package hash below identifies the previously validated installer payload, before this documentation/test-text-only follow-up.

The packaged Windows build passed `--input-canvas-test` in `build/verified-windows-0344-final-canvas/`: a 1920×1080 input viewer; base positioning/scaling/cropping; overlay pixels on the viewer and Program; ten rendered layers and refusal of an eleventh; input/input and input/scene cycle rejection; project round trip and restored rendering; hiding/removing layers, protecting referenced sources and resetting to passthrough; playlist duration discovery; paused and playing file seeks. The panel probe also simulates holding a seek slider across live position updates and verifies the final seek position. Startup and all independent panels were captured and inspected.

`tools/verify_windows_inputs.py --stream-only --receiver-ffmpeg C:/ffmpeg/bin/ffmpeg.exe` passed in `build/verified-windows-0344-final-stream/`. The loopback receiver received decodable video and audio, was interrupted, and received a second connection while Program recording continued. The sender checks its Sending/Reconnecting/Sending states. Invalid URL, unreachable server, nonempty redacted error, and cancellation of retry passed. This host's MSYS2 FFmpeg uses librtmp and cannot listen with `-listen 1`; the separate installed FFmpeg provides the receiver. This is a local transport test, not a test of a real streaming account or platform authorization.

The full packaged regression in `build/verified-windows-0344-regression/` passed file transport and lists, audio-only Take preserving the picture, recorded channel/master gain and mute, browser interaction and isolated browser audio, source removal, switching, bank composition, HTML rendering and nonmodal panels. The last slider/image-seek change was covered by the final canvas/UI run. The user's 74.7 MiB HEVC clip, a public HTTPS page and desktop capture also passed in `build/verified-windows-0344-desktop/`. The package reuses the validated Qt/GStreamer/Python runtime; no new runtime modules were added. Final application SHA-256: `1242A91ED06EDD883D1C687D3B1699F02E50F146F5A510766BC85A588F2B6CAE`; installer size: 129,303,188 bytes. These fixtures do not measure sustained load with sixteen HD/4K sources and ten active layers on every source.

## 0.34.3 per-input transport and lists

`--input-transport-test DIRECTORY` and `tools/verify_windows_inputs.py --transport` exercise file playback pause/position preservation, stop/rewind, repeated loop, re-cueing a finished non-looped source on take, and audio-only take/re-take without changing Program video. They also check unequal slideshow intervals, pause holding the current image, previous/next, list looping, append/reorder/removal, automatic video/audio playlist advancement and end, built-in clip transport and project round trips. The native development run passed under `build/transport-0343-1/`; the panel probe renders the input buttons and independent list editor.

The packaged Windows run passed transport/list tests, recorded mixer and browser audio checks, isolation between browser pages, UI panels, switching/removal and input-bank checks in `build/verified-windows-0343/`. The HEVC sample, HTTPS and display capture checks passed in `build/verified-windows-0343-desktop/`. The sample assertion now checks decoded frame content rather than one center pixel: automatic restart changes the visible moment, and the moving camera can put a dark object at the center of a valid frame. The final installer is 129,234,040 bytes and reuses the validated 0.34.2 runtime dependencies; only application code/resources changed.

## 0.34.2 mixer and interactive browser

- Added `--mixer-controls-test DIRECTORY`: loads five independent audio-only sources and a still, verifies that selecting audio does not change Preview/Program video, round-trips master mute/gain and framing, and removes a muted audio input. A recorded fixture checks unity and half channel gain, channel mute, quarter master gain, master mute and the fifth channel. Measured PCM RMS ratios were 1.00 / 0.50 / 0.00 / 0.25 / 0.00 / 1.00.
- Added `--browser-interaction-test HTML`: checks click, Unicode text insertion, scroll and click coordinates at 200% page zoom. A local Edge fixture first painted in approximately 1.3 seconds. Windows audio capture targets the actual browser process and its children, rather than the Python launcher. A second silent page checks channel isolation; optional recording verifies the browser channel mute and master gain.
- The panel probe now renders the framing and browser interaction windows alongside Library, Mixer, Playlist and Graphics. The mixer shows loaded visual sources without audio as disabled channels.
- `tools/verify_windows_inputs.py --extended` runs these checks and analyzes recorded PCM as well as video pixels. `--development` exposes development DLLs; omit it to test the portable payload with only Windows system directories in PATH.
- The complete Windows payload suite passed under `build/verified-windows-0342/` with development DLLs removed from PATH: five audio-only channels, framing, project persistence, browser interaction and two-page audio isolation, recorded browser mute/master gain, all six operator windows, switching/removal, independent video inputs, the 74.7 MiB HEVC sample, HTTPS and desktop capture. Browser PCM RMS was 2323.7 at unity, 0 muted and 1161.7 with the master at 50%. First content took 2.7 seconds in the packaged run while the installer was being compressed.

Process capture uses GStreamer's [wasapi2src process loopback](https://gstreamer.freedesktop.org/documentation/wasapi2/wasapi2src.html), which requires Windows build 20348 or later. These short fixtures do not establish sustained performance with 16 HD/4K videos, every audio device, authenticated sites or DRM playback. External page loading remains dependent on the site and connection.

## 0.34.1 Windows input corrections

Local Windows validation with GCC 16.2, Qt 6.12.1 and GStreamer 1.28.9:

- Decoded H.264/AAC clips and two dynamic video inputs, including a silent input, and verified scene pixels and independent audio in recorded output. The previous hardware decoder selection returned D3D-backed frames to a CPU-only branch; Windows URI decoders now select software decoding.
- Loaded a 74.7 MiB HEVC 3840×2160 59.94 fps source and verified a nonblack decoded picture in the 1080p Program recording.
- Rendered local HTML and a public HTTPS page through Edge, and verified frames in Program. The Windows worker uses a loopback DevTools WebSocket, retains the existing local-file/public-HTTPS restrictions, and exits on its parent shutdown request. The package now bundles its Python runtime.
- Selected a display, received frames through DXGI, recorded Program, stopped sharing and restored the saved screen input. The MSYS2 capture plugin does not expose the WGC properties used by the previous implementation. Individual windows are offered only when the runtime exposes that capability.
- Verified Preview/Program exchange for Cut, timed Fade and completed T-bar; cancelling the T-bar preserves the original assignment. Removing an on-air input remains blocked; removing it after taking it off air succeeds.
- Opened Library, Audio, Playlist and Graphics concurrently as independent non-modal windows and rendered each. These panels no longer replace the input bank or close when another panel receives focus.
- Repeated the input suite against the portable installer payload with only Windows system directories in the child process PATH: bundled runtime, transitions/removal, two video inputs and their audio, browser pixels, independent panels, the HEVC sample, HTTPS and desktop capture all passed. Installer size: 128,951,774 bytes. Evidence is generated under `build/verified-windows-0.34.1-2/` on this host.

Regression entry points: `--input-controls-test IMAGE`, `--panels-test DIRECTORY`, and `tools/verify_windows_inputs.py`. The latter tests a packaged application with development DLL paths removed; `--screen`, `--sample` and `--web-url` opt into desktop, additional media and external page checks. These short runs do not certify long productions, every GPU/codec, or browser audio.

## Initial development baseline

Local host: Omarchy 4.5, x86-64, Intel i7-5500U, 15 GiB RAM, GCC 16.2, CMake 4.4, Qt 6.12 and GStreamer 1.28.8. The sandbox hid device nodes. The Wayland and Chicony USB camera trials ran with approved access on the host. Missing runtime plugins and CMake were extracted from signed Arch packages for local development.

| Activity | Local result | Scope |
|---|---|---|
| Compile desktop and launch Qt Quick | Passed | Omarchy, software-rendered 1440×880 snapshot inspected, plus a launch in the real Wayland session |
| Record Program at 1080p30 | Passed | H.264 + stereo AAC 48 kHz. Verified actual test tone, unchanged Program after Preview selection and fade to black |
| Decode clip and composite PNG | Passed | Sample MP4 with audio and PNG with transparent and opaque regions validated from the recorded output |
| RTMP reception and branch isolation | Passed | Real FFmpeg receiver on 127.0.0.1. FLV received and decoded. Receiver disconnected and independent MKV finalized at approximately 12 s |
| Segment rollover | Passed | 67 s packaged software run produced sequential MKV segments spanning 66.56 s |
| Physical camera | Passed | Chicony USB V4L2 device selected in LiveForge. The four-second probe required at least 30 received frames. Video was neither stored nor transmitted |
| Short file A/V alignment | Passed | After reducing inter-pipeline audio buffers, two repeated flash/beep probes measured audio delays of +1.0 and +1.7 ms. The original software settings produced a delay above 150 ms |
| Arch package | Build and local staged payload | A system-wide install on a clean machine remains pending |
| Windows and Ubuntu 24.04 builds | Not run | Build workflows are prepared. No Windows host or clean Ubuntu system was used |
| Long-term A/V drift, GPU and profile tests | Not run | Reference hardware certification, GPU interop and the two-hour and longer profiles remain pending |

The RTMP loopback decode produced timestamp warnings on the test host. This short run demonstrates reception and recording isolation. It leaves stream timing and frame continuity open for the reference hardware. The local camera result covers video reception. Camera audio, hotplug and recovery remain pending.

## Remaining scope

The development build covers a small portion of P0. Complete source lifecycle and project handling, layered scenes, HTML/browser isolation, the audio bus architecture, transport and ISO, remote guests, channel automation and advanced controls remain in the [parity matrix](requirements.csv). The software media path shares the desktop process. G2 and the production process architecture follow [ADR 0001](adr/0001-software-baseline.md).

## 0.2.0 incremental validation

- A local HTML graphic with a sibling JavaScript file changed colors over time in the 1080p30 MKV output. Black remained visible through the page's transparent area. A separate PNG and clip-audio regression also passed during development.
- Terminating the active HTML worker hid the graphic. Program kept recording and the MKV finished with over nine seconds of output.
- The Chicony V4L2 camera produced frames when assigned to A and again when assigned to B. Two physical cameras running at the same time remain untested.
- A scripted T-bar held a half-fade and cancelled back to the original picture. Fade to black concealed Program and the restoration brought the original picture back. Audio follows the blackout fade in this build.
- The browser path is limited to local HTML on Linux. The complete production scenarios, full M1 acceptance, hardware timing and Windows/Ubuntu certification remain open. See [ADR 0002](adr/0002-local-html.md) and [the matrix](requirements.csv).

## 0.3.0 incremental validation

- Playlist playback completed a project save/open round trip with relative media paths. The resulting Program MKV contained a silent clip, skipped missing and corrupt material, and played the next clip with audio. A separate run confirmed cycling between valid clips. A list with only invalid material settled on black while the recorder continued.
- The ISO probe captured a clip independently of Program. The video-only ISO ended after approximately three seconds. The separate Program MKV continued for approximately eight seconds and retained its audio track.
- The default PulseAudio-compatible source accepted capture and returned PCM buffers in a four-second Omarchy probe. No microphone audio was recorded or transmitted during the probe. Windows capture remains untested.
- Playlist playback uses black between clip decoders. Frame-accurate in/out, hard starts, clock-based automation, transitions per item and uninterrupted channel playout are pending. ISO presently records one source's video at a time. Isolated audio, simultaneous ISOs and shared timecode are pending.

## 0.4.0 incremental validation

- A two-layer Program recording retained the original source before Take and then showed the scene with the configured inset position, size and opacity. The scene configuration survived a project save/open round trip. A change attempted while the scene was on Program was rejected.
- Program display uses a separate 1920×1080 frame tap and a selectable fullscreen window. The compositor is software-based. One Program display is supported in this build. Simultaneous external displays and hotplug behavior still need physical testing.
- The media check reports file presence and readability from the project, including each playlist item. Its scope is path availability; media format, codecs and corruption are still detected when each file opens.
- Scene support currently covers one background and one inset. Arbitrary layers, free crop, rotation, custom canvas and nested scenes remain open.

## 0.5.0 incremental validation

- The packaged executable produced a pair of independent Program MKVs with H.264 and AAC. Both contained the test tone. Recorder A kept writing both tracks after Recorder B finished.
- Attempting to reuse the same recording destination left Recorder A intact. In a separate run, a directory occupied Recorder B's segment filename and triggered a real write error. Recorder A continued and finalized a playable MKV with audio.
- The automated Ubuntu workflow includes the new dual-recording and scene checks. The current results are from Omarchy. The combined AT-005 profile with multiple streams and ISO, and validation on the two reference operating systems, remain open.
- The expanded synchronization harness pairs repeated flashes and beeps and writes a JSON report. The packaged executable's 28-second run measured four offsets between −27.7 and −17.7 ms. An earlier development run during compilation showed more than 400 ms of offset on one pulse. Production timing under load and long-term drift remain open.

## 0.6.0 incremental validation

- Program outputs now receive audio and video with timestamps preserved from the mixer, using a shared origin per destination instead of separate output clocks. The input and video-only ISO bridges are unchanged.
- Recorder B can use an independent Aux 1 mix with explicit clip and microphone routes. The fixture's 750 Hz clip was audible in Recorder B and absent from Recorder A. Fade to black can mute Program audio or keep it live. Both policies were verified in recorded output.
- A short output-clock trial measured four flash/beep offsets from −12.2 to −11.5 ms. A subsequent 70-second run with one competing low-priority CPU worker produced two MKV segments and measured eight pulses. Its initial offsets included +500.3 and +167.0 ms, followed by six near −32 ms. The loaded profile did not pass. The common output timestamps do not resolve startup variation in the input/compositor path.

## 0.7.0 incremental validation

- The live compositor discards the oldest queued frames when its input is overloaded. A scene outside Preview or Program receives timing gaps instead of picture buffers, so its inactive branches do less processing.
- Two 70-second runs used the repeated flash/beep fixture while one low-priority CPU worker ran concurrently. Each produced two segments and detected all eight pulses. The development build measured −13.5 to −12.9 ms. The exact packaged executable measured −35.5 to −34.1 ms. Both met the ±40 ms limit in this specific fixture.
- The packaged executable passed the PiP/Preview lock and ISO isolation regression tests. Hardware input, longer profiles, performance at higher loads and the Windows/Ubuntu baselines remain to be certified.

## 0.8.0 incremental validation

- Up to four additional local video inputs attach at runtime with their own decoders, status and transport. The input bank supports duplicate, rename, reorder, remove, playback and relink. It saves media paths relative to the project and stable input IDs referenced by the scene and Preview.
- The automated input-bank test duplicates a source, relinks and removes the duplicate, reorders the remaining two, and reopens the project. The recorded PiP contains the expected background, inset and audio. A direct Take of a bank source appears independently in the same recording.
- The bank currently covers local video. Device and network inputs keep their previous controls and lifecycle. The editor still uses one background and one inset. General layers, multiple scenes, nested scenes, lazy decoder loading at catalogue scale and cross-platform certification remain pending.

## 0.9.0 incremental validation

- A single scene can use a background, the original PiP inset and two additional layers. Each additional layer exposes input, size, placement, opacity and visibility. The two additional layers can exchange order.
- The recorded test uses two independent local video inputs, swaps overlapping layers and saves and reopens the project. It checks the top layer's pixel color, the base and PiP regions, and that a change requested while Program was live did not alter the picture. The dynamic source's audio and direct Take also passed.
- Old projects retain the original PiP configuration and use empty additional layers. The editor still handles one scene at a time. Multiple scenes, arbitrary layer counts, cropping and nested scenes remain pending.
- Disabled additional layers now forward sticky events without queuing picture or gap buffers. The 28-second synthetic clock check then paired all four events at −15.6 ms. The earlier build lost one flash in that check. Sustained load and hardware certification remain pending.

## 0.10.0 incremental validation

- Scene A and Scene B have independent compositors and project settings, and use the same input bank. Each scene supports a background, inset and two extra layers. Their input paths and identities remain shared.
- The recording test saves and reopens both scenes, then takes A to Program, edits B in Preview, and verifies that the recorded picture still matches A. It takes B to Program and checks the reversed background and inset colors. It also exercises the Program edit lock on B.
- The compositor feeds each scene selector directly and queues frames after selection. Inactive scenes send timing gaps on their outputs so the Program mixer keeps advancing after a scene is switched off. The regression checks the video packet count and duration independently from the audio.
- The packaged executable passed two consecutive A/B trials with 293 and 303 video packets in the 10-second recordings. The single-scene PiP regression also passed on that executable.
- The 28-second synthetic sync test on the packaged executable matched four flash/beep events. Audio led video by 26.2 ms in each pair, within the 40 ms tolerance for this fixture.
- Pending: dynamic scene creation, more than four layers per scene, nested scenes, physical-device recovery and the Windows/Ubuntu and sustained profiles.

### Additional scene and capture checks

| Area | Test |
|---|---|
| Layers | Test reordering without losing transforms, retaining settings for hidden layers, and reusable layouts. Document maximum nesting depth and test rejection of self-reference and cycles. |
| Layer editing | Test pointer and keyboard editing, crop on four edges, rotation, proportional resize, and alignment. Include portrait sources and a project reopened at another output resolution. |
| Camera | Exercise reported resolution, frame rate and pixel formats, plus audio-device association. Test reopen with a missing camera, disconnect while live and reconnect without interrupting healthy outputs. |
| Statistics | Detect input frame loss, rendering loss and output stalls separately. For recordings, measure each track and check A/V offset across several events. |
| Recording recovery and portable projects | Verify completed segments survive an abrupt exit and gauge recovery of the active segment. Reopen a portable project on a clean system and check how missing media is reported. |

## 0.11.0 incremental validation

- The operator workspace keeps Preview, Program, transitions and outputs visible while browsing the project library. Loaded cameras, scenes and file sources appear in the source strip, and the active recorder and stream actions change appearance while running.
- Project files keep up to 64 library entries and load up to four library sources at once. The smoke test imports, duplicates, renames, reorders, relinks, loads, unloads, removes and reopens six entries. It checks that changes to paths keep stable IDs and that a source referenced by either scene remains protected.
- The Program recording checks two pixels on opposite sides of a transparent PNG layered over a red clip. It verifies Preview isolation and that a relink attempted on air leaves the recorded image intact.
- The final package executable passed the library test and the legacy PiP test. It also passed two consecutive A/B recordings with 285 and 290 video packets. The software x264 preset is now `ultrafast` to lower CPU use after earlier timing failures on this host. Encoder quality and sustained load still need a reference profile.
- The camera assignment panel shows the selected device and its state. Assigning, replacing or disconnecting a slot is guarded while it is on Program or being recorded in ISO. Persistent device identity, automatic reconnection and capture mode selection remain open.
- The local Chicony camera passed the manual assignment and removal probe in each slot in separate four-second runs. The probe refused removal while the slot was on Program and accepted it after a cut to black. The probe counted frames without saving or streaming camera video.
- The 12-second synthetic sync run on the final package matched three flash/beep events with audio leading video by 15.8 ms. The longer reruns were interrupted before finalizing their reports. The sustained profiles and Windows/Ubuntu installation tests remain open.

## 0.12.0 incremental validation

- Add input groups Camera, Video files, Images, Web page and Local HTML. The source bank, Preview, Program and output controls remain in the main workspace. The app uses its own QML palette and controls.
- The packaged app saved and reopened a local Browser input, showed a transparent layer on Program, and kept writing a usable MKV after the worker was terminated. A separate run saved and recorded the public HTTPS test page at example.com. The browser proxy rejected loopback, private and link-local addresses in the local checks.
- The Chicony V4L2 camera was saved and restored through its persistent device link. A synthetic EOS issued to the real capture pipeline exercised disconnect and retry. The same slot remained on Program and resumed frames. A modified project with an unavailable identity retained the slot in Reconnecting. The camera probes neither recorded nor transmitted camera frames.
- Pending: physical hotplug under simultaneous recordings and streaming, supported capture modes and embedded audio, browser audio and interaction, browser resource profiles, and the Windows and Ubuntu baselines.

## 0.13.0 incremental validation

- The operating workspace puts sources and scenes in a persistent left column. The header identifies the running version and active project and gives Add input a permanent location. The library can be opened while the source column, monitors, transitions and output actions stay available.
- The project history probe saves a project, changes transition settings, saves in place twice, reopens the previous revision, then reopens the current file. The unchanged save preserves the previous revision. A per-file lock serializes saves from separate app instances. The existing atomic save now keeps one preceding revision. Automatic crash recovery remains open.

## 0.14.0 operator workspace

- The default workspace has Preview and Program above the transition controls, a horizontal input bank and a production footer. An input click prepares Preview. Right-click, double-click and Input settings expose settings for that source.
- Source configuration, tools, graphics and recording use separate menus. The UI inspection probe opens the Scene A menu and follows the Scene B Layers action through the same input menu an operator uses. Recorder A, Recorder B and ISO retain independent start and stop actions in Record.
- The packaged executable passed a recorded manual transition, cancellation, fade to black and Program restoration with the mute-audio policy. A separate run verified independent Program and backup recordings with audio.

## 0.15.0 source replacement

- Change source accepts video, still images, local HTML and public HTTPS for created library inputs. It keeps the input UUID, slot, name, load status and all scene references. A loaded replacement prepares a picture in its own decoder before attaching to the mixer. Saved projects retain the committed source until that step succeeds.
- The source replacement probe uses a loaded video, a still and a local HTML page. It verifies the same identity in both scenes, warns when a source is on air or is taken to air during preparation, rejects a broken video and saves and reopens the Browser input. The recorded output is checked for both the still and the web layer. The probe also replaces an unloaded library entry without loading it.
- The packaged executable passed this replacement probe and the A/B scene regression with independent Preview editing, project reopen and a recorded Program switch.

## 0.16.0 input audio and RTMP recovery

- The packaged Arch executable recorded two known tones. Analysis of the encoded AAC verified gain, independent mute, and a channel remaining audible after the other channel's video left Program. The test also verified pre-fader peak readings and reloaded settings from a saved project.
- FFmpeg received two playable FLV files on loopback across a receiver restart. The packaged application went from Sending to Reconnecting and back to Sending while Recorder A remained active. Both tracks had increasing packet decode timestamps. Recorder A produced 11.48 seconds of playable media in the final Arch run.
- A separate run cancelled the first retry and left a restarted receiver listening without accepting a new connection. Recorder A produced 11.39 seconds of playable media in the final Arch run. The retry delay grows across five attempts with jitter. RTMPS, long outages and sustained production load remain open.
- The software-rendered desktop screenshot shows the Audio mixer with two loaded video inputs and active peak meters.
- The final Arch executable also passed the source change regression. Changing a video to an image and then to local HTML preserved input identity and references in both scenes, and the new pictures appeared in the recording.
- The Ubuntu 24.04.5 x86-64 package was built with Qt 6.4 and GStreamer 1.24.2, installed with APT in an isolated Noble environment and launched offscreen. The installed executable matched the build payload. A second Noble environment installed the package and its declared runtime dependencies without a compiler or CMake, opened the mixer and recorded 5.4 seconds of decodable 1080p H.264 with AAC audio.
- A startup probe on Ubuntu found that Program could start with delayed audio. The live mixers now produce output while inactive pads warm up. One repeat with the test tone showed the audio track starting 7 ms after video. The runtime-only environment measured a 143 ms difference on a separate cold start. Startup timing still needs a reference profile.
- The installed Ubuntu application recovered after a local Nginx RTMP receiver restarted. FFmpeg decoded both received files and the Program recording. The separate FFmpeg receiver passed with normal logging. The system GStreamer 1.24.2 plugin emits an AMF assertion with that receiver and aborts when GLib critical warnings are made fatal. The Nginx receiver passed with fatal critical warnings enabled.
- The Ubuntu UI snapshot verified that the Follow video label fits at the default font size. Hardware capture, the native desktop session, clean machine upgrade and sustained load remain open.
- The published Windows x86-64 setup installed under the runner's user account, added its Start menu shortcut, rendered the workspace with the native Windows Qt backend, recorded Program and uninstalled. The runner uses Windows Server 2025. Windows 11 hardware testing remains open.
- The public release includes the verified Windows setup, the verified Ubuntu DEB and separate SHA-256 manifests. [LiveForge v0.16.0](https://github.com/diegodella1/LiveForge/releases/tag/v0.16.0)

## 0.23.0 development release

- GitHub Actions verified both installers and published checksums. [0.23.0 release](https://github.com/diegodella1/LiveForge/releases/tag/v0.23.0) · [CI run](https://github.com/diegodella1/LiveForge/actions/runs/47238955707)

## 0.24.0 composition, monitoring and network input

- The Ubuntu 24.04 development package launched and its extracted binary passed the scene, audio mixer and dual-recorder checks. The scene test verified three levels, project reload by scene ID, rejection of cycles, the Program edit lock and one audio contribution from a shared source. GStreamer logged a Preview caps/segment ordering warning during the test.
- The audio test verified that PFL heard the muted source, AFL respected mute and then heard the restored signal, and Program and Aux 1 kept their separate mixes.
- SRT caller and RTSP over TCP recovered video and audio after their loopback senders restarted. The Program recording showed the original picture, a black interval, then the recovered picture and tone in the same file. Both fixtures used credential-free endpoints.
- The 130-second synthetic Program and ISO comparison detected all 13 pulses in both video routes across three segments. Program audio led its video by 42.8 to 44.8 ms, exceeding the 40 ms criterion. Camera synchronization and the reference desktop tests remain open.
- A 92-second Ubuntu package repeat captured nine events in Program and ISO. Audio led video by 26.6 to 29.5 ms. The 130-second result above remains outside the 40 ms limit.
- A combined loopback exercise ran Program A and B, two source ISOs, RTMP and SRT. The loss of RTMP left both Program recordings and both ISOs finalized. Program B and one ISO fell below 30 fps during the combined load.
- The Ubuntu and Windows installer checks passed in GitHub Actions. Both installers and their checksum manifest are available from the same release. [0.24.0 release](https://github.com/diegodella1/LiveForge/releases/tag/v0.24.0) · [CI run](https://github.com/diegodella1/LiveForge/actions/runs/47244770938)

## 0.25.0 development checks

- The Ubuntu development recording checks used 1080p30 on Program A, 720p30 on Recorder B and both profiles on separate ISO runs. Each recording manifest includes resolution, target bitrate, encoded-frame count and an estimate of gaps between encoded timestamps.
- A loopback recording test ran four recorders alongside RTMP and SRT and cut RTMP during the session. All four recordings finalized. The runs with all recorders at 1080p and with 720p on the secondary recorders both showed frame loss on Program A or B. This comparison did not establish a consistent throughput improvement.
- Two identifiable audio sources stayed audible on Program. Aux 1 excluded one source after project reload, and the remaining signal reached the monitoring pipeline. The per-guest conference returns are still open.
- The playlist rehearsal left the live state unchanged. A separate playback test protected the current clip from changes and verified the revised sequence of future clips in the recorded picture.
- The local Ubuntu DEB opened the updated mixer and passed the packaged Program recording check.
- A 130-second recording from the extracted Ubuntu package matched all 13 synthetic flashes and beeps in Program and ISO. The Program audio led video by 22.0 to 25.3 ms. This fixture met the 40 ms criterion. The six-output runs still showed frame loss.
- An isolated Ubuntu upgrade from 0.24.0 launched the 0.25.0 workspace, exercised project history and uninstalled. A previously saved project kept the same SHA-256 before and after the package changes.
- GitHub completed the Ubuntu suite and Windows Server installer verification and published the installers with SHA-256 checksums. [0.25.0 release](https://github.com/diegodella1/LiveForge/releases/tag/v0.25.0) · [CI run](https://github.com/diegodella1/LiveForge/actions/runs/47251224256)

## 0.26.0 shared Program video

- Matching Program output profiles share H.264 video encoding, with separate audio mixes and bounded per-destination queues. Linux recording checks exercised late joins, independent recorder shutdown and a simulated recorder write failure. A separate RTMP loopback reconnect produced a decodable stream while Program kept recording.
- In a short 1080p loopback run with six outputs, the 0.25.0 package recorded Program A and B at 26.30 and 23.92 fps. An initial shared-encoder run recorded 28.08 and 27.28 fps. A later shared-encoder trial reached about 30 fps for all four recordings with no estimated frame gaps. Host load varied, and the sustained Production profile remains open.
- The Ubuntu development package launched, ran the media runtime check and recorded Program with its test tone. The runtime check reports missing components separately from the availability of actual devices and destinations.
- In the final combined run, all 502 video packets at common Program clock positions in A and B had identical SHA-256 hashes. In the baseline run with separate encoders, 2 of 162 packets at common clock positions matched.
- The extracted Ubuntu package detected its required runtime components and passed the Program recording smoke check. A 130-second Program and ISO run matched all 13 synthetic events, with Program audio 3.5 to 6.0 ms after video.
- The Ubuntu suite and the Windows Server installer check passed in CI. GitHub published both 0.26.0 packages with a SHA-256 manifest. The local isolated Ubuntu trial upgraded from 0.25.0, launched the installed application, exercised project save and history, then removed the package. A separate project from 0.25.0 retained its original SHA-256. [0.26.0 release](https://github.com/diegodella1/LiveForge/releases/tag/v0.26.0) · [CI run](https://github.com/diegodella1/LiveForge/actions/runs/47258372959)

## Recording boundary measurement

- The development build after 0.26 records the media clock at the stop request. The Program and ISO manifests reported tail gaps of 103 and 32 ms in a short clip test. The metric measures the gap between the final video timestamp and the stop request. The existing missing-frame estimate measures gaps between encoded frames.

## Manual playlist advance

- The Ubuntu development build marked the next playlist row and allowed the operator to advance before the active clip ended. In the automated Program recording, a 4.8-second red clip played for 1.2 seconds of sampled output. The playlist skipped a missing file, aired the blue clip at 1.4 seconds and finished on black. The suite also passed rehearsal, repeat, live edits, corrupt-file fallback and project reload.

## 0.27 guest return routing

- On Ubuntu 24.04, the headless fixture sent four different audio tones through four simultaneous returns and a Program recording. The returns used the production mixers with PCM file sinks. The first sample window measured a self-tone below 0.7 PCM amplitude units on every return. Every other intended tone exceeded 4,000. With only the excluded source enabled, its return produced silence.
- Muting one participant removed that tone from the relevant mixes. Removing a different participant stopped its own return and preserved the three healthy returns and Program recording. LiveForge rejected opening two returns to the same endpoint. The guest panel was also rendered with no audio output devices available. Hardware outputs, virtual device pairing and conferencing provider calls still require separate acceptance.
- The extracted Ubuntu candidate passed the four-guest test. An isolated upgrade from the published 0.26.0 package to the local 0.27.0 candidate launched the workspace and passed the runtime check. The project saved with 0.26.0 kept the same SHA-256 after the upgrade and removal.
- In short six-output loopback tests, all four recorders measured 30.05 to 30.07 fps and closed after RTMP was stopped. The all-1080p case measured a stop-to-last-video gap of roughly 105 ms on both Program recordings and 0.8 to 2.1 ms on the ISOs. With secondary outputs set to 720p, the gap was roughly 116 ms on the Program recordings and 4.9 to 11.3 ms on the ISOs. Both tests reported zero estimated gaps between encoded frames. The combined load still needs a sustained test.

## Installer component inventory

- The 0.27 release workflow generated a separate SPDX 2.3 document for each installer and included the document hashes in the release manifest. The Ubuntu document records the installed required dependency closure. The Windows document records the MSYS2 package owners represented in the staged payload and the NSIS package used for the setup stub. [0.27.0 release](https://github.com/diegodella1/LiveForge/releases/tag/v0.27.0) · [CI run](https://github.com/diegodella1/LiveForge/actions/runs/47262288588)
- Local schema validation passed for a 0.27 Ubuntu DEB with 403 runtime dependency entries and the published 0.26 Windows setup with 110 entries from its embedded MSYS2 inventory. Each document matched the SHA-256 of the installer it described.
