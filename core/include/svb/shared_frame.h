/*
 * shared_frame.h - shared memory from the OpenVR driver (writer) back to
 * sunshineVRbridge (reader).
 *
 * The driver publishes what it really renders (field of view, image area,
 * pose mark) and, for every frame it shows, the pose ID stamped in the frame
 * and the rotation SteamVR rendered it with, as a delta from that pose
 * (SteamVR predicts from the reported pose). The bridge forwards both to the
 * phone (RENDER_INFO and FRAME_POSE, docs/protocol.md) so its reprojection
 * starts from the exact rotation of the frame.
 *
 * Name: "Local\sunshineVRbridge-frame-v1" (Windows), "/sunshineVRbridge-frame-v1"
 * (Linux). Same sequence-lock scheme as shared_pose.h.
 */
#ifndef SVB_SHARED_FRAME_H
#define SVB_SHARED_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "svb/quat.h"
#include "svb/render_fov.h"
#include "svb/shared_pose.h"
#include "svb/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SVB_FRAME_SHM_NAME "sunshineVRbridge-frame-v1"

enum {
    SVB_FRAME_MAGIC = 0x31465653u, /* "SVF1" little-endian */
    SVB_FRAME_VERSION = 1,
    SVB_FRAME_RING = 32,
};

typedef struct svb_frame_entry {
    uint32_t seq;
    uint32_t flags; /* SVB_FRAME_* */
    uint64_t frame_index;
    uint64_t pose_id;        /* stamped in the frame; 0 = unknown */
    int64_t present_time_us; /* bridge clock */
    float delta[4];          /* w, x, y, z: rendered = pose(pose_id) * delta, head frame */
    float prediction_s;      /* how far SteamVR predicted past the pose's sample time */
    float reserved;
} svb_frame_entry;

enum svb_frame_flags {
    SVB_FRAME_MATCHED = 1u << 0, /* pose_id and delta are known */
};

/* What the driver renders, set when the HMD starts. */
typedef struct svb_frame_render {
    uint32_t seq;
    uint16_t eye_width; /* pixels of one eye's image */
    uint16_t eye_height;
    uint16_t image_top;    /* rows above the eye images (pose mark strip), 0 = none */
    uint16_t mark_cell_px; /* 0 = no pose mark */
    uint32_t flags;        /* SVB_RENDER_INFO_* bits the driver sets (pose_protocol.h) */
    float fov_tan[4];      /* outer, inner, up, down tangents, left eye */
} svb_frame_render;

typedef struct svb_frame_block {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t ring_size;
    uint64_t write_count;
    uint64_t heartbeat_us; /* driver clock = bridge clock; updated with every frame */
    svb_frame_render render;
    uint32_t reserved[16]; /* pads the ring to offset 128 */
    svb_frame_entry ring[SVB_FRAME_RING];
} svb_frame_block;

#ifdef __cplusplus
static_assert(sizeof(svb_frame_entry) == 56, "frame entry layout");
static_assert(offsetof(svb_frame_block, ring) == 128, "frame block layout");
#else
_Static_assert(sizeof(svb_frame_entry) == 56, "frame entry layout");
_Static_assert(offsetof(svb_frame_block, ring) == 128, "frame block layout");
#endif

typedef struct svb_frame_state {
    uint64_t frame_index;
    uint64_t pose_id;
    int64_t present_time_us;
    bool matched;
    svb_quat delta;
    float prediction_s;
} svb_frame_state;

typedef struct svb_render_info {
    uint32_t flags; /* SVB_RENDER_INFO_MARK_FRAME_INDEX */
    uint32_t eye_width;
    uint32_t eye_height;
    uint32_t image_top;
    uint32_t mark_cell_px;
    svb_fov fov;
} svb_render_info;

/* ---- Mapping --------------------------------------------------------------- */

typedef struct svb_frame_shm {
    svb_frame_block *block;
    svb_shm_region region;
} svb_frame_shm;

/* Driver side. */
svb_status svb_frame_shm_create(svb_frame_shm *shm, const char *name);
/* Bridge side, read only. */
svb_status svb_frame_shm_open(svb_frame_shm *shm, const char *name);
void svb_frame_shm_close(svb_frame_shm *shm);

/* ---- Access ---------------------------------------------------------------- */

void svb_frame_init(svb_frame_block *b);
bool svb_frame_valid(const svb_frame_block *b);
void svb_frame_write_render(svb_frame_block *b, const svb_render_info *r);
bool svb_frame_read_render(const svb_frame_block *b, svb_render_info *out);
void svb_frame_write(svb_frame_block *b, const svb_frame_state *f);
/* Entries after *cursor (write count), oldest first, at most cap. Updates
 * *cursor; skips what the ring already overwrote. Returns the count. */
size_t svb_frame_read_new(const svb_frame_block *b, uint64_t *cursor, svb_frame_state *out,
                          size_t cap);
int64_t svb_frame_heartbeat(const svb_frame_block *b);

#ifdef __cplusplus
}
#endif

#endif /* SVB_SHARED_FRAME_H */
