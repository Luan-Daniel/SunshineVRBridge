#include <stdlib.h>
#include <string.h>

#include "svb/pose_mark.h"
#include "test_util.h"

enum {
    CELL = SVB_MARK_DEFAULT_CELL_PX,
    W = SVB_MARK_COLS * CELL + 40,
    H = SVB_MARK_ROWS * CELL + 20
};

static uint8_t g_img[H * W];

static void test_crc8_known_value(void **state)
{
    (void)state;
    /* CRC-8/SMBUS (poly 0x07, init 0) of "123456789" is 0xF4. */
    assert_int_equal(svb_crc8((const uint8_t *)"123456789", 9), 0xF4);
}

static void test_roundtrip(void **state)
{
    (void)state;
    const uint32_t ids[] = {0, 1, 42, 0x7FFFFFFF, 0xFFFFFFFF, 0xDEADBEEF};
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        memset(g_img, 128, sizeof g_img);
        assert_int_equal(svb_mark_render_gray(ids[i], g_img, W, CELL, 0, 255), SVB_OK);
        svb_mark_result r;
        assert_int_equal(svb_mark_decode_gray(g_img, W, CELL, &r), SVB_OK);
        assert_int_equal(r.pose_id, ids[i]);
        assert_int_equal(r.contrast, 255);
        assert_false(r.inverted);
        /* The driver alternates the mark with its inverse every frame. */
        assert_int_equal(svb_mark_render_gray(ids[i], g_img, W, CELL, 255, 0), SVB_OK);
        assert_int_equal(svb_mark_decode_gray(g_img, W, CELL, &r), SVB_OK);
        assert_int_equal(r.pose_id, ids[i]);
        assert_int_equal(r.contrast, 255);
        assert_true(r.inverted);
    }
}

/* Simulates lossy video: limited range, noise and a box blur. */
static void degrade(uint8_t *img, unsigned seed, int noise, int blur)
{
    srand(seed);
    for (size_t i = 0; i < sizeof g_img; i++) {
        int v = 16 + img[i] * 219 / 255; /* limited range 16..235 */
        v += rand() % (2 * noise + 1) - noise;
        img[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    if (blur > 0) {
        static uint8_t tmp[H * W];
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                int sum = 0, n = 0;
                for (int dy = -blur; dy <= blur; dy++) {
                    for (int dx = -blur; dx <= blur; dx++) {
                        const int yy = y + dy, xx = x + dx;
                        if (yy >= 0 && yy < H && xx >= 0 && xx < W) {
                            sum += img[yy * W + xx];
                            n++;
                        }
                    }
                }
                tmp[y * W + x] = (uint8_t)(sum / n);
            }
        }
        memcpy(img, tmp, sizeof tmp);
    }
}

static void test_survives_noise_and_blur(void **state)
{
    (void)state;
    for (unsigned seed = 1; seed <= 20; seed++) {
        const uint32_t id = seed * 2654435761u;
        memset(g_img, 0, sizeof g_img);
        svb_mark_render_gray(id, g_img, W, CELL, 0, 255);
        degrade(g_img, seed, 30, 3);
        svb_mark_result r;
        assert_int_equal(svb_mark_decode_gray(g_img, W, CELL, &r), SVB_OK);
        assert_int_equal(r.pose_id, id);
    }
}

static void test_detects_corruption(void **state)
{
    (void)state;
    memset(g_img, 0, sizeof g_img);
    svb_mark_render_gray(1234, g_img, W, CELL, 0, 255);
    /* Flip one data cell (cell 20 = row 1, col 8). */
    for (int y = CELL; y < 2 * CELL; y++) {
        for (int x = 8 * CELL; x < 9 * CELL; x++) {
            g_img[y * W + x] ^= 0xFF;
        }
    }
    svb_mark_result r;
    assert_int_equal(svb_mark_decode_gray(g_img, W, CELL, &r), SVB_ERR_CHECKSUM);

    /* Flat image: no contrast. */
    memset(g_img, 90, sizeof g_img);
    assert_int_equal(svb_mark_decode_gray(g_img, W, CELL, &r), SVB_ERR_PROTOCOL);

    /* Calibration cells that are neither the pattern nor its inverse. */
    memset(g_img, 0, sizeof g_img);
    svb_mark_render_gray(1234, g_img, W, CELL, 0, 255);
    for (int y = 0; y < CELL; y++) {
        memset(g_img + (size_t)y * W, 255, (size_t)CELL * 2); /* cells 0, 1: 1 1 */
    }
    assert_int_equal(svb_mark_decode_gray(g_img, W, CELL, &r), SVB_ERR_PROTOCOL);
}

static void test_invalid_args(void **state)
{
    (void)state;
    svb_mark_result r;
    assert_int_equal(svb_mark_render_gray(1, g_img, 10, CELL, 0, 255), SVB_ERR_INVALID_ARG);
    assert_int_equal(svb_mark_decode_gray(g_img, W, 1, &r), SVB_ERR_INVALID_ARG);
    assert_int_equal(svb_mark_decode_gray(NULL, W, CELL, &r), SVB_ERR_INVALID_ARG);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_crc8_known_value),
        cmocka_unit_test(test_roundtrip),
        cmocka_unit_test(test_survives_noise_and_blur),
        cmocka_unit_test(test_detects_corruption),
        cmocka_unit_test(test_invalid_args),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
