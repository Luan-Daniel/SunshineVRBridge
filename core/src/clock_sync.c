#include "svb/clock_sync.h"

#include <string.h>

void svb_clock_sync_init(svb_clock_sync *cs, int64_t window_us, int64_t max_rtt_us)
{
    memset(cs, 0, sizeof *cs);
    cs->window_us = window_us;
    cs->max_rtt_us = max_rtt_us;
}

void svb_clock_sync_reset(svb_clock_sync *cs)
{
    svb_clock_sync_init(cs, cs->window_us, cs->max_rtt_us);
}

bool svb_clock_sync_add(svb_clock_sync *cs, int64_t ping_sent_us, int64_t pong_recv_us,
                        int64_t client_time_us)
{
    const int64_t rtt = pong_recv_us - ping_sent_us;
    if (rtt < 0 || rtt > cs->max_rtt_us) {
        return false;
    }
    svb_clock_sample *s = &cs->samples[cs->next];
    s->rtt_us = rtt;
    s->offset_us = client_time_us - (ping_sent_us + rtt / 2);
    s->at_us = pong_recv_us;
    cs->next = (cs->next + 1) % SVB_CLOCK_SYNC_SAMPLES;
    if (cs->count < SVB_CLOCK_SYNC_SAMPLES) {
        cs->count++;
    }
    return true;
}

bool svb_clock_sync_estimate(const svb_clock_sync *cs, int64_t now_us, svb_clock_sample *out)
{
    const svb_clock_sample *best = NULL;
    const svb_clock_sample *newest = NULL;
    for (int i = 0; i < cs->count; i++) {
        const svb_clock_sample *s = &cs->samples[i];
        if (!newest || s->at_us > newest->at_us) {
            newest = s;
        }
        if (now_us - s->at_us > cs->window_us) {
            continue;
        }
        if (!best || s->rtt_us < best->rtt_us) {
            best = s;
        }
    }
    /* Window expired (no recent pong): fall back to the newest sample. */
    if (!best) {
        best = newest;
    }
    if (!best) {
        return false;
    }
    *out = *best;
    return true;
}

bool svb_clock_sync_to_bridge(const svb_clock_sync *cs, int64_t now_us, int64_t client_us,
                              int64_t *bridge_us)
{
    svb_clock_sample s;
    if (!svb_clock_sync_estimate(cs, now_us, &s)) {
        return false;
    }
    *bridge_us = client_us - s.offset_us;
    return true;
}
