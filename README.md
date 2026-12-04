<p align="center">
  <img src="packaging/linux/liveforge.svg" width="82" height="82" alt="">
</p>

<h1 align="center">LiveForge</h1>

<p align="center"><strong>A live video production desk for cameras, scenes, graphics, audio and live streaming.</strong></p>

<p align="center">
  <a href="https://github.com/diegodella1/LiveForge/releases/download/v0.32.0/LiveForge-0.32.0-windows-x64-setup.exe">Download for Windows</a> ·
  <a href="https://github.com/diegodella1/LiveForge/releases/download/v0.32.0/liveforge_0.32.0_amd64.deb">Download for Ubuntu</a> ·
  <a href="#make-your-first-cut">Quick start</a> ·
  <a href="docs/operacion.md">Guía en español</a> ·
  <a href="#next-production-milestone">Roadmap</a> ·
  <a href="docs/validation.md">Test results</a>
</p>

![LiveForge with Preview and Program monitors and the audio mixer open. Two video inputs have active peak meters.](docs/images/audio-mixer.png)

LiveForge keeps the live picture and the next shot in view. Prepare an input in **Preview**, check its scene layers and audio, then send it to **Program** with a cut, a fade or the manual T-bar. Start a recording and an RTMP stream from the same workspace.

## The production desk

| Workflow | Available in the development preview |
| --- | --- |
| **Prepare a show** | Add cameras, video files, stills, HTTPS pages, local HTML, SRT and RTSP streams. Organize reusable inputs in the media library and replace sources while preserving their scene references. |
| **Switch and compose** | Browse input groups, assign sources to Multiview cells and build up to six scenes. Save layer positions as reusable layouts, adjust color and chroma key in Preview, and check Preview or Program in the luma histogram. |
| **Put graphics on air** | Use eight independent overlay channels. Preview a lower third, scoreboard, corner label or visual input. Apply a title correction on air or remove a single graphic. |
| **Mix audio** | Adjust source channels individually and calibrate audio delay on Program outputs. Monitor PFL, AFL or the Aux 1 mix. Send up to four mix-minus returns to separate audio devices. |
| **Record and stream** | Run independent Program recordings and up to four source ISOs with optional audio and a common timeline. Choose 1080p30 or 720p30 per recorder. Program recordings and RTMP and SRT share video encoding when their profiles match. |
| **Run a playlist** | Rehearse from the selected clip, set in and out points, and edit upcoming clips while the playlist is on air. Preload the next clip, schedule starts in a named time zone and resume from a saved cue, and send a prepared fallback still to Program if the final clips fail. |
| **Save your work** | Reopen a show with its media library, scenes, overlay cues, playlist and audio settings. Relink moved files from a folder or restore an autosaved copy after an interrupted session. |

## Make your first cut

1. Launch **LiveForge** and select **Color bars** in **Preview**. Press **Cut** to put it on Program.
2. Open **Add input…** and choose a video, image or camera. Double-click its input card to see its settings.
3. Open **Audio…** to set the input level. Use **Record → Record Program…** to save a local MKV and play it back.

The [operator guide](docs/operacion.md) covers source changes, scene layers, web graphics, recording routes and stream recovery.

## Run a development build

Open [GitHub Releases](https://github.com/diegodella1/LiveForge/releases) for the compiled development installers, SHA-256 sums and component inventories. On Windows 11 x86-64, run the setup executable and open LiveForge from Start. On Ubuntu 24.04 x86-64, open the DEB with your package installer or use `sudo apt install ./liveforge_0.32.0_amd64.deb`.

LiveForge is a C++20 desktop application built with Qt Quick and GStreamer. Check the [test results](docs/validation.md) for the environments and workflows verified so far.

With CMake, Ninja, Qt 6 Concurrent, Quick and QuickControls2, and the GStreamer core, app, video and pbutils development libraries installed:

```sh
cmake --preset release
cmake --build --preset release
./build/liveforge
```

Recording and streaming use GStreamer plugins from the Base, Good, Bad, Ugly and libav sets. Browser sources on Linux use Chromium and Python 3. The [operator guide](docs/operacion.md) lists the FFmpeg-assisted checks for recordings, layered scenes, audio mixing and local streaming.

## Next production milestone

Measure sustained audio/video sync and verify native screen and window capture during a real two-camera production on Windows 11 and Ubuntu 24.04.

The acceptance run uses two cameras, one shared screen and three simultaneous graphics. While Program records, the operator edits a lower third, removes the scoreboard and cuts between cameras. The resulting recording must show each change and continue playing through the whole sequence.

## Report a problem

Open an issue with your operating system, LiveForge build number, input type and steps to reproduce it. For problems during a production, include which outputs were running and what happened to Preview, Program and the recording. Synthetic media or test bars make a report easier to share and reproduce.
