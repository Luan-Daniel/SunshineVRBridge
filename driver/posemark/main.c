/*
 * svb_posemark - phase D0 prototype of the pose mark.
 *
 *   svb_posemark window [options]       (Windows) full-screen window that stamps a
 *                                       frame counter as a pose mark every vsync
 *   svb_posemark render ID OUT.pgm      write one mark as a PGM image
 *   svb_posemark decode [opts] FILE...  read marks from PGM/PPM frames, e.g.
 *                                       extracted from a stream recording with
 *                                       ffmpeg -i rec.mp4 -pix_fmt gray f%05d.pgm
 */
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pgm.h"
#include "posemark_window.h"
#include "svb/pose_mark.h"

static void usage(FILE *f)
{
    fprintf(f,
            "Usage:\n"
            "  svb_posemark window [--monitor N] [--cell PX] [--busy]   (Windows only)\n"
            "  svb_posemark render ID OUT.pgm [--cell PX]\n"
            "  svb_posemark decode [--cell PX] [--x PX] [--y PX] FILE...\n"
            "\n"
            "Default cell size: %d px. The mark is %d x %d cells.\n",
            SVB_MARK_DEFAULT_CELL_PX, SVB_MARK_COLS, SVB_MARK_ROWS);
}

static bool parse_long(const char *s, long lo, long hi, long *out)
{
    char *end = NULL;
    errno = 0;
    const long v = strtol(s, &end, 0);
    if (errno || end == s || *end || v < lo || v > hi) {
        return false;
    }
    *out = v;
    return true;
}

static int cmd_render(int argc, char **argv)
{
    long cell = SVB_MARK_DEFAULT_CELL_PX;
    const char *pos[2] = {NULL, NULL};
    int npos = 0;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--cell") == 0 && i + 1 < argc) {
            if (!parse_long(argv[++i], 2, 256, &cell)) {
                fprintf(stderr, "invalid --cell\n");
                return EXIT_FAILURE;
            }
        } else if (npos < 2) {
            pos[npos++] = argv[i];
        } else {
            usage(stderr);
            return EXIT_FAILURE;
        }
    }
    long id = 0;
    if (npos != 2 || !parse_long(pos[0], 0, (long)UINT32_MAX, &id)) {
        usage(stderr);
        return EXIT_FAILURE;
    }
    svb_image img = {(int)(SVB_MARK_COLS * cell), (int)(SVB_MARK_ROWS * cell), NULL};
    img.pixels = malloc((size_t)img.width * (size_t)img.height);
    if (!img.pixels) {
        return EXIT_FAILURE;
    }
    svb_mark_render_gray((uint32_t)id, img.pixels, (size_t)img.width, (int)cell, 0, 255);
    const svb_status st = svb_pgm_write(pos[1], &img);
    svb_image_free(&img);
    if (st != SVB_OK) {
        fprintf(stderr, "%s: %s\n", pos[1], svb_status_str(st));
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

static int cmd_decode(int argc, char **argv)
{
    long cell = SVB_MARK_DEFAULT_CELL_PX, ox = 0, oy = 0;
    long total = 0, ok = 0, crc_fail = 0, no_mark = 0, repeats = 0, skips = 0;
    bool have_prev = false;
    uint32_t prev = 0;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--cell") == 0 && i + 1 < argc) {
            if (!parse_long(argv[++i], 2, 256, &cell)) {
                fprintf(stderr, "invalid --cell\n");
                return EXIT_FAILURE;
            }
            continue;
        }
        if (strcmp(argv[i], "--x") == 0 && i + 1 < argc) {
            if (!parse_long(argv[++i], 0, 16384, &ox)) {
                fprintf(stderr, "invalid --x\n");
                return EXIT_FAILURE;
            }
            continue;
        }
        if (strcmp(argv[i], "--y") == 0 && i + 1 < argc) {
            if (!parse_long(argv[++i], 0, 16384, &oy)) {
                fprintf(stderr, "invalid --y\n");
                return EXIT_FAILURE;
            }
            continue;
        }
        svb_image img;
        svb_status st = svb_pgm_read(argv[i], &img);
        if (st != SVB_OK) {
            fprintf(stderr, "%s: %s\n", argv[i], svb_status_str(st));
            continue;
        }
        total++;
        if (ox + SVB_MARK_COLS * cell > img.width || oy + SVB_MARK_ROWS * cell > img.height) {
            printf("%s: image too small for the mark\n", argv[i]);
            no_mark++;
            svb_image_free(&img);
            continue;
        }
        svb_mark_result r;
        const uint8_t *origin = img.pixels + (size_t)oy * (size_t)img.width + (size_t)ox;
        st = svb_mark_decode_gray(origin, (size_t)img.width, (int)cell, &r);
        if (st == SVB_OK) {
            ok++;
            const char *note = "";
            if (have_prev && r.pose_id == prev) {
                repeats++;
                note = " (repeat)";
            } else if (have_prev && r.pose_id != prev + 1) {
                skips++;
                note = " (skip)";
            }
            printf("%s: id=%" PRIu32 " contrast=%d margin=%d%s\n", argv[i], r.pose_id, r.contrast,
                   r.min_margin, note);
            prev = r.pose_id;
            have_prev = true;
        } else if (st == SVB_ERR_CHECKSUM) {
            crc_fail++;
            printf("%s: CRC mismatch (contrast=%d margin=%d)\n", argv[i], r.contrast, r.min_margin);
        } else {
            no_mark++;
            printf("%s: no mark found\n", argv[i]);
        }
        svb_image_free(&img);
    }
    printf("\nframes=%ld decoded=%ld crc_fail=%ld no_mark=%ld repeats=%ld skips=%ld\n", total, ok,
           crc_fail, no_mark, repeats, skips);
    return (total > 0 && ok == total) ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int cmd_window(int argc, char **argv)
{
    svb_window_options opt = {0, SVB_MARK_DEFAULT_CELL_PX, false};
    for (int i = 0; i < argc; i++) {
        long v = 0;
        if (strcmp(argv[i], "--monitor") == 0 && i + 1 < argc &&
            parse_long(argv[i + 1], 0, 63, &v)) {
            opt.monitor = (int)v;
            i++;
        } else if (strcmp(argv[i], "--cell") == 0 && i + 1 < argc &&
                   parse_long(argv[i + 1], 2, 256, &v)) {
            opt.cell_px = (int)v;
            i++;
        } else if (strcmp(argv[i], "--busy") == 0) {
            opt.busy_background = true;
        } else {
            usage(stderr);
            return EXIT_FAILURE;
        }
    }
    const svb_status st = svb_posemark_window_run(&opt);
    if (st != SVB_OK) {
        fprintf(stderr, "window: %s\n", svb_status_str(st));
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        usage(stderr);
        return EXIT_FAILURE;
    }
    if (strcmp(argv[1], "render") == 0) {
        return cmd_render(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "decode") == 0) {
        return cmd_decode(argc - 2, argv + 2);
    }
    if (strcmp(argv[1], "window") == 0) {
        return cmd_window(argc - 2, argv + 2);
    }
    usage(strcmp(argv[1], "--help") == 0 ? stdout : stderr);
    return strcmp(argv[1], "--help") == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
