/*
 * render_fov.h - the field of view SteamVR renders for each eye.
 *
 * The phone reports the lens field of view (DISPLAY_INFO). What the driver
 * renders can follow it exactly (asymmetric), take the wider side of each
 * axis (symmetric, the 0.1 behaviour), or use the user's own angles
 * (custom). An overscan factor renders a margin past the lens edge, which
 * the phone's reprojection can use when the head turns.
 *
 * Every FOV is given for the LEFT eye as positive tangents of the half
 * angles; the right eye mirrors outer and inner.
 */
#ifndef SVB_RENDER_FOV_H
#define SVB_RENDER_FOV_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum svb_fov_mode {
    SVB_FOV_SYMMETRIC,  /* phone's lens FOV, wider side of each axis */
    SVB_FOV_ASYMMETRIC, /* phone's lens FOV as it is */
    SVB_FOV_CUSTOM      /* the angles in svb_fov_config */
} svb_fov_mode;

typedef struct svb_fov {
    float tan_outer; /* left eye: towards the left (temple) */
    float tan_inner; /* left eye: towards the nose */
    float tan_up;
    float tan_down;
} svb_fov;

typedef struct svb_fov_config {
    svb_fov_mode mode;
    /* Custom mode: half angles in degrees from the eye's centre, left eye. */
    float outer_deg;
    float inner_deg;
    float up_deg;
    float down_deg;
    /* Multiplies every tangent; 1 = exactly the lens. 1.0 .. 2.0. */
    float overscan;
} svb_fov_config;

enum {
    SVB_FOV_MIN_DEG = 10, /* per half angle */
    SVB_FOV_MAX_DEG = 80,
};

void svb_fov_config_defaults(svb_fov_config *c);
bool svb_fov_mode_parse(const char *text, svb_fov_mode *out);
const char *svb_fov_mode_str(svb_fov_mode m);

/* Same limits as DISPLAY_INFO: every tangent finite and in 0.1 .. 10. */
bool svb_fov_valid(const svb_fov *f);

/* The FOV to render. lens is the phone's (NULL if it has not sent one).
 * False when the mode needs the phone's FOV and there is none, or the
 * result is out of range. */
bool svb_fov_compute(const svb_fov_config *c, const svb_fov *lens, svb_fov *out);

/* OpenVR GetProjectionRaw values for eye 0 (left) or 1 (right):
 * left/top negative, right/bottom positive. */
void svb_fov_projection_raw(const svb_fov *f, int eye, float *left, float *right, float *top,
                            float *bottom);

/* Symmetric FOV from full angles in degrees (older driver settings). */
svb_fov svb_fov_symmetric_deg(float h_deg, float v_deg);

#ifdef __cplusplus
}
#endif

#endif /* SVB_RENDER_FOV_H */
