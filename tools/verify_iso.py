#!/usr/bin/env python3
"""Check isolated recordings with and without source audio."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess

from verify_av import pixel, run
from verify_dual_record import check_recording_profile, peak
from verify_input_audio import levels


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
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    audio_options = ["--iso-audio", "--second-iso", str(directory / "library.mkv"),
                     "--bank-file", str(bank), "--secondary-hd"]
    for mode, options in (("video", []), ("audio", audio_options)):
        run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / f"program-{mode}.mkv"),
            "--clip", str(clip), "--iso", str(directory / f"isolated-{mode}.mkv"),
            *options, env=env, timeout=28)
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
        red, green, blue = pixel(isolated, 2)
        assert red > 190 and blue > 190 and green < 30, (red, green, blue)
        late = pixel(program, 6)
        assert len(late) == 3 and max(late) < 12, late
        main_time = timeline(directory / f"program-{mode}.mkv", "program")
        iso_time = timeline(directory / f"isolated-{mode}.mkv", "source" if options else "none")
        assert main_time["clock_id"] == iso_time["clock_id"], (main_time, iso_time)
        delay = (iso_time["offset_ns"] - main_time["offset_ns"]) / 1_000_000_000
        assert 0.5 < delay < 1.6, delay
        if options:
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


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
