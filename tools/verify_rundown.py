#!/usr/bin/env python3
"""Verify clock policy, journal ownership and recorded playback after a forced restart."""
import argparse
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import subprocess
import time

from verify_av import run
from verify_playlist import classes, fixture, media_environment


def wait_for_marker(path, marker, process):
    deadline = time.monotonic() + 15
    while not path.read_text(encoding="utf-8").strip():
        assert process.poll() is None and time.monotonic() < deadline, (process.poll(), path)
        time.sleep(0.05)
    assert path.read_text(encoding="utf-8").strip() == marker, path


def verify(binary, directory, runtime_path=None, qt_platform="offscreen"):
    environment = media_environment()
    environment["QT_QPA_PLATFORM"] = qt_platform
    if runtime_path is not None:
        environment["PATH"] = runtime_path
    directory = directory.resolve()
    directory.mkdir(parents=True, exist_ok=False)
    project = directory / "scheduled.lfproject"
    journal = project.with_suffix(".lfproject.rundown")
    clock_project = directory / "clock-jump.lfproject"
    run(str(binary.resolve()), "--rundown-test", "clock-jump", "--playlist-project", str(clock_project),
        env=environment, timeout=15)
    clock_starts = json.loads(clock_project.read_text(encoding="utf-8"))["rundown"]["starts"]
    clock_journal = json.loads(clock_project.with_suffix(".lfproject.rundown").read_text(encoding="utf-8"))
    expected_decisions = {start["id"]: result for start, result in
                          zip(clock_starts, ("missed", "started", "started"), strict=True)}
    assert clock_journal["decided"] == expected_decisions and clock_journal["nextClip"] == "", clock_journal
    first = fixture(directory, "red", sound=True, duration="15")
    second = fixture(directory, "blue", sound=True, duration="2.8")
    run(str(binary.resolve()), "--rundown-test", "events-editor", env=environment, timeout=15)
    run(str(binary.resolve()), "--rundown-test", "events", "--playlist-project", str(directory / "events.lfproject"),
        "--playlist-clip", str(second), env=environment, timeout=18)
    event_project = directory / "event-restart.lfproject"
    event_journal = event_project.with_suffix(".lfproject.rundown")
    event_args = [str(binary.resolve()), "--playlist-project", str(event_project), "--rundown-test"]
    event_marker = directory / "event-restart.out"
    with event_marker.open("w") as stdout, (directory / "event-restart.log").open("w") as stderr, subprocess.Popen(
        [*event_args, "events-prepare"], env=environment, stdout=stdout, stderr=stderr,
    ) as event_start:
        try:
            wait_for_marker(event_marker, "RUNDOWN_EVENTS_READY_TO_RESTART", event_start)
            event_data = json.loads(event_project.read_text(encoding="utf-8"))
            assert event_data["schemaVersion"] == 23
            assert json.loads(event_journal.read_text(encoding="utf-8"))["nextClip"] == event_data["playlist"][1]["id"]
        finally:
            event_start.kill()
            event_start.wait(timeout=10)
    run(*event_args, "events-resume", env=environment, timeout=15)
    assert json.loads(event_journal.read_text(encoding="utf-8"))["nextClip"] == ""
    command = [str(binary.resolve()), "--playlist-project", str(project), "--rundown-test"]
    marker_path = directory / "prepare.out"
    with marker_path.open("w") as stdout, (directory / "prepare.log").open("w") as stderr, subprocess.Popen(
        [*command, "prepare", "--playlist-clip", str(first), "--playlist-clip", str(second)],
        env=environment, stdout=stdout, stderr=stderr,
    ) as start:
        try:
            wait_for_marker(marker_path, "RUNDOWN_READY_TO_RESTART", start)
            before = json.loads(journal.read_text(encoding="utf-8"))
            data = json.loads(project.read_text(encoding="utf-8"))
            rules = data["rundown"]["starts"]
            assert data["schemaVersion"] == 3 and data["rundown"]["armed"]
            assert all(rule["zone"] == "UTC" and rule["utc"].endswith("Z") for rule in rules)
            assert before["decided"] == {
                rules[0]["id"]: "missed",
                rules[1]["id"]: "superseded",
                rules[2]["id"]: "started",
            }, before
            assert before["nextClip"] == data["playlist"][1]["id"], before
            # Opening the same armed project cannot take over an active writer.
            run(*command, "locked", env=environment, timeout=10)
        finally:
            start.kill()
            start.wait(timeout=10)

    reopened_environment = environment | {"TZ": "Pacific/Honolulu"}
    # Cross the old 1 MiB cutoff without changing the schedule or its saved cursor.
    with project.open("ab") as saved:
        saved.write(b" " * (1024 * 1024) + b"\n")
    assert 1024 * 1024 < project.stat().st_size < 4 * 1024 * 1024
    run(*command, "resume", "--record", str(directory / "resumed.mkv"), env=reopened_environment, timeout=22)
    frames = classes(directory / "resumed-00000.mkv")
    assert frames.count("blue") >= 15 and "red" not in frames, frames
    after = json.loads(journal.read_text(encoding="utf-8"))
    assert after["nextClip"] == "" and after["decided"] == before["decided"], after

    run(*command, "confirm", env=environment, timeout=10)
    assert json.loads(journal.read_text(encoding="utf-8")) == after

    held = directory / "held-on-open.lfproject"
    held_data = json.loads(project.read_text(encoding="utf-8"))
    held_data["schemaVersion"] = 22
    held_data["rundown"]["holdOnOpen"] = True
    held.write_text(json.dumps(held_data), encoding="utf-8")
    held_journal = held.with_suffix(".lfproject.rundown")
    held_journal.write_text(json.dumps(before), encoding="utf-8")
    run(str(binary.resolve()), "--rundown-test", "resume-held", "--playlist-project", str(held),
        "--record", str(directory / "resumed-after-hold.mkv"), env=reopened_environment, timeout=22)
    saved_hold = json.loads(held.read_text(encoding="utf-8"))
    assert saved_hold["schemaVersion"] == 22 and saved_hold["rundown"]["holdOnOpen"] is True
    assert json.loads(held_journal.read_text(encoding="utf-8")) == after
    frames = classes(directory / "resumed-after-hold-00000.mkv")
    assert frames.count("blue") >= 15 and "red" not in frames, frames
    print("PASS held startup preserves the cursor and resumes exactly once after release", flush=True)

    rehearsal = directory / "rehearsal.lfproject"
    preview = json.loads(project.read_text(encoding="utf-8"))
    preview["rundown"]["armed"] = False
    starts_at = datetime.now(timezone.utc) + timedelta(minutes=5)
    for rule in preview["rundown"]["starts"]:
        rule["local"] = starts_at.strftime("%Y-%m-%d %H:%M:%S")
        rule["utc"] = starts_at.strftime("%Y-%m-%dT%H:%M:%SZ")
    rehearsal.write_text(json.dumps(preview), encoding="utf-8")
    original_rehearsal = rehearsal.read_bytes()
    run(str(binary.resolve()), "--rundown-test", "rehearsal-ui", "--playlist-project", str(rehearsal),
        "--ui-snapshot", str(directory / "rehearsal.png"), env=environment, timeout=15)
    assert rehearsal.read_bytes() == original_rehearsal
    assert not rehearsal.with_suffix(".lfproject.rundown").exists()

    run(str(binary.resolve()), "--rundown-test", "interrupt", "--playlist-project", str(directory / "interrupt.lfproject"),
        "--playlist-clip", str(first), "--playlist-clip", str(second), env=environment, timeout=18)
    run(str(binary.resolve()), "--rundown-test", "warm", "--playlist-project", str(directory / "warm.lfproject"),
        "--playlist-clip", str(first), "--playlist-clip", str(second), env=environment, timeout=15)

    slate = directory / "slate.png"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=lime:s=640x360", "-frames:v", "1", str(slate))
    fallback = directory / "fallback.lfproject"
    run(str(binary.resolve()), "--rundown-test", "fallback", "--playlist-project", str(fallback),
        "--playlist-clip", str(first), "--playlist-clip", str(directory / "missing.mp4"),
        "--playlist-clip", str(slate), "--record", str(directory / "fallback.mkv"),
        env=environment, timeout=24)
    frames = classes(directory / "fallback-00000.mkv")
    assert frames.count("red") >= 10 and set(frames[-10:]) == {"lime"}, frames
    fallback_data = json.loads(fallback.read_text(encoding="utf-8"))
    recorded = json.loads(fallback.with_suffix(".lfproject.rundown").read_text(encoding="utf-8"))
    assert fallback_data["schemaVersion"] == 4 and fallback_data["playlistFallbackId"] == fallback_data["inputs"][0]["id"]
    decision = fallback_data["rundown"]["starts"][0]["id"]
    assert recorded["nextClip"] == "" and recorded["decided"] == {decision: "started"}, recorded

    watchdog = directory / "watchdog.lfproject"
    watchdog_log = directory / "watchdog.log"
    fallback_video = fixture(directory, "lime", sound=False, duration="8", name="fallback-video")
    with watchdog_log.open("w", encoding="utf-8") as log:
        run(str(binary.resolve()), "--rundown-test", "fallback-watchdog", "--playlist-project", str(watchdog),
            "--playlist-clip", str(first), "--playlist-clip", str(directory / "missing.mp4"),
            "--playlist-clip", str(fallback_video), "--record", str(directory / "watchdog.mkv"),
            env=environment | {"QT_FORCE_STDERR_LOGGING": "1"}, stderr=log, timeout=29)
    assert "Playlist clip stopped delivering video:" in watchdog_log.read_text(encoding="utf-8")
    frames = classes(directory / "watchdog-00000.mkv")
    assert frames.count("red") >= 60 and set(frames[-10:]) == {"lime"}, frames
    watchdog_data = json.loads(watchdog.read_text(encoding="utf-8"))
    assert watchdog_data["schemaVersion"] == 21
    assert watchdog_data["playlistFallbackId"] == watchdog_data["inputs"][0]["id"]
    watchdog_journal = json.loads(watchdog.with_suffix(".lfproject.rundown").read_text(encoding="utf-8"))
    assert watchdog_journal["nextClip"] == ""
    assert watchdog_journal["decided"] == {watchdog_data["rundown"]["starts"][0]["id"]: "started"}

    revision = directory / "revision.lfproject"
    marker_path = directory / "revision.out"
    due = datetime.now(timezone.utc) + timedelta(seconds=4)
    for rule in rules:
        rule["local"] = due.strftime("%Y-%m-%d %H:%M:%S")
        rule["utc"] = due.strftime("%Y-%m-%dT%H:%M:%SZ")
        rule["graceSeconds"] = 10
    revision.write_text(json.dumps(data), encoding="utf-8")
    with marker_path.open("w") as stdout, subprocess.Popen(
        [str(binary.resolve()), "--rundown-test", "revision", "--playlist-project", str(revision)],
        env=environment, stdout=stdout,
    ) as process:
        try:
            wait_for_marker(marker_path, "RUNDOWN_REVISION_OPEN", process)
            data["rundown"]["armed"] = False
            replacement = revision.with_suffix(".revised")
            replacement.write_text(json.dumps(data), encoding="utf-8")
            replacement.replace(revision)
            assert process.wait(timeout=10) == 0
        finally:
            if process.poll() is None:
                process.kill()
    assert not revision.with_suffix(".lfproject.rundown").exists()
    print("PASS scheduling, ready cues, hard interruption, fallback, picture watchdog, restart, no duplicate takes and external disarm")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--runtime-path")
    parser.add_argument("--qt-platform", default="offscreen")
    args = parser.parse_args()
    verify(args.binary, args.directory, args.runtime_path, args.qt_platform)
