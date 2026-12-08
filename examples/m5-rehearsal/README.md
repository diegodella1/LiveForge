# LiveForge M5 test kit

Use the installers from the same prerelease as this kit. Choose `LiveForge-0.36.0-windows-x64-setup.exe` for Windows 11 x64 or `liveforge_0.36.0_amd64.deb` for Ubuntu 24.04 x64. The release includes `SHA256SUMS` for both installers. [Verified installers](https://github.com/diegodella1/LiveForge/releases)

Extract the entire kit into a writable folder. Open `Channel-rehearsal.lfproject` from LiveForge’s **Project** menu. The schedule opens disarmed. The project includes two short clips, a green fallback slate and sample title data. The middle clip is intentionally missing. Keep the supplied files together and use a fresh extracted copy for each platform.

## Camera-free test order

1. Run **Dry run**, **Playback and fallback**, and **Live schedule and hold** with `Channel-rehearsal.lfproject`.
2. Run [Mixed rundown cues](#mixed-rundown-cues) with `Mixed-cue-rehearsal.lfproject`. After the scheduled show finishes, reopen the project to check that its confirmed events stay complete.
3. Try the [macro triggers](#optional-macro-trigger-check), then check the remote panel and [TSL tally](#tsl-tally-without-hardware) over loopback.
4. Run [PTZ without a camera](#ptz-without-a-camera) with `PTZ-rehearsal.lfproject` and the bundled simulator. Python 3 is required for the simulator and TSL listener.
5. Rehearse the title and [live scoreboard](#live-html-scoreboard-feeds) updates and record your observations in [RESULTS.md](RESULTS.md).

## Rehearsal

1. **Dry run.** Open **Tools → Playlist… → Dry run…**. Check that Opening is readable and trimmed from 1.000 to 6.500 seconds, the middle clip is missing, and Resume is readable. Open **Schedule… → Dry run…** and check that the two starts share the same stored UTC time, Hard appears before Soft, and the selected start shows the expected playlist actions. Program and playlist transport should stay unchanged.
2. **Playback and fallback.** In **Tools → Playlist…**, select Opening and choose **Play on Program**. Watch red Opening play for about 5.5 seconds, skip the missing item and advance to blue Resume. In a fresh copy, remove Resume from the playlist and repeat. Green Fallback Slate should remain on Program after the missing clip exhausts the list.
3. **Live schedule and hold.** In a fresh copy, use **Schedule… → Edit start…** to move the Hard start to a time a minute or two ahead in your timezone. Leave the Soft start unchanged. Set a lateness window that allows time to release the hold, enable **Arm schedule**, enable **Hold starts** and save. Check that Program stays unchanged through the start time. Release **Hold starts** within the lateness window and check that Opening starts once. Disarm and save after the check.
4. **Local title data.** Open **Graphics → Overlay channels…**, select channel 1 and preview and take the title. Check for `Title loaded from local JSON`. Keep **Update title on air** enabled under **Data…**. Change `detail` in `title.json`, wait for the new text, then save invalid JSON and check that the previous valid text stays visible. Restore valid JSON or use **Data…** to select `title.csv` and check for `Title loaded from local CSV`.
5. **Remote panel and tally.** Open **Tools → Remote control…**, start the loopback service and open the displayed address in a local browser. Enter the access code, select the color bars or fallback slate as Preview, and use **Cut**. Confirm that the browser and desktop agree on Program and Preview. Reopen the panel and check that it shows the current tally. If you have a MIDI controller and a browser with Web MIDI, use **Enable MIDI** and **Learn** to bind a button, test feedback, then unplug and reconnect the controller to check that tally returns. Stop the remote service when finished.

### Video fallback on M6.6 and later

In a fresh project copy, remove Resume from the global playlist and add `media/03-resume.mp4` to the input library through **Add input… → Video files…**. In **Tools → Playlist…**, select that library video as **Fallback source**. Save, close and reopen the project. Wait for the blue fallback to load, then select Opening and choose **Play on Program**. Check that red Opening plays its trimmed segment, the unreadable item is skipped, and the blue fallback then plays on Program.

### Hold the schedule on project open

In a fresh copy, set a Hard start one minute ahead with a two-minute lateness window. Enable **Arm schedule** and **Hold starts when this project opens**, then save, close and reopen the project before the due time. Check that **Hold starts** is selected and Program stays still after the due time. Clear **Hold starts** within the lateness window and confirm that Opening starts once. Disarm and save when finished.

### Optional HTTP title feed check

With Python 3 available, open a terminal in the extracted kit. Run `python3 -m http.server 8765 --bind 127.0.0.1` on Ubuntu or `py -3 -m http.server 8765 --bind 127.0.0.1` on Windows. In the title's **Data…** controls, choose **Link feed…**, enter `http://127.0.0.1:8765/nested-title.json`, select **JSON**, and enter `/game/home` and `/game/status` as the headline and detail fields. Preview and take the title. Check that the title reads `Home 3` and `First half`. Edit those values in `nested-title.json` and check that the title refreshes. Stop the server with Ctrl+C and confirm the last valid title stays visible.

### Local HTML scoreboard

Add `scoreboard.html` through **Add input… → Local HTML…**, select it for Preview, and open **Interact with page**. Choose **Load JSON…** and select `scoreboard.json`. Check that Preview displays North 4, South 3 and `Final`. Take that source to Program. Edit `homeScore` in `scoreboard.json`, prepare a second copy of the HTML source with the edited data, and check that only Preview updates before the take. Use **Clear data** on the spare copy to check that the template defaults return.

While the spare copy is in Preview, load the revised JSON again. In `scoreboard.html`, change the definition of `.period` from `background: #a6e8ca` to `background: #ffc766`. Click **Reload** for the spare copy. Check that its period label changes color with the revised score still visible. Check that the copy on Program keeps its existing color and score.

### Live HTML scoreboard feeds

Use a fresh copy of the kit. Add `scoreboard.html` as a local HTML input, put it in Preview, and open **Interact with page → Link data feed…**. Choose `scoreboard.csv` with format **CSV**. Paste this mapping so the graphic reads the supplied column names.

```json
{"home":"home_team","away":"away_team","homeScore":"home_points","awayScore":"away_points","period":"status"}
```

1. When Preview shows North 4, South 3 and `Final`, take it to Program. In `scoreboard.csv`, replace the `4` in the second row with `5`. Save the file and check that the Program score updates in a few seconds.
2. Rename the `home_points` header to `other`, save, and check that Program keeps North 5. Restore the header, change `5` to `6`, and check that Program updates again.
3. Start the loopback server from the [HTTP title feed check](#optional-http-title-feed-check). Add a second copy of `scoreboard.html` and link it to `http://127.0.0.1:8765/scoreboard.json` as **JSON**. Leave the mapping blank. The second copy should show North 4 while the CSV copy stays at North 6.
4. Save and reopen the project with the server running. The HTTP copy should retain its last score and show **Graphics data feed paused**. Edit `homeScore` in `scoreboard.json` and choose **Start feed**. Check that only the HTTP copy updates. Stop the server and check that the HTTP copy keeps its last valid score.

### Optional native NDI tally check

If you have a build with the NDI SDK option and the separately installed NDI runtime and GStreamer plugin, run `liveforge --ndi-tally-test` on Ubuntu or `liveforge.exe --ndi-tally-test` on Windows. The check creates its own software sender, verifies its Preview and Program flags, and checks the Program picture. Record the runtime version and the command output. [NDI tally setup](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/operations.md#cameras-screen-capture-and-network-inputs)

### Optional macro check

With the loopback remote service running, send `remote-macro.json` from the extracted folder. Substitute the address and code displayed in LiveForge. Use `curl.exe` on Windows and `curl` on Ubuntu. Check that Color Bars land on Program and the panel reflects the change.

```text
curl --fail-with-body -H "Authorization: Bearer ACCESS_CODE" -H "Content-Type: application/json" --data-binary "@remote-macro.json" "LOOPBACK_ADDRESS/v1/action"
```

### TSL tally without hardware

Start the loopback service in **Tools → Remote control…** and note its port and access code. Open two terminals in the extracted kit. Run the listener in the first and the sender in the second. On Windows, use `py -3` in place of `python3`. Replace `PORT` with the remote control port and enter the access code when prompted.

```text
python3 tsl-tally.py --listen
python3 tsl-tally.py --api-port PORT --map 0=builtin:0 --map 1=builtin:1
```

Select Color bars for Preview, then Cut. The listener should show Preview on display 0, then Program on display 0 and Preview on display 1. Select Color bars again to see both lamps on display 0. Stop the remote service and confirm that both displays go off. Stop the sender and listener with Ctrl+C. Use `--api-port PORT --list` to find IDs for other available sources.

### Optional macro trigger check

Start the loopback remote service and reuse the preceding command with `@remote-trigger.json`. At the switcher, take Black, select Color Bars, and press **Cut** manually. The switcher should take Color Bars and activate **Fade to black**. Stop the remote service to clear the rule, then restore Program with **Fade to black**.

Use a fresh Channel project and remote session for a clip-end event. Send `@remote-clip-end-trigger.json`, open **Playlist…**, and play Opening on Program. After the trimmed red clip reaches its out point, check that **Fade to black** activates. To check a manual skip, run this in a fresh remote session and press **Next cue** during Opening. The skip leaves the rule waiting for the next natural clip end. Stop the remote service and restore Program when finished.

### Mixed rundown cues

Open a fresh copy of `Mixed-cue-rehearsal.lfproject`. In **Tools → Playlist… → Dry run…**, check the slide, overlay, wait, gain change, trimmed clip, overlay hide and final cut. The dry run leaves Program idle. Choose the first cue and click **Play on Program**. During the eight-second wait, select the later gain cue and change 45% to 30%. Try editing the active wait and check that its controls are disabled. Watch the title appear over the fallback slate, the clip take with the revised gain, the title disappear and the gain return to 100%. The final color bars are followed by the previous Program source.

In a fresh copy, open **Schedule… → Dry run…**. Check that Hard starts at the slide and Soft at the wait, with Hard first for their shared UTC time. Pick the Hard start, move it a minute ahead, and keep its two-minute late window. Enable **Arm schedule** and **Hold starts when this project opens**, then save, close and reopen before the due time. Release the hold after the due time. The slide should start once and the remaining events should follow in order.

When the run finishes, close and reopen the project again while the Hard start is still within its late window. Release **Hold starts**. Open **Schedule…** and confirm that the Hard start still reads **Started**. Check that the rundown stays stopped and that the slide, title and gain change do not run again. Disarm and save when finished.

### PTZ without a camera

Use Python 3 to run the simulator in the extracted folder. It provides a loopback video slate, an ONVIF service and a Sony-framed VISCA UDP endpoint. The position readout and terminal log show the simulated motion.

On Ubuntu, run `python3 ptz-simulator.py`. On Windows, run `py -3 ptz-simulator.py`.

1. Open `PTZ-rehearsal.lfproject`. Wait for **Simulated PTZ camera** to show **Receiving** and the green slate to appear in Preview. Program starts on black.
2. In **Tools → Camera PTZ…**, select **Simulated PTZ camera**. For ONVIF, use `http://127.0.0.1:8766/ptz` and profile token `rehearsal`. Leave the authentication choice at **WS-Security UsernameToken** and the credential fields empty. Keep **Block moves on Program** selected and click **Apply**.
3. Click **Read position**, jog right, up and zoom in, and read the position again. Each coordinate should change. Check that the terminal reports each move and Stop. Use **Read presets**, store a named preset at the new position, jog away and confirm **Recall…**. Read the coordinates again to check the saved position returned.
4. Cut the simulated input from Preview to Program and reopen **Camera PTZ…**. Check that the jog and recall buttons are disabled and the dialog shows the Program block. Select Black for Preview and Cut again to restore the controls.
5. Switch the protocol to **VISCA over IP (Sony UDP)**, enter IPv4 address `127.0.0.1` and UDP port `52381`, and click **Apply**. Repeat the position, jog and Program checks, using **Store in selected slot** with a spare numbered preset. The camera terminal should show both VISCA motion and Stop commands.

The test video lasts about four minutes per connection. Use **Retry Now** on the network input if the picture needs to reconnect. Stop the simulator with Ctrl+C when finished. For automated authentication, lost Stop and active movement cancellation checks, see the [PTZ validation log](https://github.com/diegodella1/LiveForge/actions/runs/47980690253).

### Optional PTZ camera check

If your LiveForge build includes **Tools → Camera PTZ…**, add an available ONVIF or Sony VISCA over IP camera as a video input. Keep it in Preview and choose the matching protocol and connection settings under **Camera PTZ…**. Read the position, jog each axis and use a spare preset slot or name to verify store and confirmed recall. Take the source to Program and check that jog and recall are blocked. Return to a different Program source when finished. Record the camera model, firmware, protocol and any Stop or preset failures in the results. [Camera setup](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/operations.md#camera-ptz)

Use a second copy for any case that edits the playlist or arms the schedule. Keep the access code private and leave streaming, recording and external destinations stopped during the rehearsal. [Operations manual](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/operations.md)

## Results

Fill in [RESULTS.md](RESULTS.md) with the platform, build and observations. Add the model of a MIDI controller or camera if you used one. Record any failure steps and include a screenshot or short recording if available. Physical PTZ, MIDI and tally interoperability are tracked alongside the software rehearsal. [Requirements tracker](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/requirements.csv)
