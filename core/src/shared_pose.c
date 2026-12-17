#include "svb/shared_pose.h"

#include <stdio.h>
#include <string.h>

#include "svb/atomics.h"

enum { READ_RETRIES = 8 };

void svb_shared_init(svb_shared_block *b)
{
    memset(b, 0, sizeof *b);
    b->version = SVB_SHM_VERSION;
    b->size = (uint32_t)sizeof *b;
    b->ring_size = SVB_SHM_RING;
    svb_fence_release();
    svb_store_release_u32(&b->magic, SVB_SHM_MAGIC); /* last: marks the block ready */
}

void svb_shared_mark_closed(svb_shared_block *b)
{
    svb_store_release_u32(&b->source_active, 0u);
    svb_store_release_u32(&b->magic, 0u);
}

bool svb_shared_valid(const svb_shared_block *b)
{
    return b && svb_load_acquire_u32(&b->magic) == SVB_SHM_MAGIC && b->version == SVB_SHM_VERSION &&
           b->size == sizeof *b && b->ring_size == SVB_SHM_RING;
}

void svb_shared_write_pose(svb_shared_block *b, const svb_pose_state *p)
{
    const uint64_t n = b->write_count; /* single writer */
    svb_shared_pose_entry *e = &b->ring[n % SVB_SHM_RING];
    const uint32_t seq = e->seq;

    svb_store_release_u32(&e->seq, seq + 1); /* odd: write in progress */
    svb_fence_release();
    volatile svb_shared_pose_entry *ve = e;
    ve->flags = p->flags;
    ve->pose_id = p->pose_id;
    ve->sample_time_us = p->sample_time_us;
    ve->q[0] = p->q.w;
    ve->q[1] = p->q.x;
    ve->q[2] = p->q.y;
    ve->q[3] = p->q.z;
    ve->omega[0] = p->omega.x;
    ve->omega[1] = p->omega.y;
    ve->omega[2] = p->omega.z;
    svb_store_release_u32(&e->seq, seq + 2); /* even: done */
    svb_store_release_u64(&b->write_count, n + 1);
}

void svb_shared_set_status(svb_shared_block *b, int64_t now_us, bool source_active)
{
    svb_store_release_u64(&b->heartbeat_us, now_us > 0 ? (uint64_t)now_us : 0u);
    svb_store_release_u32(&b->source_active, source_active ? 1u : 0u);
}

/* Copy one entry under its sequence lock. */
static bool read_entry(const svb_shared_pose_entry *e, svb_pose_state *out)
{
    for (int attempt = 0; attempt < READ_RETRIES; attempt++) {
        const uint32_t s1 = svb_load_acquire_u32(&e->seq);
        if (s1 & 1u) {
            continue;
        }
        const volatile svb_shared_pose_entry *ve = e;
        svb_pose_state p;
        p.flags = ve->flags;
        p.pose_id = ve->pose_id;
        p.sample_time_us = ve->sample_time_us;
        p.q = (svb_quat){ve->q[0], ve->q[1], ve->q[2], ve->q[3]};
        p.omega = (svb_vec3){ve->omega[0], ve->omega[1], ve->omega[2]};
        svb_fence_acquire();
        const uint32_t s2 = svb_load_acquire_u32(&e->seq);
        if (s1 == s2) {
            if (s1 == 0) {
                return false; /* never written */
            }
            *out = p;
            return true;
        }
    }
    return false;
}

bool svb_shared_read_latest(const svb_shared_block *b, svb_pose_state *out)
{
    const uint64_t n = svb_load_acquire_u64(&b->write_count);
    if (n == 0) {
        return false;
    }
    return read_entry(&b->ring[(n - 1) % SVB_SHM_RING], out);
}

bool svb_shared_find(const svb_shared_block *b, uint64_t pose_id, svb_pose_state *out)
{
    for (size_t i = 0; i < SVB_SHM_RING; i++) {
        svb_pose_state p;
        if (read_entry(&b->ring[i], &p) && p.pose_id == pose_id) {
            *out = p;
            return true;
        }
    }
    return false;
}

bool svb_shared_find_nearest(const svb_shared_block *b, svb_quat q, int64_t now_us,
                             int64_t max_age_us, svb_pose_state *out)
{
    bool found = false;
    float best = 0.0f;
    for (size_t i = 0; i < SVB_SHM_RING; i++) {
        svb_pose_state p;
        if (!read_entry(&b->ring[i], &p) || now_us - p.sample_time_us > max_age_us) {
            continue;
        }
        const float d = svb_quat_angle_between(p.q, q);
        if (!found || d < best || (d == best && p.pose_id > out->pose_id)) {
            best = d;
            *out = p;
            found = true;
        }
    }
    return found;
}

int64_t svb_shared_heartbeat(const svb_shared_block *b, bool *source_active)
{
    if (source_active) {
        *source_active = svb_load_acquire_u32(&b->source_active) != 0;
    }
    return (int64_t)svb_load_acquire_u64(&b->heartbeat_us);
}

void svb_shared_write_display(svb_shared_block *b, const svb_display_state *d)
{
    svb_shared_display *e = &b->display;
    const uint32_t seq = e->seq;
    svb_store_release_u32(&e->seq, seq + 1);
    svb_fence_release();
    volatile svb_shared_display *ve = e;
    ve->width = d->width;
    ve->height = d->height;
    ve->refresh_hz = d->refresh_hz;
    ve->ipd_m = d->ipd_m;
    for (int i = 0; i < 4; i++) {
        ve->fov_tan[i] = d->fov_tan[i];
    }
    svb_store_release_u32(&e->seq, seq + 2);
}

bool svb_shared_read_display(const svb_shared_block *b, svb_display_state *out)
{
    const svb_shared_display *e = &b->display;
    for (int attempt = 0; attempt < READ_RETRIES; attempt++) {
        const uint32_t s1 = svb_load_acquire_u32(&e->seq);
        if (s1 == 0) {
            return false;
        }
        if (s1 & 1u) {
            continue;
        }
        const volatile svb_shared_display *ve = e;
        svb_display_state d;
        d.width = ve->width;
        d.height = ve->height;
        d.refresh_hz = ve->refresh_hz;
        d.ipd_m = ve->ipd_m;
        for (int i = 0; i < 4; i++) {
            d.fov_tan[i] = ve->fov_tan[i];
        }
        svb_fence_acquire();
        if (svb_load_acquire_u32(&e->seq) == s1) {
            *out = d;
            return true;
        }
    }
    return false;
}

void svb_shared_write_display_options(svb_shared_block *b, const char *target, bool extend)
{
    char buf[sizeof b->display_target];
    memset(buf, 0, sizeof buf);
    (void)snprintf(buf, sizeof buf, "%s", target ? target : "");
    memcpy(b->display_target, buf, sizeof buf);
    svb_fence_release();
    svb_store_release_u32(&b->display_flags,
                          SVB_DISPLAY_OPT_SET | (extend ? SVB_DISPLAY_OPT_EXTEND : 0u));
}

bool svb_shared_read_display_options(const svb_shared_block *b, char *target, size_t target_cap,
                                     bool *extend)
{
    const uint32_t flags = svb_load_acquire_u32(&b->display_flags);
    if (!(flags & SVB_DISPLAY_OPT_SET) || target_cap == 0) {
        return false;
    }
    char buf[sizeof b->display_target];
    memcpy(buf, b->display_target, sizeof buf);
    buf[sizeof buf - 1] = '\0';
    (void)snprintf(target, target_cap, "%s", buf);
    if (extend) {
        *extend = (flags & SVB_DISPLAY_OPT_EXTEND) != 0;
    }
    return true;
}

void svb_shared_write_render(svb_shared_block *b, const svb_render_state *r)
{
    svb_shared_render *e = &b->render;
    const uint32_t seq = e->seq;
    svb_store_release_u32(&e->seq, seq + 1);
    svb_fence_release();
    volatile svb_shared_render *ve = e;
    ve->flags = (r->fov_set ? SVB_RENDER_SET : 0u) | (r->mark_strip ? SVB_RENDER_MARK_STRIP : 0u);
    ve->fov_tan[0] = r->fov.tan_outer;
    ve->fov_tan[1] = r->fov.tan_inner;
    ve->fov_tan[2] = r->fov.tan_up;
    ve->fov_tan[3] = r->fov.tan_down;
    svb_store_release_u32(&e->seq, seq + 2);
}

bool svb_shared_read_render(const svb_shared_block *b, svb_render_state *out)
{
    const svb_shared_render *e = &b->render;
    for (int attempt = 0; attempt < READ_RETRIES; attempt++) {
        const uint32_t s1 = svb_load_acquire_u32(&e->seq);
        if (s1 == 0) {
            return false;
        }
        if (s1 & 1u) {
            continue;
        }
        const volatile svb_shared_render *ve = e;
        const uint32_t flags = ve->flags;
        svb_render_state r;
        r.fov_set = (flags & SVB_RENDER_SET) != 0;
        r.mark_strip = (flags & SVB_RENDER_MARK_STRIP) != 0;
        r.fov = (svb_fov){ve->fov_tan[0], ve->fov_tan[1], ve->fov_tan[2], ve->fov_tan[3]};
        svb_fence_acquire();
        if (svb_load_acquire_u32(&e->seq) == s1) {
            if (r.fov_set && !svb_fov_valid(&r.fov)) {
                r.fov_set = false;
            }
            *out = r;
            return true;
        }
    }
    return false;
}
