#include "svb/render_fov.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

#define DEG_TO_RAD 0.017453292519943295f

void svb_fov_config_defaults(svb_fov_config *c)
{
    c->mode = SVB_FOV_SYMMETRIC;
    c->outer_deg = 50.0f;
    c->inner_deg = 45.0f;
    c->up_deg = 50.0f;
    c->down_deg = 50.0f;
    c->overscan = 1.0f;
}

static bool equal_nocase(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
    }
    return *a == *b;
}

bool svb_fov_mode_parse(const char *text, svb_fov_mode *out)
{
    if (equal_nocase(text, "symmetric")) {
        *out = SVB_FOV_SYMMETRIC;
    } else if (equal_nocase(text, "asymmetric")) {
        *out = SVB_FOV_ASYMMETRIC;
    } else if (equal_nocase(text, "custom")) {
        *out = SVB_FOV_CUSTOM;
    } else {
        return false;
    }
    return true;
}

const char *svb_fov_mode_str(svb_fov_mode m)
{
    switch (m) {
    case SVB_FOV_SYMMETRIC:
        return "symmetric";
    case SVB_FOV_ASYMMETRIC:
        return "asymmetric";
    case SVB_FOV_CUSTOM:
        return "custom";
    }
    return "?";
}

static bool tan_ok(float t)
{
    return isfinite(t) && t >= 0.1f && t <= 10.0f;
}

bool svb_fov_valid(const svb_fov *f)
{
    return tan_ok(f->tan_outer) && tan_ok(f->tan_inner) && tan_ok(f->tan_up) && tan_ok(f->tan_down);
}

static float tan_deg(float deg)
{
    return tanf(deg * DEG_TO_RAD);
}

bool svb_fov_compute(const svb_fov_config *c, const svb_fov *lens, svb_fov *out)
{
    svb_fov f;
    switch (c->mode) {
    case SVB_FOV_CUSTOM:
        f = (svb_fov){tan_deg(c->outer_deg), tan_deg(c->inner_deg), tan_deg(c->up_deg),
                      tan_deg(c->down_deg)};
        break;
    case SVB_FOV_ASYMMETRIC:
        if (!lens) {
            return false;
        }
        f = *lens;
        break;
    case SVB_FOV_SYMMETRIC:
    default: {
        if (!lens) {
            return false;
        }
        const float h = fmaxf(lens->tan_outer, lens->tan_inner);
        const float v = fmaxf(lens->tan_up, lens->tan_down);
        f = (svb_fov){h, h, v, v};
        break;
    }
    }
    const float k = isfinite(c->overscan) && c->overscan >= 1.0f ? c->overscan : 1.0f;
    f.tan_outer *= k;
    f.tan_inner *= k;
    f.tan_up *= k;
    f.tan_down *= k;
    if (!svb_fov_valid(&f)) {
        return false;
    }
    *out = f;
    return true;
}

void svb_fov_projection_raw(const svb_fov *f, int eye, float *left, float *right, float *top,
                            float *bottom)
{
    if (eye == 0) {
        *left = -f->tan_outer;
        *right = f->tan_inner;
    } else {
        *left = -f->tan_inner;
        *right = f->tan_outer;
    }
    *top = -f->tan_up; /* OpenVR: top is negative */
    *bottom = f->tan_down;
}

svb_fov svb_fov_symmetric_deg(float h_deg, float v_deg)
{
    const float h = tan_deg(h_deg * 0.5f);
    const float v = tan_deg(v_deg * 0.5f);
    return (svb_fov){h, h, v, v};
}
