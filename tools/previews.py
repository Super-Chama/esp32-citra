#!/usr/bin/env python3
"""Renders web/clips/<clip>.webp with the host renderer. Needs gcc and Pillow."""
import pathlib
import re
import subprocess
import sys
import tempfile

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
DATA = (ROOT / "components/citra/citra_data.h").read_text()
CLIPS = re.search(r"enum \{ (CLIP_\w+(?:, CLIP_\w+)*), CLIP_COUNT \}", DATA).group(1).replace("CLIP_", "").split(", ")
# Seconds into each clip to capture, where 1 s misses its moment.
AT = {"wave": 0.4, "nod": 0.4, "shake": 0.4, "wink": 0.4, "surprise": 0.4, "logo": 2.6}

with tempfile.TemporaryDirectory() as tmp:
    exe = f"{tmp}/citra"
    subprocess.run(["gcc", "-O2", "-std=c11", "-fsingle-precision-constant", "-fno-math-errno",
                    "-o", exe, str(ROOT / "tests/host.c"), "-lm"], check=True)
    out = ROOT / "web/clips"
    out.mkdir(exist_ok=True)
    for clip in sys.argv[1:] or CLIPS:
        ppm = f"{tmp}/{clip}.ppm"
        subprocess.run([exe, "still", clip, str(AT.get(clip, 1.0)), ppm], check=True, capture_output=True)
        Image.open(ppm).save(out / f"{clip}.webp", quality=90, method=6)
