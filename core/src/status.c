#include "svb/status.h"

const char *svb_status_str(svb_status s)
{
    switch (s) {
    case SVB_OK:
        return "ok";
    case SVB_ERR_INVALID_ARG:
        return "invalid argument";
    case SVB_ERR_PROTOCOL:
        return "malformed packet";
    case SVB_ERR_NOSPACE:
        return "buffer too small";
    case SVB_ERR_NOMEM:
        return "out of memory";
    case SVB_ERR_IO:
        return "I/O error";
    case SVB_ERR_CHECKSUM:
        return "checksum mismatch";
    case SVB_ERR_CONFIG:
        return "invalid configuration";
    case SVB_ERR_UNSUPPORTED:
        return "not supported on this platform";
    case SVB_ERR_WOULD_BLOCK:
        return "no data available";
    }
    return "unknown error";
}
