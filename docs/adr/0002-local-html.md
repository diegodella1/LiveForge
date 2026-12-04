# ADR 0002 · Local HTML browser process

## Current development status — 0.34.4

The historical decisions below describe the original Linux slice. The current worker also runs on Windows using installed Edge/Chrome and bundled Python. Browser inputs accept click, drag, text, scroll and 50–300% page zoom, and render progressively. Windows process-loopback captures the actual browser process tree into an independent audio channel; local recorded gain/mute and isolation checks passed. Linux browser audio remains unavailable. The 960×540, up-to-eight-frames-per-second rendering path and local-directory/public-HTTPS restrictions remain in place.

See the [operator guide](../operations.md#browser-inputs) and [validation](../validation.md) for current behavior and limits. CEF/GPU texture integration, configurable viewport/rate and sustained resource/security qualification remain open.

## Original decision

Status: provisional on Omarchy.

The first animated graphic path uses sandboxed Chromium in a separate process. A Python worker uses Chromium's DevTools pipe and writes bounded PNG frames to the desktop. We show the graphic over Preview and composite it in Program after Take. PNG and browser graphics share the same alpha compositor path.

The browser uses a fresh profile, a 960×540 viewport and a maximum of eight updates per second. The worker restricts requested resources to the page's own directory and data/blob resources. The operator explicitly chooses the local HTML file. A renderer exit or lack of frames hides its Program overlay and leaves the source, audio and outputs running. Browser flags and request filtering are preliminary controls. The product security verification and capability matrix still apply.

The path incurs Chromium surface readback, PNG encode/decode and a CPU copy before composition. Measure those costs in the G2 benchmark, especially with two or more animated graphics. CEF, GPU textures and a Windows browser worker remain open decisions. Remote URLs, per-source viewport/rate settings and browser interactions are not part of this slice.

## Browser inputs in 0.12.0

Browser inputs use the same frame protocol as the legacy HTML overlay. They have separate renderer processes and appear in the source bank and in scene layers. Chromium renders 960×540 at up to eight frames per second and sends video with alpha to the mixer. Browser audio, interaction and configurable viewport remain open.

Local HTML retains the directory restriction and disabled network access. Public HTTPS runs in a fresh Chromium profile. Its loopback proxy accepts port 443 tunnels and opens them only to resolved public IPv4 addresses. Chromium validates TLS. File URLs and HTTP are denied in remote mode. The worker runs with a limited environment. This design still needs the product security and load tests in the PRD.
