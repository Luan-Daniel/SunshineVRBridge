/*
 * bytes.h - bounds-checked big-endian reader and writer (internal).
 *
 * Both keep a sticky error flag: after the first out-of-bounds access every
 * further read returns 0 and every write is dropped, so callers check once.
 */
#ifndef SVB_BYTES_H
#define SVB_BYTES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct svb_reader {
    const uint8_t *p;
    size_t len;
    size_t pos;
    bool err;
} svb_reader;

static inline svb_reader svb_reader_make(const uint8_t *p, size_t len)
{
    return (svb_reader){p, len, 0, false};
}

static inline size_t svb_reader_remaining(const svb_reader *r)
{
    return r->err ? 0 : r->len - r->pos;
}

static inline bool svb_reader_take(svb_reader *r, size_t n, const uint8_t **out)
{
    if (r->err || r->len - r->pos < n) {
        r->err = true;
        return false;
    }
    *out = r->p + r->pos;
    r->pos += n;
    return true;
}

static inline uint8_t svb_read_u8(svb_reader *r)
{
    const uint8_t *b;
    return svb_reader_take(r, 1, &b) ? b[0] : 0;
}

static inline uint16_t svb_read_u16(svb_reader *r)
{
    const uint8_t *b;
    if (!svb_reader_take(r, 2, &b)) {
        return 0;
    }
    return (uint16_t)((uint16_t)(b[0] << 8) | b[1]);
}

static inline uint32_t svb_read_u32(svb_reader *r)
{
    const uint8_t *b;
    if (!svb_reader_take(r, 4, &b)) {
        return 0;
    }
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

static inline uint64_t svb_read_u64(svb_reader *r)
{
    const uint64_t hi = svb_read_u32(r);
    const uint64_t lo = svb_read_u32(r);
    return (hi << 32) | lo;
}

static inline int16_t svb_read_i16(svb_reader *r)
{
    const uint16_t u = svb_read_u16(r);
    int16_t v;
    memcpy(&v, &u, sizeof v);
    return v;
}

static inline int32_t svb_read_i32(svb_reader *r)
{
    const uint32_t u = svb_read_u32(r);
    int32_t v;
    memcpy(&v, &u, sizeof v);
    return v;
}

static inline int64_t svb_read_i64(svb_reader *r)
{
    const uint64_t u = svb_read_u64(r);
    int64_t v;
    memcpy(&v, &u, sizeof v);
    return v;
}

static inline float svb_read_f32(svb_reader *r)
{
    const uint32_t u = svb_read_u32(r);
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

typedef struct svb_writer {
    uint8_t *p;
    size_t cap;
    size_t pos;
    bool err;
} svb_writer;

static inline svb_writer svb_writer_make(uint8_t *p, size_t cap)
{
    return (svb_writer){p, cap, 0, false};
}

static inline uint8_t *svb_writer_reserve(svb_writer *w, size_t n)
{
    if (w->err || w->cap - w->pos < n) {
        w->err = true;
        return NULL;
    }
    uint8_t *out = w->p + w->pos;
    w->pos += n;
    return out;
}

static inline void svb_write_u8(svb_writer *w, uint8_t v)
{
    uint8_t *b = svb_writer_reserve(w, 1);
    if (b) {
        b[0] = v;
    }
}

static inline void svb_write_u16(svb_writer *w, uint16_t v)
{
    uint8_t *b = svb_writer_reserve(w, 2);
    if (b) {
        b[0] = (uint8_t)(v >> 8);
        b[1] = (uint8_t)v;
    }
}

static inline void svb_write_u32(svb_writer *w, uint32_t v)
{
    uint8_t *b = svb_writer_reserve(w, 4);
    if (b) {
        b[0] = (uint8_t)(v >> 24);
        b[1] = (uint8_t)(v >> 16);
        b[2] = (uint8_t)(v >> 8);
        b[3] = (uint8_t)v;
    }
}

static inline void svb_write_u64(svb_writer *w, uint64_t v)
{
    svb_write_u32(w, (uint32_t)(v >> 32));
    svb_write_u32(w, (uint32_t)v);
}

static inline void svb_write_i32(svb_writer *w, int32_t v)
{
    uint32_t u;
    memcpy(&u, &v, sizeof u);
    svb_write_u32(w, u);
}

static inline void svb_write_i64(svb_writer *w, int64_t v)
{
    uint64_t u;
    memcpy(&u, &v, sizeof u);
    svb_write_u64(w, u);
}

static inline void svb_write_f32(svb_writer *w, float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    svb_write_u32(w, u);
}

static inline void svb_write_bytes(svb_writer *w, const void *src, size_t n)
{
    uint8_t *b = svb_writer_reserve(w, n);
    if (b && n > 0) {
        memcpy(b, src, n);
    }
}

#endif /* SVB_BYTES_H */
