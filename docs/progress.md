# Development checkpoint

## Current source: 0.36.0

The validation branch includes scene overlays, prepared stingers, stereo matrices for Program and Aux 1–7, loudness and true-peak metering, independent Program recorders, video and audio ISO, and a recording throughput check. Ubuntu CI passed four independent RTMP destinations and one SRT output at 30 fps with four recorders running. It also passed two RTMP destinations and SRT for one minute at nominal 60 fps. A separate one-minute test with the experimental shared AAC path delivered 1,311 identical AAC packets to two Program recorders, two RTMP destinations and SRT at 60 fps. The automated rundown checks cover scheduled takes, fallback and recovery without replaying confirmed takes. [30 fps output report](https://github.com/diegodella1/LiveForge/actions/runs/47666614480/artifacts/15994733122) [60 fps output report](https://github.com/diegodella1/LiveForge/actions/runs/47666611493/artifacts/15995331537) [Shared AAC report](https://github.com/diegodella1/LiveForge/actions/runs/47906450652)

The latest verified 0.36.0 installers are published as `v0.36.0-m6.2` from `d93ef91`. The Ubuntu 24.04 and Windows Server 2025 suites, installer checks and manifest verification passed. The Windows installer passed on its second verification attempt after the first run missed the cropped canvas image. GitHub's SHA-256 hashes matched all six uploaded files. The Ubuntu Base test at `dad0881` sustained 30 fps for two hours with both HTML markers moving in Program and RTMP. [Published installers](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.2) [Installer validation](https://github.com/diegodella1/LiveForge/actions/runs/47930422292) [Base cadence report](https://github.com/diegodella1/LiveForge/actions/runs/47671273913/artifacts/16001593340)

Validation builds now share AAC encoding per stereo bus and use compact feeds for eligible small input layers. Short local checks covered five simultaneous outputs, Aux 7 isolation, audio delay and PCM mezzanine recording. The browser checks covered transparency and resizing through the 480 × 270 threshold. Local clips use 640 × 360 for small layers and passed resizing, cropping, paused-frame retention, playlist preroll and full-resolution direct viewing.

Browser sources used only through their native canvas feeds now suspend the parallel 1080p conversion. Direct Preview, source framing and other full-size consumers resume it. The local Chromium check observed the conversion pause and resume, verified transparency at both layer sizes, and saw live animation in direct Preview while the same source stayed in the smaller Program layer. The one-minute Production workload measures the change with the full set of sources and destinations.

Local file inputs retain their decoded picture at the source size and scale it when a full-size consumer needs it. The compact canvas check passed paused seeks, resizing, crop, framing, the first frame of a paused playlist, and the 1080p viewer. The local 1080p bank recording captured all three flash/beep pairs in Program and ISO. Program measured −20.0 ms and source ISO measured −90.8 ms against the ±40 ms sync tolerance. The preceding full-size ISO path measured −86.8 to −76.8 ms on the same fixture. The separate recording check passed with independent 720p clip and file ISOs, source-specific audio on each recording, and a shared recording clock.

Decoder timestamps are now the default for a playing Clip with source audio. This path measured 60.0 fps and +21.2 ms across three ISO pulses in Windows CI. Program measured 59.86 fps and −3.0 ms in the same run. The local check with the new default recorded the ISO at 59.86 fps and +21.2 ms across all three pulses. It passed pause, resume, seek and rewind with both an audio clip and a video-only clip. Clips that start their ISO paused or lack an audio track use the clocked fallback. [Windows 1080p60 ISO results](https://github.com/diegodella1/LiveForge/actions/runs/47936496903)

Input teardown now flushes the departing mix pads before waiting for their streaming tasks. In an isolated Ubuntu 24.04 build, the chroma project reopened and its recording verified the green key, blue key and disabled key. The build passed the stinger and directional transition checks and the authenticated WebSocket test. The nested scene missed an inset on the first attempt and passed the focused repeat. On Omarchy, replacing an off-air source preserved its identity and both scene references while Program recorded the image and browser input.

The Ubuntu suite at `b20ccd6` still hit a chroma reload timeout. Its backtrace showed an input filter waiting while a scene compositor held a buffer-allocation query. Software layers now allocate their own frames, and the chroma probe checks the restored Preview before taking the scene to Program. Three consecutive recordings in an Ubuntu 24.04 container verified the green key, blue key and disabled key. [Ubuntu timeout and backtrace](https://github.com/diegodella1/LiveForge/actions/runs/47933180883/job/147026754367)

In the Windows routing failure at `a7460a2`, the file-audio receiver inserted silent periods while the recorded AAC packets remained at most 22 ms apart. At `1b6bc3d`, the 120 ms Program delay check matched all three pulses with offsets of 75.9–108.9 ms and missed the 40 ms tolerance on one pulse. The validation branch raises the priority of audio-receive tasks for clips and the input bank on Windows. The routing and configured-delay checks passed at `79f0d86` and `d93ef91`. On `79f0d86`, Windows measured −20.3 ms with no configured delay and +136.3 ms with 120 ms configured across all three pulses. [Windows routing failure](https://github.com/diegodella1/LiveForge/actions/runs/47923106401/artifacts/16107560963) [Windows verification](https://github.com/diegodella1/LiveForge/actions/runs/47929023243/job/147012099099)

At `b20ccd6`, Windows matched all three pulses in both the zero-delay and 120 ms checks. Measured Program offsets ranged from −48.5 to −14.5 ms at zero delay. All three pulses measured +111.0 ms with 120 ms configured. The zero-delay result exceeded the ±40 ms tolerance by 8.5 ms. An additional trace matched all three ISO pulses at −148.8 ms. [Windows audio-delay evidence](https://github.com/diegodella1/LiveForge/actions/runs/47933180883/job/147026753794)

The Ubuntu guest-return failure at `79f0d86` measured a phase inversion in the 1,350 Hz tone halfway through the 200 ms sample. The full-window measurement dropped to 236, although nine of ten 20 ms slices measured above 4,000. The verifier now also measures the median level of the shorter slices and keeps the original full-window check for unexpected tones. Reanalysis of the same capture passed all four guest mixes and Program. The audio timing slip remains visible in the recording. [Ubuntu guest-return evidence](https://github.com/diegodella1/LiveForge/actions/runs/47929023243/job/147012099736)

Conditional automation scripts passed in Ubuntu and Windows installations built from `da72201`. The validation branch also routes Program and stereo audio to compatible DeckLink outputs. A software receiver verified the two tracks and failure isolation at 1080p30 and 1080p60. Physical connector playback, embedded audio, key/fill and external reference are still open. [Automation install checks](https://github.com/diegodella1/LiveForge/actions/runs/47891325029) [DeckLink controls](operations.md#scenes-multiview-and-graphics)

The validation source exposes Program as a 720p30 PipeWire camera on Linux and routes stereo Program audio to a PipeWire loopback microphone. An isolated session verified the Program image, audio on both channels and camera removal. The package built from the microphone fix in `2ce2845` passed clean installation, recording, guest routing, upgrade and uninstall in a local Ubuntu 24.04 container. Meeting-app acceptance on Linux and native virtual devices on Windows remain open. [Virtual device controls](operations.md#scenes-multiview-and-graphics)

The remote panel can send Program and Preview tally to a selected MIDI output and import or export controller profiles. The software test covers held controls, reconnect feedback and profile validation. The package from `e564ce2` also passed the local Ubuntu 24.04 install, recording, upgrade and uninstall checks. Physical controller acceptance remains open. [MIDI controls](operations.md#remote-control)

The M6 plan uses the analyzed 8 h 40 min Channel recording and a one-minute Production rehearsal with four video inputs, four browser inputs, and five simultaneous outputs. Two Ubuntu CI rehearsals with experimental compact transports measured 60.00 fps and absolute A/V offsets up to 15.15 ms at 1080p. The default rehearsal at `d93ef91` reached 46.716–46.781 fps with one matched pulse per output and absolute offsets of 85.65–86.48 ms. At `b20ccd6`, the default run measured 52.442–52.473 fps and a 33–34 ms p95 frame interval. Both Program recordings matched three pulses each. Each RTMP and SRT capture matched two. The maximum absolute offset across all five outputs was 6.12 ms, and all four browser graphics moved. Cadence remained below the 59.5 fps minimum. Reference desktop, physical device and real-provider tests remain open, along with the LiveForge license decision. [Compact rehearsals](https://github.com/diegodella1/LiveForge/actions/runs/47912787667/artifacts/16101464414) [Earlier default rehearsal](https://github.com/diegodella1/LiveForge/actions/runs/47930460620) [Latest default rehearsal](https://github.com/diegodella1/LiveForge/actions/runs/47933227702) [Continuation plan](plan-continuidad-m6.md)

The one-minute RTMP audio-pacing comparison at `b20ccd6` measured 53.385–53.400 fps and a maximum absolute A/V offset of 14.79 ms. Both runs used four logical CPUs on the same Xeon model. The pacing option remains experimental. [RTMP pacing comparison](https://github.com/diegodella1/LiveForge/actions/runs/47934290754)

The compositor now skips pixel conversion when its base layer is fully transparent and carries its frame timing through the canvas. The latest default Production run at `1536566` measured 56.571–56.595 fps on the same Xeon model with four logical CPUs. All five outputs captured at least three matched A/V pulses, with a maximum absolute offset of 27.92 ms. Program A had 205 estimated missing frames, all before it reached the shared encoder. The local canvas and virtual camera checks passed, including hiding and restoring the base while the overlay remained visible. [Production rehearsal](https://github.com/diegodella1/LiveForge/actions/runs/47936141465)

The A420 Program comparison at `55d0740` used an AMD EPYC 9V45 runner with four logical CPUs. The five outputs reached 59.231–59.236 fps, with 46 estimated missing frames each and p95 frame intervals of 17 ms. Every output matched four pulses, with a maximum absolute offset of 18.94 ms. The frame-rate target remains 59.5 fps. The default comparison used a different CPU model. [A420 Production rehearsal](https://github.com/diegodella1/LiveForge/actions/runs/47937499701)

On the same four-CPU EPYC 7763 runner at `d08492e`, BGRA measured 33.18–33.20 fps and A420 measured 54.65–54.67 fps. Neither recording configuration matched an A/V pulse. In a separate EPYC 9V74 run, A420 with RTMP pacing reached 58.05–58.06 fps with a maximum measured offset of 4.27 ms and one incomplete A/V sample per output. Both options remain experimental. [Same-runner format comparison](https://github.com/diegodella1/LiveForge/actions/runs/47938758299) [A420 with RTMP pacing](https://github.com/diegodella1/LiveForge/actions/runs/47938420704)

## Earlier increments

These entries describe their original revisions. Use the current checkpoint above for present status.

## 0.35.0 checkpoint

Added source/master three-band parametric EQ, gate, stereo-linked compressor, sample-peak limiter, independent bypass and gain-reduction meters; per-scene-layer 3D LUTs; and UUID-based Merge transitions between duplicated scenes. A separate processing window keeps controls available beside the mixer. Schema 8 persists the new settings while preserving loading of older projects.

The M2 milestone remains open. Stingers with audio, remaining motion transitions, full bus/channel routing, loudness/true-peak metering, advanced key/color/scopes, hardware qualification and the two-hour Base profile are still required. See [processing verification](validation.md#0350-production-processing-and-merge) for evidence and [operations](operations.md#production-audio-processing) for controls.

### 0.34.4 baseline


The current Windows development build includes input/runtime fixes, independent operator windows, Preview/Program swapping, source/master audio controls, audio-only inputs, interactive browser sources with isolated Windows audio, per-input transport, image/audio/video lists, duration/seek controls, a loading screen, enlarged viewers, ten overlay layers per visual input and RTMP connection/error diagnostics.

The Windows package passed local composition/persistence, timeline/drag, transport/list, mixer PCM, browser interaction/audio isolation, switching/removal, HTTPS, display capture and HEVC checks. A real loopback RTMP receiver received video/audio again after restart while Program recording continued. Full commands, artifacts and limitations are in [validation](validation.md). These checks do not certify every device, real streaming-provider authorization or sustained production loads.

The source and local Windows package are 0.34.4. Consult [Releases](https://github.com/diegodella1/LiveForge/releases) for actually published binaries; Ubuntu evidence from earlier candidates does not establish acceptance of this revision. The repository is maintained in English, including the [operator guide](operations.md), [PRD](../PRD_LiveForge.md), [requirement matrix](requirements.csv), [execution plan](../EXECUTION_PLAN.md) and [changelog](../CHANGELOG.md).

Next gates: run the updated installer CI on both baselines, qualify native camera/window capture and audio devices, repeat sustained A/V measurements under production load, and rehearse two cameras, a shared screen and graphics on Windows 11 and Ubuntu 24.04. M0–M6 and the remaining PRD scope are not marked complete by these functional checks.

## Earlier checkpoints

Historical entries below describe their original revisions; their pending items may have been implemented later. Use the current checkpoint and requirement matrix for present status.

Milestone: M0 in progress, with early M1 and later workflow slices available for local testing. Product target remains PRD 1.2.

- Local source build uses C++20, CMake, Qt Quick and GStreamer.
- The Omarchy preview has live Program/Preview, cut/fade, two camera slots, local clips, PNG and local HTML graphic, T-bar and fade to black, master gain/peak, project open/save, a basic playlist, default audio input, a two-layer scene, a fullscreen Program display, independent segmented Program recordings A and B, an Aux 1 audio route for B, a video-only ISO and one RTMP output.
- Validation lives in [validation.md](validation.md). [Requirements](requirements.csv) tracks platform readiness and tests.
- The local host camera passed a short video probe with hardware access. Version 0.16.0 has development packages for Arch and Ubuntu 24.04. The Ubuntu package installed and launched offscreen in an isolated Noble environment. The Windows workflow and Ubuntu hardware tests remain unrun.
- Next gate: run G0/G1 with a real camera and measured A/V on both reference platforms for 30 minutes, then compare GPU and browser paths in G2. Complete project handling, scene layout, source recovery and the other M1 requirements before accepting the profile.

The next timing task is to preserve clip input PTS through the compositor and quantify startup latency under load. Use the repeated flash/beep harness before and after changing the input path. Two 70-second 0.7.0 controlled runs passed after dropping stale queued compositor frames and gating unused scene inputs. Production certification remains open.

The local file bank now attaches independent inputs and preserves references through reorder, relink and project load. Next, extend the lifecycle to devices and replace the single PiP struct with scene and layer records, keeping existing projects loadable.

The scene renderer now supports two extra configurable layers. Their order, persistence and on-air edit lock were tested in Program recordings. Next, create separate scene records with independent Preview and Program instances, then validate editing one while another remains on air.

Scene A/B now use independent compositor instances and project records. The next functional slice is preserving physical camera assignments and testing disconnect and recovery while another source remains on Program. Dynamic scene creation and nested layers are still open.

The integrated media library now separates stored assets from loaded video and image sources. The source strip and camera panel expose more operating state. Model persistent device identity next and validate hotplug without stopping Program. Shared libraries, network sources and bulk relinking remain open.

Add input now separates cameras, video, images, public HTTPS and local HTML. Browser sources and the existing overlay use isolated renderers. Camera assignments persist when the backend supplies a stable identity, with retries while disconnected. Physical hotplug under active outputs, browser audio and editing, more source types and Windows/Ubuntu qualification remain open.

The operating workspace now has a persistent source column and a build identifier. Projects support in-place save and one previous revision. Autosave and recovery after an abrupt shutdown remain pending.

The operator workspace now uses a horizontal input bank below the monitors and groups the operations for each source in its contextual menu. Graphics and recording controls have their own menus. The workspace keeps its project title and build identifier.

Created video, image and Browser inputs can now change source type in place. Loaded inputs stage a decodable picture before replacement. Scene references and the project library retain the same input identity.

The audio mixer now exposes independent faders, mute and pre-fader peaks for local videos, Clip and the default microphone. Video channels can follow Program transitions or stay on independently. RTMP can retry a dropped destination while Program recording continues. Screen capture, configurable audio devices and additional audio buses remain open for the multicamera profile.

The Linux desktop portal can share a screen or window. Camera slots accept an assigned audio device. The project now supports eight independent overlay cues with editable titles and visual inputs. A Program recording verified a title correction, scoreboard removal and source cut. The production test still needs two cameras and a shared screen on hardware.
