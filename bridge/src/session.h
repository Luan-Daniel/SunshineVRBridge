/*
 * session.h - SlimeVR-protocol server state: clients, handshakes, keepalive,
 * ping/pong and the choice of the active pose source.
 *
 * Has no sockets of its own: datagrams come in through svb_session_on_datagram
 * and replies go out through the send callback, so it runs the same in the
 * bridge and in the tests.
 */
#ifndef SVB_SESSION_H
#define SVB_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "net.h"
#include "svb/clock_sync.h"
#include "svb/pose_protocol.h"
#include "svb/running_stats.h"

enum {
    SVB_MAX_CLIENTS = 8,
    SVB_KEEPALIVE_INTERVAL_US = 500000, /* heartbeat + ping, as SlimeVR-Server */
};

typedef struct svb_pose_sample {
    uint64_t pose_id;       /* header number of the datagram */
    svb_quat q_device;      /* raw rotation from the client */
    int64_t recv_time_us;   /* bridge clock */
    bool has_timestamp;     /* POSE_TIMESTAMP extension present */
    int64_t sensor_time_us; /* client clock */
    int64_t send_time_us;   /* client clock */
    /* Best guess of when the sample was taken, in bridge time: the sensor
     * time converted with the clock sync, or recv_time_us without it. */
    int64_t sample_time_us;
    bool synced; /* sample_time_us comes from the clock sync */
    int client_index;
} svb_pose_sample;

typedef struct svb_session_callbacks {
    void *ctx;
    void (*send)(void *ctx, const svb_addr *to, const uint8_t *buf, size_t len);
    void (*pose)(void *ctx, const svb_pose_sample *sample);
    void (*recenter)(void *ctx, int client_index);
    void (*source_changed)(void *ctx, int client_index); /* -1: none */
    /* DISPLAY_INFO from the active client. */
    void (*display)(void *ctx, int client_index, const svb_display_info *di);
} svb_session_callbacks;

typedef struct svb_client {
    bool used;
    svb_addr addr;
    char name[SVB_ADDR_STR_MAX];
    svb_handshake hs;
    bool extended; /* moonlightVRmod: speaks the extensions */
    uint64_t
        handshake_seq; /* session-wide count at its last handshake: new connection if it changes */
    uint64_t last_packet_number;
    int64_t last_rx_us;
    int64_t last_pose_us;
    int64_t next_keepalive_us;
    int32_t ping_id;
    int64_t ping_sent_us;
    int64_t rtt_us; /* last round trip, -1 if unknown */
    svb_clock_sync clock;
    uint64_t poses;
    uint64_t out_of_order;

    /* Per stats interval, reset by svb_session_take_stats. */
    uint64_t iv_datagrams;
    uint64_t iv_first_number; /* first packet number seen in the interval */
    uint64_t iv_poses;
    svb_running_stats iv_latency_us; /* bridge receive - sample time (synced only) */
    svb_running_stats iv_rtt_us;
} svb_client;

typedef struct svb_client_report {
    char name[SVB_ADDR_STR_MAX];
    double poses_per_s;
    double loss_pct; /* datagrams missing from the packet number sequence */
    bool has_latency;
    double latency_ms; /* sensor sample to bridge, mean */
    double jitter_ms;  /* its standard deviation */
    double rtt_ms;     /* mean round trip, -1 if unknown */
    bool synced;
    double clock_offset_ms;
} svb_client_report;

typedef struct svb_session_stats {
    uint64_t datagrams;
    uint64_t malformed;
    uint64_t unknown_sender;
    uint64_t out_of_order;
    uint64_t poses;
    uint64_t poses_ignored; /* from a non-active source */
} svb_session_stats;

typedef struct svb_session {
    svb_session_callbacks cb;
    int source_timeout_us;
    int client_forget_us;
    uint8_t sensor_id;
    uint32_t ping_seed;
    int active; /* client index, -1 if none */
    uint64_t handshakes;
    svb_client clients[SVB_MAX_CLIENTS];
    svb_session_stats stats;
} svb_session;

void svb_session_init(svb_session *s, const svb_session_callbacks *cb, int source_timeout_ms,
                      int client_forget_ms, uint8_t sensor_id);

void svb_session_on_datagram(svb_session *s, const svb_addr *from, const uint8_t *buf, size_t len,
                             int64_t now_us);

/* Keepalive, timeouts and source switching. Call at least every 100 ms. */
void svb_session_tick(svb_session *s, int64_t now_us);

/* Interval statistics of one client, then reset them. */
bool svb_session_take_stats(svb_session *s, int index, double interval_s, int64_t now_us,
                            svb_client_report *out);

#endif /* SVB_SESSION_H */
