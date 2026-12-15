#ifndef SVB_CLOCK_H
#define SVB_CLOCK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Monotonic time in microseconds, arbitrary origin. */
int64_t svb_clock_now_us(void);

/* Sleep for at least the given number of milliseconds. */
void svb_clock_sleep_ms(unsigned ms);

#ifdef __cplusplus
}
#endif

#endif /* SVB_CLOCK_H */
