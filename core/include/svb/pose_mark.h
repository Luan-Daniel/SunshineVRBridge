/*
 * pose_mark.h - block pattern that stamps a pose ID into a video frame.
 *
 * The driver draws the mark in a corner of each frame; the client reads it
 * back on the GPU to know which pose the frame was rendered with. The mark is
 * a grid of SVB_MARK_COLS x SVB_MARK_ROWS square cells, each one fully black
 * (bit 0) or fully white (bit 1), read row by row from the top left:
 *
 *   cells  0..7   calibration pattern 1,0,1,0,0,1,0,1 (sets the threshold)
 *   cells  8..39  pose ID, 32 bits, most significant bit first
 *   cells 40..47  CRC-8 (polynomial 0x07, init 0x00) of the ID's 4 bytes, big-endian
 *
 * Cell size defaults to 16 px so cells line up with 16x16 macroblocks when
 * the mark sits at a 16-aligned position. See docs/pose-mark.md.
 */
#ifndef SVB_POSE_MARK_H
#define SVB_POSE_MARK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "svb/status.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    SVB_MARK_COLS = 12,
    SVB_MARK_ROWS = 4,
    SVB_MARK_CELLS = SVB_MARK_COLS * SVB_MARK_ROWS,
    SVB_MARK_CALIB_BITS = 8,
    SVB_MARK_DEFAULT_CELL_PX = 16,
    SVB_MARK_MIN_CONTRAST = 48, /* white mean - black mean, 0..255 */
};

uint8_t svb_crc8(const uint8_t *data, size_t len);

/* Fill bits[SVB_MARK_CELLS] with 0/1 for the given pose ID. */
void svb_mark_bits(uint32_t pose_id, uint8_t bits[SVB_MARK_CELLS]);

/* Draw the mark into an 8-bit grayscale image at (0,0). The image must be at
 * least SVB_MARK_COLS*cell_px wide and SVB_MARK_ROWS*cell_px tall. */
svb_status svb_mark_render_gray(uint32_t pose_id, uint8_t *pixels, size_t stride, int cell_px,
                                uint8_t black, uint8_t white);

typedef struct svb_mark_result {
    uint32_t pose_id;
    int contrast;   /* white mean - black mean of the calibration cells */
    int min_margin; /* smallest distance of any cell mean to the threshold */
    bool inverted;  /* drawn white-on-black swapped (the driver alternates every frame) */
} svb_mark_result;

/* Read a mark at (0,0) of an 8-bit grayscale image (luma). Each cell is
 * sampled over its central half. An inverted mark (black and white swapped,
 * calibration reads 0 1 0 1 1 0 1 0) is read too and reported in inverted. Returns SVB_ERR_PROTOCOL
 * if the calibration pattern or contrast is wrong and SVB_ERR_CHECKSUM if the CRC fails. */
svb_status svb_mark_decode_gray(const uint8_t *pixels, size_t stride, int cell_px,
                                svb_mark_result *out);

#ifdef __cplusplus
}
#endif

#endif /* SVB_POSE_MARK_H */
