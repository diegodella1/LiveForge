#!/usr/bin/env python3
"""Exercise the OMT receiver process with independent audio and video."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

from verify_av import run
from verify_input_audio import levels
from verify_network_input import stop, wait_for_line


HEADER = struct.Struct("<8Iq")


def check_frames(output):
    video_ok = audio_ok = False
    for _ in range(100):
        magic, kind, size, first, second, third, fps_n, fps_d, timestamp = HEADER.unpack(
            output.read(HEADER.size)
        )
        assert magic == 0x31544D4F and 0 < size <= 512 * 1024
        data = output.read(size)
        assert len(data) == size and timestamp > 0
        if kind == 2:
            assert (first, second, fps_n, fps_d) == (320, 192, 25, 1)
            assert third >= first * 2 and size >= third * second
            assert abs(data[(second // 2) * third + first + 1] - 100) <= 8
            video_ok = True
        elif kind == 4:
            assert first == 48000 and second == 2 and third > 0 and size >= 8 * third
            assert abs(struct.unpack_from("<f", data)[0] - 0.25) < 0.01
            assert abs(struct.unpack_from("<f", data, 4 * third)[0] + 0.125) < 0.01
            audio_ok = True
        else:
            raise AssertionError(f"Unexpected OMT frame type {kind}")
        if video_ok and audio_ok:
            return
    raise AssertionError(f"OMT receiver output is incomplete (video={video_ok}, audio={audio_ok})")


def verify(sender, receiver):
    with (
        subprocess.Popen([sender, "--send-fixture"]) as sending,
        subprocess.Popen([receiver, "omt://127.0.0.1:16400"], stdout=subprocess.PIPE) as receiving,
        ThreadPoolExecutor(max_workers=1) as executor,
    ):
        try:
            executor.submit(check_frames, receiving.stdout).result(timeout=12)
        finally:
            for process in (receiving, sending):
                if process.poll() is None:
                    process.kill()
    print("PASS isolated OMT receiver frame transport for video and two audio channels")


def verify_studio(sender, receiver, binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    log = directory / "studio.log"
    recording = directory / "program.mkv"
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software", QT_FORCE_STDERR_LOGGING="1")
    env["PATH"] = str(Path(receiver).parent) + os.pathsep + env["PATH"]
    if sys.platform.startswith("linux"):
        env.pop("LD_LIBRARY_PATH", None)
    with (
        log.open("wb") as output,
        subprocess.Popen([sender, "--send-fixture", "magenta"]) as first,
        subprocess.Popen([binary, "--network-input-test", "omt://127.0.0.1:16400", "--record", str(recording)],
                         env=env, stderr=output) as studio,
    ):
        try:
            wait_for_line(studio, log, "Network Program recording", 24)
            time.sleep(2)
            stop(first)
            wait_for_line(studio, log, "Network source reconnecting", 16)
            with subprocess.Popen([sender, "--send-fixture", "cyan"]) as second:
                try:
                    wait_for_line(studio, log, "Network source recovered", 26)
                    assert studio.wait(timeout=13) == 0
                finally:
                    stop(second)
        finally:
            stop(studio)
            stop(first)

    saved = directory / "program-00000.mkv"
    pixels = run("ffmpeg", "-v", "error", "-i", str(saved), "-an", "-vf", "fps=3,scale=1:1",
                 "-pix_fmt", "rgb24", "-f", "rawvideo", "-", stdout=subprocess.PIPE).stdout
    colors = list(zip(pixels[::3], pixels[1::3], pixels[2::3]))
    magenta = [i for i, (r, g, b) in enumerate(colors) if r > 195 and g < 55 and b > 195]
    cyan = [i for i, (r, g, b) in enumerate(colors) if r < 55 and g > 195 and b > 195]
    assert len(magenta) >= 2 and len(cyan) >= 2, (magenta, cyan)
    blackout = [i for i in range(magenta[-1] + 1, cyan[0]) if max(colors[i]) < 30]
    assert blackout, (magenta, cyan)
    assert levels(saved, magenta[len(magenta) // 2] / 3, (750,), align_to_recording=True)[0] > 400
    assert max(levels(saved, blackout[len(blackout) // 2] / 3, (750, 1000), align_to_recording=True)) < 150
    assert levels(saved, cyan[-1] / 3 - 0.6, (1000,), align_to_recording=True)[0] > 400
    print("PASS OMT input recovered picture and audio during a continuous Program recording")


if __name__ == "__main__":
    paths = [Path(arg).resolve() for arg in sys.argv[1:]]
    if len(paths) == 4:
        verify_studio(*(str(path) for path in paths[:3]), paths[3])
    else:
        verify(*(str(path) for path in paths))
