#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "svb/shared_pose.h"
#include "svbd.h"

enum {
    HISTORY = 256,                 /* reported poses kept for the pose ID lookup */
    OPEN_RETRY_US = 1000000,       /* how often to look for the bridge */
    HEARTBEAT_TIMEOUT_US = 500000, /* bridge considered gone after this */
};

/* Largest rotation the extrapolation may leave unexplained (radians). The
 * compositor hands back what it computed from our pose, so the real
 * difference is float noise plus any angular acceleration it assumes. */
#define MATCH_MAX_RAD 0.003f
/* Longest prediction accepted: SteamVR predicts to the photons of the next
 * frame, a few tens of milliseconds. */
#define MATCH_MAX_PREDICTION_S 0.2f
/* Fallback: closest of the last NEAREST_POSES reported poses, within this. */
#define NEAREST_MAX_RAD 0.5f
enum { NEAREST_POSES = 64 };

typedef struct reported {
    uint64_t pose_id;
    svb_quat q;
    svb_vec3 omega_world; /* zero when reported without velocity */
    svb_vec3 omega_head;
} reported;

struct svbd_tracking {
    svbd_settings s;
    svb_shm shm;
    bool open;
    int64_t next_open_us;
    uint64_t last_pose_id;
    int64_t age_smooth_us; /* < 0 until the first sample */
    reported history[HISTORY];
    unsigned history_next;
    unsigned history_count;
};

svbd_tracking *svbd_tracking_create(const svbd_settings *s)
{
    svbd_tracking *t = calloc(1, sizeof *t);
    if (t) {
        t->s = *s;
        t->age_smooth_us = -1;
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

static void remember(svbd_tracking *t, const reported *r)
{
    t->history[t->history_next] = *r;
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
    out->sample_time_us = p.sample_time_us;
    out->age_us = now_us - p.sample_time_us;
    out->fresh = p.pose_id != t->last_pose_id;
    out->synced = (p.flags & SVB_POSE_SYNCED) != 0;
    out->q = p.q;
    out->omega_head = p.omega;
    out->omega_world = svb_quat_rotate(p.q, p.omega);
    if (out->fresh) {
        t->last_pose_id = p.pose_id;
        /* Network and clock-sync jitter move each sample's age by a few ms;
         * SteamVR extrapolates over it, so a jittery age is a jittery pose.
         * The mean age is what the prediction needs. */
        const int64_t age = out->age_us < 0 ? 0 : out->age_us;
        t->age_smooth_us =
            t->age_smooth_us < 0 ? age : t->age_smooth_us + (age - t->age_smooth_us) / 32;
    }
    out->age_smooth_us = t->age_smooth_us < 0 ? 0 : t->age_smooth_us;
}

void svbd_tracking_reported(svbd_tracking *t, const svbd_hmd_pose *p, bool with_velocity)
{
    if (!p->valid) {
        return;
    }
    /* Only new samples: keep-alive repeats of the same pose add nothing. */
    if (t->history_count > 0) {
        const reported *last = &t->history[(t->history_next + HISTORY - 1u) % HISTORY];
        if (last->pose_id == p->pose_id) {
            return;
        }
    }
    const svb_vec3 zero = {0.0f, 0.0f, 0.0f};
    const reported r = {p->pose_id, p->q, with_velocity ? p->omega_world : zero,
                        with_velocity ? p->omega_head : zero};
    remember(t, &r);
}

/* How much of the rotation v (rotation vector) the velocity w explains
 * over a time dt >= 0. Returns the residual angle and sets *dt. */
static float explain(svb_vec3 v, svb_vec3 w, float *dt)
{
    const float w2 = w.x * w.x + w.y * w.y + w.z * w.z;
    float t = 0.0f;
    if (w2 > 1e-8f) {
        t = (v.x * w.x + v.y * w.y + v.z * w.z) / w2;
        if (t < 0.0f) {
            t = 0.0f;
        } else if (t > MATCH_MAX_PREDICTION_S) {
            t = MATCH_MAX_PREDICTION_S;
        }
    }
    const svb_vec3 r = {v.x - w.x * t, v.y - w.y * t, v.z - w.z * t};
    *dt = t;
    return sqrtf(r.x * r.x + r.y * r.y + r.z * r.z);
}

bool svbd_tracking_match(const svbd_tracking *t, svb_quat rendered, svbd_pose_match *out)
{
    memset(out, 0, sizeof *out);
    out->delta = SVB_QUAT_IDENTITY;
    float best = MATCH_MAX_RAD;
    bool found = false;
    /* Newest first: with the head still, the latest ID wins ties. */
    for (unsigned i = 0; i < t->history_count; i++) {
        const reported *h = &t->history[(t->history_next + HISTORY - 1u - i) % HISTORY];
        /* SteamVR extrapolates q(t) = exp(w_world t) * q, i.e. q * exp(w_head t).
         * Both readings are tried: which one vrserver uses is checked on the
         * first real run (docs/driver.md) and logged by the driver. */
        const svb_quat local = svb_quat_mul(svb_quat_conj(h->q), rendered);
        const svb_quat world = svb_quat_mul(rendered, svb_quat_conj(h->q));
        float dt_world = 0.0f;
        float dt_local = 0.0f;
        const float r_world = explain(svb_quat_to_rotvec(world), h->omega_world, &dt_world);
        const float r_local = explain(svb_quat_to_rotvec(local), h->omega_head, &dt_local);
        const bool use_local = r_local < r_world;
        const float r = use_local ? r_local : r_world;
        if (r < best) {
            best = r;
            found = true;
            out->pose_id = h->pose_id;
            out->delta = svb_quat_normalize(local);
            out->prediction_s = use_local ? dt_local : dt_world;
            out->residual_rad = r;
            out->local_velocity = use_local;
            if (r < 1e-4f) {
                break; /* exact: no older pose can do better */
            }
        }
    }
    if (found) {
        return true;
    }
    /* Any reported pose works as the reference as long as the delta is
     * exact: take the closest recent one, so the delta stays small. */
    float nearest = NEAREST_MAX_RAD;
    const unsigned n = t->history_count < NEAREST_POSES ? t->history_count : NEAREST_POSES;
    for (unsigned i = 0; i < n; i++) {
        const reported *h = &t->history[(t->history_next + HISTORY - 1u - i) % HISTORY];
        const float a = svb_quat_angle_between(h->q, rendered);
        if (a < nearest) {
            nearest = a;
            found = true;
            out->pose_id = h->pose_id;
            out->delta = svb_quat_normalize(svb_quat_mul(svb_quat_conj(h->q), rendered));
            out->residual_rad = a;
            out->nearest = true;
        }
    }
    return found;
}

const void *svbd_tracking_shared_block(svbd_tracking *t)
{
    return t->open ? t->shm.block : NULL;
}
