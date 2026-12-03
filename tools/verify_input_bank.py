#!/usr/bin/env python3
"""Record two dynamically attached video sources in a saved and reopened scene."""
import argparse
import json
import os
from pathlib import Path
import subprocess

from verify_av import run
from verify_dual_record import peak
from verify_scene import frame, sample


def verify(binary, directory, layers=False, dual_scene=False):
    directory.mkdir(parents=True, exist_ok=False)
    paths = [directory / "red.mp4", directory / "blue.mp4"]
    for path in paths:
        args = ["ffmpeg", "-v", "error", "-f", "lavfi", "-i", f"color={path.stem}:s=640x360:r=30"]
        if path == paths[0]:
            args += ["-f", "lavfi", "-i", "sine=frequency=700:sample_rate=48000", "-c:a", "aac"]
        run(*args, "-c:v", "libx264", "-t", "11", str(path))
    project = directory / "bank.lfproject"
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", "10", "--record", str(directory / "bank.mkv"),
        "--bank-test", str(project), "--bank-file", str(paths[0]), "--bank-file", str(paths[1]),
        *(["--layer-test"] if layers else []), *(["--dual-scene-test"] if dual_scene else []),
        env=env, timeout=35)
    document = json.loads(project.read_text())
    assert [entry["path"] for entry in document["inputs"]] == ["blue.mp4", "red.mp4"]
    assert document["inputs"][1]["name"] == "Background source"
    assert document["scene"]["background"] == document["inputs"][1]["slot"]
    assert document["scene"]["inset"] == document["inputs"][0]["slot"]
    assert document["scene"]["backgroundInputId"] == document["inputs"][1]["id"]
    assert document["scene"]["insetInputId"] == document["inputs"][0]["id"]
    recording = directory / "bank-00000.mkv"
    if dual_scene:
        packet_times = run(
            "ffprobe", "-v", "error", "-select_streams", "v:0",
            "-show_entries", "packet=pts_time", "-of", "json",
            str(recording), stdout=subprocess.PIPE,
        ).stdout
        timestamps = [float(packet["pts_time"]) for packet in json.loads(packet_times)["packets"]]
        assert len(timestamps) >= 240 and timestamps[-1] >= 8.5, (
            "Program video stopped or dropped too many frames", len(timestamps),
            timestamps[-1:] or "no video timestamps",
        )
    picture = frame(recording, 5)
    background = sample(picture, 15, 130)
    inset = sample(picture, 250, 130)
    assert background[0] > 175 and max(background[1:]) < 35, background
    assert inset[2] > 175 and max(inset[:2]) < 35, inset
    assert peak(recording, 5) > 250, "Scene audio from the dynamic background source was absent"
    direct = sample(frame(recording, 7), 40, 40)
    assert direct[2] > 175 and max(direct[:2]) < 35, ("direct Take", direct)
    if dual_scene:
        catalog = document["scenes"]
        assert [entry["name"] for entry in catalog] == ["Scene A", "Interview", "Scene B"]
        assert len({entry["id"] for entry in catalog}) == 3
        assert document["previewSceneId"] == catalog[1]["id"]
        interview = catalog[1]["scene"]
        assert interview["backgroundInputId"] == document["inputs"][0]["id"]
        assert interview["insetInputId"] == document["inputs"][1]["id"]
        assert document["secondScene"]["scene"]["background"] == 1
        after_take = frame(recording, 7)
        next_inset = sample(after_take, 250, 130)
        assert next_inset[0] > 175 and max(next_inset[1:]) < 35, ("duplicated scene inset", next_inset)
    if layers:
        assert document["extraLayers"][1]["inputId"] == document["inputs"][0]["id"]
        top = sample(picture, 65, 40)
        assert top[2] > 175 and max(top[:2]) < 35, ("extra layer order", top)
    if dual_scene:
        print("PASS scene duplication, rename, order, save/reopen, and a verified Program switch")
    else:
        print("PASS dynamic input bank, saved scene references, independent recorded audio, and direct Take")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--layers", action="store_true")
    parser.add_argument("--dual-scene", action="store_true")
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve(), args.layers, args.dual_scene)
