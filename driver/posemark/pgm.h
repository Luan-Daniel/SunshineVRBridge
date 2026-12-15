/*
 * pgm.h - minimal reader/writer for binary PGM (P5) and PPM (P6) images,
 * 8 bits per sample. PPM input is converted to luma (BT.709).
 */
#ifndef SVB_PGM_H
#define SVB_PGM_H

#include <stddef.h>
#include <stdint.h>

#include "svb/status.h"

typedef struct svb_image {
    int width;
    int height;
    uint8_t *pixels; /* width * height bytes, row-major, no padding */
} svb_image;

svb_status svb_pgm_read(const char *path, svb_image *out);
svb_status svb_pgm_write(const char *path, const svb_image *img);
void svb_image_free(svb_image *img);

#endif /* SVB_PGM_H */
