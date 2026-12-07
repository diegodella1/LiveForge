# LiveForge M5 test kit

Use the `v0.36.0-m6.2` prerelease on Windows 11 or Ubuntu 24.04 (x64). Choose `LiveForge-0.36.0-windows-x64-setup.exe` for Windows or `liveforge_0.36.0_amd64.deb` for Ubuntu. The release includes `SHA256SUMS` for both installers. [Verified installers](https://github.com/diegodella1/LiveForge/releases/tag/v0.36.0-m6.2)

Extract the entire kit into a writable folder. Open `Channel-rehearsal.lfproject` from LiveForge’s **Project** menu. The schedule opens disarmed. The project includes two short clips, a green fallback slate and sample title data. The middle clip is intentionally missing. Keep the supplied files together and use a fresh extracted copy for each platform.

## Rehearsal

1. **Dry run.** Open **Tools → Playlist… → Dry run…**. Check that Opening is readable and trimmed from 1.000 to 6.500 seconds, the middle clip is missing, and Resume is readable. Open **Schedule… → Dry run…** and check that the two starts share the same stored UTC time, Hard appears before Soft, and the selected start shows the expected playlist actions. Program and playlist transport should stay unchanged.
2. **Playback and fallback.** In **Tools → Playlist…**, select Opening and choose **Play on Program**. Watch red Opening play for about 5.5 seconds, skip the missing item and advance to blue Resume. In a fresh copy, remove Resume from the playlist and repeat. Green Fallback Slate should remain on Program after the missing clip exhausts the list.
3. **Live schedule and hold.** In a fresh copy, use **Schedule… → Edit start…** to move the Hard start to a time a minute or two ahead in your timezone. Leave the Soft start unchanged. Set a lateness window that allows time to release the hold, enable **Arm schedule**, enable **Hold starts** and save. Check that Program stays unchanged through the start time. Release **Hold starts** within the lateness window and check that Opening starts once. Disarm and save after the check.
4. **Local title data.** Open **Graphics → Overlay channels…**, select channel 1 and preview and take the title. Check for `Title loaded from local JSON`. Keep **Update title on air** enabled under **Data…**. Change `detail` in `title.json`, wait for the new text, then save invalid JSON and check that the previous valid text stays visible. Restore valid JSON or use **Data…** to select `title.csv` and check for `Title loaded from local CSV`.
5. **Remote panel and tally.** Open **Tools → Remote control…**, start the loopback service and open the displayed address in a local browser. Enter the access code, select the color bars or fallback slate as Preview, and use **Cut**. Confirm that the browser and desktop agree on Program and Preview. Reopen the panel and check that it shows the current tally. If you have a MIDI controller and a browser with Web MIDI, use **Enable MIDI** and **Learn** to bind a button, test feedback, then unplug and reconnect the controller to check that tally returns. Stop the remote service when finished.

### Optional macro check

With the loopback remote service running, send `remote-macro.json` from the extracted folder. Substitute the address and code displayed in LiveForge. Use `curl.exe` on Windows and `curl` on Ubuntu. Check that Color Bars land on Program and the panel reflects the change.

```text
curl --fail-with-body -H "Authorization: Bearer ACCESS_CODE" -H "Content-Type: application/json" --data-binary "@remote-macro.json" "LOOPBACK_ADDRESS/v1/action"
```

Use a second copy for any case that edits the playlist or arms the schedule. Keep the access code private and leave streaming, recording and external destinations stopped during the rehearsal. [Operations manual](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/operations.md)

## Results

Fill in [RESULTS.md](RESULTS.md) with the platform, build and observations. Add the model of a MIDI controller if you used one. Record any failure steps and include a screenshot or short recording if available. The remaining M5 work includes PTZ, unattended source recovery and event triggers, HTTP/HTML graphics data, broader rundown events, and physical tally qualification. [Requirements tracker](https://github.com/diegodella1/LiveForge/blob/codex/liveforge-m6-validation/docs/requirements.csv)
