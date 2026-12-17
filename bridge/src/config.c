#include "config.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ini.h"
#include "svb/display_target.h"
#include "svb/pose_protocol.h"

void svb_config_defaults(svb_config *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    snprintf(cfg->bind_address, sizeof cfg->bind_address, "0.0.0.0");
    cfg->listen_port = SVB_PORT_BRIDGE;
    cfg->control_port = 6971;
    cfg->source_timeout_ms = 1000;
    cfg->client_forget_ms = 10000;
    cfg->sensor_id = 0;
    cfg->world = SVB_WORLD_ENU_Z_UP;
    cfg->mount = SVB_MOUNT_LANDSCAPE_LEFT;
    svb_pose_tracker_config_defaults(&cfg->tracker);
    cfg->prediction_horizon_ms = 0;
    cfg->shm_enabled = true;
    snprintf(cfg->display_target, sizeof cfg->display_target, "auto");
    cfg->display_extend = true;
    svb_fov_config_defaults(&cfg->fov);
    cfg->mark_strip = false;
    cfg->opentrack_enabled = true;
    snprintf(cfg->opentrack_host, sizeof cfg->opentrack_host, "127.0.0.1");
    cfg->opentrack_port = 4242;
    cfg->log_level = SVB_LOG_INFO;
    cfg->stats_interval_s = 10;
}

typedef struct load_ctx {
    svb_config *cfg;
    char *err;
    int err_cap;
} load_ctx;

static bool parse_bool(const char *v, bool *out)
{
    if (strcmp(v, "true") == 0 || strcmp(v, "1") == 0 || strcmp(v, "yes") == 0 ||
        strcmp(v, "on") == 0) {
        *out = true;
    } else if (strcmp(v, "false") == 0 || strcmp(v, "0") == 0 || strcmp(v, "no") == 0 ||
               strcmp(v, "off") == 0) {
        *out = false;
    } else {
        return false;
    }
    return true;
}

static bool parse_int(const char *v, long lo, long hi, long *out)
{
    char *end = NULL;
    errno = 0;
    const long n = strtol(v, &end, 10);
    if (errno != 0 || end == v || *end != '\0' || n < lo || n > hi) {
        return false;
    }
    *out = n;
    return true;
}

static bool parse_float(const char *v, double lo, double hi, float *out)
{
    char *end = NULL;
    errno = 0;
    const double d = strtod(v, &end);
    if (errno != 0 || end == v || *end != '\0' || !(d >= lo && d <= hi)) {
        return false;
    }
    *out = (float)d;
    return true;
}

static bool copy_str(char *dst, size_t cap, const char *v)
{
    const size_t n = strlen(v);
    if (n >= cap) {
        return false;
    }
    memcpy(dst, v, n + 1);
    return true;
}

#define KEY(sec, nm) (strcmp(section, sec) == 0 && strcmp(name, nm) == 0)

static bool apply(svb_config *c, const char *section, const char *name, const char *v)
{
    long n = 0;
    if (KEY("network", "bind_address")) {
        return copy_str(c->bind_address, sizeof c->bind_address, v);
    }
    if (KEY("network", "listen_port")) {
        if (!parse_int(v, 1, 65535, &n)) {
            return false;
        }
        c->listen_port = (uint16_t)n;
        return true;
    }
    if (KEY("network", "control_port")) {
        if (!parse_int(v, 0, 65535, &n)) {
            return false;
        }
        c->control_port = (uint16_t)n;
        return true;
    }
    if (KEY("source", "timeout_ms")) {
        if (!parse_int(v, 50, 60000, &n)) {
            return false;
        }
        c->source_timeout_ms = (int)n;
        return true;
    }
    if (KEY("source", "forget_ms")) {
        if (!parse_int(v, 1000, 600000, &n)) {
            return false;
        }
        c->client_forget_ms = (int)n;
        return true;
    }
    if (KEY("source", "sensor_id")) {
        if (!parse_int(v, 0, 255, &n)) {
            return false;
        }
        c->sensor_id = (int)n;
        return true;
    }
    if (KEY("orientation", "world")) {
        return svb_world_frame_from_str(v, &c->world);
    }
    if (KEY("orientation", "mount")) {
        return svb_mount_from_str(v, &c->mount);
    }
    if (KEY("filter", "enabled")) {
        return parse_bool(v, &c->tracker.filter_enabled);
    }
    if (KEY("filter", "min_cutoff_hz")) {
        return parse_float(v, 0.01, 100.0, &c->tracker.min_cutoff_hz);
    }
    if (KEY("filter", "beta")) {
        return parse_float(v, 0.0, 100.0, &c->tracker.beta);
    }
    if (KEY("filter", "velocity_cutoff_hz")) {
        return parse_float(v, 0.1, 500.0, &c->tracker.velocity_cutoff_hz);
    }
    if (KEY("prediction", "horizon_ms")) {
        if (!parse_int(v, 0, 200, &n)) {
            return false;
        }
        c->prediction_horizon_ms = (int)n;
        return true;
    }
    if (KEY("prediction", "max_ms")) {
        if (!parse_int(v, 0, 200, &n)) {
            return false;
        }
        c->tracker.max_predict_us = n * 1000;
        return true;
    }
    if (KEY("shared_memory", "enabled")) {
        return parse_bool(v, &c->shm_enabled);
    }
    if (KEY("display", "target")) {
        svb_display_target t;
        if (!svb_display_target_parse(v, &t)) {
            return false;
        }
        return copy_str(c->display_target, sizeof c->display_target, v[0] ? v : "auto");
    }
    if (KEY("display", "extend")) {
        return parse_bool(v, &c->display_extend);
    }
    if (KEY("render", "fov")) {
        return svb_fov_mode_parse(v, &c->fov.mode);
    }
    if (KEY("render", "fov_outer_deg")) {
        return parse_float(v, SVB_FOV_MIN_DEG, SVB_FOV_MAX_DEG, &c->fov.outer_deg);
    }
    if (KEY("render", "fov_inner_deg")) {
        return parse_float(v, SVB_FOV_MIN_DEG, SVB_FOV_MAX_DEG, &c->fov.inner_deg);
    }
    if (KEY("render", "fov_up_deg")) {
        return parse_float(v, SVB_FOV_MIN_DEG, SVB_FOV_MAX_DEG, &c->fov.up_deg);
    }
    if (KEY("render", "fov_down_deg")) {
        return parse_float(v, SVB_FOV_MIN_DEG, SVB_FOV_MAX_DEG, &c->fov.down_deg);
    }
    if (KEY("render", "overscan")) {
        return parse_float(v, 1.0, 2.0, &c->fov.overscan);
    }
    if (KEY("render", "mark_strip")) {
        return parse_bool(v, &c->mark_strip);
    }
    if (KEY("opentrack", "enabled")) {
        return parse_bool(v, &c->opentrack_enabled);
    }
    if (KEY("opentrack", "host")) {
        return copy_str(c->opentrack_host, sizeof c->opentrack_host, v);
    }
    if (KEY("opentrack", "port")) {
        if (!parse_int(v, 1, 65535, &n)) {
            return false;
        }
        c->opentrack_port = (uint16_t)n;
        return true;
    }
    if (KEY("opentrack", "invert_yaw")) {
        return parse_bool(v, &c->invert_yaw);
    }
    if (KEY("opentrack", "invert_pitch")) {
        return parse_bool(v, &c->invert_pitch);
    }
    if (KEY("opentrack", "invert_roll")) {
        return parse_bool(v, &c->invert_roll);
    }
    if (KEY("log", "level")) {
        return svb_log_level_from_str(v, &c->log_level);
    }
    if (KEY("log", "file")) {
        return copy_str(c->log_file, sizeof c->log_file, v);
    }
    if (KEY("log", "stats_interval_s")) {
        if (!parse_int(v, 0, 3600, &n)) {
            return false;
        }
        c->stats_interval_s = (int)n;
        return true;
    }
    return false;
}

#undef KEY

/* INI handler: returns nonzero on success. Records the first bad key. */
static int handler(void *user, const char *section, const char *name, const char *value)
{
    load_ctx *ctx = user;
    if (apply(ctx->cfg, section, name, value)) {
        return 1;
    }
    if (ctx->err && ctx->err[0] == '\0') {
        snprintf(ctx->err, (size_t)ctx->err_cap, "invalid key or value: [%s] %s = %s", section,
                 name, value);
    }
    return 0;
}

static svb_status finish_load(int rc, load_ctx *ctx)
{
    if (rc == 0) {
        return SVB_OK;
    }
    if (rc == -1) {
        if (ctx->err) {
            snprintf(ctx->err, (size_t)ctx->err_cap, "cannot open file");
        }
        return SVB_ERR_IO;
    }
    if (ctx->err && ctx->err[0] == '\0') {
        snprintf(ctx->err, (size_t)ctx->err_cap, "syntax error");
    }
    if (ctx->err && rc > 0) {
        char line[32];
        snprintf(line, sizeof line, " (line %d)", rc);
        const size_t len = strlen(ctx->err);
        if (len + strlen(line) < (size_t)ctx->err_cap) {
            memcpy(ctx->err + len, line, strlen(line) + 1);
        }
    }
    return SVB_ERR_CONFIG;
}

svb_status svb_config_load(svb_config *cfg, const char *path, char *err, int err_cap)
{
    if (err && err_cap > 0) {
        err[0] = '\0';
    }
    load_ctx ctx = {cfg, err, err_cap};
    return finish_load(svb_ini_parse_file(path, handler, &ctx), &ctx);
}

svb_status svb_config_load_string(svb_config *cfg, const char *text, char *err, int err_cap)
{
    if (err && err_cap > 0) {
        err[0] = '\0';
    }
    load_ctx ctx = {cfg, err, err_cap};
    return finish_load(svb_ini_parse_string(text, handler, &ctx), &ctx);
}
