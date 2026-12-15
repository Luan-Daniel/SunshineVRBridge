/*
 * clock_sync.h - estimates the offset between a client clock and the bridge
 * clock from ping/pong round trips (the pong carries the client time).
 *
 * Each round trip gives offset = client_time - (ping_sent + rtt / 2), which
 * is off by at most rtt / 2. The estimate uses the sample with the smallest
 * RTT among the recent ones, since queueing delay only ever adds to the RTT.
 */
#ifndef SVB_CLOCK_SYNC_H
#define SVB_CLOCK_SYNC_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SVB_CLOCK_SYNC_SAMPLES = 32 };

typedef struct svb_clock_sample {
    int64_t offset_us;
    int64_t rtt_us;
    int64_t at_us; /* bridge time of the pong */
} svb_clock_sample;

typedef struct svb_clock_sync {
    svb_clock_sample samples[SVB_CLOCK_SYNC_SAMPLES];
    int count; /* valid samples, up to SVB_CLOCK_SYNC_SAMPLES */
    int next;  /* ring position of the next sample */
    int64_t window_us;
    int64_t max_rtt_us; /* samples slower than this are discarded */
} svb_clock_sync;

void svb_clock_sync_init(svb_clock_sync *cs, int64_t window_us, int64_t max_rtt_us);
void svb_clock_sync_reset(svb_clock_sync *cs);

/* Record one round trip. Returns false if the sample was rejected. */
bool svb_clock_sync_add(svb_clock_sync *cs, int64_t ping_sent_us, int64_t pong_recv_us,
                        int64_t client_time_us);

/* Best current estimate: the minimum-RTT sample of the window ending at now_us. */
bool svb_clock_sync_estimate(const svb_clock_sync *cs, int64_t now_us, svb_clock_sample *out);

/* Convert a client timestamp to bridge time. False if there is no estimate. */
bool svb_clock_sync_to_bridge(const svb_clock_sync *cs, int64_t now_us, int64_t client_us,
                              int64_t *bridge_us);

#ifdef __cplusplus
}
#endif

#endif /* SVB_CLOCK_SYNC_H */
