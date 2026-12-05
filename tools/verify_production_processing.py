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

    def peak(second):
        pcm = media('-ss', second, '-i', recording, '-t', '0.35', '-vn', '-ar', 48000, '-ac', 2, '-f', 'f32le', '-')
        values = array.array('f', pcm)
        assert values and all(math.isfinite(x) for x in values)
        return max(abs(v) for v in values)

    dry, eq, limited, restored = [peak(second) for second in (1.3, 3.3, 5.3, 7.3)]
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
    report = {'program_peaks': {'dry': dry, 'source_eq': eq, 'master_limit': limited, 'bypass': restored},
              'eq_change_db': 20*math.log10(eq/dry), 'graded_program_rgb': [r,g,b]}
    (output / 'measurements.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('PASS recorded LUT output, alpha, on-air lock and project restore', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--runtime-dir', type=Path, help='Development runtime/FFmpeg directory added to PATH')
    parser.add_argument('--ffmpeg', type=Path, help='FFmpeg executable without adding its runtime directory to the application PATH')
    parser.add_argument('--qt-platform', default='offscreen', help='Use windows for a package that includes only the native Qt platform plugin')
    verify(parser.parse_args())
