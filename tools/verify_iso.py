#!/usr/bin/env python3
"""Check isolated recordings with and without source audio."""
import argparse
import json
import os
from pathlib import Path
import subprocess

from verify_av import pixel, run
from verify_dual_record import peak
from verify_input_audio import levels


def inspect(path):
    return json.loads(run(
        "ffprobe", "-v", "error", "-show_entries", "stream=codec_type:format=duration",
        "-of", "json", str(path), stdout=subprocess.PIPE,
    ).stdout)


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    clip = directory / "clip.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000",
        "-c:v", "libx264", "-c:a", "aac", "-t", "6", str(clip))
    bank = directory / "bank.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=blue:s=640x360:r=30",
        "-f", "lavfi", "-i", "sine=frequency=1250:sample_rate=48000",
        "-c:v", "libx264", "-c:a", "aac", "-t", "9", str(bank))
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    audio_options = ["--iso-audio", "--second-iso", str(directory / "library.mkv"), "--bank-file", str(bank)]
    for mode, options in (("video", []), ("audio", audio_options)):
        run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / f"program-{mode}.mkv"),
            "--clip", str(clip), "--iso", str(directory / f"isolated-{mode}.mkv"),
            *options, env=env, timeout=28)
        program = directory / f"program-{mode}-00000.mkv"
        isolated = directory / f"isolated-{mode}-00000.mkv"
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
        if options:
            assert peak(isolated, 1) > 250, "Source tone was absent from the ISO"
            assert peak(program, 0.5) < 100, "ISO source leaked into Program before the take"
            assert peak(program, 3) > 250, "Source tone was absent while the clip was on Program"
            assert peak(program, 4.7) > 250, "Program audio stopped with the ISO"
            assert peak(program, 6) < 100, "Source tone stayed on Program after cutting to black"
            library = directory / "library-00000.mkv"
            tracks = inspect(library)
            assert {track["codec_type"] for track in tracks["streams"]} == {"video", "audio"}, tracks
            assert float(tracks["format"]["duration"]) >= 3.5, tracks
            red, green, blue = pixel(library, 3)
            assert blue > 190 and max(red, green) < 30, (red, green, blue)
            for file, second, expected, other in ((isolated, 1, 750, 1250), (library, 1, 1250, 750),
                                                  (library, 3, 1250, 750), (program, 3, 750, 1250)):
                wanted, unwanted = levels(file, second, (expected, other))
                assert wanted > 500 and unwanted < 160, (file, second, wanted, unwanted)
    print("PASS video-only ISO and two concurrent source ISOs with independent audio and stop")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
