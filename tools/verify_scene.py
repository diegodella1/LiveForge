#!/usr/bin/env python3
"""Inspect the recorded composition and verify the on-air editing lock."""
import argparse
from array import array
from itertools import groupby
import json
import os
from pathlib import Path
import subprocess

from verify_av import run, trace_hang
from verify_input_audio import levels, recording_pcm, tone_levels, tone_spectrum


def frame(file, seconds, *, decode_from_start=False):
    media = ["-i", str(file)]
    seek = ["-ss", str(seconds)]
    source = media + seek if decode_from_start else seek + media
    return run(
        "ffmpeg", "-v", "error", *source,
        "-frames:v", "1", "-vf", "scale=320:180", "-pix_fmt", "rgb24",
        "-f", "rawvideo", "-", stdout=subprocess.PIPE,
    ).stdout


def sample(image, x, y):
    start = (y * 320 + x) * 3
    pixel = tuple(image[start:start + 3])
    assert len(pixel) == 3
    return pixel


def verify_chroma_phases(recording):
    raw = run("ffmpeg", "-v", "error", "-i", str(recording), "-an",
              "-vf", "scale=320:180", "-fps_mode", "passthrough", "-pix_fmt", "rgb24",
              "-f", "rawvideo", "-", stdout=subprocess.PIPE).stdout
    frame_bytes = 320 * 180 * 3
    assert raw and len(raw) % frame_bytes == 0, "Missing or incomplete chroma probe frames"
    red, blue, green, yellow = ((True, False, False), (False, False, True),
                                (False, True, False), (True, True, False))
    expected = [
        ("green key", (yellow, red, blue), (False, False)),
        ("green despill", (yellow, red, blue), (True, False)),
        ("blue despill", (green, red, yellow), (False, True)),
        ("key disabled", (green, red, blue), (False, False)),
    ]

    def classify(image):
        pixels = [sample(image, x, 80) for x in (60, 160, 260)]
        green_patch = sample(image, 136, 30)
        blue_patch = sample(image, 184, 30)
        for name, pattern, despill in expected:
            if all(all(value > 180 if bright else value < 32 for value, bright in zip(rgb, color))
                   for rgb, color in zip(pixels, pattern)):
                excess = (green_patch[1] - max(green_patch[0], green_patch[2]),
                          blue_patch[2] - max(blue_patch[0], blue_patch[1]))
                if all(-12 <= value <= 12 if suppressed else value > 16
                       for value, suppressed in zip(excess, despill)) and min(green_patch[0], blue_patch[0]) > 150:
                    return name
        return None

    views = memoryview(raw)
    frames = (classify(views[start:start + frame_bytes]) for start in range(0, len(raw), frame_bytes))
    sequence = [(phase, sum(1 for _ in group)) for phase, group in groupby(frames)]
    # Cue processing and recording can start on different wall-clock frames.
    # Count actual encoded frames in each phase without duplicating dropped frames.
    groups = iter(sequence)
    for name, _, _ in expected:
        count = next((count for phase, count in groups if phase == name and count >= 3), None)
        assert count is not None, f"Missing sustained {name} in {recording}: {sequence}"
        print(f"PASS recorded {name}: {count} consecutive frames", flush=True)


def verify(binary, directory, nested_only=False, collect_hang=False, chroma_only=False):
    directory.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    if nested_only:
        verify_nested_scene(binary, directory, env)
        return
    if chroma_only:
        verify_chroma(binary, directory, env, collect_hang)
        return
    clip = directory / "inset.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-c:v", "libx264", "-t", "7", str(clip))
    project = directory / "scene.lfproject"
    run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / "program.mkv"),
        "--clip", str(clip), "--scene-test", str(project), env=env, timeout=28)
    recording = directory / "program-00000.mkv"
    before = frame(recording, .55)
    after = frame(recording, 5)
    assert min(sample(before, 40, 40)) > 190, "Program failed to hold the previous input before Take"
    assert max(sample(after, 40, 40)) < 15, "Inset covered the background"
    inset = sample(after, 250, 130)
    assert 160 < inset[0] < 215 and inset[1] < 25 and 160 < inset[2] < 215, inset
    saved = json.loads(project.read_text())
    assert saved["scene"] == {
        "background": 1, "inset": 2, "size": 40, "horizontal": 90,
        "vertical": 90, "opacity": 75,
    }, saved
    print("PASS recorded PiP placement and opacity, Preview isolation, and Program edit lock")

    verify_nested_scene(binary, directory, env)
    verify_scene_effects(binary, directory, env, collect_hang)


def verify_nested_scene(binary, directory, env):
    nested_clip = directory / "nested-clip.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000", "-t", "12",
        "-c:v", "libx264", "-c:a", "aac", str(nested_clip))
    nested_project = directory / "nested.lfproject"
    trace = directory / "nested.log"
    try:
        with trace.open("wb") as output:
            run(str(binary.resolve()), "--nested-scene-test", str(nested_project), "--clip", str(nested_clip),
                "--record", str(directory / "nested.mkv"), env={**env, "QT_FORCE_STDERR_LOGGING": "1"},
                timeout=28, stdout=output, stderr=subprocess.STDOUT)
    finally:
        print(trace.read_text(encoding="utf-8", errors="replace"), end="")
    recording = directory / "nested-00000.mkv"
    recorded = frame(recording, 1)
    assert recorded, "The nested Program recording has no video frame at 1 s"
    for description, x, y in (("nested inset", 40, 35), ("direct inset", 280, 150)):
        r, g, b = sample(recorded, x, y)
        assert r > 220 and g < 25 and b > 220, (description, x, y, r, g, b)
    assert max(sample(recorded, 160, 90)) < 15, "The nested PiP covered the center of Program"
    original, = levels(nested_clip, 1, (750,))
    pcm = recording_pcm(recording, 1, align_to_recording=True)
    mixed, = tone_levels(pcm, (750,))
    if not 0.7 < mixed / original < 1.4:
        samples = array("h", pcm)
        print(f"Nested Program 750 Hz amplitude {mixed:.1f}, source {original:.1f}")
        for first in range(0, len(samples), 960):
            amplitude, phase = tone_spectrum(samples[first:first + 960], (750,))[0]
            print(f"  {1 + first / 48000:.3f}s, amplitude {amplitude:.0f}, phase {phase:+.1f} degrees")
        raise AssertionError("Nested Program audio differs from a single copy of the clip")
    saved = json.loads(nested_project.read_text())
    child, middle, parent = saved["scenes"]
    assert middle["scene"]["insetSceneId"] == child["id"], saved
    assert parent["scene"]["backgroundSceneId"] == middle["id"], saved
    print("PASS three-level nested scene, cycle rejection and a single copy of the shared audio")


def verify_scene_effects(binary, directory, env, collect_hang):
    color_clip = directory / "color.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=red:s=640x360:r=30",
        "-c:v", "libx264", "-t", "12", str(color_clip))
    upper = directory / "half-blue.png"
    pattern = "nullsrc=s=640x360:r=1,format=rgba,geq=r=0:g=0:b=255:a='if(lt(X,W/2),0,255)'"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", pattern, "-frames:v", "1", str(upper))
    color_project = directory / "color.lfproject"
    run(str(binary.resolve()), "--scene-color-test", str(color_project), "--clip", str(color_clip),
        "--library-image", str(upper), "--record", str(directory / "color-program.mkv"), env=env, timeout=28)
    color_recording = directory / "color-program-00000.mkv"
    corrected = frame(color_recording, 1.4)
    base_gray = sample(corrected, 60, 80)
    alpha_gray = sample(corrected, 250, 80)
    for gray in (base_gray, alpha_gray):
        assert min(gray) >= 12 and max(gray) - min(gray) < 9, gray
    assert min(base_gray) - max(alpha_gray) > 12, (base_gray, alpha_gray)
    bypassed = frame(color_recording, 3.7)
    red = sample(bypassed, 60, 80)
    blue = sample(bypassed, 250, 80)
    assert red[0] > 180 and max(red[1:]) < 32, red
    assert blue[2] > 180 and max(blue[:2]) < 32, blue
    saved = json.loads(color_project.read_text())
    assert saved["schemaVersion"] == 5 and saved["scenes"][0]["colors"][2]["saturation"] == 0, saved
    print("PASS color correction and alpha preservation, bypass undo, project reload and Program protection")

    verify_chroma(binary, directory, env, collect_hang)


def verify_chroma(binary, directory, env, collect_hang):
    plate = directory / "chroma.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=lime:s=640x360:r=30",
        "-vf", "drawbox=x=320:y=0:w=320:h=360:color=blue:t=fill,drawbox=x=220:y=80:w=200:h=200:color=red:t=fill,"
        "drawbox=x=240:y=24:w=70:h=76:color=0xb0d345:t=fill,drawbox=x=330:y=24:w=70:h=76:color=0xb64ccd:t=fill",
        "-c:v", "libx264", "-t", "12", str(plate))
    background = directory / "yellow.png"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=yellow:s=640x360", "-frames:v", "1", str(background))
    chroma_project = directory / "chroma.lfproject"
    chroma_log = directory / "chroma.log"
    command = [str(binary.resolve()), "--scene-chroma-test", str(chroma_project), "--clip", str(plate),
               "--library-image", str(background), "--record", str(directory / "chroma-program.mkv")]
    with chroma_log.open("wb") as output:
        with subprocess.Popen(command, env={**env, "QT_FORCE_STDERR_LOGGING": "1", "LIVEFORGE_TRACE_SHUTDOWN": "1"},
                              stdout=output, stderr=subprocess.STDOUT) as process:
            try:
                status = process.wait(timeout=38)
            except subprocess.TimeoutExpired:
                try:
                    if collect_hang:
                        trace_hang(process, directory / "chroma.backtrace.log")
                finally:
                    process.kill()
                raise
            if status:
                raise subprocess.CalledProcessError(status, command)
    recording = directory / "chroma-program-00000.mkv"
    verify_chroma_phases(recording)
    saved = json.loads(chroma_project.read_text())
    assert saved["schemaVersion"] == 24 and saved["scenes"][0]["chroma"][2] == {
        "mode": 1, "angle": 28, "noiseRadius": 4, "darkSensitivity": 96, "lightSensitivity": 104, "despill": 100,
    }, saved
    print("PASS green and blue chroma keys and despill, project reload, Program protection and key disable")
    with (directory / "layer-matte.log").open("wb") as output:
        run(str(binary.resolve()), "--layer-matte-test", str(chroma_project),
            "--ui-snapshot", str(directory / "layer-matte.png"), env=env | {"QT_FORCE_STDERR_LOGGING": "1"},
            stdout=output, stderr=subprocess.STDOUT, timeout=45)
    print("PASS scene inspector matte, layer changes and color Program output")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    subset = parser.add_mutually_exclusive_group()
    subset.add_argument("--nested-only", action="store_true", help="Run only the three-level Program recording.")
    subset.add_argument("--chroma-only", action="store_true", help="Run only the chroma key and despill recording.")
    parser.add_argument("--trace-hang", action="store_true", help="Collect a GDB backtrace through sudo if chroma hangs.")
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve(), args.nested_only, args.trace_hang, args.chroma_only)
