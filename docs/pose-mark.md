# Pose mark (phase D0)

To reproject, the client must know which head pose each video frame was rendered with. The
driver stamps the pose ID into a corner of every frame as a block pattern, and the client reads
it back on the GPU. Milestone M3 checks that the mark survives the video encoder before the
driver is written.

## Layout

A grid of 12 × 4 square cells, 16 px each by default (192 × 64 px), read row by row from the
top left. Each cell is fully black (0) or fully white (1).

| Cells | Content |
|---|---|
| 0–7 | calibration pattern `1 0 1 0 0 1 0 1`, sets the black/white threshold and rejects inverted or missing marks |
| 8–39 | pose ID, 32 bits, most significant first |
| 40–47 | CRC-8 (polynomial 0x07, init 0) of the pose ID as 4 big-endian bytes |

The reader averages the central half of each cell, so blur at the cell edges does not matter.
16 px cells line up with 16 × 16 macroblocks when the mark sits at a 16-aligned position.
The C code is in [`core/src/pose_mark.c`](../core/src/pose_mark.c); the client reimplements
the reader in a shader.

## Measuring with `svb_posemark`

1. On the streaming PC, run `svb_posemark window --monitor N --busy` on the monitor Sunshine
   captures (the virtual display). The window stamps a frame counter every vsync; `--busy`
   adds motion so the encoder works hard. Esc quits.
2. Stream it to the phone and record the stream, or record the encoder output on the PC.
3. Extract frames as grayscale and decode them:

   ```sh
   ffmpeg -i recording.mp4 -pix_fmt gray frames/f%05d.pgm
   svb_posemark decode frames/*.pgm
   ```

   The summary line counts frames decoded, CRC failures, missing marks, repeated IDs (the
   encoder or capture skipped a new frame) and skipped IDs (dropped frames). `contrast` and
   `margin` show how far each mark is from failing.

`svb_posemark render ID out.pgm` writes a single mark, for checking a decoder.

## Offline check with x264

`tools/posemark_x264_check.py` encodes 120 frames of fast-moving noise (worst case) with the
mark in the corner, at the bitrates given, and decodes them. First run (2026-12-15, x264
ultrafast + zerolatency, 1280 × 720 at 60 fps):

| Bitrate | Decoded | CRC failures | Stale marks |
|---|---|---|---|
| 1 Mbps | 120/120 | 0 | 4 |
| 2 Mbps | 120/120 | 0 | 2 |
| 5 Mbps | 120/120 | 0 | 0 |

Every mark was read, but when the encoder is starved it can leave the mark's macroblocks
unchanged for a frame or two ("repeats" in the summary): the client then reads the previous
pose ID. On a real stream (tens of Mbps, game content) this should not happen, and M3 measures
it on the real Sunshine path. If it does, D1 can force the mark region to change every frame
(for example by alternating it with its inverse; the calibration cells detect the inversion).
