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
    bool shm_open;
    svb_opentrack_out opentrack;
    bool opentrack_open;
    svb_quat last_head;
    uint64_t last_pose_id;
    volatile sig_atomic_t *stop_flag;
    int64_t next_stats_us;
} svb_bridge;

svb_status svb_bridge_init(svb_bridge *b, const svb_config *cfg, volatile sig_atomic_t *stop_flag);
svb_status svb_bridge_run(svb_bridge *b);
void svb_bridge_destroy(svb_bridge *b);

/* Send a control command to a running bridge and print its answer. */
svb_status svb_bridge_send_command(uint16_t control_port, const char *cmd);

#endif /* SVB_BRIDGE_H */
