#include "svb/running_stats.h"

#include <math.h>
#include <string.h>

void svb_stats_reset(svb_running_stats *s)
{
    memset(s, 0, sizeof *s);
}

void svb_stats_add(svb_running_stats *s, double x)
{
    s->n++;
    if (s->n == 1) {
        s->min = s->max = x;
    } else {
        s->min = x < s->min ? x : s->min;
        s->max = x > s->max ? x : s->max;
    }
    const double d = x - s->mean;
    s->mean += d / (double)s->n;
    s->m2 += d * (x - s->mean);
}

double svb_stats_stddev(const svb_running_stats *s)
{
    return s->n > 1 ? sqrt(s->m2 / (double)(s->n - 1)) : 0.0;
}
