/*
 * running_stats.h - count, mean, standard deviation, min and max of a
 * stream of values (Welford's algorithm), with no storage per sample.
 */
#ifndef SVB_RUNNING_STATS_H
#define SVB_RUNNING_STATS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct svb_running_stats {
    uint64_t n;
    double mean;
    double m2;
    double min;
    double max;
} svb_running_stats;

void svb_stats_reset(svb_running_stats *s);
void svb_stats_add(svb_running_stats *s, double x);
double svb_stats_stddev(const svb_running_stats *s);

#ifdef __cplusplus
}
#endif

#endif /* SVB_RUNNING_STATS_H */
