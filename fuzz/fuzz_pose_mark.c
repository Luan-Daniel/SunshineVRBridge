/* libFuzzer target: pose mark decoder on arbitrary pixels. */
#include <stddef.h>
#include <stdint.h>

#include "svb/pose_mark.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    enum { CELL = 4, W = SVB_MARK_COLS * CELL, H = SVB_MARK_ROWS * CELL };
    if (size < (size_t)(W * H)) {
        return 0;
    }
    svb_mark_result r;
    (void)svb_mark_decode_gray(data, W, CELL, &r);
    return 0;
}
