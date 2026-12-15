#ifndef SVB_POSEMARK_WINDOW_H
#define SVB_POSEMARK_WINDOW_H

#include <stdbool.h>

#include "svb/status.h"

typedef struct svb_window_options {
    int monitor; /* index in EnumDisplayMonitors order */
    int cell_px;
    bool busy_background; /* moving pattern, to load the video encoder */
} svb_window_options;

/* Runs until Esc is pressed. SVB_ERR_UNSUPPORTED outside Windows. */
#ifdef _WIN32
svb_status svb_posemark_window_run(const svb_window_options *opt);
#else
static inline svb_status svb_posemark_window_run(const svb_window_options *opt)
{
    (void)opt;
    return SVB_ERR_UNSUPPORTED;
}
#endif

#endif /* SVB_POSEMARK_WINDOW_H */
