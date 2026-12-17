#ifndef SVB_CONFIG_H
#define SVB_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#include "log.h"
#include "svb/orientation.h"
#include "svb/pose_tracker.h"
#include "svb/render_fov.h"
#include "svb/status.h"

enum { SVB_CFG_STR_MAX = 256 };

typedef struct svb_config {
    /* [network] */
    char bind_address[SVB_CFG_STR_MAX];
    uint16_t listen_port;
    uint16_t control_port; /* loopback only; 0 disables */

    /* [source] */
    int source_timeout_ms; /* switch source after this much silence */
    int client_forget_ms;  /* drop a client after this much silence */
    int sensor_id;         /* which sensor of the client is the head */

    /* [orientation] */
    svb_world_frame world;
    svb_mount mount;

    /* [filter] and [prediction] */
    svb_pose_tracker_config tracker;
    int prediction_horizon_ms; /* OpenTrack output only; the driver predicts itself */

    /* [shared_memory] */
    bool shm_enabled;

    /* [display]: passed to the driver through the shared memory */
    char display_target[32]; /* svb_display_target_parse text */
    bool display_extend;     /* switch Windows from "Duplicate" to "Extend" if needed */

    /* [render]: what the SteamVR driver renders, passed through the shared memory */
    svb_fov_config fov;
    bool mark_strip; /* keep the top rows of the stream for the pose mark */

    /* [opentrack] */
    bool opentrack_enabled;
    char opentrack_host[SVB_CFG_STR_MAX];
    uint16_t opentrack_port;
    bool invert_yaw, invert_pitch, invert_roll;

    /* [log] */
    svb_log_level log_level;
    char log_file[SVB_CFG_STR_MAX];
    int stats_interval_s; /* 0 disables */
} svb_config;

void svb_config_defaults(svb_config *cfg);

/* Load an INI file over the current values. Unknown keys are reported as
 * errors with their line number in err (if not NULL). */
svb_status svb_config_load(svb_config *cfg, const char *path, char *err, int err_cap);

/* Same, from a string (used by the tests). */
svb_status svb_config_load_string(svb_config *cfg, const char *text, char *err, int err_cap);

#endif /* SVB_CONFIG_H */
