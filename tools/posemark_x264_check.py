#!/usr/bin/env python3
"""Offline check of the pose mark through a real H.264 encoder.

Builds 1280x720 frames of fast-moving noise (worst case for the encoder) with
a pose mark in the top-left corner, encodes them with x264 at the given
bitrates, decodes the result and runs `svb_posemark decode` on it.

Needs ffmpeg and numpy. Usage:
    tools/posemark_x264_check.py build/linux-debug/driver/svb_posemark 2M 5M 10M
"""
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

W, H, FRAMES, FPS = 1280, 720, 120, 60
CELL, MARK_W, MARK_H = 16, 12 * 16, 4 * 16


def read_pgm(path: Path) -> np.ndarray:
    data = path.read_bytes()
    return np.frombuffer(data[-MARK_W * MARK_H:], dtype=np.uint8).reshape(MARK_H, MARK_W)


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    tool = Path(sys.argv[1]).resolve()
    bitrates = sys.argv[2:]
    rng = np.random.default_rng(1)
    noise = rng.integers(0, 256, (H, W * 2), dtype=np.uint8)
    failed = False
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        raw = work / "raw.yuv"
        with raw.open("wb") as out:
            chroma = np.full((H // 2) * (W // 2) * 2, 128, np.uint8).tobytes()
            for i in range(FRAMES):
                mark_path = work / "mark.pgm"
                subprocess.run([tool, "render", str(1000 + i), mark_path], check=True)
                off = (i * 24) % W
                frame = noise[:, off:off + W].copy()
                frame[0:MARK_H, 0:MARK_W] = read_pgm(mark_path)
                out.write(frame.tobytes())
                out.write(chroma)
        for br in bitrates:
            frames = work / f"out_{br}"
            frames.mkdir()
            enc = work / f"enc_{br}.mp4"
            subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo",
                            "-pix_fmt", "yuv420p", "-s", f"{W}x{H}", "-r", str(FPS),
                            "-i", raw, "-c:v", "libx264", "-preset", "ultrafast",
                            "-tune", "zerolatency", "-b:v", br, "-maxrate", br,
                            "-bufsize", br, enc], check=True)
            subprocess.run(["ffmpeg", "-loglevel", "error", "-i", enc, "-pix_fmt", "gray",
                            frames / "f%04d.pgm"], check=True)
            res = subprocess.run([tool, "decode", *sorted(map(str, frames.glob("*.pgm")))],
                                 capture_output=True, text=True)
            print(f"{br}: {res.stdout.strip().splitlines()[-1]}")
            failed |= res.returncode != 0
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
