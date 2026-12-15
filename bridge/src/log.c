#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static svb_log_level g_level = SVB_LOG_INFO;
static FILE *g_file = NULL;

static const char *const k_names[] = {"debug", "info", "warn", "error", "off"};

bool svb_log_open(svb_log_level level, const char *file_path)
{
    g_level = level;
    if (file_path && file_path[0] != '\0') {
        g_file = fopen(file_path, "a");
        if (!g_file) {
            return false;
        }
    }
    return true;
}

void svb_log_close(void)
{
    if (g_file) {
        fclose(g_file);
        g_file = NULL;
    }
}

void svb_log_set_level(svb_log_level level)
{
    g_level = level;
}

bool svb_log_level_from_str(const char *s, svb_log_level *out)
{
    for (int i = 0; i <= (int)SVB_LOG_OFF; i++) {
        if (strcmp(s, k_names[i]) == 0) {
            *out = (svb_log_level)i;
            return true;
        }
    }
    return false;
}

static void write_line(FILE *f, const char *stamp, svb_log_level level, const char *msg)
{
    fprintf(f, "%s [%-5s] %s\n", stamp, k_names[level], msg);
    fflush(f);
}

void svb_log(svb_log_level level, const char *fmt, ...)
{
    if (level < g_level || level >= SVB_LOG_OFF) {
        return;
    }
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    // NOLINTNEXTLINE(clang-analyzer-valist.Uninitialized): false positive, va_start is above
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    char stamp[32];
    const time_t now = time(NULL);
    struct tm tm_now;
#ifdef _WIN32
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &tm_now);

    write_line(stderr, stamp, level, msg);
    if (g_file) {
        write_line(g_file, stamp, level, msg);
    }
}
