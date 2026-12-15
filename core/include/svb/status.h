#ifndef SVB_STATUS_H
#define SVB_STATUS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum svb_status {
    SVB_OK = 0,
    SVB_ERR_INVALID_ARG,
    SVB_ERR_PROTOCOL,
    SVB_ERR_NOSPACE,
    SVB_ERR_NOMEM,
    SVB_ERR_IO,
    SVB_ERR_CHECKSUM,
    SVB_ERR_CONFIG,
    SVB_ERR_UNSUPPORTED,
    SVB_ERR_WOULD_BLOCK,
} svb_status;

const char *svb_status_str(svb_status s);

#ifdef __cplusplus
}
#endif

#endif /* SVB_STATUS_H */
