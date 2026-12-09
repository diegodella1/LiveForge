# Changelog

These entries describe source revisions. Check [Releases](https://github.com/diegodella1/LiveForge/releases) for published binaries and [validation](docs/validation.md) for test scope.

## 0.36.1

- Clip zoom and pan now apply a complete crop rectangle between frames while keeping the overlay output at 1080p.
- Move, crop and resize live input layers with transparent margins. Draw on Program using the transparent telestrator.
- The switcher keeps the T-bar visible, stacks input cards in vertical rows and provides settings on each card. Cue overlays on the input card and take them from the transition bar.

- New operator sessions start with one Black input. Schema 27 preserves the visible built-in inputs, empty scene collections and generated solid-color sources while retaining older-project support.
- Added editable solid-color inputs, including live color updates, duplication and portable project storage without image assets.
- Added per-input Close controls that remove cards and source references, release source resources and take affected content off air. Active ISO/direct outputs and transitions are checked before any changes.
- Added About LiveForge with runtime versions, searchable GStreamer plugin metadata and installed third-party notices.

- The Aux 1 mixer allows 20 ms for late audio buffers to reduce short audio dropouts during concurrent output.
- Prepare production measures capacity for independent software H.264 encoders. Recording storage estimates include a 10% reserve.
- Rundowns can combine clips, supported transitions, overlay takes and hides, source and master audio changes, and waits. Inspect a dry run, edit future cues during playback and resume a saved cursor after restart.
- ONVIF camera controls accept HTTP Digest challenges with SHA-256 or legacy MD5.
- Camera PTZ controls for ONVIF UsernameToken and Sony-framed VISCA over UDP, with position, jog speed, preset confirmation and configurable Program movement inhibition.
- Schedule dry runs show local and UTC start times, conflicts, clip trims and fallback actions. Schedule recovery retains confirmed decisions and resumes from the saved clip cursor.
- Playlist playback skips clips that stop delivering video for seven seconds. A preloaded local video can serve as the fallback and resumes when taken to Program.
- The **Network stream…** input accepts RTSP over TCP, SRT, RTMP/RTMPS playback, HTTP media and HLS playlists.
- The studio can start at 1080p60 with `--video-rate 60`. Verification reports measure actual cadence and gaps under the selected workload.
- Preview and Program expose a histogram, luma waveform and vectorscope. Video tally follows visible inputs through nested scenes and live overlays.
- Added original local HTML templates for a lower third, ticker, clock and scoreboard.
- Local HTML inputs can prepare per-source JSON snapshots in Preview. The scoreboard reads its values from the snapshot, and projects store the prepared values using schema 20.
- Added a local Program telestrator with selectable stroke color and width, eraser, clear and an independent live tally. Hiding the layer preserves its drawing for the current project session.
- Video pickers expose local MPEG Program Stream files, with a system check for the MPEG-2 and AC-3 playback components.
- Windows and Ubuntu validation installers include SPDX inventories with package hashes and source revisions. See the [M6 validation plan](docs/plan-continuidad-m6.md) for the exact tested builds, open profile checks and hardware acceptance.

## 0.36.0 M5 rehearsal prerelease

- Local HTML graphics accept live JSON and CSV from files or HTTP endpoints. Field mappings can update an on-air graphic, and the source retains its last valid snapshot when a feed fails.
- Windows x64 and Ubuntu 24.04 x64 installers include SHA-256 checksums and SPDX inventories. The camera-free kit includes live scoreboard, mixed rundown and simulated PTZ exercises. [M5 rehearsal downloads](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m5-rehearsal.1) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48157766427)

## 0.36.0 M6.17 prerelease

- Network decoders refresh pipeline latency as tracks reconnect. RTSP and HTTP checks verified picture and sound recovery during Program recording.
- Opening a project closes the Internal routes editor so an edit from the previous project cannot be applied to the newly opened one.
- The Windows and Ubuntu installers include their SPDX inventories and SHA-256 checksums. The camera-free M5 kit accompanies both. [M6.17 downloads](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.17) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48072469539)

## 0.36.0 M6.16 prerelease

- Four project-saved internal routes bind a picture to a stereo audio bus and can be published through SRT or optional NDI. SRT destinations using the same internal route share its encoder.
- SRT can send a Multiview picture with live Preview and Program and the project's assigned input cells.
- Windows and Ubuntu installers and the camera-free M5 kit are available with SHA-256 checksums. [M6.16 downloads](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.16) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48063849477)

## 0.36.0 M6.15 prerelease

- Each SRT destination can select Program, Preview, a loaded video input or a scene, with an independent choice of audio bus.
- Reloading an off-air local HTML input keeps its existing picture until the updated page has rendered with the saved JSON data.
- Single-file WAV playback retains the decoder between loops to reduce gaps around file boundaries.
- The camera-free M5 tests cover clock jumps, mixed-cue recovery and simulated PTZ, tally and MIDI. [M6.15 installers and M5 kit](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.15) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48047382428)

## 0.36.0 M6.14 prerelease

- The Preview scene inspector can show the selected layer’s alpha matte and reduce green or blue spill on that layer.
- The mixer reads gain-reduction meters from cached audio processors during project reload.
- Untrimmed Clip picture is scheduled 20 ms earlier on Windows and Ubuntu to reduce the measured Program-to-ISO flash gap. [M6.14 installers and M5 kit](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.14) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48035406818)

## 0.36.0 M6.13 prerelease

- Program and ISO recorders can save additional stereo audio buses as separate 24-bit PCM tracks in each Matroska segment. The recording timeline identifies the tracks, buses, and ISO source.
- Four independently controlled SRT outputs expose connection and traffic metrics per route. Each RTMP or SRT route can select its own audio bus. Up to five RTMP and SRT outputs can run together.
- With the optional GStreamer NDI plugins and vendor runtime, LiveForge can receive a named or directly addressed NDI source and send Program picture with stereo audio from Program or a selected Aux bus.
- The camera-free M5 kit covers mixed rundown cues, simulated ONVIF and Sony VISCA, and loopback TSL tally. Windows and Ubuntu CI verified the exact installers for recording, upgrade and removal. [M6.13 installers and kit](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.13) [Installer verification](https://github.com/diegodella1/LiveForge/actions/runs/48022425091)

## 0.36.0 M6.12 prerelease

- Rounded masks over opaque video blend onto black before conversion. Transparent layers retain alpha.
- Finalized recording timelines use the next segment's confirmed opening time when a rollover reports a stale close time.
- Verified recorded MPEG-2 and AC-3 playback in the Windows installation, including top-field-first and bottom-field-first material. [M6.12 installers and test kit](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.12)

## 0.36.0

- Input cards expose overlay buttons 1–8, active/pending tally and a preferred channel. `O` toggles the preferred channel; number keys act only on the focused card. Takes preserve the underlying Preview/Program selections.
- Overlays accept scenes, test sources and input compositions. Audio-follow-video includes audible overlay sources once, even when the same input appears on multiple channels or in Program. Live scene overlays keep their editing protections.
- Prepared file stingers with straight alpha, an explicit cut point, independent audio gain and reusable decoded media. Preparation is asynchronous and bounded to 1080p, ten seconds and a 512 MiB video cache; unavailable stingers cannot start an automatic take. Cut remains available.
- Directional Slide, Wipe and Fly, plus centered Zoom, use smoothstep easing. Wipe reveals the original image without stretching it. Completed transitions restore full-size geometry and exchange Preview/Program.
- Two independently closable fullscreen outputs can each show full-resolution Program or Preview on a selected monitor. Display loss closes the affected window; physical hotplug qualification remains open.
- Schema 9 persists preferred overlay channels, stinger paths/timing/gain and transition direction. Older projects still load; projects using these features require a compatible version.
- Normal mixing retains native input geometry and avoids redundant compositor renegotiation. Engine message batches are bounded and latency updates are coalesced to keep the interface responsive while rebuilding projects.
- Added real Program pixel/audio, transition and Windows interface checks. M2/M3 sustained profiles, complete audio routing and hardware/platform acceptance remain open.

## 0.35.0

- Source and master production audio: three-band parametric EQ, gate, stereo-linked compressor and sample-peak limiter. Independent bypass controls, persistent parameters and gain-reduction meters in a separate processing window.
- Per-scene-layer 3D `.cube` LUTs with trilinear interpolation, alpha preservation, bypass, undo, relative project paths and on-air editing protection.
- Merge transitions interpolate position, size and opacity for matching layer UUIDs in duplicated scenes. Unmatched/different-crop layers fade; a second Take is ignored while the transition completes, then Preview and Program swap.
- Schema 8 protects projects using the new processing/LUT/Merge settings from being opened by older builds that would ignore them. Older projects remain readable.
- Windows metadata discovery follows the software-decoder playback policy; playlist duration and seek checks passed under the composition workload.
- New real-buffer and recorded-output checks cover audio transfer functions, limiting, bypass, LUT pixels/alpha, project restore and Merge behavior. These are development checks; the full M2 milestone remains open.

## 0.34.4

- Startup loading screen with initialization stages.
- Full-resolution input viewers and up to ten overlay layers per visual input, with movement, scaling, cropping, opacity and visibility.
- Persistent input compositions, circular-reference rejection and protection for referenced sources.
- File duration discovery, elapsed-time displays, seek bars and playlist timelines. Seeking preserves playback state; live updates do not interrupt dragging.
- Separate RTMP/RTMPS server and key fields, a persistent status panel, throughput, reconnect count and redacted errors.
- Local RTMP recovery tested while Program recording continued, plus composition, playback, audio, browser and Windows capture checks.
- Updated the README, operator guide, PRD, execution plan, requirement descriptions and examples in English, with current screenshots and explicit platform/test limits.

## 0.34.3

- Per-input Play, Pause, Stop, Loop, previous/next, mute and volume controls.
- File restart on take; audio-only takes preserve the live picture.
- Independent image lists and audio/video playlists, item ordering/removal and per-image intervals.
- List order, intervals, selection and loop settings saved with projects.

## 0.34.2

- Master gain/mute and independent input audio channels, including audio-only files, devices, system capture and supported network audio.
- Loaded-media limit increased to 16.
- Browser click/drag/keyboard/scroll interaction, page zoom and progressive loading.
- Isolated Windows browser audio and visual-input zoom/framing.

## 0.34.1

- Windows video, browser and screen-input fixes and required runtime packaging.
- Input removal controls and independent operator windows.
- Previous Program source moved to Preview after completed transitions.

## 0.34.0 and earlier

Earlier revisions introduced scene editing/nesting, color/key controls, libraries, monitoring, independent recording/ISO outputs, SRT/RTSP, scheduling, recovery, shortcuts, remote control and title data. See [development checkpoints](docs/progress.md), [historical validation](docs/validation.md) and Git history.
