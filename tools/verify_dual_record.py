#!/usr/bin/env python3
"""Verify two independent Program recorders and destination collision handling."""

import argparse
from array import array
import json
import os
from pathlib import Path
import subprocess

from verify_av import pixel, run


def inspect(path):
    return json.loads(run(
        "ffprobe", "-v", "error", "-count_packets",
        "-show_entries", "stream=codec_type,start_time,width,height,nb_read_packets:format=duration",
        "-of", "json", str(path), stdout=subprocess.PIPE,
    ).stdout)


def peak(path, second):
    data = run(
        "ffmpeg", "-v", "error", "-i", str(path), "-ss", str(second),
        "-vn", "-t", "0.4", "-ac", "1", "-f", "s16le", "-", stdout=subprocess.PIPE,
    ).stdout
    return max((abs(sample) for sample in array("h", data)), default=0)


def recording_timeline(path):
    manifest = path.with_name(path.name.removesuffix("-00000.mkv") + ".timeline.json")
    return json.loads(manifest.read_text())


def check_recording_profile(path, width, height, kbps, encoder="shared_program"):
    video = next(stream for stream in inspect(path)["streams"] if stream["codec_type"] == "video")
    assert (video["width"], video["height"]) == (width, height), (path, video)
    data = recording_timeline(path)
    metrics = data["video"]
    assert (metrics["width"], metrics["height"], metrics["fps"], metrics["kbps"]) == (width, height, 30, kbps), metrics
    assert metrics["encoder"] == encoder, metrics
    assert metrics["encoded_frames"] >= int(video["nb_read_packets"]) > 0, (video, metrics)
    assert metrics["estimated_missing_frames"] >= 0 and data["state"] == "closed", data


def video_packets(path):
    return json.loads(run(
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_data_hash", "SHA256",
        "-show_entries", "packet=pts_time,flags,data_hash", "-of", "json",
        str(path), stdout=subprocess.PIPE,
    ).stdout)["packets"]


def program_frames(packets, timeline):
    origin = timeline["offset_ns"] / 1e9
    fps = timeline["video"]["fps"]
    return {round((float(packet["pts_time"]) + origin) * fps): packet["data_hash"]
            for packet in packets if "K" not in packet["flags"]}


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", "8", "--record", str(directory / "a.mkv"),
        "--record-backup", str(directory / "b.mkv"), "--secondary-hd", env=env, timeout=28)
    primary, secondary = [directory / f"{name}-00000.mkv" for name in ("a", "b")]
    check_recording_profile(primary, 1920, 1080, 4500)
    check_recording_profile(secondary, 1280, 720, 2500)
    for media in (primary, secondary):
        info = inspect(media)
        tracks = {stream["codec_type"]: float(stream["start_time"]) for stream in info["streams"]}
        assert tracks.keys() == {"video", "audio"}, info
        assert abs(tracks["video"] - tracks["audio"]) < 0.25, f"Startup audio delay in {media}: {tracks}"
        assert peak(media, 1) > 250, f"Missing tone in {media}"
    assert float(inspect(primary)["format"]["duration"]) >= 6.5
    assert 2.0 <= float(inspect(secondary)["format"]["duration"]) <= 5.0
    assert max(pixel(primary, 6)) < 12, "Program did not keep recording after Recorder B stopped"
    assert peak(primary, 6) > 250
    collision = directory / "collision.mkv"
    run(str(binary.resolve()), "--smoke", "6", "--record", str(collision),
        "--record-backup", str(collision), env=env, timeout=26)
    assert len(list(directory.glob("collision-*.mkv"))) == 1
    assert float(inspect(directory / "collision-00000.mkv")["format"]["duration"]) >= 4.5
    # Occupy the splitmux file with a directory so the real recording sink cannot open it.
    (directory / "unwritable-00000.mkv").mkdir()
    primary_on_failure = directory / "survivor.mkv"
    run(str(binary.resolve()), "--smoke", "6", "--record", str(primary_on_failure),
        "--record-backup", str(directory / "unwritable.mkv"), "--expect-backup-failure",
        env=env, timeout=26)
    primary_media = directory / "survivor-00000.mkv"
    assert float(inspect(primary_media)["format"]["duration"]) >= 4.5
    assert peak(primary_media, 4) > 250
    clip = directory / "aux-source.mp4"
    run("ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=magenta:s=640x360:r=30",
        "-f", "lavfi", "-i", "sine=frequency=750:sample_rate=48000", "-t", "6",
        "-c:v", "libx264", "-c:a", "aac", str(clip))
    run(str(binary.resolve()), "--smoke", "7", "--record", str(directory / "program-only.mkv"),
        "--record-backup", str(directory / "aux.mkv"), "--clip", str(clip), "--backup-aux",
        env=env, timeout=27)
    assert peak(directory / "program-only-00000.mkv", 2) < 100, "Aux clip leaked into Program"
    auxiliary = directory / "aux-00000.mkv"
    assert peak(auxiliary, 2) > 250, "Aux did not contain the clip"
    check_recording_profile(auxiliary, 1920, 1080, 4500)
    auxiliary_packets = video_packets(auxiliary)
    first_video_packet = auxiliary_packets[0]
    assert "K" in first_video_packet["flags"] and float(first_video_packet["pts_time"]) < 0.5, first_video_packet
    program_only = directory / "program-only-00000.mkv"
    program_timeline = recording_timeline(program_only)
    auxiliary_timeline = recording_timeline(auxiliary)
    assert program_timeline["clock_id"] == auxiliary_timeline["clock_id"]
    program_video = program_frames(video_packets(program_only), program_timeline)
    auxiliary_video = program_frames(auxiliary_packets, auxiliary_timeline)
    overlap = program_video.keys() & auxiliary_video.keys()
    assert len(overlap) >= 15 and all(program_video[frame] == auxiliary_video[frame] for frame in overlap), overlap
    print("PASS independent 1080p and 720p recorders, video metrics, sink failure recovery and Aux 1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
