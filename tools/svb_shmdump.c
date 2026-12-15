/*
 * svb_shmdump - prints what the driver would read from the bridge's shared
 * memory: newest pose, its age, angular speed and the bridge heartbeat.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "svb/clock.h"
#include "svb/shared_pose.h"

int main(int argc, char **argv)
{
    double seconds = 5.0;
    if (argc == 3 && strcmp(argv[1], "--seconds") == 0) {
        seconds = strtod(argv[2], NULL);
    } else if (argc != 1) {
        fprintf(stderr, "Usage: svb_shmdump [--seconds S]\n");
        return EXIT_FAILURE;
    }
    svb_shm shm;
    if (svb_shm_open(&shm, SVB_SHM_NAME) != SVB_OK) {
        fprintf(stderr, "shared memory %s not found: is the bridge running?\n", SVB_SHM_NAME);
        return EXIT_FAILURE;
    }
    const int64_t end = svb_clock_now_us() + (int64_t)(seconds * 1e6);
    while (svb_clock_now_us() < end) {
        const int64_t now = svb_clock_now_us();
        if (!svb_shared_valid(shm.block)) {
            printf("block not valid (bridge stopped?)\n");
        } else {
            bool active = false;
            const int64_t heartbeat = svb_shared_heartbeat(shm.block, &active);
            svb_pose_state p;
            if (svb_shared_read_latest(shm.block, &p)) {
                const svb_euler e = svb_quat_to_euler_yxz(p.q);
                printf("pose %" PRIu64 " age %.1f ms%s yaw %6.1f pitch %6.1f roll %6.1f "
                       "speed %.0f deg/s, heartbeat %.0f ms ago, source %s\n",
                       p.pose_id, (double)(now - p.sample_time_us) / 1000.0,
                       (p.flags & SVB_POSE_SYNCED) ? " (synced)" : "", e.yaw, e.pitch, e.roll,
                       (double)svb_vec3_length(p.omega) * 57.29577951308232,
                       (double)(now - heartbeat) / 1000.0, active ? "active" : "none");
            } else {
                printf("no pose yet\n");
            }
            svb_display_state d;
            if (svb_shared_read_display(shm.block, &d)) {
                printf("  display %ux%u @ %.1f Hz, ipd %.1f mm, tan l%.2f r%.2f u%.2f d%.2f\n",
                       (unsigned)d.width, (unsigned)d.height, (double)d.refresh_hz,
                       (double)d.ipd_m * 1000.0, (double)d.fov_tan[0], (double)d.fov_tan[1],
                       (double)d.fov_tan[2], (double)d.fov_tan[3]);
            }
        }
        svb_clock_sleep_ms(500);
    }
    svb_shm_close(&shm);
    return EXIT_SUCCESS;
}
