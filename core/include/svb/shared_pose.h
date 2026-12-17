/*
 * shared_pose.h - shared memory between sunshineVRbridge (writer) and the
 * OpenVR driver (reader).
 *
 * One fixed-layout block holds a ring of the latest head poses, each with its
 * pose ID, sample time (bridge clock = svb_clock_now_us, the same monotonic
 * clock in both processes), rotation and angular velocity, so the driver can
 * predict to its own display time and find the pose ID of a frame later.
 * Every ring entry is guarded by a sequence lock: the writer never waits and
 * a reader retries if it raced a write.
 *
 * Name: "Local\sunshineVRbridge-pose-v1" on Windows (per login session),
 * "/sunshineVRbridge-pose-v1" (shm_open) on Linux.
 */
#ifndef SVB_SHARED_POSE_H
#define SVB_SHARED_POSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "svb/quat.h"
#include "svb/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SVB_SHM_NAME "sunshineVRbridge-pose-v1"

enum {
    SVB_SHM_MAGIC = 0x31425653u, /* "SVB1" little-endian */
    SVB_SHM_VERSION = 1,
    SVB_SHM_RING = 64, /* entries; 64 poses = 64 ms at 1 kHz */
};

enum svb_display_opt_flags {
    SVB_DISPLAY_OPT_SET = 1u << 0,    /* display_target and the flags below are valid */
    SVB_DISPLAY_OPT_EXTEND = 1u << 1, /* switch Windows from "Duplicate" to "Extend" if needed */
};

enum svb_pose_flags {
    SVB_POSE_SYNCED = 1u << 0, /* sample time from the client clock sync */
};

typedef struct svb_shared_pose_entry {
    uint32_t seq; /* odd while being written */
    uint32_t flags;
    uint64_t pose_id;
    int64_t sample_time_us;
    float q[4];     /* w, x, y, z: head rotation in OpenVR space, recentered */
    float omega[3]; /* rad/s, head frame */
    float reserved;
} svb_shared_pose_entry;

/* Display data from the client (protocol v1, DISPLAY_INFO). Zero until then. */
typedef struct svb_shared_display {
    uint32_t seq;
    uint32_t width; /* full stream size, both eyes */
    uint32_t height;
    float refresh_hz;
    float ipd_m;
    float fov_tan[4]; /* left, right, top, bottom tangents, left eye */
    uint32_t reserved[6];
} svb_shared_display;

typedef struct svb_shared_block {
    uint32_t magic;
    uint32_t version;
    uint32_t size;          /* sizeof(svb_shared_block) */
    uint32_t ring_size;     /* SVB_SHM_RING */
    uint64_t write_count;   /* entries written so far; newest = (write_count - 1) % ring */
    uint64_t heartbeat_us;  /* bridge clock (non-negative), updated every loop (~20 ms) */
    uint32_t source_active; /* 1 while a pose source is connected */
    uint32_t reserved0;
    svb_shared_display display;
    /* Display choice from the bridge's ini ([display]), written once at start.
     * All zero from an older bridge: the driver keeps its own settings. */
    char display_target[32]; /* svb_display_target_parse text, NUL terminated */
    uint32_t display_flags;  /* SVB_DISPLAY_OPT_* */
    uint32_t reserved[30];   /* pads the ring to offset 256 */
    svb_shared_pose_entry ring[SVB_SHM_RING];
} svb_shared_block;

/* Same layout for every compiler: checked here and in C++ by the driver. */
#ifdef __cplusplus
static_assert(sizeof(svb_shared_pose_entry) == 56, "entry layout");
static_assert(offsetof(svb_shared_block, ring) == 256, "block layout");
#else
_Static_assert(sizeof(svb_shared_pose_entry) == 56, "entry layout");
_Static_assert(offsetof(svb_shared_block, ring) == 256, "block layout");
#endif

typedef struct svb_pose_state {
    uint64_t pose_id;
    int64_t sample_time_us;
    uint32_t flags;
    svb_quat q;
    svb_vec3 omega;
} svb_pose_state;

/* ---- Mapping (platform) -------------------------------------------------- */

typedef struct svb_shm {
    svb_shared_block *block;
    void *handle; /* HANDLE on Windows */
    int fd;       /* POSIX */
    bool owner;
    char name[64];
} svb_shm;

/* Bridge side: create (or take over) the block and initialise it. */
svb_status svb_shm_create(svb_shm *shm, const char *name);
/* Driver side: map an existing block read-only. SVB_ERR_IO if absent. */
svb_status svb_shm_open(svb_shm *shm, const char *name);
void svb_shm_close(svb_shm *shm);

/* ---- Access -------------------------------------------------------------- */

void svb_shared_init(svb_shared_block *b);
void svb_shared_write_pose(svb_shared_block *b, const svb_pose_state *p);
void svb_shared_set_status(svb_shared_block *b, int64_t now_us, bool source_active);
/* Writer going away: readers see the block as invalid from now on. */
void svb_shared_mark_closed(svb_shared_block *b);
/* Bridge heartbeat time and whether a pose source is active. */
int64_t svb_shared_heartbeat(const svb_shared_block *b, bool *source_active);

/* Display data (DISPLAY_INFO from the client). seq = 0 means none yet. */
typedef struct svb_display_state {
    uint32_t width;
    uint32_t height;
    float refresh_hz;
    float ipd_m;
    float fov_tan[4];
} svb_display_state;

void svb_shared_write_display(svb_shared_block *b, const svb_display_state *d);
/* False if the client never sent display info or the read kept racing. */
bool svb_shared_read_display(const svb_shared_block *b, svb_display_state *out);

/* Display options ([display] in the bridge ini). target is copied, cut to 31 chars. */
void svb_shared_write_display_options(svb_shared_block *b, const char *target, bool extend);
/* False if the bridge did not set them (older bridge). target_cap >= 32. */
bool svb_shared_read_display_options(const svb_shared_block *b, char *target, size_t target_cap,
                                     bool *extend);

/* True if the block has the expected magic, version and size. */
bool svb_shared_valid(const svb_shared_block *b);
/* Newest pose. False if none was written or the read kept racing the writer. */
bool svb_shared_read_latest(const svb_shared_block *b, svb_pose_state *out);
/* Pose with this ID if it is still in the ring. */
bool svb_shared_find(const svb_shared_block *b, uint64_t pose_id, svb_pose_state *out);
/* Ring entry whose rotation is closest to q, among the last max_age_us. */
bool svb_shared_find_nearest(const svb_shared_block *b, svb_quat q, int64_t now_us,
                             int64_t max_age_us, svb_pose_state *out);

#ifdef __cplusplus
}
#endif

#endif /* SVB_SHARED_POSE_H */
