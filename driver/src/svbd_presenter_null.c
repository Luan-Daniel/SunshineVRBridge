/*
 * svbd_presenter_null.c - no direct mode (Linux for now).
 *
 * The driver then runs in extended mode: SteamVR's compositor opens its own
 * window on the virtual monitor. Poses still flow; only the pose mark (and so
 * client reprojection by pose ID) is missing. A Vulkan presenter is the
 * planned replacement, see docs/linux.md.
 */
#include "svbd.h"

svbd_presenter *svbd_presenter_create(const svbd_settings *s, svb_status *status)
{
    (void)s;
    *status = SVB_ERR_UNSUPPORTED;
    return NULL;
}

void svbd_presenter_destroy(svbd_presenter *p)
{
    (void)p;
}

svb_status svbd_presenter_create_swap_set(svbd_presenter *p, uint32_t pid, uint32_t width,
                                          uint32_t height, uint32_t format, uint32_t samples,
                                          uint64_t handles_out[3], uint32_t *flags_out)
{
    (void)p;
    (void)pid;
    (void)width;
    (void)height;
    (void)format;
    (void)samples;
    handles_out[0] = handles_out[1] = handles_out[2] = 0;
    *flags_out = 0;
    return SVB_ERR_UNSUPPORTED;
}

void svbd_presenter_destroy_swap_set(svbd_presenter *p, uint64_t any_handle)
{
    (void)p;
    (void)any_handle;
}

void svbd_presenter_destroy_all(svbd_presenter *p, uint32_t pid)
{
    (void)p;
    (void)pid;
}

void svbd_presenter_next_index(svbd_presenter *p, const uint64_t handles[2], uint32_t indices[2])
{
    (void)p;
    (void)handles;
    indices[0] = indices[1] = 0;
}

void svbd_presenter_submit_layer(svbd_presenter *p, const uint64_t textures[2],
                                 const svbd_texture_bounds bounds[2], const svb_quat rendered[2])
{
    (void)p;
    (void)textures;
    (void)bounds;
    (void)rendered;
}

void svbd_presenter_present(svbd_presenter *p, uint64_t sync_texture, uint64_t pose_id)
{
    (void)p;
    (void)sync_texture;
    (void)pose_id;
}

bool svbd_presenter_post_present(svbd_presenter *p)
{
    (void)p;
    return false;
}

uint64_t svbd_presenter_adapter_luid(const svbd_presenter *p)
{
    (void)p;
    return 0;
}

svb_quat svbd_presenter_frame_rotation(const svbd_presenter *p)
{
    (void)p;
    return (svb_quat){1.0f, 0.0f, 0.0f, 0.0f};
}

void svbd_presenter_stats(svbd_presenter *p, char *buf, size_t cap)
{
    (void)p;
    if (cap > 0) {
        buf[0] = '\0';
    }
}

void svbd_presenter_window_size(const svbd_presenter *p, uint32_t *width, uint32_t *height)
{
    (void)p;
    *width = 0;
    *height = 0;
}
