/*
 * bridge.h - the running bridge: sockets, session, orientation and outputs.
 */
#ifndef SVB_BRIDGE_H
#define SVB_BRIDGE_H

#include <signal.h>
#include <stdbool.h>

#include "config.h"
#include "opentrack.h"
#include "session.h"
#include "svb/orientation.h"
#include "svb/pose_tracker.h"
#include "svb/shared_frame.h"
#include "svb/shared_pose.h"

/* Text commands accepted on the loopback control port. */
#define SVB_CMD_RECENTER "recenter"
#define SVB_CMD_QUIT "quit"
#define SVB_CMD_STATUS "status"

typedef struct svb_bridge {
    svb_config cfg;
    svb_udp pose_sock;
    svb_udp control_sock;
    svb_session session;
    svb_orientation orient;
    svb_pose_tracker tracker;
    svb_shm shm;
    svb_opentrack_out opentrack;
    svb_quat last_head;
    uint64_t last_pose_id;
    volatile sig_atomic_t *stop_flag;
    int64_t next_stats_us;
    /* Frames the driver shows (driver -> bridge), forwarded to the phone. */
    svb_frame_shm frames;
    int64_t next_frames_open_us;
    uint64_t frames_cursor;
    uint64_t frames_forwarded;
    svb_render_info render_sent;
    int64_t next_render_send_us;
    uint64_t render_client_seq; /* handshake_seq of the client last sent RENDER_INFO */
    uint64_t out_number;        /* packet number of bundles to the client */
    bool shm_open;
    bool opentrack_open;
    bool frames_open;
    bool render_known;
} svb_bridge;

svb_status svb_bridge_init(svb_bridge *b, const svb_config *cfg, volatile sig_atomic_t *stop_flag);
svb_status svb_bridge_run(svb_bridge *b);
void svb_bridge_destroy(svb_bridge *b);

/* Send a control command to a running bridge and print its answer. */
svb_status svb_bridge_send_command(uint16_t control_port, const char *cmd);

#endif /* SVB_BRIDGE_H */
