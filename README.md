<p align="center">
  <img src="packaging/linux/liveforge.svg" width="84" height="84" alt="LiveForge logo">
</p>

<h1 align="center">LiveForge</h1>

<p align="center"><strong>A desktop switcher for live video, audio, graphics, recording, and streaming.</strong></p>

<p align="center">
  <a href="#downloads">Downloads</a> ·
  <a href="#quick-start">Quick start</a> ·
  <a href="#what-you-can-do">Features</a> ·
  <a href="#build-from-source">Build from source</a> ·
  <a href="#documentation">Documentation</a>
</p>

<p align="center">
  <img src="docs/images/studio-0.36.0.png" width="1100" alt="LiveForge studio with Preview and Program monitors, source cards, and switcher controls">
</p>

Cue sources in **Preview**, switch them to **Program**, and mix audio, graphics, and recordings from one desktop. LiveForge runs locally on Windows and Ubuntu, with separate windows for the mixer, source viewer, rundown, and fullscreen outputs.

## Downloads

**0.36.1 operator preview** includes live clip zoom and pan, transparent input framing, and drawing over Program. The live zoom check passed on Windows and Ubuntu. CI reported failures in SRT routing and RTMP playback/reconnection. [Release notes][operator-release] / [SHA-256 checksums][checksums] / [Previous M5 rehearsal release][m5-release]

| Platform | Download | Install |
| --- | --- | --- |
| **Windows 11 x64** | [Windows setup][windows] | Run the unsigned development installer, then open LiveForge from Start. |
| **Ubuntu 24.04 x64** | [Ubuntu DEB][ubuntu] | Open the DEB in your package installer or run `sudo apt install ./liveforge_0.36.1_amd64.deb`. |
| **Windows or Ubuntu** | [Camera-free M5 test kit][kit] | Extract it into a writable folder and follow the included README. |

The kit includes sample shows, timed rundown exercises, live scoreboard data, simulated ONVIF and Sony VISCA cameras, loopback tally, and a results sheet. [Rehearsal guide][rehearsal] · [All releases][releases]

## Quick start

1. **Try a cut.** A new session starts on Black. Choose **Add input > Color bars**, select its card in Preview, then press **Cut**. Color bars appear on Program, and the previous Program source moves to Preview.
2. **Add a source.** Use **Add input…** to load a file, camera, screen, or network feed. Select its source card to cue it. Use the gear on a visual input to move, crop or resize its content. Empty areas show the underlying Program picture when taken as an overlay. Use **Zoom and framing** to zoom or pan a playing clip live.
3. **Mix audio and graphics.** Open **Audio…** to set levels and routing. Use **Graphics → Overlay channels…** to preview and take a title, scene, or HTML graphic.
4. **Record a test.** Choose **Record → Record Program…**. For a live destination, open **Stream → Streaming settings and status…**, enter its connection details, then check the picture and sound at the receiver.
5. **Save your show.** Use the **Project** menu. Reopening starts Program on black. A saved schedule can resume playback when explicitly armed.

Use **Graphics > Telestrator > Take drawing** to draw over Program. The drawing is transparent outside the strokes. **Tools > About LiveForge** lists installed plugins and third-party licenses.

## What you can do

| Workflow | LiveForge features |
| --- | --- |
| **Switching and scenes** | Preview and Program, Cut, timed Fade, directional transitions, prepared stingers, manual T-bar, and Fade to black. Compose and nest scenes with crop, position, opacity, color correction, chroma key, and 3D LUTs. |
| **Sources and playback** | Cameras, screen capture, audio devices, video and audio files, images, lists, local HTML, and public HTTPS pages. Network playback supports RTSP, SRT, HTTP/HLS, and RTMP through an ingest service. |
| **Graphics and live data** | Eight overlay channels, editable titles, and HTML templates for lower thirds, tickers, clocks, and scoreboards. Local HTML graphics can use JSON and CSV feeds, update on air, and retain the last valid values when a feed fails. |
| **Audio** | Program and seven auxiliary buses, independent sends, PFL/AFL, gain and delay, EQ, gate, compressor, limiter, and up to four mix-minus returns. |
| **Recording and streaming** | Independent Program and backup recordings, up to four source ISO recordings, segmented MKV, and selectable audio buses. Configure up to four RTMP/RTMPS slots and four SRT slots, with up to five active destinations across both protocols. |
| **Rundowns and control** | Trims, preload, fallback media, scheduled starts, and a saved execution cursor. Use the authenticated browser panel, macros, MIDI mapping, tally feedback, and ONVIF or Sony VISCA PTZ controls. |

<details>
<summary>See the mixer, source editor, and streaming controls</summary>

![Audio processing with EQ and dynamics controls](docs/images/audio-processing.png)

![Input layer editor with framing and cropping controls](docs/images/input-layers.png)

![Streaming settings with separate server and key fields](docs/images/stream-settings.png)

</details>

## Platform notes

- **Video.** The software compositor defaults to 1920×1080 at 30 fps. Start with `--video-rate 60` for 1080p60. Sustained performance depends on the sources, composition, outputs, and machine.
- **Screen capture.** Windows uses DXGI for display capture. Individual-window selection depends on the installed capture backend. Ubuntu uses the PipeWire desktop portal where available.
- **Browser sources.** Windows uses Edge or Chrome with the bundled Python runtime. Ubuntu uses Chromium and Python 3. Isolated browser audio is available on supported Windows systems. Hosted sources use public HTTPS, and local HTML assets are scoped to the graphic’s directory.
- **NDI and production qualification.** NDI requires the optional GStreamer plugin and vendor runtime. Native NDI tally also requires an SDK-enabled build and still needs vendor-runtime verification. Physical controller and camera checks, meeting integrations, and sustained Production acceptance are tracked in the validation notes and plan. [Validation notes][validation] · [Execution plan][plan]

## Build from source

The [main branch][source] contains the current development code. Install a C++20 toolchain, CMake 3.22+, Ninja, Qt 6.4+ with Quick, Quick Controls 2, Concurrent, Network, and WebSockets, GStreamer development libraries, and libebur128 1.2.6+. Linux also needs Qt D-Bus. Recording and streaming use GStreamer plugins from the Base, Good, Bad, Ugly, and libav sets. [Build dependencies][workflow] · [Build and verification guide][build-guide]

```sh
git clone --branch main https://github.com/diegodella1/LiveForge.git
cd LiveForge
cmake --preset release
cmake --build --preset release
./build/liveforge --system-check
./build/liveforge
```

On Windows, run the commands in an **MSYS2 UCRT64** shell and launch `./build/liveforge.exe`. Build a Windows setup executable with `bash packaging/windows/build-installer.sh`. On Ubuntu, build the DEB with `cpack --config build/CPackConfig.cmake -B dist`.

## Documentation

| Guide | What it covers |
| --- | --- |
| [Operator guide][operations] | Inputs, mixing, graphics, recording, streaming, PTZ, and remote control |
| [Camera-free rehearsal][rehearsal] | Sample projects, expected results, and a worksheet for Windows and Ubuntu |
| [Validation notes][validation] | Test results, installer evidence, and open checks |
| [Execution plan][plan] and [requirements][requirements] | Milestones, acceptance criteria, and current coverage |
| [Changelog][changelog] | Published changes and their release links |

## Report a problem

Include your OS, LiveForge version, source type, active outputs, and the shortest steps that reproduce the issue. Say whether Preview, Program, audio, or the recording was affected. A short clip or a log captured with color bars can help. Remove stream keys and credentials before sharing logs. [Open an issue][issues]

[operator-release]: https://github.com/diegodella1/LiveForge/releases/tag/v0.36.1-operator.1
[m5-release]: https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m5-rehearsal.1
[windows]: https://github.com/diegodella1/LiveForge/releases/download/v0.36.1-operator.1/LiveForge-0.36.1-windows-x64-setup.exe
[ubuntu]: https://github.com/diegodella1/LiveForge/releases/download/v0.36.1-operator.1/liveforge_0.36.1_amd64.deb
[kit]: https://github.com/diegodella1/LiveForge/releases/download/v0.36.0-m5-rehearsal.1/LiveForge-M5-camera-free-test-kit.zip
[checksums]: https://github.com/diegodella1/LiveForge/releases/download/v0.36.1-operator.1/SHA256SUMS
[releases]: https://github.com/diegodella1/LiveForge/releases
[source]: https://github.com/diegodella1/LiveForge/tree/main
[rehearsal]: https://github.com/diegodella1/LiveForge/blob/main/examples/m5-rehearsal/README.md
[operations]: https://github.com/diegodella1/LiveForge/blob/main/docs/operations.md
[build-guide]: https://github.com/diegodella1/LiveForge/blob/main/docs/operations.md#build-and-verification
[workflow]: https://github.com/diegodella1/LiveForge/blob/main/.github/workflows/build.yml
[validation]: https://github.com/diegodella1/LiveForge/blob/main/docs/validation.md
[plan]: https://github.com/diegodella1/LiveForge/blob/main/EXECUTION_PLAN.md
[requirements]: https://github.com/diegodella1/LiveForge/blob/main/docs/requirements.csv
[changelog]: https://github.com/diegodella1/LiveForge/blob/main/CHANGELOG.md
[issues]: https://github.com/diegodella1/LiveForge/issues
