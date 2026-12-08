#!/usr/bin/env python3
"""Check isolated recordings with and without source audio."""
import argparse
import json
from pathlib import Path
import re
import signal
import subprocess
import time

from verify_av import pixel, run
from verify_dual_record import check_recording_profile, peak, recording_environment
from verify_input_audio import levels
from verify_sync import beep_times, flash_times, log, match_events, ordered_video_packet_metrics, video_packet_metrics, white_frames


def inspect(path):
    return json.loads(run(
        "ffprobe", "-v", "error", "-show_entries", "stream=codec_type:format=duration",
        "-of", "json", str(path), stdout=subprocess.PIPE,
    ).stdout)


def timeline(path, audio):
    metadata = json.loads(path.with_suffix(".timeline.json").read_text())
    assert metadata["version"] == 1 and metadata["state"] == "closed", metadata
    assert metadata["audio"] == audio, metadata
    assert len(metadata["segments"]) == 1, metadata
    segment = metadata["segments"][0]
    assert segment["file"] == path.stem + "-00000.mkv", segment
    assert 0 <= segment["start_ns"] < segment["end_ns"], segment
    return metadata


def flash(path):
    output = run("ffmpeg", "-hide_banner", "-copyts", "-i", str(path), "-an",
                 "-vf", "scale=1:1,signalstats,metadata=select:key=lavfi.signalstats.YAVG:value=220:function=greater,showinfo",
                 "-f", "null", "-", stderr=subprocess.PIPE, text=True).stderr
    match = re.search(r"pts_time:([0-9.]+)", output)
    assert match, f"Missing white flash in {path}"
    return float(match[1])


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "clip.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000",
        # The clip opens at 1.2 s and is taken at 2.2 s in audio mode. A source
        # already recording to ISO should play through the Take without a seek.
        "-vf", "drawbox=x=0:y=0:w=iw:h=ih:color=white:t=fill:enable='between(t,1.55,1.79)'",
        "-c:v", "libx264", "-c:a", "aac", "-t", "6", str(clip))
    bank = directory / "bank.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=blue:s=640x360:r=30",
        "-f", "lavfi", "-i", "sine=frequency=1250:sample_rate=48000",
        "-c:v", "libx264", "-c:a", "aac", "-t", "9", str(bank))
    env = recording_environment()
    audio_options = ["--iso-audio", "--second-iso", str(directory / "library.mkv"),
                     "--bank-file", str(bank), "--secondary-hd"]
    for mode, options in (("video", []), ("audio", audio_options)):
        command = [str(binary.resolve()), "--smoke", "8", "--record", str(directory / f"program-{mode}.mkv"),
                   "--clip", str(clip), "--iso", str(directory / f"isolated-{mode}.mkv"), *options]
        if env.get("LIVEFORGE_TRACE_CLIP_ISO_VIDEO") == "1":
            diagnostic = directory / f"clip-{mode}.log"
            with diagnostic.open("wb") as output:
                run(*command, env=env, timeout=28, stdout=output, stderr=subprocess.STDOUT)
            if mode == "audio":
                trace = diagnostic.read_text(encoding="utf-8", errors="replace")
                for stage in ("clip-decoder", "clip-bridge", "program-input", "program-tap"):
                    assert f"ISO flash {stage} bright 1" in trace, f"Missing flash at {stage} in {diagnostic}"
        else:
            run(*command, env=env, timeout=28)
        program = directory / f"program-{mode}-00000.mkv"
        isolated = directory / f"isolated-{mode}-00000.mkv"
        expected_profile = (1280, 720, 2500) if options else (1920, 1080, 4500)
        check_recording_profile(isolated, *expected_profile, encoder="source")
        main = inspect(program)
        iso = inspect(isolated)
        assert float(main["format"]["duration"]) >= 6.5, main
        assert 2 <= float(iso["format"]["duration"]) <= 4.5, iso
        assert {entry["codec_type"] for entry in main["streams"]} == {"video", "audio"}, main
        expected_tracks = {"video", "audio"} if options else {"video"}
        assert {entry["codec_type"] for entry in iso["streams"]} == expected_tracks, iso
        # Sample the magenta plate before the white flash used for clock alignment.
        red, green, blue = pixel(isolated, 1)
        assert red > 190 and blue > 190 and green < 30, (red, green, blue)
        late = pixel(program, 6)
        assert len(late) == 3 and max(late) < 12, late
        main_time = timeline(directory / f"program-{mode}.mkv", "program")
        iso_time = timeline(directory / f"isolated-{mode}.mkv", "source" if options else "none")
        assert main_time["clock_id"] == iso_time["clock_id"], (main_time, iso_time)
        delay = (iso_time["offset_ns"] - main_time["offset_ns"]) / 1_000_000_000
        assert 0.5 < delay < 1.6, delay
        if options:
            if env.get("LIVEFORGE_TEST_DIRECT_CLIP_ISO", "1") == "1":
                assert iso_time.get("timestamp_source") == "decoder", iso_time
            assert peak(isolated, 1) > 250, "Source tone was absent from the ISO"
            assert peak(program, 0.5) < 100, "ISO source leaked into Program before the take"
            assert peak(program, 3) > 250, "Source tone was absent while the clip was on Program"
            assert peak(program, 4.7) > 250, "Program audio stopped with the ISO"
            assert peak(program, 6) < 100, "Source tone stayed on Program after cutting to black"
            library = directory / "library-00000.mkv"
            check_recording_profile(library, 1280, 720, 2500, encoder="source")
            library_time = timeline(directory / "library.mkv", "source")
            assert library_time["clock_id"] == main_time["clock_id"], library_time
            assert library_time["offset_ns"] > iso_time["offset_ns"], library_time
            iso_flash = flash(isolated)
            assert iso_flash < 2.15, f"Taking the clip appears to have restarted the ISO, flash at {iso_flash:.3f} s"
            alignment = flash(program) - (delay + iso_flash)
            assert abs(alignment) < 0.15, f"Program and ISO flash differ by {alignment:.3f} s"
            print(f"Program minus ISO flash on the shared clock: {alignment * 1000:+.1f} ms")
            tracks = inspect(library)
            assert {track["codec_type"] for track in tracks["streams"]} == {"video", "audio"}, tracks
            assert float(tracks["format"]["duration"]) >= 3.5, tracks
            red, green, blue = pixel(library, 3)
            assert blue > 190 and max(red, green) < 30, (red, green, blue)
            for file, second, expected, other in ((isolated, 1, 750, 1250), (library, 1, 1250, 750),
                                                  (library, 3, 1250, 750), (program, 3, 750, 1250)):
                wanted, unwanted = levels(file, second, (expected, other))
                assert wanted > 500 and unwanted < 160, (file, second, wanted, unwanted)
    print("PASS independent source ISOs, isolated audio and shared Program/ISO timeline")


def verify_live_clock(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "clip.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=320x180:r=30",
        "-t", "12", "-c:v", "libx264", str(clip))
    program = directory / "program.mkv"
    isolated = directory / "iso.mkv"
    manifests = [path.with_suffix(".timeline.json") for path in (program, isolated)]
    command = [str(binary.resolve()), "--smoke", "12", "--record", str(program),
               "--clip", str(clip), "--iso", str(isolated), "--iso-throughout"]
    with (directory / "recording.log").open("wb") as log, subprocess.Popen(
        command, env=recording_environment(), stdout=log, stderr=subprocess.STDOUT,
    ) as app:
        try:
            deadline = time.monotonic() + 8
            while not all(path.is_file() and json.loads(path.read_text())["state"] == "recording"
                          for path in manifests):
                if app.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("Program and ISO did not start before the clock-stall probe")
                time.sleep(0.05)
            time.sleep(0.5)
            app.send_signal(signal.SIGSTOP)
            try:
                time.sleep(0.9)
            finally:
                app.send_signal(signal.SIGCONT)
            assert app.wait(timeout=24) == 0, "The outputs did not finalize after the stall"
        finally:
            if app.poll() is None:
                app.kill()

    for name, path, audio in (("Program", program, "program"), ("ISO", isolated, "none")):
        data = timeline(path, audio)
        packets = video_packet_metrics([directory / segment["file"] for segment in data["segments"]], 30)
        assert packets["largest_interval_ms"] >= 650, (name, packets)
        assert abs(data["requested_stop_ns"] / 1e9 - packets["last_pts_seconds"]) < 1, (name, data, packets)
        print(f"PASS {name} preserved a {packets['largest_interval_ms']:.0f} ms gap on the recording clock")


def verify_clip_transport(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    with_audio = directory / "with-audio.mp4"
    video_only = directory / "video-only.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-f", "lavfi", "-i", r"aevalsrc=0.035*sin(2*PI*750*t)+0.6*between(t\,1.4\,1.6)*sin(2*PI*1000*t):s=48000",
        "-vf", "drawbox=x=0:y=0:w=iw:h=ih:color=white:t=fill:enable='between(t,1.4,1.6)'",
        "-t", "9", "-c:v", "libx264", "-c:a", "aac", str(with_audio))
    run("ffmpeg", "-v", "error", "-i", str(with_audio), "-an", "-c:v", "copy", str(video_only))
    env = recording_environment()
    env.pop("LIVEFORGE_TEST_DIRECT_CLIP_ISO", None)
    report = {}
    for clip, has_audio in ((with_audio, True), (video_only, False)):
        recording = directory / f"iso-{clip.stem}.mkv"
        run(str(binary.resolve()), "--clip", str(clip), "--clip-iso-transport-test", str(recording),
            env=env, timeout=35)
        metadata = timeline(recording, "source")
        timestamp_source = "decoder" if has_audio else None
        assert metadata.get("timestamp_source") == timestamp_source, metadata
        segment = directory / metadata["segments"][0]["file"]
        tracks = inspect(segment)["streams"]
        assert {track["codec_type"] for track in tracks} == {"video", "audio"}, tracks
        timing = ordered_video_packet_metrics([segment], 30)
        assert timing["non_monotonic_pts_packets"] == 0 and timing["packets_with_pts"] > 0, timing
        audio_peak = peak(segment, 0.25)
        assert (audio_peak > 250 if has_audio else audio_peak < 100), (clip.name, audio_peak)
        paused = recording.with_stem(recording.stem + "-paused")
        paused_metadata = timeline(paused, "source")
        assert "timestamp_source" not in paused_metadata, paused_metadata
        paused_segment = directory / paused_metadata["segments"][0]["file"]
        paused_peak = peak(paused_segment, 0.25)
        paused_pixel = pixel(paused_segment, 0.25)
        assert paused_peak < 100 and paused_pixel[0] > 190 and paused_pixel[2] > 190, (clip.name, paused_peak, paused_pixel)
        resumed_peak = peak(paused_segment, 1.0)
        assert (resumed_peak > 250 if has_audio else resumed_peak < 100), (clip.name, resumed_peak)
        report[clip.stem] = {"timestamp_source": timestamp_source, "video_packets": timing, "audio_peak": audio_peak,
                             "paused_audio_peak": paused_peak, "paused_picture": list(paused_pixel), "resumed_audio_peak": resumed_peak}
        if has_audio:
            held_frames = metadata["video"]["hold_frames_submitted"]
            assert held_frames > 0 and timing["largest_interval_ms"] < 500, (held_frames, timing)
            silence = log(["-copyts", "-i", str(segment)], "-vn", "-af", "silencedetect=n=-52dB:d=0.5")
            hold = re.search(r"silence_end: ([\d.]+) \| silence_duration: ([\d.]+)", silence)
            assert hold, silence
            end, seconds = map(float, hold.groups())
            held_picture = pixel(segment, end - seconds / 2)
            assert held_picture[0] > 190 and held_picture[2] > 190, held_picture
            pts = run("ffprobe", "-v", "error", "-select_streams", "v:0", "-show_packets", "-show_entries", "packet=pts_time",
                      "-of", "csv=p=0", str(segment), stdout=subprocess.PIPE, text=True).stdout.splitlines()
            start = end - seconds
            frame_times = [float(value.split(",", 1)[0]) for value in pts if value]
            during_hold = [time for time in frame_times if start < time < end]
            bounds = [start, *during_hold, end]
            held_gap = max(second - first for first, second in zip(bounds, bounds[1:]))
            assert held_gap <= 2 / 30 + 0.001, held_gap
            source = ["-copyts", "-i", str(segment)]
            offsets, missing_flash, missing_beep = match_events(flash_times(white_frames(source)), beep_times(source), 0.25)
            assert len(offsets) == 1 and not missing_flash and not missing_beep and abs(offsets[0]) <= 40, (
                offsets, missing_flash, missing_beep)
            report[clip.stem].update(hold_frames_submitted=held_frames, hold_silence_seconds=seconds,
                                     hold_largest_interval_ms=round(held_gap * 1000, 2),
                                     resumed_flash_to_tone_ms=offsets[0])
    (directory / "transport-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print("PASS Clip ISO pause, resume, seek and rewind with source audio and a video-only clip")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--clock-stall-only", action="store_true", help="Check Program and ISO timestamps across a Linux process stall")
    parser.add_argument("--clip-transport-only", action="store_true", help="Check Clip playback controls while recording ISO")
    args = parser.parse_args()
    if args.clock_stall_only:
        verify_live_clock(args.binary, args.directory.resolve())
    elif args.clip_transport_only:
        verify_clip_transport(args.binary, args.directory.resolve())
    else:
        verify(args.binary, args.directory.resolve())
