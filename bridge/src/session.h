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
#include "svb/pose_protocol.h"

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
    int client_index;
} svb_pose_sample;

typedef struct svb_session_callbacks {
    void *ctx;
    void (*send)(void *ctx, const svb_addr *to, const uint8_t *buf, size_t len);
    void (*pose)(void *ctx, const svb_pose_sample *sample);
    void (*recenter)(void *ctx, int client_index);
    void (*source_changed)(void *ctx, int client_index); /* -1: none */
} svb_session_callbacks;

typedef struct svb_client {
    bool used;
    svb_addr addr;
    char name[SVB_ADDR_STR_MAX];
    svb_handshake hs;
    bool extended; /* moonshineVRmod: speaks the extensions */
    uint64_t last_packet_number;
    int64_t last_rx_us;
    int64_t last_pose_us;
    int64_t next_keepalive_us;
    int32_t ping_id;
    int64_t ping_sent_us;
    int64_t rtt_us;          /* last round trip, -1 if unknown */
    int64_t clock_offset_us; /* client clock - bridge clock */
    bool has_clock_offset;
    uint64_t poses;
    uint64_t out_of_order;
} svb_client;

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
    svb_client clients[SVB_MAX_CLIENTS];
    svb_session_stats stats;
} svb_session;

void svb_session_init(svb_session *s, const svb_session_callbacks *cb, int source_timeout_ms,
                      int client_forget_ms, uint8_t sensor_id);

void svb_session_on_datagram(svb_session *s, const svb_addr *from, const uint8_t *buf, size_t len,
                             int64_t now_us);

/* Keepalive, timeouts and source switching. Call at least every 100 ms. */
void svb_session_tick(svb_session *s, int64_t now_us);

#endif /* SVB_SESSION_H */
