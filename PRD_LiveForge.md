# LiveForge — Product requirements and implementation specification

Version 1.2 · December 3, 2026. English documentation revision: December 4, 2026.

LiveForge is a working name. Code, identifiers, documentation and user-facing text are maintained in English. This document specifies the full product target; it does not claim that every requirement is implemented. Consult [progress](docs/progress.md), the [requirement matrix](docs/requirements.csv) and [validation](docs/validation.md) for current evidence.

## 1. Product decision

Build a live audiovisual production application for Windows and Linux. It must support manually operated multicamera shows and automated linear channels. Remote interviews use Zoom, Teams or Google Meet with different levels of integration.

Every in-scope workflow needs reproducible functional tests. Preview, Program and the mixer retain their operational meanings. LiveForge must have its own visual identity, hierarchy and control layout, as described in §9.

Windows and Linux are first-class targets for the core. Cards, plugins and external services need not have identical support on both. Every capability must declare availability and limitations; a platform limitation must never be presented as a completed feature.

### Final product outcome

An installable general release for Windows 11 and Ubuntu 24.04 supporting four workflows: multicamera production, remote interviews, events with ISO recording, and automated linear channels. Full scope includes P0, P1 and P2. Explicit exclusions in §4.2 and documented conditions in §4.3 define the boundaries. M0–M6 are internal deliveries until release acceptance passes.

Each applicable requirement needs reproducible platform-specific evidence. If a dependency prevents a committed capability, release requires an alternative backend/workflow meeting the same acceptance criteria or an explicit product decision changing approved scope. Recording a blocker is tracking, not acceptance. Final approval requires clean installations, real hardware, rehearsals of all four workflows, and product-owner sign-off.

## 2. Feasibility and limits

This is technically feasible broadcast software. The main challenge is maintaining audiovisual clocking, composition, encoding and failure recovery simultaneously. Codex can implement and verify iterations; capture cards, drivers, GPUs, provider integrations and long sessions require real environments.

Estimate schedules from architecture experiments. This specification is not a performance guarantee for arbitrary computers. Storing 1,000 configured inputs does not imply decoding 1,000 simultaneous 4K cameras. Every performance figure below is a proposed target requiring reproducible measurement.

The engine mixes media locally. Technologies with compatible licenses may be used.

## 3. Users and tasks

| User | Need | Observable outcome |
| --- | --- | --- |
| Live operator | Switch cameras, videos and graphics while controlling audio | Continuous Program and predictable actions |
| Producer | Prepare scenes, guests and rundown | A show ready before going on air |
| Channel operator | Run playlists and contingencies | Continuity when content or sources fail |
| Technician | Configure interfaces, buses and destinations | Diagnostics across the complete chain |
| Overlay developer | Load HTML and data | Updatable transparent graphics |

Priority use cases: interviews with cameras and guests; linear channels with videos and scheduled blocks; local-output/streaming events; ISO recording for editing; and data-driven HTML graphics for television operations.

## 4. Scope and coverage rules

### 4.1 Included in the complete product

Audiovisual inputs; Preview/Program; transitions; overlays; layered scenes; auxiliary mixes; color correction and chroma; audio buses; dual recording; ISO; multiple streaming destinations; physical, NDI, SRT and fullscreen outputs; virtual camera; PTZ; tally; MIDI; shortcuts; activators; automation; scheduling; API; portable projects; multiview; measurement; telestrator; meeting adapters; and data/public-comment tools where providers authorize access.

### 4.2 Explicit exclusions

- A proprietary calling system.
- Instant Replay: sports-oriented circular ingest, slow motion, events and replay operation.
- An animation editor and editable design-file import.

Normal video playback and source delay remain in scope. The scene composition editor remains included even without a title-design application.

### 4.3 Provider-dependent or research-dependent capabilities

Zoom SDK, Teams through NDI, SDI cards, key/fill, OMT, legacy formats, interlacing, audio plugins, editable PowerPoint and specific control hardware. Keep these capabilities in the matrix as research or conditional integrations, with their actual status recorded.

### 4.4 Allowed requirement states

`planned`, `spike`, `in_progress`, `implemented_unverified`, `verified`, `blocked_external`, `unsupported`, `excluded`.

A simulation tests UI/contracts only and cannot establish a real integration as `verified`. Final coverage lists requirement, version, backend, test, evidence, restrictions and state per platform.

## 5. Platforms and capability matrix

Proposed baseline: Windows 11 x86-64 and Ubuntu 24.04 LTS x86-64. Validate dependency versions when establishing the repository. Linux must be tested on Wayland and X11. ARM, other distributions, macOS and production containers are outside the baseline.

| Capability | Windows | Linux | Policy |
| --- | --- | --- | --- |
| Mixing, scenes, files, audio, recording | Native | Native | Required on both platforms |
| GPU | D3D11 first | Vulkan/OpenGL based on experiments | Shared contract, separate backends |
| Webcam | Media Foundation or verified backend | V4L2 | Enumerate actual formats |
| Audio | WASAPI; optional ASIO | PipeWire; ALSA where appropriate | Validate clock and channels |
| Screen capture | Native Windows API | PipeWire portal on Wayland; X11 | Respect user selection |
| HTML | Offscreen CEF target | Offscreen CEF target | Validate alpha and copy cost |
| NDI input/output | NDI SDK | NDI SDK | Redistribution subject to license |
| SRT/RTMP | Yes | Yes | Same product API |
| Zoom | SDK worker to validate | SDK worker to validate | Scope depends on technical validation |
| Teams | External client → NDI | Local NDI receiver; external Teams sender | Do not promise a Linux Teams NDI sender |
| Meet | Window/audio capture | Portal/audio capture | No guaranteed per-participant media integration |
| Virtual camera | Driver or dedicated component | v4l2loopback or verified alternative | Separate, explicit installation |
| SDI | Manufacturer SDK | Manufacturer SDK where available | Certify model, driver and firmware |
| Audio plugins | Subject to format/license | Subject to format/license | No binary equivalence assumed |

The UI queries a proposed `CapabilityRegistry`: `supported`, `available`, `configured`, `reason`, `backendVersion`. Missing optional SDKs must not prevent building the core. Use feature flags and dynamic loading for optional components. These are architecture targets; current deviations are recorded in ADRs.

## 6. Scale targets and acceptance profiles

Proposed functional ceilings, subject to reference-product inventory: 1,000 configured inputs; eight overlay channels; two Program recorders; five streaming destinations; four external routes; four virtual media routes; four SRT routes; two fullscreen outputs. An external route does not automatically equal an encoder or an OS virtual-camera device.

Adapters announce real limits. Renaming a shared resource in the UI does not multiply it. Distinguish project, input, output and encoder resolutions.

| Profile | Proposed load | Required evidence |
| --- | --- | --- |
| M1 switching | 1080p30, camera, clip, fallback image/color, audio, one HTML source, recorder and local stream | Two continuous hours and fault injection |
| Base | 1080p30, four active inputs, two HTML sources, recorder and stream | Two continuous hours in M2 |
| Production | 1080p60, eight active inputs, four HTML sources, two recorders, three streams | Short rehearsals for this release |
| Channel | 1080p30, playlist, overlays, recorder and stream with reconnects | Analysis of the recorded eight-hour rehearsal for this release |
| UHD | 3840×2160p30, four active inputs, two overlays, recorder and stream | Two hours on documented hardware |
| DCI | 4096×2160 | Format and compatible-route test |
| Catalog | 1,000 configured inputs, mostly suspended | Opening, search and editing without blocking the UI |

Before approving a profile, record CPU, GPU, VRAM, RAM, SSD, NIC, OS, drivers and versions. An initial laboratory configuration—not a guaranteed minimum—is a modern eight-core CPU, 32 GB RAM, GPU with 8 GB VRAM and compatible encoder, NVMe storage and wired networking. Measure before recommending purchases.

## 7. Proposed architecture and decision gates

### 7.1 Initial stack

- C++20 and CMake for the core, adapters and desktop.
- Qt 6/QML for UI; review licensing and distribution obligations.
- GStreamer for ingest, decode, conversion, encoding and transport where appropriate.
- A GPU compositor behind a small interface. Validate Qt RHI or another abstraction before committing to a complete renderer.
- Offscreen CEF in a separate process for HTML. Keep privileged web control separate from external pages.
- SQLite for preferences/local indexing; versioned JSON projects with folder or ZIP assets.
- JSON commands with JSON Schema; local HTTP and WebSocket control/events.
- TypeScript only for the remote panel, HTML tools and generated schemas where useful.

Do not implement two complete engines simultaneously. First test camera → texture → composition → encoder on both systems. GStreamer alone does not guarantee texture sharing between D3D11, Vulkan and CEF: measure each boundary and document CPU/GPU copies.

### 7.2 Processes

1. `liveforge-engine`: authoritative state, clock, media graph, composition, buses and routes.
2. `liveforge-desktop`: controls, monitoring and presentation; a UI crash must not stop the engine in the target architecture.
3. `liveforge-browser-worker`: isolated HTML pages, watchdog and quotas.
4. `liveforge-meeting-worker`: Zoom integration with isolated credentials and failures.
5. `liveforge-plugin-host`: third-party audio and untrusted scripting as milestones require.

Outputs/recorders may have workers when experiments justify the cost. Do not claim isolation while a worker error can still stop the main clock.

### 7.3 Media contracts

`VideoFrame`: source ID, PTS, rational duration, clock domain, dimensions, pixel format, primaries, transfer function, matrix, range, alpha, memory type, handle, stride, ownership and synchronization signal.

`AudioBlock`: source, PTS, sample rate, explicit channels/layout, sample count, internal float32 format, buffers, clock domain and discontinuity.

`Source`: enumerate, probe, open, start, pause, applicable seek, stop, close, capabilities, events, statistics and state. `Output`: configure, validate, start, drain, stop, recover. `GpuBackend`: upload, import, composite, convert, export, fence and capabilities.

Use bounded buffers, explicit ownership and per-branch backpressure. A slow output must not block every output. Reuse memory; avoid allocation, disk access and synchronous logging in media callbacks.

### 7.4 Clock and synchronization

Use a monotonic clock. Audio maintains sample continuity; video scheduling aligns PTS to the production clock. Wall time is for schedules and metadata only. Preserve rational frame rates, including 30000/1001 and 60000/1001.

Resample drifting sources with bounded correction and metrics. Define late-frame, missing-frame and discontinuity policies. Do not fix drift by periodically restarting the entire pipeline. Delay controls declare their range, resource cost and effect when changed live.

### 7.5 Architecture gates

- **G0:** build and play a video test pattern with audio on both OSes.
- **G1:** real camera + file + composition + 30-minute recording with measured A/V.
- **G2:** texture transfers, hardware encoding, HTML alpha and copy measurements.
- **G3:** NDI/SRT ingest with loss/reconnect without blocking Program.
- **G4:** authorized Zoom integration and separately verified return paths on Windows/Linux.

Each gate produces an ADR, minimal runnable code, results, limits and a decision. Resolve or adapt a failed backend before building extensive UI on top of it.

## 8. Detailed functional requirements

P0 means operational foundations; P1 advanced production; P2 complete scope. Priorities order implementation; all remain in scope. The execution matrix assigns milestones according to dependencies.

### 8.1 Projects and assets — PRJ

- PRJ-001 [P0]: Create, open, save and Save As; versioned format with stable UUIDs, atomic writes, previous-save backup and autosave recovery.
- PRJ-002 [P0]: Project resolution, rational FPS, audio rate, bus names and routes. Validate changes requiring an output restart.
- PRJ-003 [P0]: Asset catalog with relative/original paths, optional hash and state. Relink individually or by folder without losing in/out points or layers.
- PRJ-004 [P1]: Portable package with manifest and selected assets; exclude keys and tokens.
- PRJ-005 [P1]: Import/export device and shortcut settings separately from projects; migrations and missing-device detection.
- PRJ-006 [P1]: Edit undo/redo must not silently reverse streaming or recording actions. Keep live-action history separate.
- PRJ-007 [P1]: Recover after abrupt termination without automatically resuming public broadcasts by default. Unattended mode requires a previously configured policy.

Acceptance: a Windows project opens on Linux using relative paths. Unavailable assets remain identified and configured without preventing the rest of the project from loading.

### 8.2 Inputs — IN

- IN-001 [P0]: Supported USB cameras/capture cards; enumerate resolutions, FPS, pixel formats and associated audio. Explain busy or disconnected devices.
- IN-002 [P0]: Video/audio files through codecs actually available. Target MP4/MOV/MKV containers and build-dependent H.264/PCM/AAC; do not promise every profile based on extension.
- IN-003 [P0]: Play/pause/stop, seek, loop, in/out, backend-supported playback speed, elapsed/remaining time and end-of-media actions.
- IN-004 [P0]: PNG/JPEG, solid color, black, bars and test audio. Preserve PNG alpha.
- IN-005 [P0]: Screen/window capture with configurable cursor and resize handling; visible Wayland permission state.
- IN-006 [P1]: NDI discovery, source selection, audio, metadata/tally and loss/reconnect. Distinguish HX reception from HX transmission capability.
- IN-007 [P1]: Library-supported SRT caller/listener/rendezvous, latency, stream ID, passphrase stored as a secret and network metrics.
- IN-008 [P1]: RTSP and HTTP/HLS reception; RTMP through an explicit listener/ingest service. An RTMP output URL is not a working receiver.
- IN-009 [P0]: Local/remote HTML with alpha, viewport, FPS, refresh, reload, mute, zoom and interactive input in edit mode.
- IN-010 [P1]: Image sequences and alpha stingers; slideshows with duration and transitions.
- IN-011 [P1]: Device, file and network audio inputs and audio extraction from audiovisual sources; channel remapping.
- IN-012 [P1]: Derived inputs from Preview, Program and internal outputs; prevent graph cycles.
- IN-013 [P2]: Documents/presentations: native PDF/images; PPTX through conversion or capture. Editable PowerPoint animation playback is not guaranteed on Linux.
- IN-014 [P2]: Configurable video delay with bounded memory/disk; visible discontinuities and lost history. This is not Instant Replay.
- IN-015 [P2]: Track DVD/legacy formats with explicit feasibility and limits; do not bypass protections or depend on nonredistributable libraries.
- IN-016 [P2]: Research OMT SDK, platforms and license; implement an adapter if viable or retain a documented blocker.
- IN-017 [P0]: Lifecycle `offline → opening → ready → playing/paused → reconnecting/error`; configurable source placeholders.
- IN-018 [P1]: Suspend unused sources, prewarm and limit thumbnails. Program, ISO and referenced sources retain resources according to dependencies.

Acceptance: disconnecting a camera during streaming preserves the rest of the mix. Reconnection restores its identity without duplicating the input. A failed HTML source must not freeze the engine.

### 8.3 Mixer and transitions — MIX

- MIX-001 [P0]: Preview is independent of Program; selecting Preview does not change the broadcast.
- MIX-002 [P0]: Cut and automatic fade with duration in frames/milliseconds; manual T-bar with continuous progress.
- MIX-003 [P1]: Individually specified wipe, slide, zoom, fly and equivalent motion transitions, with easing and direction.
- MIX-004 [P1]: Stinger with cut point and audio; prewarm before enabling TAKE.
- MIX-005 [P1]: Merge scenes using layer UUID correspondence; specify position, scale and alpha interpolation.
- MIX-006 [P0]: Fade to black with independent audio policy, unambiguous indication and controlled reversal.
- MIX-007 [P0]: Define cancellation/completion of an active transition; a second TAKE must not create undefined state.
- MIX-008 [P1]: Configurable Quick Play: transition, playback and restart policy without unexpected jumps.
- MIX-009 [P1]: Auxiliary Preview/Program mixes with their own transitions and routing.

Acceptance: a prewarmed cut takes effect within two production frames at p95 on reference hardware. This excludes network and external-display latency.

### 8.4 Layers, composition and effects — COMP

- COMP-001 [P0]: Scenes with input-referencing layers; z-order, position, scale, crop, 2D rotation, alpha, anchor and aspect fit/fill/stretch.
- COMP-002 [P0]: Visual editor with selection, guides, safe areas, alignment and numeric values; safe Preview editing.
- COMP-003 [P1]: Eight independent overlays with order, input, duration and transitions; activation does not change Program selection.
- COMP-004 [P1]: Nested scenes and layer flattening with explicit audio/transform contracts; validate a DAG and document maximum depth.
- COMP-005 [P1]: Chroma/luma key, tolerance, softness, despill, masks and matte preview.
- COMP-006 [P1]: Exposure/gain, contrast, saturation, balance, lift/gamma/gain and supported 3D LUTs; per-effect bypass.
- COMP-007 [P1]: Waveform, vectorscope and histogram with bounded analysis cost.
- COMP-008 [P2]: Masks, borders, shadows and 2.5D virtual layouts with virtual-camera motion. Proprietary set import is not implied.
- COMP-009 [P1]: Basic text, clock, countdown, ticker and scoreboard through HTML or native components; API/data updates.
- COMP-010 [P2]: Telestrator with stroke, color, thickness, erase and clear; independent output layer and optional authenticated remote control.
- COMP-011 [P0]: Initial SDI/HD/SDR Rec.709 pipeline with explicit range/matrix; Rec.601 where appropriate. HDR/advanced management requires ADRs and tests; no silently incorrect conversion.
- COMP-012 [P2]: Adapter-specific interlacing/deinterlacing with field dominance; acceptance uses test patterns, not metadata alone.

Acceptance: alpha edges without halos, chroma without contaminating lower layers, and nested scenes without recursive feedback.

### 8.5 Audio — AUD

- AUD-001 [P0]: Internal float32, 48 kHz baseline and resampling of other input rates.
- AUD-002 [P0]: Gain, fader, mute, monitoring solo, pan/balance, phase inversion, peak/RMS meters and clipping indication.
- AUD-003 [P0]: Master, monitor and nameable auxiliary buses. Initial product target: at least seven auxiliaries, checked against the reference audit.
- AUD-004 [P1]: Per-source/channel matrix; mono, stereo and output-supported multichannel buses with explicit pre/post-fader routing.
- AUD-005 [P0]: Optional audio-follow-video, fades and rules for scenes sharing an input.
- AUD-006 [P1]: Positive synchronization delay; negative compensation only by buffering video or other routes, never a fictitious negative delay.
- AUD-007 [P1]: Parametric EQ, compressor, limiter and gate with bypass, persistent settings and gain-reduction measurement.
- AUD-008 [P1]: Validated integrated/short-term loudness and true peak with configurable targets.
- AUD-009 [P0, M2/M4]: Per-remote-destination mix-minus. Verify identifiable routing signals in M2 and real participant returns in M4. Prevent sending meeting audio back to its own link or duplicating voices by mixing combined and individual feeds.
- AUD-010 [P1]: PFL/AFL, monitor-device selection and loss alerts. Solo must not mute Program without an explicit mode.
- AUD-011 [P2]: Isolated third-party plugin host, platform-specific formats and compatibility list; automatic bypass on crash.
- AUD-012 [P1]: Multitrack audio in recordings/ISOs with a manifest relating tracks, buses and sources.

Acceptance: a two-hour flash/beep test stays within ±40 ms A/V on a certified profile. Verify mix-minus with participant-specific tones, not casual listening alone.

### 8.6 Recording and MultiCorder — REC

- REC-001 [P0]: Record Program to a selected path with codec, bitrate/quality, FPS, resolution and audio-bus presets.
- REC-002 [P1]: Two independent Program recorders; stopping one does not stop the other.
- REC-003 [P1]: Selected-source ISO recording with configurable pre/post processing and estimated cost.
- REC-004 [P0]: Fault-tolerant container, segmentation and safe finalization. Validate MKV or fragmented MP4; optional later remux without re-encoding.
- REC-005 [P0]: Disk-full, invalid-path and encoder errors affect only their recorder; preserve streaming and already-written media.
- REC-006 [P1]: Size/duration limits, segment continuity and names with UTC plus local offset in the manifest.
- REC-007 [P1]: Storage, throughput and encoder preflight; calculated GB/hour with margin.
- REC-008 [P1]: Separate PCM/WAV, multitrack, timecode or a common metadata/manifest timeline.
- REC-009 [P2]: Mezzanine presets compatible with available codec licenses.

Acceptance: forced termination leaves earlier segments playable, with loss bounded to the active segment according to container behavior. Verify by playback and timestamps.

### 8.7 Streaming and outputs — OUT

- OUT-001 [P0]: Generic RTMP/RTMPS URL/key configuration; redact secrets in UI, logs and exports.
- OUT-002 [P1]: Up to five independent destinations with start/stop, state, bitrate, frames and per-destination retries.
- OUT-003 [P1]: Four independently configured SRT routes with metrics. Expose route/encoder/destination relationships.
- OUT-004 [P1]: Four external video routes from Program, Preview, mix, input or multiview, with selectable audio bus.
- OUT-005 [P1]: Two fullscreen outputs on selected displays; hotplug/resolution changes must not stop Program.
- OUT-006 [P1]: Named NDI outputs with tally and backend-supported alpha/multichannel audio.
- OUT-007 [P1]: Four internal virtual routes publishable to adapters, distinguished from OS virtual webcams.
- OUT-008 [P2]: Virtual camera/audio for meeting applications. Explain driver/permission requirements and verify a real installation before claiming support.
- OUT-009 [P2]: SDI/HDMI through certified cards, modes, embedded audio, key/fill and external reference where hardware/SDK support them.
- OUT-010 [P1]: Monitorable LAN output with documented endpoint, tested clients and stated latency. Third-party product names are not compatibility guarantees.
- OUT-011 [P1]: Multiple bitrates through explicit encoders and hardware-session preflight; share a bitstream only when parameters match.
- OUT-012 [P0]: Bounded reconnect backoff, jitter, cancellation and count; destination failures must not block composition or recording.

Acceptance: disconnect one destination for 60 seconds and recover it while others continue. Authentication errors must not cause indefinite retries without feedback. Two destinations alone do not establish two-machine redundancy.

### 8.8 Guests and meetings — MTG

Common model: `MeetingSession`, `Participant`, `MediaTrack`, `ReturnRoute`, `PermissionState`. Separate stable identity from display name; rebind inputs on reconnect. Received resolution depends on provider, account, network and session; do not guarantee individual 1080p feeds.

- MTG-001 [P1]: Prioritize Zoom. Run separate Windows/Linux spikes for human-operated joining, media permissions, participant selection, screen sharing and lifecycle.
- MTG-002 [P1]: Distinguish Meeting SDK from Video SDK; the latter does not imply access to existing Zoom meetings.
- MTG-003 [P1]: Evaluate SDK/RTMS permitted use and cost. Use Meeting SDK for operated applications and RTMS for authorized ingest where applicable; do not assume RTMS supports audiovisual returns.
- MTG-004 [P1]: Video return through a verified SDK capability or virtual device; audio through validated mix-minus. Raw-media reception alone is insufficient.
- MTG-005 [P1]: Denied/revoked permissions preserve placeholders and explain recovery; do not bypass capture notices or host controls.
- MTG-006 [P1]: Teams through NDI from a supported client/configuration; select feeds/labels and ingest actual available audio. Do not claim isolated audio when the sender provides only a mix.
- MTG-007 [P1]: Linux receives NDI from a compatible Teams machine on the network; document the external-sender dependency.
- MTG-008 [P1]: Meet through window/audio capture, window selection, crop and return. This receives the visible composition, not guaranteed individual feeds.
- MTG-009 [P0]: Generic capture is an explicit Zoom/Teams fallback; label it as capture rather than native integration.
- MTG-010 [P1]: Before broadcast, check permissions, return audio, echo, screen sharing, names, connectivity and consent.
- MTG-011 [P1]: Keep credentials outside projects; short-lived tokens, OAuth where appropriate and secure credential signing where required. Never ship client secrets in the binary.

Acceptance: four real guests, one reconnect, mute, camera-off and screen sharing, without duplicated audio or echo. Validate audio/returns independently of video. Eight Zoom guests are an extended profile subject to measured limits.

The December 3, 2026 source review recorded an announced January 15, 2027 shutdown of Meet Media API, so this design does not depend on it. Recheck provider documentation before implementation. The meeting REST API is not a substitute for real-time media access.

### 8.9 Playlists, rundown and channel operation — AUTO

- AUTO-001 [P0]: Ordered clips, duration, in/out, loop, next and completion actions. Missing media must not block the whole list.
- AUTO-002 [P1]: Rundown events for transitions, overlays, clips, audio and waits; per-item state and future editing without changing the active event.
- AUTO-003 [P1]: Local-time/IANA-zone scheduling with stored UTC instant and original rule; explicit nonexistent/repeated-time, timezone-change and clock-jump policies.
- AUTO-004 [P1]: Hard/soft starts, manual hold and fallback; visible priorities/conflicts before activation.
- AUTO-005 [P1]: Clip-end, transition, state-change and time triggers; debounce, recursion limits and loop protection.
- AUTO-006 [P1]: Macros of validated commands, pause, conditions, timeout and error handling; safe cancellation.
- AUTO-007 [P2]: Restricted scripting API in an isolated process with CPU/memory budgets; no arbitrary scripts in real-time callbacks.
- AUTO-008 [P1]: Unattended channel mode with preloaded slate/video fallback, source watchdog, retries and explicitly configured startup policy.
- AUTO-009 [P1]: Dry runs list actions without broadcasting or changing real destinations.
- AUTO-010 [P1]: Persist execution/cursor; do not replay confirmed actions after restart. Idempotence prevents duplicate recordings or TAKEs.

Acceptance: a 24-hour schedule with missing media, failed sources and late events uses fallback and logs decisions. A process watcher is not broadcast failover between machines.

### 8.10 Data, HTML and social content — DATA

- DATA-001 [P1]: Local/HTTP JSON/CSV with refresh, timeout, schema and last-valid-value handling; map values to text/properties.
- DATA-002 [P1]: Special text in external data must never execute engine commands.
- DATA-003 [P1]: HTML graphics receive data through a secure per-source namespace; hot reload in Preview and promotion to Program.
- DATA-004 [P2]: Public-comment ingest through authorized APIs, moderation queue, approve/remove and overlay display; no universal social-network access promise.
- DATA-005 [P1]: Original HTML templates for lower third, ticker, clock and basic scoreboard, with existing-widget integration documentation.

### 8.11 Control, PTZ and tally — CTRL

- CTRL-001 [P0]: Local/global shortcuts where the OS permits, conflict handling, UUID assignments and learning mode.
- CTRL-002 [P1]: MIDI input/output, feedback, debounce and importable profiles.
- CTRL-003 [P1]: HTTP/WebSocket with stable commands, authentication, versioned events and responsive remote panel.
- CTRL-004 [P1]: Certified VISCA-over-IP/ONVIF PTZ: pan/tilt/zoom, speed, presets and state; validate protocol variants.
- CTRL-005 [P1]: Configurable movement inhibition for on-air cameras and warning before preset recall.
- CTRL-006 [P1]: Consistent Program/Preview tally for shared sources/scenes, NDI and configurable hardware adapters.
- CTRL-007 [P2]: Stream Deck/controller integration through public protocols, MIDI or dedicated plugins; do not depend on Windows DLLs for Linux.
- CTRL-008 [P1]: Activators update lights/faders/controllers on state changes; reconnect restores current state, not only future events.

## 9. Operator experience

Apple and Dieter Rams are references for clarity, precision and restraint. LiveForge should feel carefully designed from installation through on-air operation. Visual design, icons and interface organization must be original.

- **Hierarchy:** prioritize Program and broadcast state. Keep Preview, audio and transitions in predictable positions. Reserve accent colors for meaningful states/actions; critical states also need distinguishable text or icons.
- **Clarity:** recognizable control names with visible effects/states. Explain settings that restart a source or interrupt an output. Alerts identify the problem, affected scope and available action.
- **Progressive density:** the initial view supports preparation and live operation. Routing, effects, automation and diagnostics open in contextual panels that can remain visible. Keyboard operation, configurable shortcuts and saved layouts must not move critical controls during a show.
- **Original visual system:** reusable Qt/QML typography, spacing, icons, contrast, focus, states and motion. Apply them to installation, first launch, empty states, errors and recovery. Use brief orienting motion and support small displays and OS scaling.

### 9.1 Main window

Organize around Program, Preview and the source bank. CUT, AUTO, duration, T-bar and FTB remain available live. Master audio, recording, streaming and overall state stay visible. Open the inspector, advanced mixer, rundown, outputs and guests as needed. Detailed metrics are accessible from overall status; critical alerts remain visible when their panel closes.

### 9.2 Interaction rules

- Preview/preparation must not change Program without TAKE or an explicit live-edit control. Input-level live edits must be clearly identified as affecting every use of that source.
- Keep recording/broadcast indicators visible; failure and activity must not look alike.
- Confirm actions that interrupt an active broadcast or replace a project, except in an explicitly configured operator mode.
- Provide an emergency fallback/black and profile-dependent mute shortcut.
- Avoid keyboard-capturing modal dialogs during normal operation.
- Support UI scaling, keyboard navigation, visible focus and non-color-only state cues.
- Save/restore layouts. Target a full 1920×1080 workspace and usable 1366×768 operation through panels.
- Maintain the current UI and repository in English. Keep localization structurally possible without blocking architecture on it.

### 9.3 Input configuration

Target tabs: General, Playback, Transform, Layers, Color/Key, Audio, Triggers, PTZ, Diagnostics. Separate live-editable properties from source-restarting changes. Show estimated cost and negotiated formats, not only requested values.

### 9.4 UX acceptance

On each OS, test with at least one experienced production operator and one person new to LiveForge. Supply work objectives and fixtures; record success, help requests, mistakes, time and blockers:

1. Install, open an example project and locate Program, Preview, recording and streaming.
2. Add a camera, clip and graphic; prepare/take a shot, adjust audio and record. Preparation must not alter Program.
3. Identify a disconnected camera and failed stream, determine what remains on air, and recover.
4. Open routing/rundown and return to operation; repeat critical actions by keyboard and with OS scaling.

Both user profiles must complete critical tasks without assistance in the final rehearsal. Fix and repeat any accidental on-air change, ambiguous critical state or keyboard lock. Check 1366×768 legibility and the full 1920×1080 workspace.

## 10. Data model and API

Entities: Project, Asset, Source, Scene, Layer, Mix, OverlayChannel, AudioBus, AudioRoute, OutputRoute, EncoderProfile, Recorder, StreamDestination, MeetingSession, ScheduleEvent, Macro, Shortcut, DeviceBinding and Capability.

Illustrative project example, not the current on-disk schema:

```json
{
  "schemaVersion": 1,
  "id": "project-uuid",
  "name": "Interview",
  "video": {"width": 1920, "height": 1080, "fps": {"num": 30000, "den": 1001}, "colorSpace": "rec709"},
  "audio": {"sampleRate": 48000},
  "sources": [{"id": "cam-1", "type": "camera", "deviceBinding": "studio-cam", "fallback": "slate-1"}],
  "scenes": [{"id": "scene-1", "layers": [{"id": "layer-1", "sourceId": "cam-1", "z": 0}]}],
  "mixes": [{"id": "main", "preview": "scene-1", "program": "slate-1"}],
  "secretReferences": []
}
```

Use real UUIDs in production; short example IDs improve readability only. Secret references contain identifiers, never values.

Illustrative command:

```json
{"protocolVersion":1,"requestId":"uuid","command":"mix.transition","params":{"mixId":"main","targetId":"scene-1","type":"fade","durationFrames":15},"expectedRevision":42}
```

Responses distinguish `accepted` and `completed` and include request ID, revision and structured errors. Events include sequence, engine instance ID, monotonic timestamp and revision. Clients request a snapshot after sequence loss. Repeated request IDs are deduplicated within a documented idempotency window.

Minimum errors: DEVICE_UNAVAILABLE, FORMAT_UNSUPPORTED, PERMISSION_DENIED, PROVIDER_PERMISSION_REQUIRED, RESOURCE_EXHAUSTED, OUTPUT_AUTH_FAILED, DISK_FULL, GRAPH_CYCLE, REVISION_CONFLICT, TIMEOUT and CAPABILITY_UNAVAILABLE.

Proposed REST: `/api/v1/state`, `/capabilities`, `/devices`, `/projects`, `/commands`, `/health`; WebSocket `/api/v1/events`. Prefer named pipes or Unix-domain sockets for the local engine. Network control is disabled by default and limited to loopback unless remote operation is explicitly configured. The development panel's current `/v1/state` and `/v1/action` endpoints are documented in the operator guide.

## 11. Security and isolation

Use control tokens, operator/read-only roles and origin allowlists. Do not bind every interface by default. LAN control requires explicit configuration, authentication and TLS or a documented proxy.

External HTML must not access engine files, secrets, commands or privileged networking. Validate URLs/assets. Local overlay sites require explicit origin policies. Limit page size, FPS, memory and restart count.

Validate project packages against path traversal, ZIP bombs and malicious assets. Use OS secret storage where available or a documented encrypted alternative. Redact logs and exclude meeting passwords from bundles.

Isolate scripts/plugins with clear permissions and cancellation. No cloud telemetry by default. Diagnostic exports must be reviewable before sharing and exclude keys and personal media.

## 12. Performance, reliability and observability

Initial targets to confirm on certified hardware:

- 16.67 ms frame budget at 60 fps; compositor p95 below 70% of the Production-profile budget.
- Prewarmed cuts/commands within two frames p95; local UI responses below 100 ms p95, excluding asset loading.
- Measure late, dropped and duplicated frames per branch/reason. Do not hide duplicates to report zero loss.
- Continuous A/V offset within ±40 ms; report discontinuities separately.
- Bounded queues with occupancy metrics; no destination imposes unbounded backpressure on Program.
- Stable memory after warm-up: assess multi-hour net growth, reject unexplained sustained growth and set absolute thresholds after establishing a baseline.
- Browser/meeting-worker restart without engine restart. Engine failure interrupts output; recovery is not seamless continuity.
- Project saving must not block the audiovisual thread.

Structured logs include UTC, monotonic time, process, source/output and request ID. Metrics include CPU/GPU frame time, encode time, queue depth, underruns, resampling ratio, networking, reconnects, storage space and write speed. Provide a bounded diagnostic event history, quotas, rotation and actionable explanations.

## 13. Failures and expected behavior

| Event | Expected action | Preserve |
| --- | --- | --- |
| Camera disconnected | Placeholder and reconnect | Identity, scene and other sources' audio |
| HTML blocked | Bounded worker restart | Program and other overlays |
| Destination network lost | Reconnect that branch | Recording and other destinations |
| Disk full | Stop affected recorder and alert | Broadcast and finalized files |
| Audio plugin crash | Policy-controlled bypass or route mute | Engine and other buses |
| GPU device lost | Attempt recovery; report interruption | Project and logs |
| UI crash | Engine continues; UI reconnects in target architecture | Broadcast and recording |
| Zoom permission revoked | Policy-controlled mute/freeze and explanation | Local production |
| Missing clip | Skip or configured fallback | Rundown continuity |
| Duplicate command | Deduplicate | Exactly one real action |

Do not automatically cut to an unexpected camera when another fails. Define per-source and per-production fallback priorities explicitly.

## 14. Tests and acceptance criteria

### 14.1 Verification layers

Unit tests cover mixing math, transforms, graphs, clocks, routing, idempotency and migrations. Integration tests exercise real pipelines/recovery. End-to-end checks operate reference files. Hardware-in-loop covers capture, PTZ, tally, GPU and SDI. Provider tests use authorized accounts separately from public CI.

Original fixtures include frame-counter bars, synchronized flash/beep, premultiplied/nonpremultiplied alpha, VFR/CFR clips, different color matrices, identifiable multichannel tones, corrupt files and degraded networks. Preserve seeds/configuration for reproducibility.

### 14.2 Mandatory scenarios

- **AT-001:** 1080p camera, file, transparent HTML and audio; cut, fade, record and stream to a real local receiver.
- **AT-002:** change Preview without affecting Program; verify output hashes/frame counters.
- **AT-003:** simultaneous overlays and acyclic nested scenes; compare final frames with a defined tolerance.
- **AT-004:** two-hour A/V/drift measurement with a source using another clock.
- **AT-005:** dual recording, multiple destinations and ISO; stopping one branch preserves others.
- **AT-006:** network, disk, source, browser and UI failures according to §13.
- **AT-007:** mix-minus with participant-specific signals and verified Program returns.
- **AT-008:** open the same package on Windows/Linux and migrate earlier schemas.
- **AT-009:** load 1,000 configured inputs without activating them all; measure time/resources.
- **AT-010:** short rehearsals of the full Production profile and analysis of the recorded eight-hour Channel rehearsal for this release. Report actual durations, maxima, percentiles, losses and discontinuities.
- **AT-011:** Wayland/X11 capture permissions, cancellation, window changes and restart.
- **AT-012:** secrets absent from exports, logs and crash reports; reject unauthenticated API requests.
- **AT-013:** keyboard/MIDI cause exactly one action and restore feedback on reconnect.
- **AT-014:** late schedule events, restart and timezone changes without duplicate actions.
- **AT-015:** clean-machine installation on each OS without development tools or optional SDKs; explain unavailable capabilities.

### 14.3 Definition of Done

Each requirement needs real implementation, error handling, applicable persistence, relevant tests, documentation and per-OS status. Compilation alone is not validation. Linux CI does not certify Windows or hardware. Mark unexecuted manual checks `not_run` with a reason.

Every release includes versions, SBOM, installers, changelog, capability matrix, results and known limits. Complete-product acceptance requires auditing the full scope.

## 15. Capability inventory and traceability

Maintain `docs/requirements.csv` with `id,behavior,priority,windows_status,linux_status,test_id,evidence,dependency,notes,milestone`.

Audit the reference product's official v29 manual and accessible screens in an authorized installation. Record differences between v29 and the current commercial comparison; do not silently add later features to the v29 reference. Record names/behavior without copying visual assets.

Audit presets, video controls, clocks, categories, input pause, overlays, performance/decoder options, every input type, layers, triggers, audio plugins/buses, recording fault tolerance, outputs/key-fill, per-destination streaming, LAN, shortcuts/activators, PTZ/tally, scripting, data, multiview, social tools and telestrator. Mark exclusions rather than removing them.

This audit is the first product task; a summarized purchase-page feature list is not an exhaustive specification.

## 16. Implementation milestones

The [execution plan](EXECUTION_PLAN.md) defines dependencies, milestone tests and installable-product approval.

### M0 — Inventory and spikes

Deliver the matrix, ADRs, dependency probes, audiovisual test pattern, GPU/HTML benchmarks and Zoom/hardware plans. Acceptance: G0/G1 on both OSes and measured risks. This phase must produce more than mockups.

### M1 — Operational vertical slice

Camera, file, image/color, audio, Preview/Program, cut/fade, layered scene, HTML, persistent project, basic UI/diagnostics, recording and test-receiver RTMP. Pass AT-001/002, the two-hour M1 switching profile and separate camera/RTMP disconnection tests on both OSes. Measure A/V and recording/Program continuity.

### M2 — Production composition and audio

Eight overlays, nested scenes, chroma/color, stinger/merge, buses, DSP, audio-follow-video and mix-minus. Pass the two-hour Base profile, AT-003/004, identifiable mix-minus routing, alpha checks and shared-source audio deduplication.

### M3 — Transport and multiple outputs

NDI/SRT/RTSP, external routes, fullscreen, independent encoders/destinations, second recorder and ISO. Isolate failures, provide resource preflight and validate profiles per backend.

### M4 — Meetings

Platform-verified Zoom, Teams NDI and Meet capture; participant identity, screen sharing and returns. Do not promise controls providers do not expose. Pass AT-007 and permission/reconnect scenarios.

### M5 — Channel operation and control

Rundown, scheduling, fallback, macros, data, remote control, MIDI, PTZ, tally and LAN monitoring. Use the recorded Channel rehearsal for release evidence.

### M6 — Advanced coverage and certification

Telestrator, virtual sets, virtual camera, SDI/key-fill, plugins, legacy and remaining adapters. Certify Windows/Linux and agreed hardware, close the requirement matrix, verify clean installs, supply operations documentation and rehearse all four production workflows. Product-owner approval follows §1 and the execution plan.

Dependencies may change the sequence through ADRs; never mark future features complete. Estimates are unreliable before M0. Reassess remaining work from complexity/evidence after each milestone.

## 17. Target repository organization

This is the target architecture, not a statement that all directories already exist:

```text
apps/desktop/
apps/engine/
apps/remote-control/
core/clock/
core/graph/
core/video/
core/audio/
core/state/
core/commands/
adapters/capture/
adapters/network/
adapters/outputs/
adapters/meetings/
workers/browser/
workers/plugins/
schemas/
assets/original/
tests/unit/
tests/integration/
tests/e2e/
tests/fixtures/
tools/diagnostics/
tools/benchmarks/
packaging/windows/
packaging/linux/
docs/adr/
docs/requirements.csv
docs/capabilities.md
docs/validation.md
docs/progress.md
CMakePresets.json
AGENTS.md
README.md
```

Provide development/release builds and OS/compiler presets. Pin dependencies by version/hash. Do not download proprietary SDKs without authorization or accepted terms. Document optional installation and detect components without hardcoded personal folders.

CI targets formatting/lint, compilation and unit tests on Windows/Linux, software integration fixtures, and supported sanitizer jobs. GPU/SDK/hardware jobs use dedicated runners with diagnostic artifacts. Test clean installation before release. A software fallback is not a GPU benchmark.

## 18. Distribution and licensing

Target a Windows installer and native Linux package. Consider AppImage/Flatpak only after validating GPU, device, SDK and permission access. Optional headless engine operation does not imply desktop capture without a graphical session.

Inventory licenses for Qt, GStreamer/plugins, any FFmpeg use, CEF, NDI, Zoom, codecs and manufacturer SDKs. Define linking/redistribution policy per component. Technical availability alone does not authorize bundling ASIO, virtual-camera drivers or plugins. Include SBOM and third-party notices.

Do not claim signing without a real certificate. Document unsigned development distribution and a real signing plan. Updates must not restart an on-air application without an explicit operator decision.

## 19. Risks and pending decisions

| Risk | Impact | Required resolution |
| --- | --- | --- |
| Excess CPU/GPU copies | Late frames and heat | G2 benchmark before scaling |
| Zoom SDK/policies | Blocked or costly integration | Validated SDK/RTMS spike |
| Driver differences | Environment-dependent support | Device/backend matrix |
| Heavy HTML | Resource use or crashes | Isolation, quotas and fallback |
| Audio drift | Unsynchronized Program | Clocking, resampling and long tests |
| Encoder-session limits | Outputs fail to start | Preflight and explicit fallback |
| Extensive UI without an engine | Apparent rather than real functionality | Runnable vertical slices |
| Unaudited legacy scope | Incomplete coverage | Traceable inventory |
| Licensing | Distribution blocked | Per-dependency ADR |
| Unexpected automation | Incorrect on-air changes | Dry-run, idempotency and permissions |

Final name, primary GPU, certified capture devices, typical active-source count and priority resolution do not block M0. Defaults: local desktop application, Windows/Linux x86-64, 1080p first, local data, no mandatory account and no telemetry.

## 20. Instructions for Codex contributors

1. Read this specification and any applicable AGENTS.md before modifying the repository.
2. Inspect existing files and preserve user changes. Create a minimal skeleton only for an empty repository; do not unnecessarily replace an existing project.
3. Maintain progress, requirements and ADRs, separating verified facts, targets and hypotheses.
4. Begin with M0 and M1. Do not attempt the entire PRD in one response or substitute a mockup for implementation.
5. Deliver real media functionality in each vertical slice. Use local stream receivers; do not broadcast publicly by default.
6. Never fabricate metrics or connection states. Identify fixture/test modes explicitly.
7. Keep shared interfaces and OS adapters; guard platform-specific includes.
8. Do not invent provider APIs. Consult current official documentation when implementing integrations.
9. Keep credentials and restricted SDKs out of Git. For missing dependencies, provide a probe and actionable message while continuing independent work.
10. Maintain the build and relevant tests. Record untested platforms; Linux cross-compilation does not prove Windows execution.
11. Document failure/recovery behavior during implementation.
12. At handoff, state changes, execution steps, tests, limits and the next concrete task. Update progress without turning pending work into claimed results.
13. Leave a reproducible checkpoint when context runs low; resume from the first incomplete requirement without restarting completed work.
14. Do not reduce scope for convenience. Record technical changes in ADRs and update the matrix when blockers arise.

### Suggested initial prompt

```text
Implement the project in PRD_LiveForge.md.
Inspect the workspace and read existing instructions first.
Work on M0 and the first M1 vertical slice: a real cross-platform
audiovisual engine, not a mockup. Document architecture and capabilities.
Test a pattern, audio, composition and recording on the available platform.
Configure Windows 11 and Ubuntu 24.04 x86-64 builds/CI.
State exactly which platforms and hardware were tested.
Continue implementable tasks until there is a runnable slice.
Do not use public broadcasts or real credentials as defaults.
Update docs/progress.md with commands, evidence and next steps.
```

### Suggested continuation prompt

```text
Read PRD_LiveForge.md, applicable AGENTS.md files, docs/progress.md and ADRs.
Inspect the actual repository state. Continue the first incomplete
requirement in the current milestone. Preserve scope and contracts;
implement, run relevant tests and update evidence.
Do not replace real integrations with mocks.
```

## 21. Initial concrete backlog

| ID | Task | Dependency | Observable completion |
| --- | --- | --- | --- |
| BOOT-01 | Repository/toolchain inventory | None | Reproducible report |
| BOOT-02 | CMake presets and two-OS CI | BOOT-01 | Builds on both runners |
| BOOT-03 | Project/Command schemas | BOOT-01 | Valid/invalid case checks |
| ENG-01 | Monotonic clock and rational FPS | BOOT-02 | Scheduler tests |
| ENG-02 | Video pattern and PCM tone | ENG-01 | Verifiable real file |
| ENG-03 | Source lifecycle and bounded queues | ENG-01 | Isolated source failure |
| GPU-01 | Baseline renderer on both OSes | ENG-02 | Real composited frame |
| IO-01 | Camera and file ingest | ENG-03 | Real capture/playback |
| AUD-01 | Master mixer and resampling | ENG-02 | Tones and measured A/V |
| REC-01 | Fault-tolerant recording | GPU-01/AUD-01 | Playable segments |
| UI-01 | Preview/Program and CUT/FADE | GPU-01 | Commands change output |
| WEB-01 | Isolated CEF alpha | GPU-01 | Real overlay and isolated crash |
| NET-01 | Local-receiver RTMP | REC-01 | Received/analyzed stream |
| PROJ-01 | Save/load and relink | BOOT-03 | Round trip and cross-platform paths |
| QA-01 | M1 switching rehearsal/diagnostics | Integrated M1 | Two-hour per-OS sync/fault report |

## 22. Sources and currency

The original specification records a December 3, 2026 source review. Architecture, UX, performance and milestone proposals are project decisions, not vendor promises. The English revision preserves that dated record rather than asserting a new provider audit.

- [NDI platform considerations](https://docs.ndi.video/all/developing-with-ndi/sdk/platform-considerations)
- [NDI SDK and supported formats](https://ndi.video/for-developers/ndi-sdk/)
- [GStreamer Vulkan plugin](https://gstreamer.freedesktop.org/documentation/vulkan/index.html)
- [Zoom Meeting SDK](https://developers.zoom.us/docs/meeting-sdk/)
- [Zoom Windows raw media](https://developers.zoom.us/docs/meeting-sdk/windows/default-ui/advanced-features/raw-data/)
- [Zoom Linux raw media](https://developers.zoom.us/docs/meeting-sdk/linux/default-ui/advanced-features/raw-data/)
- [Zoom Linux SDK and policies](https://developers.zoom.us/docs/meeting-sdk/linux/)
- [Zoom RTMS](https://developers.zoom.us/docs/rtms/)
- [Teams NDI/SDI production](https://learn.microsoft.com/en-us/microsoftteams/use-ndi-in-meetings)
- [Google Meet release notes](https://developers.google.com/workspace/meet/release-notes)

Revalidate SDK documentation and permissions when implementing integrations. The exact Qt/GStreamer/CEF/GPU combination and licensing still require M0 ADRs.
