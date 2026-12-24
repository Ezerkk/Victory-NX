#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Makes the film of the tests: make.py FFMPEG FILE.mp4

90 pictures of 1920x1080, 30 by second. Each one has its own number, in binary, as eight wide bars, light for 1. Below them
the colors are always the same, blue on the left and red on the right, and a light bar crosses the image, so that there is
movement. The sound is a tone, silent from second 1 to second 2, at 44100 Hz: the program wants 48000."""
import math
import struct
import subprocess
import sys
from pathlib import Path

ffmpeg, output = sys.argv[1], Path(sys.argv[2])
W, H, PICTURES, RATE = 1920, 1080, 90, 44100
sound = output.with_suffix(".pcm")
sound.write_bytes(b"".join(struct.pack("<hh", *(2 * [0 if RATE <= i < 2 * RATE else round(8000 * math.sin(2 * math.pi * 441 * i / RATE))]))
                           for i in range(PICTURES * RATE // 30)))
command = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{W}x{H}", "-r", "30", "-i", "-",
           "-f", "s16le", "-ar", str(RATE), "-ac", "2", "-i", str(sound), "-c:v", "libx264", "-profile:v", "high", "-level", "4.1", "-bf", "3", "-refs", "4", "-g", "30",
           "-crf", "18", "-threads", "1", "-c:a", "aac", "-b:a", "128k", "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:v", "+bitexact", "-flags:a", "+bitexact",
           "-movflags", "+faststart", str(output)]
encoder = subprocess.Popen(command, stdin=subprocess.PIPE)
half = W // 4
colors = (b"\xb4" * half + b"\x50" * half) * (H // 2) + (b"\x50" * half + b"\xb4" * half) * (H // 2)
for n in range(PICTURES):
    bars = b"".join((b"\xc8" if n >> (7 - b) & 1 else b"\x28") * (W // 8) for b in range(8))
    at = n * (W - 100) // PICTURES
    below = b"\x60" * at + b"\xa0" * 100 + b"\x60" * (W - 100 - at)
    encoder.stdin.write(bars * (H // 2) + below * (H // 2) + colors)
encoder.stdin.close()
if encoder.wait():
    sys.exit("o filme do teste não saiu")
sound.unlink()
print(f"filme do teste: {output.stat().st_size} bytes")
