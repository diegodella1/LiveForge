#!/usr/bin/env python3
"""Kill the local HTML worker while recording and check that Program survives."""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import time

from verify_av import run
from verify_html import PAGE, SCRIPT


def stop_worker_during_recording(app, page, timeline):
    deadline = time.monotonic() + 15
    while not timeline.is_file():
        assert app.poll() is None, f"LiveForge exited before recording: {app.returncode}"
        assert time.monotonic() < deadline, "Program recording did not start"
        time.sleep(0.05)
    # Allow the HTML take and the pre-failure sample to reach the recording.
    time.sleep(6)
    assert app.poll() is None, f"LiveForge exited before renderer interruption: {app.returncode}"
    children = Path(f"/proc/{app.pid}/task/{app.pid}/children").read_text().split()
    workers = []
    for child in children:
        try:
            command = Path(f"/proc/{child}/cmdline").read_bytes()
        except FileNotFoundError:
            continue
        arguments = command.removesuffix(b"\0").split(b"\0")
        if arguments[-2:-1] == [os.fsencode(page)]:
            workers.append(int(child))
    assert len(workers) == 1, f"Could not identify the HTML renderer: {workers}"
    os.kill(workers[0], signal.SIGTERM)


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    page = directory / "graphic.html"
    page.write_text(PAGE)
    (directory / "graphic.js").write_text(SCRIPT)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    with subprocess.Popen([
        str(binary.resolve()), "--smoke", "11", "--record", str(directory / "failure.mkv"),
        "--overlay", str(page),
    ], env=env) as sender:
        try:
            stop_worker_during_recording(sender, page, directory / "failure.timeline.json")
            assert sender.wait(timeout=20) == 0, "Program recording failed after renderer exit"
        finally:
            if sender.poll() is None:
                sender.kill()
    recording = directory / "failure-00000.mkv"
    duration = run(
        "ffprobe", "-v", "error", "-show_entries", "format=duration", "-of",
        "default=nokey=1:noprint_wrappers=1", str(recording), stdout=subprocess.PIPE,
    )
    assert float(duration.stdout) > 9, duration.stdout
    for second, graphics in [(4, True), (8, False)]:
        frame = run(
            "ffmpeg", "-v", "error", "-ss", str(second), "-i", str(recording),
            "-frames:v", "1", "-vf", "crop=10:10:955:535,scale=1:1",
            "-pix_fmt", "rgb24", "-f", "rawvideo", "-", stdout=subprocess.PIPE,
        ).stdout
        assert len(frame) == 3 and (max(frame) > 150) == graphics, frame
    print("PASS worker exit hides HTML while Program recording stays active")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
