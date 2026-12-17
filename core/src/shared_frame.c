#include "svb/shared_frame.h"

#include <string.h>

#include "svb/atomics.h"

enum { READ_RETRIES = 8 };

svb_status svb_frame_shm_create(svb_frame_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    const svb_status st = svb_shm_region_create(&shm->region, name, sizeof(svb_frame_block));
    if (st != SVB_OK) {
        return st;
    }
    shm->block = shm->region.ptr;
    svb_frame_init(shm->block);
    return SVB_OK;
}

svb_status svb_frame_shm_open(svb_frame_shm *shm, const char *name)
{
    memset(shm, 0, sizeof *shm);
    const svb_status st = svb_shm_region_open(&shm->region, name, sizeof(svb_frame_block), false);
    if (st != SVB_OK) {
        return st;
    }
    shm->block = shm->region.ptr;
    return SVB_OK;
}

void svb_frame_shm_close(svb_frame_shm *shm)
{
    if (shm->block && shm->region.owner) {
        svb_store_release_u32(&shm->block->magic, 0u);
    }
    svb_shm_region_close(&shm->region);
    shm->block = NULL;
}

void svb_frame_init(svb_frame_block *b)
{
    memset(b, 0, sizeof *b);
    b->version = SVB_FRAME_VERSION;
    b->size = (uint32_t)sizeof *b;
    b->ring_size = SVB_FRAME_RING;
    svb_fence_release();
    svb_store_release_u32(&b->magic, SVB_FRAME_MAGIC);
}

bool svb_frame_valid(const svb_frame_block *b)
{
    return b && svb_load_acquire_u32(&b->magic) == SVB_FRAME_MAGIC &&
           b->version == SVB_FRAME_VERSION && b->size == sizeof *b &&
           b->ring_size == SVB_FRAME_RING;
}

static uint16_t clamp_u16(uint32_t v)
{
    return v > 0xFFFFu ? (uint16_t)0xFFFFu : (uint16_t)v;
}

void svb_frame_write_render(svb_frame_block *b, const svb_render_info *r)
{
    svb_frame_render *e = &b->render;
    const uint32_t seq = e->seq;
    svb_store_release_u32(&e->seq, seq + 1);
    svb_fence_release();
    volatile svb_frame_render *ve = e;
    ve->eye_width = clamp_u16(r->eye_width);
    ve->eye_height = clamp_u16(r->eye_height);
    ve->image_top = clamp_u16(r->image_top);
    ve->mark_cell_px = clamp_u16(r->mark_cell_px);
    ve->flags = r->flags;
    ve->fov_tan[0] = r->fov.tan_outer;
    ve->fov_tan[1] = r->fov.tan_inner;
    ve->fov_tan[2] = r->fov.tan_up;
    ve->fov_tan[3] = r->fov.tan_down;
    svb_store_release_u32(&e->seq, seq + 2);
}

bool svb_frame_read_render(const svb_frame_block *b, svb_render_info *out)
{
    const svb_frame_render *e = &b->render;
    for (int attempt = 0; attempt < READ_RETRIES; attempt++) {
        const uint32_t s1 = svb_load_acquire_u32(&e->seq);
        if (s1 == 0) {
            return false;
        }
        if (s1 & 1u) {
            continue;
        }
        const volatile svb_frame_render *ve = e;
        svb_render_info r;
        r.flags = ve->flags;
        r.eye_width = ve->eye_width;
        r.eye_height = ve->eye_height;
        r.image_top = ve->image_top;
        r.mark_cell_px = ve->mark_cell_px;
        r.fov = (svb_fov){ve->fov_tan[0], ve->fov_tan[1], ve->fov_tan[2], ve->fov_tan[3]};
        svb_fence_acquire();
        if (svb_load_acquire_u32(&e->seq) == s1) {
            *out = r;
            return true;
        }
    }
    return false;
}

void svb_frame_write(svb_frame_block *b, const svb_frame_state *f)
{
    const uint64_t n = b->write_count; /* single writer */
    svb_frame_entry *e = &b->ring[n % SVB_FRAME_RING];
    const uint32_t seq = e->seq;
    svb_store_release_u32(&e->seq, seq + 1);
    svb_fence_release();
    volatile svb_frame_entry *ve = e;
    ve->flags = f->matched ? SVB_FRAME_MATCHED : 0u;
    ve->frame_index = f->frame_index;
    ve->pose_id = f->pose_id;
    ve->present_time_us = f->present_time_us;
    ve->delta[0] = f->delta.w;
    ve->delta[1] = f->delta.x;
    ve->delta[2] = f->delta.y;
    ve->delta[3] = f->delta.z;
    ve->prediction_s = f->prediction_s;
    svb_store_release_u32(&e->seq, seq + 2);
    svb_store_release_u64(&b->heartbeat_us,
                          f->present_time_us > 0 ? (uint64_t)f->present_time_us : 0u);
    svb_store_release_u64(&b->write_count, n + 1);
}

static bool read_entry(const svb_frame_entry *e, svb_frame_state *out)
{
    for (int attempt = 0; attempt < READ_RETRIES; attempt++) {
        const uint32_t s1 = svb_load_acquire_u32(&e->seq);
        if (s1 & 1u) {
            continue;
        }
        const volatile svb_frame_entry *ve = e;
        svb_frame_state f;
        f.matched = (ve->flags & SVB_FRAME_MATCHED) != 0;
        f.frame_index = ve->frame_index;
        f.pose_id = ve->pose_id;
        f.present_time_us = ve->present_time_us;
        f.delta = (svb_quat){ve->delta[0], ve->delta[1], ve->delta[2], ve->delta[3]};
        f.prediction_s = ve->prediction_s;
        svb_fence_acquire();
        if (svb_load_acquire_u32(&e->seq) == s1) {
            if (s1 == 0) {
                return false;
            }
            *out = f;
            return true;
        }
    }
    return false;
}

size_t svb_frame_read_new(const svb_frame_block *b, uint64_t *cursor, svb_frame_state *out,
                          size_t cap)
{
    const uint64_t n = svb_load_acquire_u64(&b->write_count);
    if (*cursor > n) {
        *cursor = 0; /* the driver started again */
    }
    uint64_t first = *cursor;
    if (n - first > SVB_FRAME_RING - 1u) {
        first = n - (SVB_FRAME_RING - 1u); /* keep away from the entry being written */
    }
    size_t count = 0;
    for (uint64_t i = first; i < n && count < cap; i++) {
        if (read_entry(&b->ring[i % SVB_FRAME_RING], &out[count])) {
            count++;
        }
        *cursor = i + 1;
    }
    return count;
}

int64_t svb_frame_heartbeat(const svb_frame_block *b)
{
    return (int64_t)svb_load_acquire_u64(&b->heartbeat_us);
}
