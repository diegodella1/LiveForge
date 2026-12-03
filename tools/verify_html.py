#!/usr/bin/env python3
"""Verify an animated, transparent local HTML graphic in a Program recording."""
import argparse
import os
from pathlib import Path
import subprocess

from verify_av import run

PAGE = """<!doctype html>
<meta charset="utf-8">
<style>
  body { margin: 0; }
  div { position: absolute; inset: 25%; background: #ff0; }
</style>
<div></div>
<script src="graphic.js"></script>
"""
SCRIPT = """const box = document.querySelector("div");
const start = performance.now();
function update(now) {
  box.style.background = Math.floor((now - start) / 800) % 2 ? "#0ff" : "#ff0";
  requestAnimationFrame(update);
}
requestAnimationFrame(update);
"""


def verify(binary, directory):
    directory.mkdir(parents=True, exist_ok=False)
    page = directory / "graphic.html"
    page.write_text(PAGE)
    (directory / "graphic.js").write_text(SCRIPT)
    env = os.environ.copy()
    env.pop("QT_QPA_PLATFORMTHEME", None)
    env.pop("QT_STYLE_OVERRIDE", None)
    env.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
    run(str(binary.resolve()), "--smoke", "9", "--record", str(directory / "html.mkv"),
        "--overlay", str(page), env=env, timeout=29)
    pixels = run(
        "ffmpeg", "-v", "error", "-ss", "4", "-i", str(directory / "html-00000.mkv"),
        "-vf", "fps=5,scale=16:16", "-pix_fmt", "rgb24", "-f", "rawvideo", "-",
        stdout=subprocess.PIPE,
    ).stdout
    size = 16 * 16 * 3
    colors = set()
    center = (8 * 16 + 8) * 3
    for start in range(0, len(pixels), size):
        r, g, b = pixels[start + center:start + center + 3]
        corner = pixels[start:start + 3]
        assert max(corner) < 15, "HTML background covered the black Program source"
        if r > 210 and g > 210 and b < 40:
            colors.add("yellow")
        if r < 40 and g > 210 and b > 210:
            colors.add("cyan")
    assert colors == {"yellow", "cyan"}, colors
    print("PASS animated HTML with a sibling script and transparent background in Program")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    verify(args.binary, args.directory.resolve())
