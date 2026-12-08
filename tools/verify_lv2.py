#!/usr/bin/env python3
"""Verify an isolated LV2 effect in a continuous Program recording."""
import argparse
import array
import math
import os
from pathlib import Path
import selectors
import shutil
import signal
import statistics
import subprocess
import time


def verify(binary, directory):
    directory.mkdir(parents=True)
    directory = directory.resolve()
    bundle = directory / 'stereo-gain.lv2'
    shutil.copytree(Path(__file__).with_name('fixtures') / bundle.name, bundle)
    subprocess.run(['cc', '-shared', '-fPIC', str(bundle / 'stereo.c'),
                    '-o', str(bundle / 'stereo.so')], check=True, timeout=30)
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software',
               QT_FORCE_STDERR_LOGGING='1')
    with (directory / 'studio.log').open('w') as log, subprocess.Popen(
        [str(binary.resolve()), '--audio-plugin-test', str(bundle), '--record', str(directory / 'program.mkv')],
        env=env, stdout=subprocess.PIPE, stderr=log,
    ) as studio:
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(studio.stdout, selectors.EVENT_READ)
                assert selector.select(12) and studio.stdout.readline() == b'LV2_ACTIVE\n', 'Effect did not activate'
            children = Path(f'/proc/{studio.pid}/task/{studio.pid}/children').read_text().split()
            workers = [int(child) for child in children
                       if Path(f'/proc/{child}/comm').read_text().strip() == 'liveforge-lv2']
            assert len(workers) == 1, workers
            worker = workers[0]
            time.sleep(1.4)
            os.kill(worker, signal.SIGSTOP)
            time.sleep(1.4)
            os.kill(worker, signal.SIGCONT)
            time.sleep(1.4)
            os.kill(worker, signal.SIGKILL)
            assert studio.wait(timeout=12) == 0, 'Program recording did not finish'
        finally:
            if studio.poll() is None:
                studio.kill()

    program = directory / 'program-00000.mkv'

    def measure(start):
        data = subprocess.check_output([
            'ffmpeg', '-v', 'error', '-ss', str(start), '-i', str(program),
            '-t', '0.45', '-vn', '-ac', '2', '-ar', '48000', '-f', 'f32le', '-',
        ], timeout=20)
        samples = array.array('f', data)
        assert len(samples) == 43200 and all(math.isfinite(sample) for sample in samples)
        windows = [samples[i:i + 1920] for i in range(0, len(samples) - 1920, 1920)]
        return [statistics.median(max(map(abs, window[channel::2])) for window in windows) for channel in range(2)]

    dry = measure(.6)
    assert min(dry) > .035, dry
    for stage, second, expected in (
        ('active', 1.9, (.5, .25)),
        ('stalled', 3.3, (1, 1)),
        ('resumed', 4.7, (.5, .25)),
        ('crashed', 6.1, (1, 1)),
        ('restarted', 7.5, (.5, .25)),
    ):
        ratios = [peak / reference for peak, reference in zip(measure(second), dry)]
        assert all(abs(actual - target) < .1 for actual, target in zip(ratios, expected)), (stage, ratios)
        print(f'PASS {stage} channel ratios {ratios[0]:.3f}, {ratios[1]:.3f}')
    frames = subprocess.check_output([
        'ffprobe', '-v', 'error', '-select_streams', 'v:0', '-count_frames', '-show_entries', 'stream=nb_read_frames',
        '-of', 'default=noprint_wrappers=1:nokey=1', str(program),
    ], timeout=20)
    assert int(frames) >= 215, frames
    print('PASS continuous Program recording through stall, worker crash and restart')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory)
