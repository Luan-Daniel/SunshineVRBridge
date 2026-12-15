#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "svb/clock.h"

#ifdef _WIN32
#include <windows.h>

int64_t svb_clock_now_us(void)
{
    static LARGE_INTEGER freq; /* constant after boot; benign race */
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const int64_t secs = now.QuadPart / freq.QuadPart;
    const int64_t rem = now.QuadPart % freq.QuadPart;
    return secs * 1000000 + rem * 1000000 / freq.QuadPart;
}

void svb_clock_sleep_ms(unsigned ms)
{
    Sleep(ms);
}

#else
#include <time.h>

int64_t svb_clock_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

void svb_clock_sleep_ms(unsigned ms)
{
    struct timespec ts = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
    while (nanosleep(&ts, &ts) != 0) {
    }
}
#endif
