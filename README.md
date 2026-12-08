<p align="center">
  <img src="packaging/linux/liveforge.svg" width="82" height="82" alt="LiveForge logo">
</p>

<h1 align="center">LiveForge</h1>

<p align="center"><strong>A desktop production switcher for live video, audio, graphics and streaming.</strong></p>

<p align="center">
  <a href="https://github.com/diegodella1/LiveForge/releases">Downloads</a> ·
  <a href="#quick-start">Quick start</a> ·
  <a href="docs/operations.md">Operator guide</a> ·
  <a href="CHANGELOG.md">Changelog</a> ·
  <a href="docs/validation.md">Test results</a>
</p>

![LiveForge 0.36.0 with Preview, Program and per-input controls.](docs/images/studio-0.36.0.png)

Prepare a source in **Preview**, take it to **Program**, mix its audio, and record or stream the result. LiveForge runs locally and is built with C++20, Qt Quick and GStreamer. Its source library, mixer, playlists and graphics tools open in independent windows that can stay visible on another monitor.

**Current source version: 0.36.0 — development preview.** The Windows build has passed the local checks listed below. The product targets Windows 11 and Ubuntu 24.04 x86-64; full production acceptance and hardware qualification remain in progress. Published installers and checksums are listed in [GitHub Releases](https://github.com/diegodella1/LiveForge/releases). A locally tested source revision does not imply that installers for both platforms have already been published.

## What is available

| Workflow | Current behavior |
| --- | --- |
| **Inputs** | Cameras, video/audio files, images, image lists, audio/video playlists, public HTTPS pages, local HTML, screen capture, audio devices and RTSP, SRT, HTTP/HLS and RTMP playback sources. RTMP playback uses an ingest service. Store up to 1,000 library entries and keep up to 16 media inputs loaded. |
| **Switching** | Preview/Program, Cut, timed Fade, prepared stingers with audio/cut point, directional Slide/Wipe/Fly, Zoom, Merge between matching scene layers, manual T-bar and Fade to black. After a completed take, the previous Program source becomes Preview. |
| **Playback** | Per-input Play, Pause, Stop, Loop, previous/next, elapsed time, duration and a seek bar. Files restart when taken to Program; audio-only takes preserve the live picture. |
| **Playlists** | Independent image, audio and video lists with add/reorder/remove controls. Images have individual intervals from 1 to 3,600 seconds. Playlist timelines show item durations and the current position. |
| **Composition** | A full-resolution input viewer and up to ten overlay layers per visual input, with position, scale, edge cropping, visibility and opacity. Six scene slots provide scene editing, nesting, saved layouts, color/key controls and per-layer 3D `.cube` LUTs. Circular references are rejected. |
| **Audio** | Source faders, mute and meters; master volume/mute; audio-follow-video; independent audio-only sources; Aux 1, PFL/AFL monitoring, Program audio delay and up to four mix-minus returns. Source/master processing includes three-band parametric EQ, gate, stereo-linked compressor, sample-peak limiter, bypass and gain-reduction meters. |
| **Browser inputs** | Click, drag, text entry, scrolling and page zoom. Windows browser audio has its own channel. Visual-source zoom/framing also applies to files, images and other visual inputs. |
| **Graphics** | Eight independent overlay channels with direct 1–8 input buttons, preferred channels, tally and Follow audio; editable titles, scene/source overlays and local JSON/CSV title data. |
| **Recording** | Independent Program and backup recordings, up to four source ISOs, 1080p30/720p30 recorder profiles, segmented MKV files and timeline manifests. Matching Program output profiles share video encoding. |
| **Streaming** | Four RTMP/RTMPS destinations with independent audio buses, status, throughput, queued video counts, redacted errors and bounded automatic reconnect. A separate SRT output supports caller, listener and rendezvous modes. |
| **Show control** | A global video playlist with trim/preload, scheduled starts, timezone handling, fallback stills and a persistent execution cursor; local shortcuts and authenticated remote control. |
| **Fullscreen outputs** | Two independent windows, each assigned Program or Preview at full resolution on a selected display. |
| **Projects** | Persistent source identities, media references, scenes, input layers, playlists and mixer settings. In-place save, a previous revision, autosave recovery and folder relinking. |

## Quick start

1. Open LiveForge. The loading screen shows startup stages while the media engine initializes.
2. Choose **Color bars** in Preview, then press **Cut** to take it to Program.
3. Use **Add input…** to add a source. Select its card to cue it; use its playback and audio buttons as needed.
4. Click **⛶** on a visual input to open its larger viewer. Enable **Edit layers**, choose a source and click **Add layer**. Drag the outline to move the selected layer, drag its corner to scale, or enter crop/position values. These input-level edits apply live, including when the source is on Program.
5. Open **Audio…** to balance channels and master level. Use a channel’s **FX** button or the master **Processing…** button for EQ and dynamics. Use **Record → Record Program…** for a local test recording.
6. Open **Stream → Streaming settings and status…**, enter the server URL and stream key, and start streaming. Watch the connection state and errors, then confirm the public broadcast on the receiving platform.
7. Save your show from **Project**. Opening a project starts Program on black and leaves recording/streaming outputs stopped. Scheduled playback can resume only for an explicitly armed saved schedule.

Use the **1–8** buttons on a visual input to toggle that overlay channel without changing Preview/Program. **O** uses its preferred channel. The number keys act only on a focused input card. See the [operator guide](docs/operations.md) for detailed workflows.

To rehearse PTZ, timed rundown events, remote controls and live graphics without equipment, use the Windows or Ubuntu installer and the camera-free M5 kit from the same prerelease. The kit includes sample projects, simulated ONVIF and Sony VISCA cameras, and a results sheet. [M5 rehearsal downloads](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m5-rehearsal.1) [Rehearsal guide](examples/m5-rehearsal/README.md)

## Platform support and current limits

<details>
<summary>Audio processing, input layers and streaming controls</summary>

![The production audio window with EQ and dynamics controls.](docs/images/audio-processing.png)

![The enlarged input viewer with position, scale, opacity and cropping controls.](docs/images/input-layers.png)

![Streaming settings with separate server and key fields and persistent connection status.](docs/images/stream-settings.png)

</details>

- The software compositor runs at **1920×1080, 30 fps**. Higher-resolution/frame-rate source files do not change the project output format. Windows clips use software decoding; 4K/60 media can be CPU intensive.
- Windows capture uses DXGI. Individual-window capture is offered only when the installed GStreamer runtime has the required WGC backend; the tested MSYS2 package offers full-screen capture. Linux desktop capture uses the PipeWire portal where available.
- Windows browser sources use installed Edge or Chrome and the packaged Python runtime. Isolated browser audio requires Windows process-loopback support. Linux browser sources use Chromium and Python and currently have no browser-audio channel.
- Browser rendering uses a 960×540 viewport at up to eight updates per second. Public web inputs accept HTTPS on the standard port; local HTML is restricted to resources in its own directory. Authenticated sites, DRM and arbitrary local-network pages are not established capabilities of this build.
- The input/layer limits are functional limits, not a performance guarantee for sixteen HD/4K sources with ten active layers each.
- LUTs use CPU-based trilinear interpolation on SDR BGRA frames; 2–65 point 3D `.cube` tables are supported, without 1D shapers or HDR color management. The audio limiter controls sample peaks, not true peaks. Stingers are predecoded asynchronously, limited to 1080p, ten seconds and a 512 MiB video cache. Program loudness and true-peak meters are available. Complete multichannel routing and sustained M2 qualification remain open.
- GPU rendering, broader routing/bus controls, NDI, meeting integrations, specialized hardware and sustained production qualification remain on the roadmap. See the [requirement matrix](docs/requirements.csv) and [execution plan](EXECUTION_PLAN.md).

## Download and install

Use [GitHub Releases](https://github.com/diegodella1/LiveForge/releases) for published development installers, SHA-256 checksums and SPDX inventories. Select assets actually attached to the release you want to test.

- **Windows x86-64:** run `LiveForge-<version>-windows-x64-setup.exe`, then launch LiveForge from Start. Development installers are unsigned.
- **Ubuntu 24.04 x86-64:** install the DEB with your package manager or `sudo apt install ./liveforge_<version>_amd64.deb`.

Windows bundles Qt, GStreamer plugins and Python. Edge or Chrome is required for browser inputs. Linux browser inputs need Chromium and Python 3.

## Build from source

Install a C++20 toolchain, CMake 3.22+, Ninja, Qt 6.4+ with Core/Concurrent/Gui/Network/Quick/QuickControls2/WebSockets, GStreamer development packages for core, app, audio, video and pbutils, and libebur128 1.2.6 or later. Recording and streaming require plugins from the Base, Good, Bad, Ugly and libav sets.

```sh
cmake --preset release
cmake --build --preset release
./build/liveforge
```

On Windows, use an **MSYS2 UCRT64** shell and run `./build/liveforge.exe`. The [Windows workflow](.github/workflows/build.yml) lists the toolchain packages. Create a setup executable with:

```sh
bash packaging/windows/build-installer.sh
```

Set `LIVEFORGE_PORTABLE=1` to retain a portable folder in `dist/`; `LIVEFORGE_BUILD_DIR` selects a nondefault build directory. On Ubuntu, generate a DEB after building:

```sh
cpack --config build/CPackConfig.cmake -B dist
```

## Verification

The Windows checks cover playback, audio-only takes, image/audio/video lists, seeks, ten-layer composition, project persistence, the viewer and startup/tool windows, mixer levels, browser interaction/audio isolation, RTMP receive/reconnect, a 74.7 MiB HEVC clip, HTTPS and capture. [Validation notes](docs/validation.md) distinguish short checks from hardware and sustained-load acceptance.

For a source build:

```sh
./build/liveforge --system-check
python3 tools/verify_production_processing.py build/liveforge build/check-production-processing
python3 tools/verify_stinger.py build/liveforge build/check-transitions
python3 tools/verify_av.py build/liveforge
python3 tools/verify_input_bank.py build/liveforge build/test-input-bank --layers --dual-scene
```

For a Windows portable package, using PowerShell:

```powershell
python tools/verify_windows_inputs.py dist/LiveForge-0.36.0-windows-x64/liveforge.exe build/check-inputs --ffmpeg-dir C:/ffmpeg/bin --transport --extended
python tools/verify_windows_inputs.py dist/LiveForge-0.36.0-windows-x64/liveforge.exe build/check-canvas --ffmpeg-dir C:/ffmpeg/bin --canvas-only
python tools/verify_windows_inputs.py dist/LiveForge-0.36.0-windows-x64/liveforge.exe build/check-stream --ffmpeg-dir C:/ffmpeg/bin --stream-only
```

Each check needs a fresh output directory. Streaming tests require FFmpeg with native RTMP listener support; `--receiver-ffmpeg` can select a separate receiver binary. Package checks remove development DLL directories from `PATH`; add `--development` only for an unbundled build. The [operator guide](docs/operations.md#build-and-verification) lists the broader suite.

## Repository guide

| Path | Purpose |
| --- | --- |
| `apps/desktop/` | Qt Quick UI, desktop entry point, shortcuts and remote control |
| `core/` | Media graph, input transport/composition, audio, outputs, overlays and rundown |
| `workers/browser/` | Isolated browser rendering and interaction |
| `tools/` | Media, transport, synchronization and package checks |
| `packaging/` | Windows/Linux packaging and component inventories |
| `docs/` | Operations, evidence, requirement tracking and architecture decisions |
| [PRD_LiveForge.md](PRD_LiveForge.md) | Full product requirements and acceptance targets |
| [EXECUTION_PLAN.md](EXECUTION_PLAN.md) | Milestones, dependencies and remaining production gates |

Code, documentation, examples, commit messages and user-facing text are maintained in English.

## Report a problem

Open an [issue](https://github.com/diegodella1/LiveForge/issues) with your OS, version, input type, reproduction steps and active outputs. Include the visible error and whether Preview, Program, audio and recording were affected. Prefer synthetic media or test bars, and remove stream keys and other secrets from shared logs.
