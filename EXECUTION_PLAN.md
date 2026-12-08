# LiveForge — Execution plan

Updated for the 0.36.0 development source. The final product is an installable release accepted on Windows 11 and Ubuntu 24.04. Coverage is measured against the [PRD](PRD_LiveForge.md), [requirement matrix](docs/requirements.csv) and four production workflows below. M0–M6 deliver runnable increments and accumulated evidence; hardware and authorized-account validation are part of the work.

## Current checkpoint

The M5 rehearsal prerelease ships Windows x64 and Ubuntu 24.04 x64 installers from `3133898`. The Windows and Ubuntu jobs completed clean installation, recording, project-preserving upgrade and uninstall checks. The camera-free kit covers live graphics feeds, scheduled cues, simulated PTZ and loopback TSL tally. [M5 rehearsal downloads](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m5-rehearsal.1) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48157766427)

The verified M6.17 prerelease ships Windows x64 and Ubuntu 24.04 x64 installers from `851180e`. It improves network input recovery and closes the Internal routes editor when opening a project. The English camera-free M5 kit includes scheduled mixed cues, simulated ONVIF and Sony VISCA, and loopback TSL tally. Source and installer checks cover clock jumps, startup hold and recovery without replaying confirmed cues. [M6.17 prerelease](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.17) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48072469539) [Camera-free kit](https://github.com/diegodella1/LiveForge/releases/download/v0.36.0-m6.17/LiveForge-M5-camera-free-test-kit.zip)

Channel evidence comes from the analyzed 8 h 40 min recording and a separate one-minute rehearsal of restart, fallback and RTMP recovery. Short Production runs using the default A420 compositor and RTMP audio pacing met the five-output cadence and A/V targets on Ubuntu and one Windows runner class. Both CI platforms completed the two-hour Base availability test. Ubuntu held 30 fps. Windows averaged 29.968 fps, with video gaps up to 800 ms. Throughput on slower Windows machines, reference desktop validation, physical devices and authorized guest accounts remain open. The product owner deferred the LiveForge license decision. [Windows Production result](https://github.com/diegodella1/LiveForge/actions/runs/48000708652) [Two-hour Base reports](https://github.com/diegodella1/LiveForge/actions/runs/48002600947) [Development checkpoint](docs/progress.md) [M6 evidence](docs/plan-continuidad-m6.md)

| Area | Available for testing | Remaining work |
| --- | --- | --- |
| Show preparation | Missing-media checks, runtime diagnostics, storage estimates, short write-speed and software H.264 capacity probes, project recovery and relinking | Sustained destination throughput and hardware encoder-session qualification |
| Inputs and playback | Windows video/web/display fixes, up to 16 loaded inputs, audio-only sources, per-input transport, image/audio/video lists, seeks and durations | Wider codec/device qualification, configurable source profiles, sustained high-load measurements |
| Composition | Six scenes, nesting/cycle rejection, scene color/key/LUT controls with green/blue despill, stinger/motion/UUID-based Merge transitions and direct 1–8 overlay takes, an HTML ticker, input viewers and ten input overlay layers with transforms/crop, safe-area guides in Preview and the input viewer | GPU rendering and the remaining advanced effects |
| Audio | Source/master gain and mute, independent Program and seven nameable auxiliary buses with independent per-send level and pre/post-fader taps, selectable device outputs, per-input and per-bus stereo channel maps, Follow video, PFL/AFL, Program delay and loudness/true-peak meters, four mix-minus returns, source/master EQ/dynamics and separately identified PCM tracks in Program and ISO recordings | Multichannel routing, isolated plugin compatibility and hardware validation |
| Transport | Four RTMP/RTMPS destinations and four SRT destinations, with a combined maximum of five active RTMP and SRT destinations. Optional NDI input and output, RTSP/SRT/HTTP/HLS and ingest-service RTMP inputs, and two Program/Preview fullscreen windows. M6.16 supports SRT Multiview and four project-saved picture and audio routes for SRT and NDI. | Native NDI interoperability and tally, concurrent output throughput, and reference-platform Production cadence and synchronization |
| Guests | Four independently excluded audio returns | Zoom/Teams/Meet integrations, persistent participant identity and video returns |
| Control and automation | Authenticated panel, HTTP v1 actions and WebSocket events, browser MIDI learning, tally feedback and portable MIDI profiles, scheduled starts/preload, mixed rundown cues, persistent cursor, title feeds and ONVIF/Sony VISCA PTZ controls | Physical MIDI and PTZ checks, global shortcuts and NDI tally |
| Distribution | Versioned 0.36.0 Windows and Ubuntu installers with SPDX inventories. CI covers install, first launch, recording, update and uninstall. | Qualify the exact release candidate on both reference desktops and obtain product-owner approval |

The source library can hold 1,000 entries with up to 16 loaded. The source count attainable with ten layers per input depends on resolution and reference hardware. Current input transforms apply live and are labeled accordingly. Scene-inspector edits retain their off-air protections.

## Milestones and completion gates

| Milestone | Dependencies | Delivery | Evidence required to close |
| --- | --- | --- | --- |
| **M0 — Feasibility** | Both OSes, camera, GPU and toolchain | Inventory, builds/CI, ADRs and test harness | G0/G1 on both OSes; measure G2 GPU/HTML paths and resolve backend design before scaling M1 |
| **M1 — Basic live production** | M0 and validated G2 design | Preview/Program, cut/fade, camera, clip, fallback, audio, scene, transparent HTML, projects, recorder and RTMP | AT-001/002/006/008/011; two-hour M1 switching profile on both OSes, measured A/V and camera/network failures during recording/streaming |
| **M2 — Composition and audio** | M1 | Overlays, nested scenes, effects, transitions, buses, DSP and mix-minus | AT-003/004 and two-hour Base profile; shared-source audio without duplication and identifiable return exclusions |
| **M3 — Transport and recording** | M2 and G3 | NDI/SRT/RTSP, multiple destinations, auxiliary/fullscreen outputs, second recorder and ISO | AT-005/006/009; short rehearsals of the full Production load for this release, route isolation, frame/tail losses, recovery and synchronization |
| **M4 — Guests** | M2, NDI reception from M3, Zoom G4 | Documented Zoom/Teams/Meet ingest and returns | AT-007 with four real guests, reconnect, permissions, mute, screen sharing and mix-minus |
| **M5 — Channel and control** | M1–M3; can advance while M4 is qualified | Rundown, schedules, fallback, macros, data, API, remote control, MIDI, PTZ and tally | AT-012/013/014 and analysis of the recorded eight-hour Channel rehearsal, including restart, missing media, late events and recovery without replaying confirmed actions |
| **M6 — Installable product** | M1–M5 and release dependencies resolved | Advanced features, installers, operations documentation, migrations, licenses/SBOM and certification | AT-010/015, applicable profiles, UX §9.4, clean install/update/uninstall and product-owner approval |

G3 transport faults, G4 Zoom, licensing and hardware availability can be investigated from M0. Record backend decisions in ADRs. Estimate milestones after dependencies and performance are measured, then reassess at each gate. Do not treat an external blocker as completion of committed scope.

For the current release, the product owner replaced the 72-hour Channel gate with analysis of the operator-stopped rehearsal that ran for over eight hours and waived the eight-hour Production run. Use short rehearsals to measure the full 1080p60 Production load. Record unmet performance or synchronization targets in the release evidence.

## Delivery sequence

1. **Scene editing and operator desk.** Direct Preview manipulation, keyboard operation and persistent output states; stable scene/layer identities; create/duplicate/rename/reorder; crop/rotation/scale/alignment; edit undo/redo, saved layouts and take/fallback shortcuts. Reopen older projects preserving assignments, edit an off-air copy while another scene stays live, and verify keyboard takes in recorded output at 1366×768 and 1920×1080.
2. **Capture and recovery.** Complete platform screen/window pickers and cursor support, device/output states, autosave, preflight and folder relinking. Test window selection, resize, closure and re-sharing while recording; recover interrupted projects with outputs stopped; rehearse two cameras, one screen and three graphics on both desktop baselines.
3. **Composition and production audio.** Nested-scene cycle detection, transitions/stingers, key/color/scopes, overlay order/duration/transitions, clocks/tickers and JSON/CSV data; buses, source/channel matrix, PFL, A/V delay and processing. Verify shared-source audio, final frames, identifiable routes and sustained Base-profile synchronization.
4. **Professional outputs and ISO.** Independent sessions/destinations, NDI/SRT input/output, RTSP input, Multiview/fullscreen/auxiliary outputs, simultaneous source-audio ISOs, common timeline and disk/encoder preflight. Test destination loss and storage failure while unaffected outputs continue; qualify Production load and begin GPU investigation alongside capture work.
5. **Remote interviews.** Build on the audio matrix for mix-minus, participant identity and recovery. Investigate Zoom permissions on both OSes early. Integrate Teams through authorized NDI and Meet through capture/audio per the PRD. Rehearse four guests, shared screens, mute, loss/reconnect and participant-specific returns.
6. **Channel and control.** Extend playlists into editable rundown events with preload, trims, schedules, priorities, fallback and persistent execution. Add dry-run, macros, authenticated API/panel, MIDI, PTZ and tally. Analyze the recorded Channel rehearsal and verify missing media, late events, restart and reconnect without duplicate confirmed actions.
7. **Advanced coverage and release.** Finish remaining in-scope adapters, virtual outputs, SDI/key-fill, plugins, legacy formats and operator tools. Audit all requirements and run final acceptance against the exact binaries to be distributed.

## Historical development increments

These entries record earlier work; current availability is summarized above. Historical limitations are not claims about the latest implementation.

| Revision | Increment and evidence |
| --- | --- |
| 0.22 | Per-scene undo/redo, Aux 1 sends and multiple ISOs. Local checks recorded two distinct-audio ISOs alongside Program and received RTMP/SRT concurrently while preserving recording after RTMP loss. |
| 0.23 | Separate PFL monitoring device/level and recorder manifests sharing an engine clock for Program, backup and ISO. |
| 0.24 | Nested scenes with cycle protection and one audio contribution per shared source; AFL; SRT caller/RTSP-over-TCP input recovery; Program/ISO pulse comparison. |
| 0.25 | Independent 1080p30/720p30 profiles, recorded-frame accounting, Aux 1 source exclusion/listening and future-playlist editing/dry runs. |
| 0.26 | Shared video encoding for matching Program profiles and required/optional runtime diagnostics. Ubuntu update/start/uninstall checked while preserving a project. |
| 0.27 | Four independent guest returns, playlist advance and recording-tail measurement. Each return requires an output device. |
| 0.28 | Persistent trims and separate next-clip audio/video preload; recorded-cut and preload-regeneration checks. |
| 0.29 | Segment durations, return to previous Program, timezone-aware scheduled starts, execution logging and saved-cursor recovery. |
| 0.30 | Scheduled first-clip preloading and reuse for hard starts; preloaded fallback still after playlist exhaustion on failure. |
| 0.31 | Assignable local shortcuts with conflict/focus checks; per-layer Preview color, bypass and undo, verified through output and project restore. |
| 0.32 | Green/blue video key with tolerance and on-air protection; corrected stale timestamps in keyed clip paths. |
| 0.33 | Pending-start editing with stable IDs; Program SRT listener with sequential receiver checks; source filters, persistent Multiview assignments, saved layouts, histogram and Program delay. |
| 0.34.0 | Remote panel/API, browser MIDI learning, data-linked titles, luma key and additional SRT modes in the development candidate. |
| 0.34.1–0.34.4 | Windows input/runtime fixes, independent tools, Preview/Program swap, mixer/audio-only/browser work, per-input transport/lists, loading screen, viewer/layers, timelines and RTMP diagnostics. See [changelog](CHANGELOG.md) and [validation](docs/validation.md). |

### Timing evidence and remaining qualification

- An Omarchy 60-second six-output synthetic run measured about 30.01 fps across four recorders. A 130-second test with 48 ms Program audio delay paired 13 pulses at +6.8 to +9.5 ms. Physical calibration and long profiles remained open.
- A 0.30 synthetic run was interrupted after fourteen one-minute segments each for Program and ISO. Its 28 Program samples ranged from −85.7 to −18.3 ms; the worst pulse had 1.5 ms ISO A/V and Program video 87 ms behind ISO video. The ±40 ms target was not met by that run.
- A 0.31 Ubuntu 24.04 runner completed 30 minutes and all 60 Program/ISO pulses, with Program offset between −40 and −30 ms. [Run](https://github.com/diegodella1/LiveForge/actions/runs/47274326066) · [Artifacts](https://github.com/diegodella1/LiveForge/actions/runs/47274326066/artifacts/15813289607)
- The 0.32 runner also passed its synthetic 30-minute check. [Run](https://github.com/diegodella1/LiveForge/actions/runs/47279132197) · [Artifacts](https://github.com/diegodella1/LiveForge/actions/runs/47279132197/artifacts/15816471118)
- The isolated Ubuntu 0.33 candidate opened with essential plugins missing and explained them; with only `alpha` missing it disabled keying. A short sync check measured −30.9 ms on three pulses. Combined output tests finalized four recordings after RTMP loss and decoded two sequential SRT receivers. Parallel tests pushed Program recorders below 30 fps; the isolated repeat measured 30.05–30.07 fps without estimated inter-frame gaps.

Repeat combined tests under sustained load and with physical sources on both reference desktops. Qualify dedicated guest-return devices and complete the Production transport routes. GPU, cameras, native desktops, provider accounts and specialized devices require access to the relevant environments. Keep software-contract evidence separate from hardware/provider acceptance.

## Guest integration investigations

- **NDI/Teams:** connect a GStreamer receiver to an authorized NDI sender, interrupt it, and verify video/audio recovery during recording. Check SDK redistribution terms. Use a supported Teams client/admin-enabled production configuration. Verify whether per-user feeds repeat meeting audio and route a single mixed-audio input when appropriate. [GStreamer NDI](https://gstreamer.freedesktop.org/documentation/ndi/) · [SDK distribution](https://docs.ndi.video/all/developing-with-ndi/sdk/software-distribution) · [Teams production guidance](https://support.microsoft.com/en-us/teams/calls-devices/broadcasting-audio-and-video-from-microsoft-teams-with-ndi-and-sdi-technology)
- **Zoom:** perform G4 per OS with a Meeting SDK application and authorized test host. Measure participant video/audio and screen sharing with active permissions/consent. Revalidate Linux audio-runtime requirements and use one input when ingesting a combined meeting mix. [Windows raw media](https://developers.zoom.us/docs/meeting-sdk/windows/default-ui/advanced-features/raw-data/) · [Linux raw media](https://developers.zoom.us/docs/meeting-sdk/linux/default-ui/advanced-features/raw-data/)
- **Meet:** qualify the PRD's window/audio-capture path with application audio available. Rehearse screen sharing, capture loss and restore while Program and returns stay active.

These are investigation steps, not claims of completed provider integrations. Recheck current documentation at implementation time.

## M0 work order

1. Inventory repository, toolchains, computers and devices: CPU/GPU/memory, drivers, capture/audio, storage and network. Record gaps per platform.
2. Establish CMake presets/CI and a frame-counter pattern with synchronized audio pulses. Record reproducible artifacts, versions and commands.
3. Run G0/G1 using the same methodology on both OSes: camera/file ingest, composition, 30-minute recording, A/V/drift and late/duplicate-frame measurements.
4. Run G2 with representative HTML, alpha and hardware encoding. Measure copies, frame times and stability; select platform backends before expanding renderer/UI scope.
5. Audit committed capabilities and assign milestones while tests run. Prioritize hardware/account/laboratory access by the tests it enables. Obtain representative projects and equipment from the product owner.

## UI work throughout implementation

- **M0:** establish the visual language and prototype show preparation, live operation and output recovery while engine experiments proceed.
- **M1:** apply QML components to the real engine; verify states, keyboard, scaling and understandable camera/network errors.
- **M2–M5:** add routing, guests and rundown in their milestones and repeat critical workflows after new controls/panels.
- **M6:** rehearse installation, first launch and operation on both OSes against PRD §9.4; fix and retest blockers before installer approval.

## Input bank and layer model

1. Persistent input identity, name, state, visual order and portable path; add/duplicate/rename/reorder/relink/play/pause/remove. Verify two independent file inputs keep the correct recorded layers after reordering and reopening.
2. Extend lifecycle/recovery to cameras, audio, screen and network, preserving references through source replacement. Separate stored catalog entries from active decoders. Test disconnect, device change, pause and reopening while healthy branches continue.
3. Preserve old PiP projects while separating scene identity, layer identity and source reference. Support position, size, crop, opacity, visibility and order. Prepare scene edits in Preview; label explicitly live input edits. Verify composition/audio for scenes sharing sources.
4. Add canvas/keyboard manipulation, alignment, safe guides and nested-scene cycle rejection. Measure CPU/GPU cost and degradation under large loads; repeat usability checks on Windows/Ubuntu.

Track COMP-001/002/004, PRJ-003 and each input requirement independently. A file-bank reference test does not close device lifecycle or the complete editor requirements.

## Requirement tracking and release approval

Each matrix row links requirement, test, revision, backend, per-OS state and evidence. Cross-cutting requirements are checked at the first enabling milestone and again on the final candidate. Progress records what ran, where and what remains. For blocked integrations, identify provider/hardware, operational impact and the decision needed to close the gap.

Test the same candidate binaries intended for distribution on clean systems with certified devices. Use representative media, graphics, shortcuts and hardware, and resolve failures preventing the expected outcomes.

| Production workflow | Required outcome |
| --- | --- |
| Multicamera show | Prepare, cut/fade, mix audio/graphics, stream and record; camera/destination loss preserves healthy branches |
| Remote interview | Assign sources, return audio without echo, show screen sharing and recover reconnecting guests through documented platform routes |
| ISO-recorded event | Playable synchronized Program/ISOs, required outputs, and isolated recorder/destination failure |
| Linear channel | Analyze the recorded eight-hour rehearsal. Verify scheduling, overlays, missing-media fallback and resume without replaying confirmed actions |

General-release approval requires versioned installers; clean install/first launch/update with preserved projects/uninstall; documented devices/drivers/optional dependencies; audited P0/P1/P2 evidence on both platforms; applicable performance/recovery rehearsals; installation/operations/diagnostic guides; original examples; migration notes; changelog, manifest, SBOM, licenses and platform limits; and product-owner sign-off. Failures preventing broadcast, recovery, synchronization or playback of committed recordings require correction and another rehearsal.
