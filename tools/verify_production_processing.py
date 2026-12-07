#!/usr/bin/env python3
"""Verify production audio and LUTs through real buffers and recorded Program output."""
import argparse
import array
import json
import math
import os
from pathlib import Path
import subprocess


def verify(args):
    output = args.directory.resolve()
    output.mkdir(parents=True, exist_ok=False)
    binary = args.binary.resolve()
    env = os.environ.copy()
    if args.runtime_dir:
        env['PATH'] = str(args.runtime_dir.resolve()) + os.pathsep + env['PATH']
    env.update(QT_QPA_PLATFORM=args.qt_platform, QT_QUICK_BACKEND='software', QT_FORCE_STDERR_LOGGING='1')
    ffmpeg = str(args.runtime_dir.resolve() / ('ffmpeg.exe' if os.name == 'nt' else 'ffmpeg')) if args.runtime_dir else 'ffmpeg'
    if args.ffmpeg:
        ffmpeg = str(args.ffmpeg.resolve())

    def media(*arguments):
        return subprocess.check_output([ffmpeg, '-v', 'error', *map(str, arguments)], env=env, timeout=45)

    def app(name, *arguments):
        try:
            result = subprocess.run([str(binary), *map(str, arguments)], env=env, capture_output=True, timeout=90)
        except subprocess.TimeoutExpired as error:
            (output / f'{name}.log').write_bytes((error.stdout or b'') + (error.stderr or b''))
            raise
        (output / f'{name}.log').write_bytes(result.stdout + result.stderr)
        if result.returncode:
            raise RuntimeError(f'{name}: {result.returncode}\n{result.stderr.decode(errors="replace")}')
        print(f'PASS {name}', flush=True)

    tone = output / 'tone.wav'
    media('-f', 'lavfi', '-i', 'sine=frequency=1000:sample_rate=48000', '-af', 'volume=4', '-t', 40, tone)
    app('audio', '--production-audio-test', output / 'audio', '--bank-file', tone)
    recording = output / 'audio/processed-program-00000.mkv'

    def measure(second):
        pcm = media('-ss', second, '-i', recording, '-t', '0.35', '-vn', '-ar', 48000, '-ac', 2, '-f', 'f32le', '-')
        values = array.array('f', pcm)
        assert values and all(math.isfinite(x) for x in values)
        # Keep the original peak check and retain the shape of the measurement window.
        block_samples = 4800  # 50 ms, 48 kHz stereo.
        peaks = [max(map(abs, values[index:index + block_samples]))
                 for index in range(0, len(values), block_samples)]
        return {'start_seconds': second, 'peak': max(peaks), 'block_peaks': peaks}

    windows = {name: measure(second) for name, second in (
        ('dry', 1.3), ('source_eq', 3.3), ('master_limit', 5.3), ('bypass', 7.3)
    )}
    dry, eq, limited, restored = (window['peak'] for window in windows.values())
    report = {'program_peaks': {name: window['peak'] for name, window in windows.items()},
              'program_measurement_windows': windows}
    if dry and eq:
        report['eq_change_db'] = 20 * math.log10(eq / dry)
    measurements = output / 'measurements.json'
    measurements.write_text(json.dumps(report, indent=2), encoding='utf-8')
    assert dry > 0, windows['dry']
    assert .20 < eq/dry < .31, (dry, eq)
    # AAC may overshoot the sample ceiling slightly; raw-buffer tests check it exactly.
    assert .058 < limited < .072, limited
    assert .9 < restored/dry < 1.1, (dry, restored)
    print('PASS recorded source EQ, master limiter and live bypass', flush=True)
    app('composition', '--production-composition-test', output / 'composition')
    frame = media('-ss', 1, '-i', output / 'composition/graded-program-00000.mkv', '-frames:v', 1,
                  '-vf', 'scale=320:180', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-')
    offset = (90*320+160)*3
    r, g, b = frame[offset:offset+3]
    assert b > 200 and r < 35 and g < 35, (r, g, b)
    merge = media('-i', output / 'composition/merge-program-00000.mkv',
                  '-vf', 'scale=64:36', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-')
    frame_bytes = 64 * 36 * 3
    next_frame = 0
    for column in (9, 32, 54):
        pixel = (18 * 64 + column) * 3
        first_match = next((offset for offset in range(next_frame, len(merge), frame_bytes)
                            if merge[offset + pixel] > 200 and merge[offset + pixel + 2] < 30), None)
        assert first_match is not None, f"Recorded Merge layer did not reach column {column}"
        next_frame = first_match + frame_bytes
    report['graded_program_rgb'] = [r,g,b]
    measurements.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('PASS recorded LUT output, alpha, on-air lock and project restore', flush=True)
    red = output / 'overlay-video.mp4'
    media('-f', 'lavfi', '-i', 'color=red:size=640x360:rate=30', '-i', tone, '-t', 20,
          '-c:v', 'libx264', '-preset', 'ultrafast', '-c:a', 'aac', red)
    app('input-overlays', '--input-overlays-test', output / 'input-overlays', '--bank-file', red)
    overlay_peaks = {}
    for name in ('single', 'shared', 'hidden'):
        pcm = media('-ss', '0.6', '-i', output / f'input-overlays/{name}-00000.mkv', '-t', '0.4',
                    '-vn', '-ar', 48000, '-ac', 2, '-f', 'f32le', '-')
        overlay_peaks[name] = max(map(abs, array.array('f', pcm)))
    assert overlay_peaks['single'] > .3, overlay_peaks
    assert .9 < overlay_peaks['shared'] / overlay_peaks['single'] < 1.1, overlay_peaks
    assert overlay_peaks['hidden'] < .001, overlay_peaks
    report['overlay_audio_peaks'] = overlay_peaks
    measurements.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('PASS input overlays: numbered routes, alpha, persistence and nonduplicated Follow audio', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--runtime-dir', type=Path, help='Development runtime/FFmpeg directory added to PATH')
    parser.add_argument('--ffmpeg', type=Path, help='FFmpeg executable without adding its runtime directory to the application PATH')
    parser.add_argument('--qt-platform', default='offscreen', help='Use windows for a package that includes only the native Qt platform plugin')
    verify(parser.parse_args())
