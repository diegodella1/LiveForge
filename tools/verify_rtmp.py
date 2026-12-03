#!/usr/bin/env python3
"""Verify loopback RTMP reception and recording after receiver disconnect."""
import argparse
import os
from pathlib import Path
import socket
import subprocess
import time

from verify_av import run


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    endpoint = f"rtmp://127.0.0.1:{port}/live/verify"
    received = directory / "receiver.flv"
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    with (directory / "receiver.log").open("wb") as log, subprocess.Popen([
        "ffmpeg", "-hide_banner", "-nostdin", "-listen", "1", "-i", endpoint,
        "-c", "copy", "-flush_packets", "1", str(received),
    ], stderr=log) as receiver:
        try:
            time.sleep(0.5)
            with subprocess.Popen([
                str(binary.resolve()), "--smoke", "12", "--record", str(directory / "session.mkv"),
                "--local-rtmp", endpoint, "--expect-stream-loss",
            ], env=env) as sender:
                try:
                    deadline = time.monotonic() + 8
                    while not received.exists() or received.stat().st_size < 20_000:
                        if time.monotonic() > deadline or sender.poll() is not None or receiver.poll() is not None:
                            raise RuntimeError("Loopback receiver did not receive media")
                        time.sleep(0.1)
                    receiver.terminate()
                    receiver.wait(timeout=4)
                    if sender.wait(timeout=22) != 0:
                        raise RuntimeError("Sender did not record through the stream failure")
                finally:
                    if sender.poll() is None:
                        sender.kill()
        finally:
            if receiver.poll() is None:
                receiver.kill()
    for media in (received, directory / "session-00000.mkv"):
        run("ffmpeg", "-v", "error", "-i", str(media), "-f", "null", "-")
    print(f"PASS loopback received {received.stat().st_size} bytes; recording finalized after disconnect")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
