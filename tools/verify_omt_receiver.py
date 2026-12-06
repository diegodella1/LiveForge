#!/usr/bin/env python3
"""Exercise the OMT receiver process with independent audio and video."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct
import subprocess
import sys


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


if __name__ == "__main__":
    verify(*(str(Path(arg).resolve()) for arg in sys.argv[1:]))
