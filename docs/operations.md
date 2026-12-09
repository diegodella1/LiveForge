# Operating LiveForge

This guide describes the 0.36.0 development source. See [validation](validation.md) for tested platforms and [Releases](https://github.com/diegodella1/LiveForge/releases) for published installers. The UI and repository are maintained in English.

## First cut

To rehearse with a prepared shot, copy the [First Show example folder](../examples/first-show) with its MP4 and PNG. Open **First-show.lfproject** from the copy. Program opens on Black and the practice scene opens in Preview. The scene uses color bars and a moving inset clip with a 750 Hz tone. The transparent graphic is available in Graphics.

1. Launch LiveForge from the application menu or the built executable. A loading screen shows initialization stages. A new session contains only **Black**, with Black in both Preview and Program. Opening an existing project restores its saved sources.
2. Choose **Add input… → Color bars**, then press **Cut** to put it on **Program**.
3. Use **Add input…** to add a source. Select a visual input to prepare it in Preview, then use **Cut**, **Fade** or the **T-bar** to take it live. The T-bar is always visible between the monitors, including at the minimum window size.
4. Open **Audio…** to check channel and master levels. Make a local recording with **Record → Record Program…** before relying on a new source.

Completing Cut, Fade or the T-bar moves the previous Program source into Preview. Cancelling the T-bar preserves the original assignments. **Fade to black** covers Program, including live graphics, and can be reversed. **Tools → Transition settings…** sets fade duration and whether Program audio follows the blackout.

Library, mixer, playlists, graphics, schedule, guest returns and histogram tools are independent windows. Move them to another monitor or keep several visible. Closing a tool window hides its controls; it does not stop its sources or outputs.

## Sources and library

**Add input…** offers solid colors, Black, Color bars, scenes, cameras, video/audio files, audio devices, images, public HTTPS pages, local HTML, screen capture, network streams and lists. The project library stores up to 1,000 entries, with up to 16 media inputs loaded. Actual decoding capacity depends on resolution and hardware.

Source cards show thumbnails, names, state and Preview/Program indicators. Thumbnails run at up to 4 fps at 192 × 108. LiveForge suspends thumbnail generation when cards and Multiview stop requesting it. Video tally includes visible scene layers and nested sources. Program also includes live overlay sources and both sides of an active transition. Use **All**, **Cameras**, **Media**, **Audio**, **Scenes** and **Live sources** to filter the bank. A scene produces its thumbnail when active and retains its previous view when inactive.

- Inputs fill a grid with new rows below and a vertical scrollbar. Selecting an input scrolls its card into view.
- Click **⚙** on any input card or right-click it for that input's settings, including test sources. Opening settings does not change Preview or Program. Double-click opens its editor; screen sources open their action menu.
- **Rename input…** or **F2** renames the focused source. Scene cards use **Rename scene…**.
- **Input card ⚙ → Change source…** replaces supported file/image/web sources while retaining identity, name, ordering and layer references. Take an active source off Program first. Loaded replacements are prepared while the existing source remains available.
- **Library → Manage…** exposes search, rename, duplicate, reorder, relink and load/unload actions.
- Click **×**, choose **Close input…**, or press **Delete** on a focused card to close it after confirmation. This removes its card, scene/input-layer references, prepared overlays and direct rundown cues, and stops its source resources. If Program uses the source, Program cuts to Black; live overlays using it are removed. Media files stay on disk. Finish transitions and stop the playlist or any ISO/direct output using that source first. Other inputs and Program recordings can continue. The last scene and even the last visible input can be closed; the engine retains an internal black fallback.

### Solid colors and project compatibility

Choose **Add input… → Solid color…**, pick an opaque color and confirm. The source can be used as a scene background or an overlay. **Input card ⚙ → Change color…** updates it live, including on Program. Colors can be renamed, duplicated, loaded/unloaded and saved without creating image files. Portable projects retain them without external assets.

Projects with colors, a customized built-in input list or no scenes use schema 27. Existing projects remain readable and retain their original built-in sources. Closed built-in inputs remain closed after reopening; use **Add input…** to add them again. Older LiveForge builds cannot open schema 27 projects.

### About and third-party notices

Open **Tools → About LiveForge…** for application, Qt and GStreamer versions, project/source links, installed license texts and a searchable media-plugin inventory. Plugin entries show the version, package, source and license reported by the installed plugin; linked libraries can have additional terms. The notice overview links to upstream sources and explains optional runtimes. Windows packages include collected license texts and MSYS2 package metadata. This screen does not change the license of LiveForge or certify distribution compliance.

**Project → Check media files…** lists missing/unreadable paths. **Relink from folder…** matches filenames while preserving references. Ambiguous duplicate filenames require individual relinking. Codec support is checked when media loads.

PNG sources preserve alpha. Supported image/video/audio formats depend on installed decoders. Windows file decoding uses CPU-compatible frames; 4K/60 media can require substantial CPU time.

Local video pickers include authored MPEG Program Stream files (`.mpg`, `.mpeg`, `.vob`). **System check** reports the MPEG-2 and AC-3 playback components. The file path covers unencrypted clips with those codecs. DVD menus, chapter navigation, optical devices and other legacy codecs require separate backends and qualification.

**System check → Interlaced MPEG file input** shows whether the deinterlacer is available. Clip and library inputs convert `.mpg`, `.mpeg` and `.vob` video marked as interlaced to progressive before scaling. Field order follows the decoder. [GStreamer deinterlace](https://gstreamer.freedesktop.org/documentation/deinterlace/)

## Playback and per-input controls

Cards provide **Play**, **Pause**, **Stop**, **Loop**, previous/next and **≡** list editing where applicable. Audio controls include mute, volume −/+, a slider and percentage. Controls that do not apply to a source are disabled; live cameras do not have file-loop controls.

**Pause** holds position. **Stop** rewinds the file; a list returns to its first item. Files start from the beginning when taken to Program, even without Loop. Lists start from the selected item. **Loop** repeats the file or complete list at the end.

Audio-only files load paused. Selecting one cues audio separately; **Cut** or **Fade** starts it while keeping Program's picture. **Play** on its card starts it directly. Other independent channels keep playing until paused, stopped or muted.

### Duration and seeking

File cards show elapsed time and duration. Drag the seek bar and release to seek; pausing remains paused. Keyboard adjustments are also supported. Durations are discovered in the background; `--:--` means a duration is not yet available or cannot be determined. Seeking is available only for sources that support it.

### Image, audio and video lists

Choose **Image list…**, **Audio playlist…** or **Video playlist…** from **Add input…**, then select multiple files. Open **≡ / Edit input playlist…** for the list window.

Add files, reorder with ↑/↓, remove with × and select the current item. Image intervals range from 1 to 3,600 seconds per image. Play advances automatically, Pause holds the current image, and previous/next allow manual operation. The timeline shows item durations and the active item's progress; click a block to cue it and use the seek bar to choose its position. The timeline is a playback/list arrangement view, not a multitrack video editor.

Order, intervals, selected item and loop settings are saved. Reopened lists remain stopped.

### Input video delay

Open **Zoom and framing** for a video source and set **Video delay (ms)**. Use **Delayed video ready** to confirm the buffer is ready before taking the source live. The maximum is 400 ms for opaque video and 180 ms for browser graphics with alpha. A setting of 0 bypasses the delay.

The delay applies to the picture in Preview, Program and scenes. Audio and source ISO use live timing. Seeking, replacing a source or losing its frame history restarts buffering. During buffering, existing views can hold the last picture until a delayed frame arrives. The panel reports lost history and memory pressure. History is kept in RAM, with limits of 96 MiB per source and 256 MiB across the studio. Only the configured delay is saved in the project.

### PDF documents

Open **Add input → PDF document…**, then choose **Document pages…** from the input menu. Use the page number, **Previous** or **Next** to choose a page. The input keeps showing the current page while the next page renders. Set up the page in Preview before taking the input to Program. Changes to a page on Program go live when rendering finishes. LiveForge saves the selected page with the project.

PDF sources require a build with Qt PDF. Save the PDF without a password before loading it. For editable presentations with animations, use **Screen or window…** to capture the presentation app. For static slides, export the presentation as PDF and open that file as a source.

## Enlarged viewer and input layers

Click **⛶** on a visual card to open its independent full-resolution viewer. **Full screen** expands the window. **Edit layers** shows the composition controls.

**Safe areas** displays centered guides for the action area at 90% and the title area at 80% of the image in the viewer.

- **Base** modifies the original source picture.
- Choose another loaded visual source and click **Add layer** to overlay it. Each input supports up to ten overlay layers in addition to its base.
- Select a layer, drag its outline to move it, or drag the bottom-right corner to scale it. Numeric controls set X/Y position, scale, opacity and cropping on each edge.
- Cropping removes edges while preserving content scale/position; it does not stretch the cropped image back to the original frame.
- **Corner radius** masks the corners. **Border width** draws a border inside the layer, using **Border color**. **Shadow opacity** enables a shadow behind the layer outline. **Shadow X** and **Shadow Y** move the shadow without moving the source. Radius, border and offsets are percentages of the shorter cropped edge.
- Larger layer numbers appear above smaller ones. **Layer visible**, **Remove layer** and **Reset layer** control the selected layer.

Input-level changes apply live to Preview, Program and outputs using that input. They are saved in the project. Input layers with a mask, border or shadow save as schema 18. Cycles between inputs and scenes are rejected. **Close input…** removes references after confirmation, as described above. Audio from visible sources follows mixer and **Follow video** rules.

Open **Move, crop and resize...** from the input gear. Drag inside the outline to move the selected layer, drag an edge handle to crop, or drag the corner to resize. The checkerboard marks empty space, where the underlying picture shows through when the input is used as an overlay.

Enable **Virtual camera** in the input viewer to animate a layered layout. Set each layer’s **Layer depth**, using lower values for the background and higher values for the foreground. Set the target pan, zoom and duration, then use **Move camera**. Layers closer to the camera move farther during the same move. **Return camera** moves back to the original framing. Set up the shot in Preview before sending it to Program. Projects with virtual camera settings use schema 19 and open at the original framing.

**Zoom and framing…** in a visual source's menu provides the separate 100–400% zoom and horizontal/vertical framing controls. These apply throughout that source's uses and persist in the project; **Reset** restores the original framing.

## Mixer and audio-only sources

**Audio…** opens the mixer with per-source fader, mute and pre-fader meter. **Master** adjusts or mutes Program's mix. Channel/master settings persist. Sources without audio are marked **No audio**. Enable **Follow video** to follow Program transitions; disable it for independent playback.

- **Audio files…** accepts supported WAV, MP3, FLAC, M4A, AAC, Ogg/Opus and other media formats.
- **Audio device…** selects a microphone or interface. On Windows, **Capture system audio instead** captures the computer's combined output.
- **Network stream… → Receive audio only** receives audio from supported network sources while Program keeps its current picture.
- **Connect microphone** enables the default microphone; camera settings can associate an audio device with a camera.
- **PFL** monitors before fader/mute; **AFL** monitors the result of fader, mute and Program-follow rules. **Output…** selects the monitoring device. **Monitor** affects listening volume only. Press the active monitor button again to stop listening.

Avoid capturing the same audio twice through both system capture and a dedicated channel.

Open **Audio buses…** from the mixer to edit sends in a compact matrix. Each source has independent sends to **Program** and seven auxiliary buses. Select an auxiliary from the dropdown to rename or listen to it. Recorder B can record the selected bus, and its timeline identifies the bus number. The four guest returns use Aux 1 source assignments. To create an Aux-only source, leave its fader up, enable Aux 1 and turn off Program. The **Post-fader** Aux mode follows the source fader. **Pre-fader** sends the processed source at unity before that fader. Both modes respect source mute, and the Aux 1 exclusion applies only to Aux 1. Select a bus above the matrix to adjust that bus’s tap and send level (0–100%) for each source. Earlier projects with a shared pre-fader setting apply it to all auxiliary sends. Independent taps and levels require schema 14 support. The four guest returns continue to use post-fader source signals. Follow video applies only to Program and keeps its setting while that send is off. PFL can still audition the source. The Program send is saved per source. Older projects default to Program enabled, and a project with an explicit Program exclusion requires schema 10 support. A project with a pre-fader Aux setting requires schema 11 support. Additional bus assignments or custom bus names require schema 13 support.

The four **L → L**, **R → L**, **L → R**, and **R → R** controls map the source's stereo channels before processing. For a left-only microphone, enable both left-source routes and clear the right-source routes. Selecting both sources for one destination averages them. Routing applies to Program, Aux 1, monitoring and guest mixes. Source ISOs keep the original source signal. Custom channel maps require project schema 12 support.

From **Audio buses… → Device outputs…**, select an audio device for Program or an auxiliary and click **Send**. Several buses can feed different devices at once. **Stop** disconnects just that send. Refresh the list after connecting a device. Active device sends stop when another project opens and must be started again. Keep guest return devices dedicated to their guest to preserve mix-minus.

### Aux 1 and Program audio delay

Enable **Aux 1** on channels needed in the auxiliary mix. **Aux 1 excludes** removes one selected source regardless of its send setting. **Listen to Aux 1** monitors that mix. Recorder B can record Aux 1. The exclusion persists in the project.

**Program audio delay** delays Program recording/streaming audio by 0–500 ms when audio arrives ahead of video. Adjust it with outputs stopped and verify a reference recording. The value persists; ISOs retain their source timing.

### Guest returns

1. Send the operator microphone and each isolated guest voice to Aux 1. If a meeting provides one mixed feed, route it to Program through one input and keep it out of the return to that meeting.
2. Open **Guest returns…** from Audio or Tools. Assign each guest's incoming audio and a dedicated output device. If the guest's screen share carries audio on a separate LiveForge input, select it under **Share audio…**. With virtual devices, select the paired input in the meeting application.
3. Press **Start** and check the return with the guest before broadcasting.

Up to four returns can run independently. They honor source gains and mutes, and exclude the assigned guest and optional screen-share audio. A temporary network disconnection preserves the assignment. Removing either excluded input stops the associated return. Recorder B's Aux 1 exclusion is separate. Verify routes and restart required outputs after reopening a project.

When a guest starts sharing during a call, select their separate share audio on the active return before sending that input to Aux 1. Stop the share audio send before clearing its exclusion.

### Meeting capture

For a Zoom, Teams or Meet session that you have permission to broadcast, use **Add input… → Screen or window…** to capture the meeting picture. Select the meeting window where the platform picker supports it. If the picker offers displays only, use a dedicated display and keep notifications and private content off it. Prepare the capture in Preview and name the input for its content, for example **Teams window capture**.

Add the meeting audio on one separate input. Use an available dedicated audio route where possible, and listen to it in PFL before sending it to Program. If that input contains the whole meeting mix, individual participants in that mix cannot be excluded independently. Use each guest's separate incoming source for a dedicated mix-minus return where available.

Before taking the picture live, confirm consent, names, screen-share framing, audio sync and the return path with the guests. Rehearse ending and reselecting the capture, muting a guest, and restoring the picture after a disconnect. Capture feeds the visible meeting composition and any audio routed to LiveForge.

#### Provider rehearsal

| Provider | Feed to prepare | Audio and return |
| --- | --- | --- |
| Zoom | Join in the Zoom client and select its window through the LiveForge capture picker. A separate SDK trial needs a Zoom app and an authorized meeting. Zoom documents host permissions and participant notices for Meeting SDK media access. RTMS is a separate ingest path with account credits and its own approval flow. The Video SDK joins custom sessions. | Use the Zoom client's separate audio route if available. Verify the microphone and camera selected in the client. [Meeting SDK media permissions](https://developers.zoom.us/docs/meeting-sdk/windows/default-ui/advanced-features/raw-data/) [RTMS overview](https://developers.zoom.us/docs/rtms/) [RTMS meeting permissions](https://developers.zoom.us/docs/rtms/meetings/ux-overview/) [Video SDK authorization](https://developers.zoom.us/docs/video-sdk/auth/) |
| Teams | Where the meeting policy and desktop client permit it, prepare Teams broadcast production before joining. Add the participant and screen-share feeds exposed by that client through LiveForge's optional NDI input. Ubuntu can receive the feeds from a supported Teams sender on the same network. Window capture is available when the desktop capture picker supports it. | Microsoft documents the same incoming mix on each individual NDI feed. Enable meeting audio from just one of those inputs. [Teams meeting policy](https://learn.microsoft.com/en-us/microsoftteams/use-ndi-in-meetings) [Teams NDI feeds and audio](https://support.microsoft.com/en-us/teams/calls-devices/broadcasting-audio-and-video-from-microsoft-teams-with-ndi-and-sdi-technology) |
| Google Meet | Capture the browser window or a dedicated display. Pin and crop the desired composition in Preview. If the operator shares a presentation, select a separate tab or window to keep the meeting out of the presentation. | Route the browser's meeting audio once. Test the microphone return and any shared-tab audio independently. [Presenting in Google Meet](https://support.google.com/meet/answer/9308856?hl=en) |

1. In a private rehearsal with four guests, log the provider, client version, OS and source types. Keep a fallback slate ready in Preview. Have each guest speak alone while everyone else confirms they hear that voice once and hear no return of their own voice. With a shared meeting mix, use the client for the call's audio return and keep its mix out of that return.
2. Have one guest mute and unmute and another start and stop screen sharing. Confirm the picture, names and audio remain correctly assigned. Briefly deny or revoke the selected capture permission in the rehearsal. Take the fallback, restore permission through the provider or system dialog and verify the recovered feed in Preview.
3. Disconnect and reconnect one guest. Verify the inputs, return device assignments and any participant labels before taking the feed live again. Record whether Program and the independent returns stayed active, how long recovery took, and any echo or duplicated voice. For a window capture that stopped when the client closed, use **Choose screen or window…** on the existing input and select the new window.

The synthetic four-guest verifier checks the LiveForge audio routing before a provider rehearsal. Provider rehearsals, receiving live Teams NDI feeds, and Zoom SDK integration remain open. [Guest audio validation](validation.md#027-guest-return-routing)

## Browser inputs

Windows uses installed Edge/Chrome with temporary profiles and bundled Python. Linux uses Chromium and Python. Remote pages accept public HTTPS on port 443; local HTML can use resources from its own directory. Both can provide alpha video.

**Interact with page…** opens click, drag, keyboard and wheel controls. **Page zoom** ranges from 50% to 300%. Pages appear progressively rather than waiting for all resources. Interaction changes are visible on Program if the source is live.

Windows browser audio captures the browser process tree and has its own volume, mute and Follow video controls. It requires Windows process-loopback support; unavailable capture is reported while video remains usable. Linux browser sources currently have no audio channel.

The renderer uses a 960×540 viewport at up to eight updates per second. Site load times vary. Authentication, DRM and arbitrary private-network pages are not established capabilities of this build. See the [browser ADR](adr/0002-local-html.md) for the current implementation and restrictions.

## HTML graphics templates

Copy a template into the folder for your show before editing it. On Ubuntu, the installer puts the templates in `/usr/share/liveforge/graphics`. On Windows, open the `graphics` folder next to `liveforge.exe`.

| Template | Customize it |
| --- | --- |
| [Lower third](../assets/lower-third.html) | Replace the name. The line below it displays the computer's local time. |
| [Ticker](../assets/ticker.html) | Edit the text in `notice`. The ticker repeats it continuously. |
| [Clock](../assets/clock.html) | The clock follows the computer's local time in 24-hour format. Set a `timeZone` in `Intl.DateTimeFormat` to use another zone. |
| [Scoreboard](../assets/scoreboard.html) | Load team names, scores and the period from JSON, or edit the defaults in the markup. |

Use **Add input… → Local HTML…** to open a template or an existing widget. Keep a local widget's CSS, scripts and images in its own folder, preserving relative paths. For a hosted widget, use **Web page…** with its public HTTPS URL. Check the graphic in Preview, then take it on an overlay channel. To change a live template, prepare a separate copy in Preview and take the replacement when ready.

### Data for local HTML graphics

Open **Interact with page** for a local HTML source and choose **Load JSON…**. Select a file containing a JSON object up to 64 KiB. The new page prepares off air and replaces the Preview source when it has a picture. Take the result to Program or use an overlay channel. To update a graphic that is already live, prepare a second copy with the revised file and take that copy when ready. **Clear data** restores the template defaults. Invalid files leave the existing graphic in place.

**Reload** prepares changes to the HTML off air and keeps the existing Preview picture until the updated page is ready. Reload uses the source's saved JSON snapshot. Use **Load JSON…** to replace those values.

The scoreboard accepts this shape.

```json
{"home":"North","away":"South","homeScore":2,"awayScore":1,"period":"Second half"}
```

A local widget can read `window.liveforge?.data` when its script starts. The data is read-only and available to the source's main document. Use `textContent` for text fields. Each source keeps its own snapshot. Save the project to retain those values, and load the file again when its contents change. Portable project exports include the saved values.

For automatic updates, take the local HTML source off air and choose **Interact with page → Link data feed…**. Choose a JSON or CSV file, or enter an HTTP or HTTPS address and select the format. Use a JSON object or a CSV header followed by one data row with unique column names. LiveForge checks about every two seconds, times out HTTP requests after three seconds, and keeps the last valid snapshot when data is missing, invalid, or exceeds 64 KiB. Updates also reach the graphic while it is on air.

The optional mapping is a JSON object whose keys are the properties the graphic expects. For example, `{"homeScore":"/scores/home"}` reads a nested JSON value, and `{"homeScore":"Home Points"}` reads a CSV column. A missing mapped field leaves the previous snapshot in place. Leave the mapping empty to pass through every property or column. In a custom template, read the initial value and listen for `window`'s `liveforge-data` event to read each new snapshot. The bundled scoreboard already listens for updates.

Reopening a project restores the last valid snapshot. Local files resume automatically. Choose **Start feed** to resume an HTTP feed. Portable exports carry the snapshot. **Clear data** removes the feed and restores template defaults after the graphic is off air.

## Cameras, screen capture and network inputs

**Add input… → Camera…**, a camera card's menu or **Tools → Camera assignments…** opens assignment settings. Stable device identifiers persist where the backend supports them; reconnection retries the same identity. Select the associated audio device before taking it live and check its mixer channel.

**Screen or window…** opens the platform picker. Choose whether to show the cursor, prepare Preview and take it when ready. **Stop sharing** stops capture without stopping recording. Reopening a project requires a fresh screen/window selection.

- Linux uses the desktop portal/PipeWire where available.
- Windows uses DXGI for displays. Individual-window choices appear only with the required WGC runtime backend. The currently tested MSYS2 package provides full-screen capture.

**Network stream…** accepts RTSP over TCP, SRT, RTMP(S) playback URLs from an ingest service, and HTTP(S) media. Enter the playlist URL for an HLS source. Use the browser-source dialog for HTTPS pages you want to render. Wait for **Receiving**, check Preview and the audio meter, then take the input. Source loss produces black and **Reconnecting** while the receiver retries. SRT modes are expressed in the URL as in `srt://host:7001?mode=rendezvous&localport=7002`. The project keeps the media URL.

In M6.7 and later, select a network source in the library to set **Connection recovery**. **Keep retrying** is the default. Choose **Manual only**, or allow one, two or three automatic attempts spaced at least three seconds apart. When the limit is reached, the source shows **Disconnected**. Click **Retry now** to try again without replacing the input or taking it off Program. Five seconds of restored media resets the retry budget. Save the project to keep the policy.

In development builds with the optional GStreamer NDI plugin and NDI runtime, open **Network stream… → Find NDI sources** and select a named sender. To enter an endpoint directly, use `ndi://host:port`. For a sender selected by name, the project stores its NDI name so it can discover the sender again after an address change. The same input supports **Receive audio only** and the saved network retry policy. Check **System diagnostics** for the `NDI input plugins` entry. The NDI runtime and plugin are supplied separately. [GStreamer NDI source](https://gstreamer.freedesktop.org/documentation/ndi/ndisrc.html) [NDI runtime distribution](https://docs.ndi.video/all/developing-with-ndi/sdk/software-distribution)

To build with native Preview and Program tally for NDI video inputs, set `LIVEFORGE_NDI_SDK_INCLUDE_DIR` at CMake configure time to the NDI 6 SDK include directory. The **Native NDI tally adapter** entry in **System diagnostics** indicates whether the build includes it. LiveForge checks `NDI_RUNTIME_DIR_V6` first, then `NDI_RUNTIME_DIR_V5`, and on Linux then the standard library path. Tally follows the same source visibility as the LiveForge tally display, including sources nested in scenes. It uses a metadata-only NDI receiver alongside the video input. [NDI receiver tally](https://docs.ndi.video/all/developing-with-ndi/sdk/ndi-recv)

Run `liveforge --ndi-tally-test` on an SDK-enabled build with the GStreamer NDI plugin and NDI runtime installed. It creates a temporary software sender and checks Preview, Program, both tallies together, and both off at the sender. The test also checks that the sender's picture reaches Program. It requires no physical camera.

### Camera PTZ

In M6.8 and later, open **Tools → Camera PTZ…** and choose the video input that carries the camera. Choose **ONVIF** and enter the camera's PTZ service URL and media profile token. Fill in the camera username and password. In M6.9 and later, choose **WS-Security UsernameToken** or **HTTP Digest**. HTTP Digest accepts SHA-256 or legacy MD5 challenges with `qop=auth` and challenges that omit `qop`. [HTTP Digest specification](https://www.rfc-editor.org/rfc/rfc7616.html) Click **Apply**. Settings stay in the current project session. Open a different project to clear the stored credentials and camera associations. [ONVIF PTZ service specification](https://github.com/onvif/specs/blob/development/wsdl/ver20/ptz/wsdl/ptz.wsdl)

For ONVIF, set **Jog speed** and click a direction or zoom button to request a one-second move. **Stop** ends a move and is available when the camera is on Program. **Read position** displays the pan, tilt, zoom and movement state that the device reports. Use **Read presets** to list the camera's presets, **Store preset** to save its position under a name, and **Recall…** to review and confirm a move to a preset.

For Sony-framed VISCA over IP, choose **VISCA over IP (Sony UDP)**, enter the camera's IPv4 address and UDP port (usually 52381), and click **Apply**. LiveForge sends Stop after a 600 ms jog and retries an unanswered Stop once. **Read position** displays the device's raw position units. Select one of the first 16 numbered preset slots to replace its contents or recall it. The camera may have more slots or use different numbering on its own controls. [Sony VISCA over IP command list](https://www.sony.net/Products/CameraSystem/CA/BRC_X1000_BRC_H800/Technical_Document/C456100141.pdf#page=9)

**Block moves on Program** is enabled by default. It uses the selected input's video tally, including when the input appears in a visible scene or live overlay. Taking a moving input to Program requests Stop. Preset recall checks the same protection again when confirmed. The simulators cover ONVIF UsernameToken and HTTP Digest and Sony-framed VISCA over UDP. Physical camera qualification and other VISCA variants remain open. [ONVIF PTZ device test procedures](https://www.onvif.org/wp-content/uploads/2025/01/ONVIF_PTZ_Device_Test_Specification_24.12.pdf)

The M5 rehearsal kit includes a loopback video source and both PTZ protocols for practice on the desktop. The simulator displays a green slate and reports changes through the position readout and terminal log. [PTZ rehearsal without hardware](../examples/m5-rehearsal/README.md#ptz-without-a-camera)

An optional OMT receiver accepts an explicit address such as `omt://host:6400` from **Network stream…**. It supplies video and the first two audio channels to the studio. Extract the receiver bundle for your platform and keep the executable and SDK libraries together. Put that directory on the executable search path used by LiveForge. Ubuntu also requires the Avahi service. To build the receiver from source, configure CMake with `-DLIVEFORGE_OMT_SDK_DIR=/path/to/sdk` pointing to the directory containing `libomt.h` and the platform library, then build the `liveforge-omt-receive` target. [OMT SDK build instructions](https://github.com/openmediatransport/libomt#readme)

## Scenes, Multiview and graphics

Up to six scene slots are available. **Add input… → Scene** creates one; its menu renames, duplicates, reorders or removes it. Source references remain stable when scenes are reordered.

### Scene editing in Preview

**Edit scene** opens the scene inspector for **Base**, **PiP**, **Layer 3** and **Layer 4**. These four scene branches are distinct from an input's ten overlay layers. Select a branch in the inspector or click its Preview outline.

Use **Safe areas** to show or hide the 90% action and 80% title guides in the editor's Preview.

- Drag the outline/corner for position/scale. Use alignment controls to center or align edges.
- **Crop and rotate** exposes edge cropping and 90° rotations. **Reset transform** resets those properties.
- **Color** adjusts brightness, contrast, saturation and hue. Bypass preserves settings; Reset restores defaults.
- **Chroma/Key** supports green, blue and luma modes where the GStreamer `alpha` plugin is available. Tolerance, noise radius, dark/light sensitivity and luma threshold/softness adjust the matte. For a green or blue key, turn up **Despill** to reduce that color on the visible subject without changing matte transparency. A nonzero setting saves in project schema 24.
- Select a keyed scene layer in Preview and turn on **Show matte** in **Chroma/Key**. White shows opaque pixels, black shows transparent pixels, and gray shows partial coverage. The inspector displays the key before the layer’s crop, rotation, and opacity. The view closes while the scene is on air.
- Arrow keys move the focused outline; **+**/**−** scale it; **Shift** increases the step.
- **Undo/Redo** applies to scene editing, with each drag grouped as one change. History is session-local; final composition persists.
- Scene-source choices insert complete nested scenes. Cycles are blocked, and one shared audio source contributes only once to Program through Follow video.

The scene inspector locks when its scene contributes to Program. Prepare scene changes in Preview and take them explicitly. This differs from the input-level viewer's clearly labeled live transforms.

**Layouts… / Scene layouts…** applies compositions to chosen sources. **Save current layout…** stores a reusable local layout; Undo restores the previous scene composition.

**Tools → Multiview…** shows Preview, Program and sources. Assign inputs to cells or Reset to automatic assignments; choices persist with the project. Clicking a source cues Preview. Fullscreen expands the view; Esc returns. **Tools → Fullscreen output 1… / Fullscreen output 2…** opens independent windows on selected monitors. Each can show Program or Preview at 1920×1080. Choose different monitors when both are visible. Esc closes the focused output; closing one leaves the other and Program processing running. Display removal closes the affected window. Display assignments are session-only and are not restored from projects; physical monitor hotplug/resolution qualification remains open.

**Tools → DeckLink output…** selects a playback device at the studio's 1080p30 or 1080p60 rate. Connect the card and configure its output in Blackmagic Desktop Video before launching LiveForge. The route sends Program as 8-bit YUV with embedded 48 kHz stereo and uses the configured Program audio delay. Select **Tools → Stop DeckLink output** to release the card before switching projects. The transport has passed software tests. Connector playback and embedded audio still require bench testing. Key/fill and external reference remain pending. [GStreamer DeckLink video](https://gstreamer.freedesktop.org/documentation/decklink/decklinkvideosink.html) [GStreamer DeckLink audio](https://gstreamer.freedesktop.org/documentation/decklink/decklinkaudiosink.html)

On Linux, **Tools → Start virtual camera** exposes Program as **LiveForge Camera** at 720p30 through PipeWire. This requires a running PipeWire session, the GStreamer PipeWire plugin and an application with PipeWire camera support. Grant camera access in the receiving application when prompted. Select **Tools → Stop virtual camera** to remove the device before switching projects. [PipeWire stream roles](https://pipewire.pages.freedesktop.org/pipewire/page_streams.html)

To expose Program audio as a microphone, run the following command in a PipeWire session with PulseAudio compatibility enabled.

```sh
pw-loopback --name=liveforge-virtual-audio --channels=2 \
  --capture-props='{ media.class=Audio/Sink node.name=liveforge-virtual-audio-in node.description=LiveForge-Audio-In }' \
  --playback-props='{ media.class=Audio/Source node.name=liveforge-virtual-microphone node.description=LiveForge-Microphone }'
```

Open **Audio → Audio buses… → Device outputs…**, select **LiveForge-Audio-In** in the Program row, and click **Send**. Choose **LiveForge-Microphone** in the receiving application. Click **Stop** on the Program route before ending the loopback command. An isolated Linux session verified both devices with Program media. Acceptance in a meeting app remains open.

**Tools → Video scopes…** analyzes Preview or Program. The **Luma histogram** counts samples by brightness. The **Luma waveform** shows brightness by horizontal position on a 0–100 scale. The **Vectorscope** plots Cb and Cr with neutral colors at the center. The panel samples the SDR monitor image up to five times a second. [ITU-R BT.709](https://www.itu.int/rec/R-REC-BT.709-6-201506-I/en)

### Direct input overlays

Every visual input card has **O** and **1–8** buttons. Click a number to prepare that input on the channel and see it in Preview, without changing what is on air. Click again to clear the preview while retaining the prepared assignment. The input's full composition is used, including its layers; scene, image, browser, video, camera and test sources are supported when available. Audio-only sources use the mixer instead.

Use the numbered **Overlays** controls in the transition bar between Preview and Program to take the prepared source, remove the live overlay, or cancel a pending take. Preparing a different input on an occupied channel leaves the current overlay on air until you take the replacement from this bar. A main Cut/Fade leaves overlay cues independent. Right-clicking an input's number also prepares it; input-card controls never take or remove an overlay.

The last numbered cue or take becomes the input's preferred channel, saved by persistent input/scene identity. **O** prepares that preferred channel. Prepared assignments are marked blue and live/pending assignments red; the card's **OVL** tally lists live channels. With the card focused, keys **1–8** also only prepare; they are not global shortcuts and typing elsewhere does not invoke them. Input transport remains under its Play/Pause/Stop/Loop controls.

Overlay takes do not change Preview or the underlying Program selection. On-air scene overlays protect their scenes and nested sources from editing. Clear prepared references in the Overlay desk before deleting a referenced input. Project restore recalls assignments with every overlay off air.

### Live graphics and title data

**Graphics → Overlay channels…** manages eight independent channels. Prepare a title or source overlay, preview it, and take it live. Higher-numbered channels appear above lower ones; visual overlays preserve available alpha. A source with **Follow video** contributes audio while visible in an overlay. It contributes once even if shared with Program or other overlay channels; its existing fader/mute still applies. Aux and guest-return routes retain their separate controls.

**Title** offers headline/detail text. **Apply on air** updates a live title after preparation; **Remove from air** removes that channel. **Open graphic…** loads a PNG or local HTML into the legacy direct graphic channel. Try the original [lower-third example](../assets/lower-third.html).

**Data…** binds local JSON with `headline`/`detail`, or CSV with those columns and one data row. Incomplete rewrites/read failures retain the last valid value. **Update title on air** enables automatic changes to an already-live title. Bindings persist in projects.

When linking a file or feed, set **Headline field** and **Detail field** to choose the source fields. CSV looks up columns by header, so the file can include other columns in any order. For JSON, use a top-level key or a pointer such as `/game/teams/0/name`. Custom JSON fields can contain text, numbers or booleans. Leave **Detail field** blank to show only the headline. LiveForge retains the last valid title if a selected field goes missing or a matching CSV header appears twice. [JSON Pointer syntax](https://www.rfc-editor.org/rfc/rfc6901.html)

In the same controls, **Link feed…** fetches the same JSON or CSV fields from an HTTP or HTTPS address. Select the format when connecting. LiveForge polls about every two seconds and keeps the last valid title if a response fails, redirects, exceeds 64 KiB, takes longer than three seconds, or contains invalid fields. The fields render as plain text. Use a feed address without credentials. The address is saved in the project, and **Start feed** resumes it after opening the project. Portable exports carry the prepared title and omit the feed address.

### Public comments

Use an integration you control to receive public comments through the provider’s authorized API. The integration submits each comment to LiveForge’s existing authenticated remote service. Keep the access code with your integration. LiveForge uses the same code for other remote controls.

```sh
curl --fail-with-body --request POST "$LIVEFORGE_REMOTE_URL/v1/comments" \
  --header "Authorization: Bearer $LIVEFORGE_REMOTE_CODE" \
  --header 'Content-Type: application/json' \
  --data '{"provider":"Event chat","id":"message-123","author":"Viewer","text":"Great show!"}'
```

Send one object per request and supply a stable message ID for that provider. The provider, ID, author and comment are limited to 40, 128, 80 and 130 characters respectively. The queue holds up to 64 comments. A successful submission or a duplicate recently received returns HTTP 202. Invalid entries, a full queue or locked remote controls return HTTP 409. Pending comments clear when another project opens.

Open **Graphics → Moderate public comments…** to review the queue. Choose an overlay channel and **Approve for preview**, or use **Remove** to discard the selected entry. Check the preview in **Overlay channels** and select **Take** when it is ready to go on air. Use **Remove from air** on the overlay channel to clear the on-air comment.

### Telestrator

Open **Graphics → Telestrator…** and select **Take drawing** to draw live over Program. Choose a stroke color and width, then click or drag in the picture. **Eraser** removes part of the drawing and **Clear drawing** removes all strokes. Hide the drawing or close the window to take it off air. Taking it again restores the strokes until they are cleared or a project is opened.

The drawing sits above the graphics channels and below stingers and fade to black. It appears in Program recordings and streams. Preview and source ISOs keep their own picture. The drawing is temporary and project files omit its strokes and live state.

## Stingers and motion transitions

Open **Tools → Transition settings…** and choose the automatic transition. **Slide**, **Wipe** and **Fly** offer four directions with smoothstep easing; **Zoom** grows from the center. Wipe reveals original pixels instead of stretching them. The duration control applies to these transitions, Fade and Merge. The manual T-bar remains a Fade. A repeated Take is ignored until the active transition finishes and Preview/Program swap.

For **Stinger**, choose a local video using **Choose and prepare…**. Preparation runs in the background, retaining straight alpha and normalizing playback to 30 fps/stereo 48 kHz. The status must be **Ready** before the automatic Stinger button can run; Cut remains available. Set **Cut point (ms)** to the point where the animation covers the picture change, set audio volume (0% mutes it), and press **Apply cut point and volume**. The source picture and its Follow audio switch at the cut point beneath the animation. Stinger audio feeds Program before its master processing; it is not automatically sent to Aux or guest returns. Fade to black covers the stinger too.

Files must contain video at no more than 1920×1080, last at most ten seconds and fit the 512 MiB decoded video cache. A shorter or lower-resolution file is needed when the cache limit is exceeded. Embedded audio is trimmed to the animation duration. Native frame dimensions and alpha are cached; output scales to the project frame. This is an SDR/CPU implementation, not a guarantee for every alpha codec or heavy production load.

Stinger paths are relative to the project where possible. Loading a project prepares the file again; a missing/invalid file leaves Stinger unavailable without silently substituting another transition. Clear and reload to refresh a file edited on disk. Schema 9 stores stinger settings, motion direction and preferred overlay channels; older projects still load.

## Recording

**Record Program…** and **Record backup…** write separate segmented MKV recordings. Use distinct base filenames and start or stop each independently. Recorder A uses Program for its primary audio. Recorder B can use Program or any Aux bus. Each track follows the routing and gain controls for its bus.

Under **Record → Segment limits…**, set a duration in seconds, a size in MiB, or both for new recordings in the current session. The default is 60 seconds. The recorder splits at keyframe boundaries, so the final duration or size can exceed the selected limit. The command-line equivalents are `--segment-seconds` and `--segment-mib`.

**Isolated recordings…** supports up to four sources at once. Choose a supported source, filename and whether to include its direct audio. Stopping one ISO leaves other ISOs and Program recording active.

Choose 1080p or 720p per recorder. LiveForge starts at 30 fps by default. Launch with `liveforge --video-rate 60` (or `LiveForge.exe --video-rate 60` on Windows) to run the session at 60 fps. The setting is selected at launch for the entire session. Matching Program profiles share video encoding, and ISOs encode their own sources. **Check storage…** estimates available time for the selected profile and recorder count. Calculate mixed profiles separately. **Tools → Prepare production…** combines missing-media checks, runtime availability and storage estimates.

Choose **Mezzanine 1080p** or **Mezzanine 720p** to record H.264 with an independently decodable frame at every position and 24-bit stereo PCM at 48 kHz. The video targets are 80 Mb/s and 45 Mb/s respectively. Both profiles use segmented MKV and appear in Recorder A, Recorder B and ISO. Estimates include PCM. Actual size varies with picture content. Check that your editing application can import the MKV files before a session.

In development builds, choose **Additional audio tracks** in Recorder A, Recorder B or the ISO dialog to save selected Program and Aux buses on separate tracks. The original Program, backup bus or source audio stays first when included. An ISO can record its selected buses with **Include source audio** cleared. Additional tracks use 48 kHz, 24-bit stereo PCM. Budget about 1.04 GB per additional track per hour alongside the primary recording estimate.

Storage estimates reserve 10% above the calculated audio and video rates. Select **Measure write speed** in either storage panel to compare the destination with that estimate. LiveForge writes and flushes a temporary 16 MiB sample in the selected folder, then removes it. Rehearse the intended output load to check sustained throughput.

In **Tools → Prepare production…**, choose a profile, enter the number of independent encoders, and select **Measure encoders** before opening outputs. Count matching Program destinations once per profile, each ISO separately, and each independently encoded SRT picture separately. Two senders sharing the same named SRT route count as one. The check encodes two seconds of synthetic video per encoder and shows the slowest measured frame rate. It covers software H.264 and leaves composition, audio, network, and storage to the show rehearsal. The check cancels when a media output starts.

Run `liveforge --video-rate 60 --check-encoder 0 --encoder-count 2` to save the same measurement as JSON. The zero-based profile values are 0 for 1080p, 1 for 720p, 2 for Mezzanine 1080p, and 3 for Mezzanine 720p.

### Aligning Program and ISO recordings

Each recorder writes `name.timeline.json` beside its MKVs. Compare recordings sharing `clock_id`. A frame's engine-clock position is `offset_ns` plus its original MKV timestamp. If an editor rebases each segment to zero, place its start at `offset_ns + start_ns`. Values are nanoseconds.

The manifest identifies source, the primary audio route, video profile, encoded frames and estimated missing frames. Use `audio_tracks` for the complete track list. `index` is the zero-based index among the MKV's audio tracks, with the primary track first when selected and the remaining buses in numerical order. Each entry captures the bus or input identity, label and codec when the recording starts. The manifest also records the configured segment limits and each segment's filename, start time in UTC, local UTC offset in seconds, and finalized size. In a closed timeline, the next file's opening timestamp determines the rollover boundary when the prior close message reports an earlier time. Estimated missing frames still reflect the video timestamps. `requested_stop_ns` records the stop request in the file's local timeline. `video_tail_gap_ns` measures the finalized video's tail-to-request gap. Consult the measured A/V limits before treating a profile as certified.

Program recordings also count raw video at the Program tap, pushes accepted by the shared encoder input, encoded video at the relay tap, and pushes accepted by the recording input. Compare those counts with `encoded_frames` in the finalized manifest. A queue can accept a push and later discard a buffer under load. Startup, keyframe recovery and frames still in flight at stop can also produce differences.

## Streaming

### Internal routes

Open **Stream → Internal routes…** and choose one of the four routes. Give it a name, choose a picture and a stereo bus, then click **Apply**. Save the project to keep the definitions. The picture can follow Program or Preview, use Multiview, or stay assigned to a loaded input or scene. To edit a route that is publishing, stop its publishers first.

Choose the named route as the video source in **SRT outputs…**, or as the source in **NDI output…**. Both publishers use the picture and audio bus from the definition. Two SRT destinations using the same internal route share its H.264 encoder and keep separate connection states and metrics. On Linux, **Tools → Start virtual camera** publishes Program to apps through PipeWire.

Development builds support four RTMP/RTMPS destination slots and four SRT output slots, with up to five RTMP and SRT outputs active together. RTMP carries Program video. Choose **Audio bus** for each destination before starting it. Program audio is the default. RTMP reconnects reuse the bus selected for that destination.

Open **Stream → Streaming settings and status…** and choose **Destination**. Enter **Server URL** and **Stream key** separately, or enter a complete publish URL with an empty key field. Each draft stays in session memory. The reveal control lets the operator inspect the selected key.

Select a destination to see its connection state, bitrate, sent bytes, queued video frames, retry count and redacted errors. **Reconnect automatically** makes up to five attempts with increasing waits and jitter. **Stop streaming** stops the selected destination and cancels its pending attempts.

Sending indicates media is being sent to the server. Confirm the public broadcast on the receiving platform. Invalid addresses, rejected credentials and unreachable receivers must be diagnosed from the returned error; receiving media locally does not validate a real service account.

Open **Stream → SRT outputs…** and select a destination. Use Caller to connect to a receiver listening at `srt://host:port`, Listener to accept a receiver, or Rendezvous with the required `localport` URL parameter. Use a distinct local bind endpoint for each Listener or Rendezvous route on the same interface. **Waiting** means the listener is waiting for a receiver, including after disconnection. Each route shows its connection state, bitrate, sent bytes, video frames accepted by the output, and the number of connected callers for Listener mode. Each has its own MPEG-TS mux, socket and selected stereo AAC bus. [GStreamer SRT sender](https://gstreamer.freedesktop.org/documentation/srt/srtsink.html)

Choose **Video source** before starting an SRT route. Program is the default and shares the Program H.264 encoder with outputs using the same profile. Preview follows the switcher’s Preview selection. A loaded input or scene stays assigned to the route across switcher changes. Stop the route before unloading its assigned input or deleting its assigned scene. Each route with another video source uses a dedicated encoder.

On the validation branch, **Multiview** sends a 1080p picture with Preview and Program across the top. The lower grid uses four columns and follows the cell assignments from **Tools → Multiview…**. Empty and unavailable cells show black. Assignments and current monitor pictures can change while the route is connected. Use **Audio bus** to select the single stereo feed that accompanies the grid.

With `ndisinkcombiner`, `ndisink`, and the optional NDI runtime installed, open **Stream → NDI output…** and name the sender. For Program picture, select Program audio or a stereo auxiliary bus. For an internal route, the sender uses its saved picture and bus. Open the named feed in an NDI receiver on the local network. The feed uses the studio frame rate and can run while RTMP, SRT and recording are active. Stop it from the same menu. System diagnostics lists the required output plugins. [GStreamer NDI output](https://gstreamer.freedesktop.org/documentation/ndi/ndisink.html)

For LAN monitoring, select **Listener** and enter `srt://<studio-ip>:7001`, using the studio machine's LAN address. Match the audio bus to the monitoring feed. From the receiving computer, open `srt://<studio-ip>:7001?mode=caller` in an SRT-capable player. To check the endpoint with FFmpeg, capture five seconds and inspect the resulting file.

```sh
ffmpeg -f mpegts -i 'srt://<studio-ip>:7001?mode=caller' -t 5 -map 0 -c copy monitor.ts
```

The loopback acceptance test used FFmpeg and decoded H.264 and AAC from two successive connections. End-to-end latency on a separate LAN receiver remains to be measured.

## Global playlist and scheduling

The global **Tools → Playlist…** differs from independent input playlists: **Play on Program** controls Program. Select the opening cue, reorder future items and use **Next cue** to advance. Unreadable clips and unavailable cue targets are skipped. **Stop to black** explicitly stops playback on black.

In M6.9 and later, use **Add cue…** to insert a transition, overlay, audio change or wait alongside media clips. Each item shows its own execution state. Use **Transition** to take a saved input with Cut, Fade, Merge, Stinger, Slide, Wipe, Zoom or Fly. Timed directions follow the switcher's direction, and Stinger uses the prepared asset and its own cut point. **Overlay** takes or hides an existing channel. **Audio** changes a source or the Program master gain and mute state. **Wait** keeps the current Program output until its timer expires. Edit or move future cues while the rundown runs. The active cue keeps its original settings.

**Trim…** sets in/out seconds with up to three decimals; an empty out value uses file end. Duration displays show the selected segment. **Dry run…** lists readable/missing items, trims and expected ending without starting real outputs. Codec validation still happens during playback.

The next clip shows Preparing, Ready or Unavailable. Ready clips use preload on transition. Editing the upcoming item/trim rebuilds its preload. **Return to Program** restores the previously live source on normal completion; use black if that source is unavailable or depends on the playlist clip.

Starting in M6.6, **Fallback source** accepts a loaded library image or a local video. Choosing an off-air video pauses it, and reopening the project prepares its first frame. Cue it to the desired position before arming the schedule. A playlist clip that delivers no video for seven seconds is skipped. If the playlist needs time to open the next clip or runs out of playable clips after a failure, the ready fallback goes to Program and a paused video resumes. Normal completion still follows the configured black or return behavior.

### Scheduled starts and recovery

Open **Schedule…** and choose the starting cue, local date/time and IANA zone. For repeated times choose the occurrence. For nonexistent times choose a different time. Stored UTC instants remain stable when the computer's timezone changes. If the system clock moves forward, the current UTC time determines which pending starts are still in their late windows. If it moves backward, saved decisions still prevent those starts from running again.

**Edit start…** modifies pending starts while preserving their identity. Save the project to update an armed schedule. Consumed starts cannot be edited. **Soft** waits for current playback; **Hard** may interrupt it. Both respect active transitions, clip ISO and **Hold starts**. Expired lateness windows become Missed; simultaneous Hard starts take priority, with list order breaking ties.

In **Schedule… → Dry run…**, review starts by their stored UTC times. At the same time, Hard starts appear before Soft starts, and the schedule order breaks ties within each group. Select a pending start to inspect its playlist actions, file availability and fallback. The rehearsal reads the current clock and journal. After a restart, a tracked rundown skips confirmed clip and control cues. An unfinished wait starts its full interval again. An armed schedule continues to run during rehearsal.

When playback is stopped, a scheduled first clip may preload up to four seconds before its start. Preparation keeps audio/video off Program. A Hard start can reuse a matching prepared clip.

Enable **Arm schedule** and save to authorize execution. Opening that armed project can resume valid schedules and continue from the next saved clip. In M6.7 and later, enable **Hold starts when this project opens** to keep an armed schedule on hold at startup. Clear **Hold starts** when ready to continue from the saved cue. `liveforge --project /path/to/show.lfproject` opens it at startup. Save As copies and previous revisions open disarmed.

The `.rundown` file beside the project records consumed starts and the next clip. Progress is saved before the take; an interruption between saving and output resumes at the following clip. Keep project and execution record together.

## Projects, recovery and shortcuts

Projects save the library, loaded sources, ordered scenes, clip/graphic references, overlay settings, Preview selection, input transforms/layers, lists and audio settings. **Ctrl+S** saves in place. **Open previous revision** opens the preceding changed save; use Save As to preserve it separately. Loading starts Program on black, prepares overlays off air and leaves outputs stopped, subject to explicitly armed schedule behavior above.

Choose **Project → Export portable copy…**, select the local files to include, and choose a parent folder. LiveForge creates a new folder with `project.lfproject`, the selected files under `assets`, and a manifest listing copied and omitted files. The original project stays open. Remote source addresses are removed and shown as missing inputs so they can be configured on the receiving system. Use self-contained HTML or copy its dependent resources beside the exported page.

To open a copy received from another system, choose **Project → Open portable copy…** and select the folder. LiveForge checks the listed paths, sizes and hashes before loading the project with its schedule disarmed. Relink omitted assets and reconfigure remote sources in the receiving studio.

Unsaved changes are copied locally every five seconds. On startup, restore a recovery copy as a separate project, discard it or leave it pending under **Project → Recover unsaved project…**. Recovery leaves Program black and outputs stopped. Save As preserves the recovered project. The first application instance owns recovery until it closes.

**Tools → Keyboard shortcuts…** assigns Cut, Fade, Fade to black, Next playlist clip and Hold/Resume starts. Assign a combination; conflicts are reported and preferences persist locally. Shortcuts apply with the production window focused. Global shortcuts remain roadmap work.

Use **Tools → Export studio profile…** to back up both camera assignments, their audio inputs, the monitoring output, and shortcut bindings in a `.lfprofile` file. On the receiving studio, choose **Tools → Import studio profile…**. Take affected cameras off Program and stop their ISO recordings before changing their assignments. Stop audio monitoring before changing its output. If LiveForge cannot match a device on the receiving system, the import lists its saved name so you can assign the replacement. A missing camera with a saved device ID retains its slot for reconnection. The profile controls device assignments and shortcuts independently of the project file.

Project format additions include playlist trims (2), scheduling (3), fallback stills (4), scene color (5), chroma (6), luma key (7), input video delay (16), PDF document pages (17), local HTML data (20), video fallback (21), startup hold and network retry policies (22), mixed rundown cues (23), chroma despill (24), and custom internal route definitions (25). Open projects with a build supporting their features.

## Remote control

**Tools → Remote control…** starts a loopback panel or explicitly configured LAN HTTPS service. LAN mode requires a trusted PEM certificate and RSA/EC private key. Open the displayed address and enter the access code; it rotates each time the service starts.

The panel selects Preview, cuts/fades, controls blackout, advances clips and holds/resumes scheduling. In browsers supporting Web MIDI, choose **MIDI control → Enable MIDI**, grant device access, select an action and Learn a note/control. Bindings are stored in that browser and can be removed there.

Select **Profile and feedback input** and its **Feedback output** to display tally on a controller that accepts the learned MIDI messages. Source bindings send value 127 for Program, 64 for Preview and 0 when the source is off air. The panel restores the tally when the selected output reconnects. [Web MIDI output](https://developer.mozilla.org/en-US/docs/Web/API/MIDIOutput/send)

Use **Export profile** to save the selected controller's bindings as JSON. On the receiving browser, enable MIDI, select the controller to import onto and choose **Import profile…**. Imported bindings replace matching controls and retain the other bindings. Preview actions use the source IDs of the show, so open the corresponding project to reuse those actions.

Use `GET /v1/state` and `POST /v1/action` with `Authorization: Bearer <token>`. Actions include `preview` with an input `id`, `cut`, `fade`, `nextClip`, and `blackout` or `scheduleHeld` with boolean `enabled` values.

Subscribe at `/v1/events` on the same port, using `ws://` on loopback or `wss://` with LAN HTTPS. Send the access code as the first text message within five seconds. Once authenticated, the connection sends `{"version":1,"event":"state","state":{...}}` with a complete snapshot in the same format as `/v1/state`. Further snapshots are sent when the state changes. Reconnect and send the code again to receive current Program, Preview and tally. The browser panel resumes HTTP polling when its subscription drops and retries the subscription. Send actions through `POST /v1/action`.

`GET /v1/state` exposes video tally as `videoTally`. Match its keys against the `slot` values in `inputs`. Each active entry provides independent `program` and `preview` booleans. An absent entry has both indicators off.

For remote drawing, the operator at the desk chooses **Take drawing** in the local telestrator. In the authenticated remote panel, open **Telestrator** and watch Program on your return feed. Set color and thickness, then draw within the 16:9 area. Releasing the pointer sends the stroke to Program. Use **Erase** to remove part of a drawing or **Clear drawing** to clear the layer shared by local and remote users. The desk can stop remote drawing by hiding the layer or locking remote controls.

API clients can send `drawTelestrator` to `/v1/action` with `points` containing up to 64 `[x, y]` pairs normalized between 0 and 1, `thickness` between 2 and 80 and a `color` in `#RRGGBB` form. Use `erase: true` for an erasing stroke. Send `clearTelestrator` to clear the layer. Both actions use the same access code as the other controls and require `telestratorLive` in `/v1/state`.

### TSL UMD tally

The M5 kit's `tsl-tally.py` reads the authenticated loopback Remote control state and sends TSL UMD v5 display messages over UDP. Run `--api-port PORT --list` to find source IDs. Start the sender with your remote control port, the receiver's IPv4 address and UDP port, its screen index and one to sixteen `--map DISPLAY=SOURCE_ID` assignments. The access code is entered at the prompt.

```text
python3 tsl-tally.py --api-port PORT --receiver RECEIVER_IP --port 62000 --screen 0 --map 0=builtin:0 --map 1=builtin:1
```

The right lamp shows Program in red and the left lamp shows Preview in green. Both lamps can be on at once. The UTF-16LE label uses the current source name and gives Program priority for its text tally. The sender reads the state ten times per second and refreshes the receiver every two seconds. If the remote service becomes unreachable, the sender clears its lamps. If LiveForge issues a new access code after restart, restart the sender and enter the current code. Use `--listen` in a second terminal for a software rehearsal with the same bridge. [TSL UMD v5 specification](https://tslproducts.com/wp-content/uploads/Manuals/Control/tsl-umd-protocol.pdf#page=6)

### Remote macros

Send `startMacro` to the authenticated `/v1/action` endpoint with 1–32 steps and an overall `timeoutMs` of 100–30,000. LiveForge validates every step before accepting the request and runs one macro at a time. The macro below previews Black, waits 250 ms, cuts to Black, then waits until Black is on Program and the transition has finished.

```json
{
  "action": "startMacro",
  "timeoutMs": 5000,
  "steps": [
    {"action": "preview", "id": "builtin:1"},
    {"action": "pause", "milliseconds": 250},
    {"action": "cut", "id": "builtin:1"},
    {"action": "waitForProgram", "id": "builtin:1"}
  ]
}
```

Macro `cut` and `fade` require the ID of the intended Preview source and fail if Preview changes. Use source IDs from `GET /v1/state`. `pause` accepts 1–5,000 ms, and `blackout` accepts a boolean `enabled` value. The state response includes `macroState` and the zero-based `macroStep` index. A macro ends with `completed`, `failed`, `timedOut` or `cancelled`. Send `{"action":"cancelMacro"}` to cancel pending steps. Locking remote controls or stopping the service also cancels pending steps. A transition already started finishes normally.

### Macro triggers

M6.7 and later accept `armMacroTrigger` on the authenticated `/v1/action` endpoint. Each rule has an operator-chosen `id`, an `event`, the same `steps` and `timeoutMs` as a macro, and an optional `debounceMs` from 100 to 60,000. The default debounce is 250 ms. This example cancels blackout when a clip played by the global playlist reaches its end.

```json
{
  "action": "armMacroTrigger",
  "id": "after-clip",
  "event": {"type": "clipEnd", "id": "builtin:2"},
  "timeoutMs": 4000,
  "steps": [{"action": "blackout", "enabled": false}]
}
```

| Event type | When it fires |
| --- | --- |
| `clipEnd` | When an on-air clip naturally ends or the global playlist reaches the trim out point. Manual skips and media failures leave the rule waiting. |
| `transitionCompleted` | When a timed transition or T-bar transition takes the new source to Program. |
| `programChanged` | When a different source is taken to Program, including cuts. |
| `blackoutChanged` | When blackout changes to the event's `enabled` boolean. |
| `time` | Once, at a future ISO 8601 UTC instant, for example `{"type":"time","utc":"2027-01-15T10:30:00Z"}`. It expires if the system clock passes the target by more than two seconds before the check. |

The first three events accept an optional source `id` from `/v1/state`. Rule IDs use up to 64 letters, digits, hyphens, or underscores. Arming an existing ID replaces its rule. Send `{"action":"removeMacroTrigger","id":"after-clip"}` to remove it. Up to 16 rules can be armed per remote session. Stopping the service or opening another project clears them.

Rules share the macro runner. Matching rules are considered in registration order, with transition rules evaluated before Program-change rules on a completed transition. A busy or locked runner skips a trigger instead of queuing a delayed on-air action. Studio events caused by a macro cannot start another macro. The `macroTriggers` state array reports whether each rule is armed, the number of runs it started and its latest result. `macroTriggerId` identifies the rule associated with the current or last macro and is empty for a manually started macro or script.

### Restricted automation scripts

Send `startScript` to the same authenticated endpoint to select macro steps based on the current studio state. For example, this script takes Black if Color Bars is on Program and the studio is out of blackout.

```json
{
  "action": "startScript",
  "timeoutMs": 5000,
  "script": [
    {"if": {"program": "builtin:0"}, "then": [
      {"if": {"blackedOut": false}, "then": [
        {"action": "preview", "id": "builtin:1"},
        {"action": "cut", "id": "builtin:1"}
      ]}
    ]}
  ]
}
```

Each `if` accepts either a `program` source ID or a `blackedOut` boolean, a `then` array, and an optional `else` array. Conditions use the state captured when LiveForge accepts the request. Scripts can contain up to eight nested condition levels and 128 entries across all branches. The selected sequence can contain up to 32 macro steps. An empty selection completes without an action. The grammar consists of these conditions and the macro steps documented above.

HTTP `202` means LiveForge accepted the script for compilation. Poll `GET /v1/state` for `macroState`. The state starts at `compiling` and changes to `running` when the first action is ready to execute. If any branch contains an invalid instruction, the script ends in `failed` before executing a step. Scripts and macros share one execution slot and the same cancellation controls. Each request has its own overall `timeoutMs` budget, including compilation for scripts.

On Windows and Linux, a separate process evaluates conditions and validates every branch. It receives the script and the two snapshot values and returns the selected steps to the studio. The process has a one-second CPU budget, a 512 MiB memory cap and a two-second elapsed deadline for compilation. The memory cap applies to committed memory on Windows and address space on Linux. The studio revalidates the steps before executing them through the macro runner. [Windows job limits](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information) [Linux resource limits](https://man7.org/linux/man-pages/man2/setrlimit.2.html)

### Stream Deck with Bitfocus Companion

Run Companion on the LiveForge computer for loopback control. Start the service from **Tools → Remote control…** and copy the displayed address and access code. If Companion runs on another computer, start the LAN HTTPS service and use an address whose certificate Companion trusts.

In Companion, add a **Generic: HTTP Requests** connection. Set the base URL to the displayed LiveForge address without the trailing slash. Add a POST action to a button's press step, set the URI to `/v1/action`, select `application/json`, and set the header field to `{"Authorization":"Bearer ACCESS_CODE"}` using your current access code. Repeat the header on each action. Refresh the code in Companion after restarting the LiveForge service. [Bitfocus HTTP connection](https://bitfocus.io/connections/generic-http)

| Button | JSON body |
| --- | --- |
| Preview Black | `{"action":"preview","id":"builtin:1"}` |
| Cut | `{"action":"cut"}` |
| Fade | `{"action":"fade"}` |
| Blackout on | `{"action":"blackout","enabled":true}` |
| Blackout off | `{"action":"blackout","enabled":false}` |

Use the same header with `GET /v1/state` to look up `inputs[].id` for project sources. During rehearsal, press **Preview Black** and verify Preview before pressing **Cut**. A `401` means the access code is missing or expired. A `409` means LiveForge rejected the action in its current state, for example when remote control is locked or a take is already underway.

## Installation

Download the package for your operating system. M6.10 provides matching Windows x64 and Ubuntu 24.04 x64 installers built from `c9b31f3`. Both passed installation, recording, upgrade and uninstall checks in CI. The same release provides the M5 practice kit with the mixed-cue and Channel rehearsals, macro events and loopback PTZ. [M6.10 release](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.10)

The `release-manifest` CI artifact is generated after both platform suites and installer checks pass. It contains `release-manifest.json` with the source revision and workflow run, plus `SHA256SUMS` for both installers and their SPDX inventories. To verify all four downloads, place them beside `SHA256SUMS` and run `sha256sum --check SHA256SUMS`. On Windows, use `Get-FileHash -Algorithm SHA256` and compare each installed package download with the matching entry.

On Windows x64, run `LiveForge-0.36.0-windows-x64-setup.exe`, then open LiveForge from Start. The development installer is unsigned. Setup bundles Qt, GStreamer and Python. Use an installed Edge or Chrome browser for browser sources. On Ubuntu 24.04 x64, open a terminal in the download folder and install the DEB. Install Chromium and Python for browser sources.

```sh
sudo apt install ./liveforge_0.36.0_amd64.deb
```

When building a DEB from source, run `cpack --config build/CPackConfig.cmake -B dist` after compiling and install the generated file from `dist/`.

On Arch/Omarchy, build the native package locally:

```sh
(cd packaging/linux && makepkg)
sudo pacman -U ./packaging/linux/liveforge-0.36.0-1-x86_64.pkg.tar.zst
```

Use the application menu or `liveforge` to launch. Optional runtime/hardware dependencies must be installed and verified on the target machine.

## Production audio processing

Open **Audio…**, then **FX** beside a source or **Processing…** beside Master. This opens an independent window. Enable the desired processors, clear **Bypass built-in processing**, adjust parameters and click **Apply processing**. Changes apply live; **Reload saved controls** discards unapplied edits and reads the current channel settings. Each processor has its own enable/bypass switch, and the gate/compressor/limiter show gain reduction in dB.

The chain is three parametric bell EQ bands → stereo-linked gate → stereo-linked peak compressor with makeup gain → sample-peak limiter. The engine processes stereo float PCM at 48 kHz. EQ bands offer 20 Hz–20 kHz, ±18 dB and Q 0.1–10. The gate has a fixed 2 ms attack and 50 ms hold, adjustable threshold/release. The compressor exposes threshold, ratio, attack, release and makeup. The limiter exposes ceiling (−24 to 0 dBFS) and release.

Source processing precedes the fader, routing and PFL/AFL taps, and therefore feeds Program, Aux 1 and guest returns. Source ISO taps retain original media audio. Master processing follows the master fader and feeds Program recording/streaming; Aux 1 and guest returns do not pass through the master processor. Audio mute, Follow video and mix-minus exclusions retain their existing behavior. The limiter bounds sample peaks, and codecs can introduce output overshoot. The Program meter shows integrated and three-second short-term loudness in LUFS and the maximum true peak in dBTP since reset. It measures the Program mix before encoding. The editable targets are operator settings and highlight readings above target. They do not change output gain. Reset meters starts a fresh measurement and opening a project clears the history. [ITU-R BS.1770-5](https://www.itu.int/dms_pubrec/itu-r/rec/bs/R-REC-BS.1770-5-202311-I!!PDF-E.pdf)

### Optional Linux LV2 effects

In the Master processing window, choose an installed `.lv2` bundle and enter the exact plugin URI from its manifest. **Start effect** loads it with its default controls before the built-in master DSP. **Stop effect** removes it immediately. Assignments are session-only and opening another project clears the effect.

The Linux worker accepts stereo effects with two audio inputs, two audio outputs and optional scalar controls at 48 kHz. Effects that require LV2 host extensions, instruments, sidechains, plugin editors and effects that require the host to compensate their internal latency remain unqualified. The worker runs installed native code as the current user. Choose a bundle you trust. A slow reply, worker exit or invalid output passes the original audio through and preserves the recording timeline. [LV2 port and feature specification](https://drobilla.net/files/lv2_docs/ns/lv2core.html)

| Tested Linux bundle | Result |
| --- | --- |
| LiveForge stereo gain fixture | Program retained dry audio through a worker stall and crash, then resumed the requested gain after restart |
| MDA Limiter and Overdrive 1.2.12 | The worker processed 20 stereo blocks for each effect at its default controls |
| MDA Piano 1.2.12 | The worker rejected the instrument because it requires `urid:map` |

The MDA package was verified and unpacked for local testing. [Arch Linux package](https://archlinux.org/packages/extra/x86_64/mda.lv2/)

## 3D LUTs and Merge transitions

For a LUT, select an off-air scene in Preview, open its inspector, choose a layer and switch to **Color**. **Load LUT…** accepts a local 3D `.cube` file. **Bypass LUT** temporarily removes its effect; **Clear** removes the assignment. Color bypass also bypasses the LUT. These edits participate in scene undo/redo and remain locked while the scene is on air.

The loader accepts a single 2–65 point `LUT_3D_SIZE` table, optional `TITLE`, comments and `DOMAIN_MIN`/`DOMAIN_MAX`, up to 24 MiB. Interpolation is trilinear with red as the fastest table axis. Alpha is preserved. Tables run on SDR BGRA pixels after the existing color adjustment; HDR management and 1D shapers are not supported. Malformed imports retain the previous grade. Project paths are relative; keep the `.cube` beside your project/media when moving a show. A project with an unavailable LUT is refused rather than silently broadcasting an ungraded scene. Imported tables are cached for the session.

For **Merge**, duplicate a scene and change the duplicated layers’ positions, sizes or opacity. Open **Transition settings…**, select **Merge matching scene layers** and set a duration. Put the original on Program, select the copy in Preview and press **Merge**. Duplicated layers preserve UUID correspondence; shared sources with matching crops/rotation animate with smooth easing. Unmatched layers, changed sources/crops and non-scene takes use a fade. Nested parent/child takes also fade. Cut and manual T-bar retain their existing behavior. A repeated Take during an active transition is ignored, and completion returns the old Program to Preview. Scene layouts remain unchanged by animation.

Projects using processing, LUTs or Merge save as schema 8 and require 0.35.0 or later. Stingers, motion directions and preferred overlay channels use schema 9 and require 0.36.0 or later. Older projects still open.

## Build and verification

**Tools → System check…** lists required/optional components for media, recording, network, browser and capture. `liveforge --system-check` emits JSON; exit code 31 means a required component is missing. Check event devices/destinations in Preview and with a real test recording.

Install CMake, Ninja, a C++20 compiler, Qt 6 Core/Concurrent/Gui/Network/Quick/QuickControls2, GStreamer development headers and required plugins, and libebur128 development headers, then:

```sh
cmake --preset release
cmake --build --preset release
python3 tools/verify_production_processing.py build/liveforge build/production-processing-check
python3 tools/verify_av.py build/liveforge
python3 tools/verify_clip.py build/liveforge build/test-clip
python3 tools/verify_sync.py build/liveforge build/test-sync
python3 tools/verify_dual_record.py build/liveforge build/test-dual-record
python3 tools/verify_scene.py build/liveforge build/test-scene
python3 tools/verify_input_bank.py build/liveforge build/test-input-bank --layers --dual-scene
python3 tools/verify_media_library.py build/liveforge build/test-media-library
python3 tools/verify_source_change.py build/liveforge build/test-source-change
python3 tools/verify_browser_input.py build/liveforge build/test-browser-input
python3 tools/verify_playlist.py build/liveforge build/test-playlist
python3 tools/verify_rundown.py build/liveforge build/test-rundown
python3 tools/verify_iso.py build/liveforge build/test-iso
python3 tools/verify_switcher.py build/liveforge build/test-switcher
python3 tools/verify_html.py build/liveforge build/test-html
python3 tools/verify_html_failure.py build/liveforge build/test-html-failure
python3 tools/verify_rtmp.py build/liveforge build/test-rtmp
python3 tools/verify_rtmp.py build/liveforge build/test-rtmp-srt --with-srt
python3 tools/verify_rtmp.py build/liveforge build/test-production-full --production
python3 tools/verify_rtmp.py build/liveforge build/test-production-hd --production --secondary-hd
python3 tools/verify_network_input.py build/liveforge build/test-srt-input
python3 tools/verify_rtmp_reconnect.py build/liveforge build/test-rtmp-reconnect
python3 tools/verify_rtmp_reconnect.py build/liveforge build/test-rtmp-cancel --cancel
python3 tools/verify_input_audio.py build/liveforge build/test-input-audio
python3 tools/verify_guest_returns.py build/liveforge build/test-guest-returns
python3 tools/verify_overlays.py build/liveforge build/test-overlays
```

These checks require FFmpeg and fresh output directories. Network tests use local sockets. Pass `--http` for an HTTP transport stream, `--hls` for a live playlist over HTTP, or `--rtmp` for an RTMP playback URL. To use the Windows CI fixture, pass `--mediamtx path/to/mediamtx.exe` with `--rtmp` or `--rtsp`. The Ubuntu CI RTSP fixture uses `--rtsp` with Python GI and the GStreamer RTSP server bindings. The Ubuntu RTMP fixture passes `--rtmp-server-module` with the path to the nginx RTMP module.

For sustained sync, use `--seconds 1800 --period 30`; `--first-pulse` places pulses near segment boundaries and `--compare-iso` adds a source reference. Inspect offsets/unmatched events in `sync-report.json`.

To measure the effect of Program audio delay, record a zero-delay run with `--compare-iso-audio`. Repeat with the same `--fixture` and `--program-audio-delay 120`, and point `--audio-delay-baseline` to the first run's `sync-report.json`. The new report gives the delay increase relative to the same source ISO audio and checks it alongside the flash and tone alignment.

To compare a media-bank file routed directly to Program with the same file routed through an input canvas, run `verify_sync.py` once with `--bank-route direct` and once with `--bank-route canvas`. Use `--compare-iso` to record the file's isolated audio and video. In `sync-report.json`, `program_video_minus_iso_video_ms` shows how much later the same picture appeared in Program for each matched flash.

Use separate output directories for each profile. Select `production` in the CI workflow for the one-minute release check of the full workload, including A/V synchronization.

```sh
python3 tools/verify_base_profile.py build/liveforge build/rehearsal-base --seconds 7200
python3 tools/verify_base_profile.py build/liveforge build/rehearsal-production --production --seconds 60 --measure-av
```

Both profiles require a working sandboxed browser and a loopback RTMP listener in FFmpeg. Production also requires SRT. Production requires at least 59.5 observed frames per second on every output, the lower bound for rounding to 60 fps. In the first Program A and SRT captures, the continuous test tones must have zero quiet 10 ms blocks in the measured window, which excludes startup and shutdown. The report records the cadence result, estimated missing frames, HTML motion and timestamps for up to ten of the largest frame gaps per output. The output folder holds segmented recordings, receiver captures, application logs and timeline manifests.

Production reports the bytes and average write rate for each capture. On Linux, `production-cpu-profile.json` also samples available disk space and proportional memory (PSS) for LiveForge and its workers, with the capture receivers measured separately. Use `processes_read` and `processes` to compare samples with the same coverage. Compare memory after warm-up across a sustained run.

Add `--measure-av` to check flash/beep synchronization on all five Production outputs. The report checks up to the first eight seconds of every segment that spans at least five seconds. It records unmatched markers, signed audio-minus-video offsets and the absolute p95 and maximum per output. The check requires a matched pulse in each sampled segment and a maximum absolute offset of 40 ms.

For a fresh Channel rehearsal, `--seconds` sets its duration and defaults to eight hours. A one-minute preflight uses the same player, recorder and loopback receiver. The script interrupts its test instance after confirming a scheduled cue, checks the saved cursor on restart, and restarts the receiver while the recorder continues. The output directory holds the two received streams, recording segments, the rundown journal and `channel-report.json`.

```sh
python3 tools/verify_channel_profile.py build/liveforge build/rehearsal-channel --seconds 60
```

The Channel report includes packet cadence for the local recording and both RTMP captures. Review the largest interval, the 50th, 95th and 99th percentiles, missing-frame estimates and repeated or backwards timestamps. To add these measurements to evidence from a completed run, pass its evidence directory alone.

```sh
python3 tools/verify_channel_profile.py --cadence-only build/rehearsal-channel
```

If the operator stopped the rehearsal before the final segment was closed, wait for the recorder and receivers to exit, then add `--interrupted`. The cadence report includes the readable packets in the last segment and leaves the original files untouched.

Windows package checks are documented in the [README](../README.md#verification). `--transport`, `--extended`, `--canvas-only`, `--stream-only` and `--desktop-only` select relevant scenarios. The last option accepts a local `--sample`, public `--web-url` and `--screen`. Browser audio/capture need an appropriate Windows desktop session. Stream fixtures need FFmpeg native RTMP listening; `--receiver-ffmpeg` selects a separate build if the media-analysis FFmpeg uses librtmp.

Consult [validation](validation.md) and the [requirement matrix](requirements.csv) for what was actually run. Short functional checks do not certify long production sessions or untested hardware.
