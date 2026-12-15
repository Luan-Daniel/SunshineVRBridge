#include <stdlib.h>
#include <string.h>

#include "svb/pose_tracker.h"
#include "svb/shared_pose.h"
#include "svbd.h"

enum {
    HISTORY = 256,                 /* reported poses kept for the pose ID lookup */
    OPEN_RETRY_US = 1000000,       /* how often to look for the bridge */
    HEARTBEAT_TIMEOUT_US = 500000, /* bridge considered gone after this */
};

/* Largest rotation difference still accepted as "the same pose" (radians).
 * The compositor hands back what we reported, so the real difference is
 * float noise; a miss means the frame was rendered from a pose that is no
 * longer in the history (or SteamVR predicted it). */
#define MATCH_MAX_RAD 0.002f

typedef struct reported {
    uint64_t pose_id;
    svb_quat q;
} reported;

struct svbd_tracking {
    svbd_settings s;
    svb_shm shm;
    bool open;
    int64_t next_open_us;
    uint64_t last_pose_id;
    reported history[HISTORY];
    unsigned history_next;
    unsigned history_count;
};

svbd_tracking *svbd_tracking_create(const svbd_settings *s)
{
    svbd_tracking *t = calloc(1, sizeof *t);
    if (t) {
        t->s = *s;
        t->shm.fd = -1;
    }
    return t;
}

void svbd_tracking_destroy(svbd_tracking *t)
{
    if (!t) {
        return;
    }
    if (t->open) {
        svb_shm_close(&t->shm);
    }
    free(t);
}

static void ensure_open(svbd_tracking *t, int64_t now_us)
{
    if (t->open && !svb_shared_valid(t->shm.block)) {
        svbd_log("bridge closed its shared memory");
        svb_shm_close(&t->shm);
        t->open = false;
        t->next_open_us = now_us + OPEN_RETRY_US;
    }
    if (t->open || now_us < t->next_open_us) {
        return;
    }
    t->next_open_us = now_us + OPEN_RETRY_US;
    if (svb_shm_open(&t->shm, t->s.shm_name) == SVB_OK) {
        if (svb_shared_valid(t->shm.block)) {
            t->open = true;
            svbd_log("connected to sunshineVRbridge shared memory");
        } else {
            svb_shm_close(&t->shm);
        }
    }
}

static void remember(svbd_tracking *t, uint64_t pose_id, svb_quat q)
{
    t->history[t->history_next] = (reported){pose_id, q};
    t->history_next = (t->history_next + 1u) % HISTORY;
    if (t->history_count < HISTORY) {
        t->history_count++;
    }
}

void svbd_tracking_poll(svbd_tracking *t, int64_t now_us, svbd_hmd_pose *out)
{
    memset(out, 0, sizeof *out);
    out->q = SVB_QUAT_IDENTITY;
    ensure_open(t, now_us);
    if (!t->open) {
        return;
    }
    bool active = false;
    const int64_t hb = svb_shared_heartbeat(t->shm.block, &active);
    out->connected = active && now_us - hb < HEARTBEAT_TIMEOUT_US;

    svb_pose_state p;
    if (!svb_shared_read_latest(t->shm.block, &p)) {
        return;
    }
    out->valid = true;
    out->pose_id = p.pose_id;
    out->age_us = now_us - p.sample_time_us;
    out->fresh = p.pose_id != t->last_pose_id;
    out->q = p.q;
    if (t->s.prediction_ms > 0) {
        const int64_t horizon = (int64_t)t->s.prediction_ms * 1000;
        out->q = svb_predict_rotation(p.q, p.omega, p.sample_time_us, now_us + horizon, horizon);
    }
    if (out->fresh) {
        t->last_pose_id = p.pose_id;
        remember(t, p.pose_id, out->q);
    }
}

uint64_t svbd_tracking_pose_id_for(svbd_tracking *t, svb_quat rendered)
{
    uint64_t best_id = 0;
    float best = MATCH_MAX_RAD;
    /* Newest first: equal rotations (head still) resolve to the latest ID. */
    for (unsigned i = 0; i < t->history_count; i++) {
        const unsigned k = (t->history_next + HISTORY - 1u - i) % HISTORY;
        const float a = svb_quat_angle_between(t->history[k].q, rendered);
        if (a < best) {
            best = a;
            best_id = t->history[k].pose_id;
        }
    }
    return best_id;
}

const void *svbd_tracking_shared_block(svbd_tracking *t)
{
    return t->open ? t->shm.block : NULL;
}
