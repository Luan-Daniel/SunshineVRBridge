#include "pgm.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_DIM = 16384 };

static int next_char_skip_comments(FILE *f)
{
    int c = fgetc(f);
    while (c == '#') {
        while (c != '\n' && c != EOF) {
            c = fgetc(f);
        }
        c = fgetc(f);
    }
    return c;
}

static bool read_header_int(FILE *f, int *out)
{
    int c = next_char_skip_comments(f);
    while (c != EOF && isspace(c)) {
        c = next_char_skip_comments(f);
    }
    if (c == EOF || !isdigit(c)) {
        return false;
    }
    long v = 0;
    while (c != EOF && isdigit(c)) {
        v = v * 10 + (c - '0');
        if (v > MAX_DIM) {
            return false;
        }
        c = fgetc(f);
    }
    /* c is the single whitespace that ends the token */
    *out = (int)v;
    return c != EOF && isspace(c);
}

svb_status svb_pgm_read(const char *path, svb_image *out)
{
    memset(out, 0, sizeof *out);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return SVB_ERR_IO;
    }
    char magic[2];
    int w = 0, h = 0, maxval = 0;
    svb_status st = SVB_ERR_PROTOCOL;
    if (fread(magic, 1, 2, f) != 2 || magic[0] != 'P' || (magic[1] != '5' && magic[1] != '6')) {
        goto done;
    }
    const int channels = magic[1] == '5' ? 1 : 3;
    if (!read_header_int(f, &w) || !read_header_int(f, &h) || !read_header_int(f, &maxval) ||
        w <= 0 || h <= 0 || maxval != 255) {
        goto done;
    }
    const size_t n = (size_t)w * (size_t)h;
    uint8_t *raw = malloc(n * (size_t)channels);
    if (!raw) {
        st = SVB_ERR_NOMEM;
        goto done;
    }
    if (fread(raw, (size_t)channels, n, f) != n) {
        free(raw);
        goto done;
    }
    if (channels == 3) {
        for (size_t i = 0; i < n; i++) {
            const unsigned r = raw[3 * i], g = raw[3 * i + 1], b = raw[3 * i + 2];
            raw[i] = (uint8_t)((2126u * r + 7152u * g + 722u * b + 5000u) / 10000u);
        }
    }
    out->width = w;
    out->height = h;
    out->pixels = raw;
    st = SVB_OK;
done:
    fclose(f);
    return st;
}

svb_status svb_pgm_write(const char *path, const svb_image *img)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        return SVB_ERR_IO;
    }
    const size_t n = (size_t)img->width * (size_t)img->height;
    const bool ok = fprintf(f, "P5\n%d %d\n255\n", img->width, img->height) > 0 &&
                    fwrite(img->pixels, 1, n, f) == n;
    return (fclose(f) == 0 && ok) ? SVB_OK : SVB_ERR_IO;
}

void svb_image_free(svb_image *img)
{
    free(img->pixels);
    img->pixels = NULL;
    img->width = img->height = 0;
}
