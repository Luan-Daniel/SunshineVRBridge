#include "svb/pose_mark.h"

#include <stdlib.h>
#include <string.h>

static const uint8_t k_calib[SVB_MARK_CALIB_BITS] = {1, 0, 1, 0, 0, 1, 0, 1};

uint8_t svb_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            const unsigned shifted = (unsigned)crc << 1;
            crc = (uint8_t)((crc & 0x80u) ? shifted ^ 0x07u : shifted);
        }
    }
    return crc;
}

static void id_bytes(uint32_t id, uint8_t out[4])
{
    out[0] = (uint8_t)(id >> 24);
    out[1] = (uint8_t)(id >> 16);
    out[2] = (uint8_t)(id >> 8);
    out[3] = (uint8_t)id;
}

void svb_mark_bits(uint32_t pose_id, uint8_t bits[SVB_MARK_CELLS])
{
    memcpy(bits, k_calib, SVB_MARK_CALIB_BITS);
    for (int i = 0; i < 32; i++) {
        bits[SVB_MARK_CALIB_BITS + i] = (uint8_t)((pose_id >> (31 - i)) & 1u);
    }
    uint8_t b[4];
    id_bytes(pose_id, b);
    const uint8_t crc = svb_crc8(b, sizeof b);
    for (int i = 0; i < 8; i++) {
        bits[SVB_MARK_CALIB_BITS + 32 + i] = (uint8_t)((crc >> (7 - i)) & 1u);
    }
}

svb_status svb_mark_render_gray(uint32_t pose_id, uint8_t *pixels, size_t stride, int cell_px,
                                uint8_t black, uint8_t white)
{
    if (!pixels || cell_px <= 0 || stride < (size_t)SVB_MARK_COLS * (size_t)cell_px) {
        return SVB_ERR_INVALID_ARG;
    }
    uint8_t bits[SVB_MARK_CELLS];
    svb_mark_bits(pose_id, bits);
    const size_t cell = (size_t)cell_px;
    for (size_t row = 0; row < SVB_MARK_ROWS; row++) {
        for (size_t col = 0; col < SVB_MARK_COLS; col++) {
            const uint8_t v = bits[row * SVB_MARK_COLS + col] ? white : black;
            for (size_t y = 0; y < cell; y++) {
                memset(pixels + (row * cell + y) * stride + col * cell, v, cell);
            }
        }
    }
    return SVB_OK;
}

static int cell_mean(const uint8_t *pixels, size_t stride, int cell_px, int row, int col)
{
    const int q = cell_px / 4; /* sample the central half */
    const int x0 = col * cell_px + q, x1 = (col + 1) * cell_px - q;
    const int y0 = row * cell_px + q, y1 = (row + 1) * cell_px - q;
    long sum = 0;
    long n = 0;
    for (int y = y0; y < y1; y++) {
        const uint8_t *line = pixels + (size_t)y * stride;
        for (int x = x0; x < x1; x++) {
            sum += line[x];
            n++;
        }
    }
    return n > 0 ? (int)(sum / n) : 0;
}

svb_status svb_mark_decode_gray(const uint8_t *pixels, size_t stride, int cell_px,
                                svb_mark_result *out)
{
    if (!pixels || !out || cell_px < 2 || stride < (size_t)SVB_MARK_COLS * (size_t)cell_px) {
        return SVB_ERR_INVALID_ARG;
    }
    int means[SVB_MARK_CELLS];
    for (int i = 0; i < SVB_MARK_CELLS; i++) {
        means[i] = cell_mean(pixels, stride, cell_px, i / SVB_MARK_COLS, i % SVB_MARK_COLS);
    }

    out->inverted = false;
    int white_sum = 0, black_sum = 0, whites = 0, blacks = 0;
    for (int i = 0; i < SVB_MARK_CALIB_BITS; i++) {
        if (k_calib[i]) {
            white_sum += means[i];
            whites++;
        } else {
            black_sum += means[i];
            blacks++;
        }
    }
    int white = white_sum / whites;
    int black = black_sum / blacks;
    if (black - white >= SVB_MARK_MIN_CONTRAST) {
        /* Inverted mark: read the cells as their complement. */
        for (int i = 0; i < SVB_MARK_CELLS; i++) {
            means[i] = 255 - means[i];
        }
        white = 255 - white;
        black = 255 - black;
        out->inverted = true;
    }
    out->contrast = white - black;
    if (out->contrast < SVB_MARK_MIN_CONTRAST) {
        return SVB_ERR_PROTOCOL;
    }
    const int threshold = (white + black) / 2;

    uint8_t bits[SVB_MARK_CELLS];
    int min_margin = 255;
    for (int i = 0; i < SVB_MARK_CELLS; i++) {
        bits[i] = means[i] > threshold ? 1 : 0;
        const int margin = abs(means[i] - threshold);
        if (margin < min_margin) {
            min_margin = margin;
        }
    }
    out->min_margin = min_margin;
    if (memcmp(bits, k_calib, SVB_MARK_CALIB_BITS) != 0) {
        return SVB_ERR_PROTOCOL;
    }

    uint32_t id = 0;
    for (int i = 0; i < 32; i++) {
        id = (id << 1) | bits[SVB_MARK_CALIB_BITS + i];
    }
    uint8_t crc = 0;
    for (int i = 0; i < 8; i++) {
        crc = (uint8_t)((crc << 1) | bits[SVB_MARK_CALIB_BITS + 32 + i]);
    }
    uint8_t b[4];
    id_bytes(id, b);
    if (svb_crc8(b, sizeof b) != crc) {
        return SVB_ERR_CHECKSUM;
    }
    out->pose_id = id;
    return SVB_OK;
}
