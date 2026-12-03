#!/usr/bin/env python3
"""Check the partial T-bar, fade to black, and restoration in Program."""
import argparse
import os
from pathlib import Path

from verify_av import pixel, run
from verify_dual_record import peak


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", "10", "--record", str(directory / "switcher.mkv"),
        "--manual-switcher", env=env, timeout=30)
    recording = directory / "switcher-00000.mkv"
    baseline, half, cancelled, blackout, restore = (
        max(pixel(recording, second)) for second in (1, 3, 4.4, 6, 8)
    )
    assert baseline > 75 and baseline * 0.3 < half < baseline * 0.7, (baseline, half)
    assert abs(cancelled - baseline) < 10, (baseline, cancelled)
    assert blackout < 8 and abs(restore - baseline) < 10, (baseline, blackout, restore)
    assert peak(recording, 6) < 100, "Program audio survived an audio blackout"
    run(str(binary.resolve()), "--smoke", "10", "--record", str(directory / "picture-only.mkv"),
        "--manual-switcher", "--keep-blackout-audio", env=env, timeout=30)
    picture_only = directory / "picture-only-00000.mkv"
    assert max(pixel(picture_only, 6)) < 8 and peak(picture_only, 6) > 250
    print("PASS T-bar, fade to black, and separate Program audio policy")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
