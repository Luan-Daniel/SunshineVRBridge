#ifndef SVB_LOG_H
#define SVB_LOG_H

#include <stdbool.h>

typedef enum svb_log_level {
    SVB_LOG_DEBUG = 0,
    SVB_LOG_INFO,
    SVB_LOG_WARN,
    SVB_LOG_ERROR,
    SVB_LOG_OFF,
} svb_log_level;

#if defined(__GNUC__) || defined(__clang__)
#define SVB_PRINTF(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define SVB_PRINTF(fmt_idx, arg_idx)
#endif

/* Logs go to stderr and, if a path is given, to that file (appended). */
bool svb_log_open(svb_log_level level, const char *file_path);
void svb_log_close(void);
void svb_log_set_level(svb_log_level level);
bool svb_log_level_from_str(const char *s, svb_log_level *out);

void svb_log(svb_log_level level, const char *fmt, ...) SVB_PRINTF(2, 3);

#define SVB_DEBUG(...) svb_log(SVB_LOG_DEBUG, __VA_ARGS__)
#define SVB_INFO(...) svb_log(SVB_LOG_INFO, __VA_ARGS__)
#define SVB_WARN(...) svb_log(SVB_LOG_WARN, __VA_ARGS__)
#define SVB_ERROR(...) svb_log(SVB_LOG_ERROR, __VA_ARGS__)

#endif /* SVB_LOG_H */
