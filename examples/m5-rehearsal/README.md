# LiveForge M5 test kit

Use the installers from the same prerelease as this kit. Choose `LiveForge-0.36.0-windows-x64-setup.exe` for Windows 11 x64 or `liveforge_0.36.0_amd64.deb` for Ubuntu 24.04 x64. The release includes `SHA256SUMS` for both installers. [Verified installers](https://github.com/diegodella1/LiveForge/releases)

Extract the entire kit into a writable folder. Open `Channel-rehearsal.lfproject` from LiveForge’s **Project** menu. The schedule opens disarmed. The project includes two short clips, a green fallback slate and sample title data. The middle clip is intentionally missing. Keep the supplied files together and use a fresh extracted copy for each platform.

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

### Optional macro check

With the loopback remote service running, send `remote-macro.json` from the extracted folder. Substitute the address and code displayed in LiveForge. Use `curl.exe` on Windows and `curl` on Ubuntu. Check that Color Bars land on Program and the panel reflects the change.

```text
curl --fail-with-body -H "Authorization: Bearer ACCESS_CODE" -H "Content-Type: application/json" --data-binary "@remote-macro.json" "LOOPBACK_ADDRESS/v1/action"
```

### Optional macro trigger check

Start the loopback remote service and reuse the preceding command with `@remote-trigger.json`. At the switcher, take Black, select Color Bars, and press **Cut** manually. The switcher should take Color Bars and activate **Fade to black**. Stop the remote service to clear the rule, then restore Program with **Fade to black**.

### Mixed rundown cues

Open a fresh copy of `Mixed-cue-rehearsal.lfproject` in a build with **Tools → Playlist… → Add cue…**. In **Dry run…**, check the slide, overlay, wait, gain change, trimmed clip, overlay hide and final cut. The dry run leaves Program idle. Choose the first cue and click **Play on Program**. During the eight-second wait, select the later gain cue and change 45% to 30%. Try editing the active wait and check that its controls are disabled. Watch the title appear over the fallback slate, the clip take with the revised gain, the title disappear and the gain return to 100%. The final color bars are followed by the previous Program source. The schedule opens disarmed.

### Optional PTZ camera check

If your LiveForge build includes **Tools → Camera PTZ…**, add an available ONVIF or Sony VISCA over IP camera as a video input. Keep it in Preview and choose the matching protocol and connection settings under **Camera PTZ…**. Read the position, jog each axis and use a spare preset slot or name to verify store and confirmed recall. Take the source to Program and check that jog and recall are blocked. Return to a different Program source when finished. Record the camera model, firmware, protocol and any Stop or preset failures in the results. [Camera setup](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/operations.md#camera-ptz)

Use a second copy for any case that edits the playlist or arms the schedule. Keep the access code private and leave streaming, recording and external destinations stopped during the rehearsal. [Operations manual](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/operations.md)

## Results

Fill in [RESULTS.md](RESULTS.md) with the platform, build and observations. Add the model of a MIDI controller if you used one. Record any failure steps and include a screenshot or short recording if available. Remaining M5 acceptance includes physical PTZ, MIDI and tally, plus operator qualification of unattended recovery and triggers. [Requirements tracker](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/requirements.csv)
