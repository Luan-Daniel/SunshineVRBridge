#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
/* after windows.h */
#include <timeapi.h>
#endif

#include "bridge.h"
#include "config.h"
#include "log.h"
#include "net.h"
#include "svb/display_target.h"
#include "svb/version.h"

static volatile sig_atomic_t g_stop = 0;

#ifdef _WIN32
static BOOL WINAPI on_console_event(DWORD type)
{
    (void)type;
    g_stop = 1;
    return TRUE;
}
#else
static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}
#endif

static void install_stop_handlers(void)
{
#ifdef _WIN32
    SetConsoleCtrlHandler(on_console_event, TRUE);
#else
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#endif
}

static void usage(FILE *f)
{
    fprintf(f,
            "sunshineVRbridge %s\n"
            "\n"
            "Usage:\n"
            "  sunshinevrbridge [--config FILE] [--log-level LEVEL]   run the bridge\n"
            "  sunshinevrbridge --recenter [--config FILE]            recenter a running bridge\n"
            "  sunshinevrbridge --stop [--config FILE]                stop a running bridge\n"
            "  sunshinevrbridge --status [--config FILE]              print the bridge status\n"
            "  sunshinevrbridge --print-config                        print the default config\n"
            "  sunshinevrbridge --list-displays [--config FILE]       monitors and the one\n"
            "                                                         [display] target picks\n"
            "  sunshinevrbridge --prepare-display [--config FILE]     switch Windows to Extend\n"
            "                                                         before the stream starts\n"
            "\n"
            "  --port N           UDP port for pose clients (overrides [network] listen_port)\n"
            "  --control-port N   loopback control port (overrides [network] control_port)\n"
            "  sunshinevrbridge --version | --help\n",
            SVB_VERSION_STRING);
}

/* Run by the host's "prep" command, before it starts capturing: if Windows
 * mirrors the screens, switch to Extend now, so the host captures the right
 * monitor from the first frame (the driver would only do it once SteamVR
 * starts, after the capture began). Never fails the stream: exit code 0. */
static int prepare_display(const svb_config *cfg)
{
    svb_monitor_info mons[16];
    bool mirrored = false;
    int n = svb_display_list(mons, 16, &mirrored);
    if (n == 0) {
        printf("no monitor list on this system: nothing to prepare\n");
        return EXIT_SUCCESS;
    }
    svb_display_target t;
    if (!svb_display_target_parse(cfg->display_target, &t)) {
        (void)svb_display_target_parse("auto", &t);
    }
    if (mirrored && t.kind != SVB_DISPLAY_PRIMARY) {
        if (!cfg->display_extend) {
            printf("Windows is duplicating displays and [display] extend is off: leaving it\n");
        } else if (svb_display_extend(4000)) {
            printf("switched Windows from Duplicate to Extend\n");
            n = svb_display_list(mons, 16, &mirrored);
        } else {
            printf("could not switch to Extend (press Win+P and choose Extend)\n");
        }
    }
    const int pick = svb_display_pick(&t, mons, (size_t)n, 0, 0);
    if (pick >= 0) {
        printf("[display] target = %s -> monitor %d (%s %ux%u)\n", cfg->display_target, pick,
               mons[pick].gdi_name, mons[pick].width, mons[pick].height);
    } else {
        printf("[display] target = %s matches no monitor yet\n", cfg->display_target);
    }
    return EXIT_SUCCESS;
}

/* Lists the monitors and which one [display] target picks for a stream of
 * the size the phone last sent (or none). Same code as the driver. */
static int list_displays(const svb_config *cfg)
{
    svb_monitor_info mons[16];
    bool mirrored = false;
    const int n = svb_display_list(mons, 16, &mirrored);
    if (n == 0) {
        printf("no monitor list on this system (Windows only)\n");
        return EXIT_SUCCESS;
    }
    for (int i = 0; i < n; i++) {
        printf("%d  %-14s %5ux%-5u at (%ld,%ld)%s%s  %s\n", i, mons[i].gdi_name, mons[i].width,
               mons[i].height, (long)mons[i].x, (long)mons[i].y, mons[i].primary ? "  main" : "",
               mons[i].is_virtual ? "  virtual" : "", mons[i].friendly);
    }
    if (mirrored) {
        printf("Windows is duplicating displays (Win+P). The driver switches to Extend when\n"
               "[display] extend is on (it is %s).\n",
               cfg->display_extend ? "on" : "off");
    }
    svb_display_target t;
    if (!svb_display_target_parse(cfg->display_target, &t)) {
        printf("[display] target = %s is not valid\n", cfg->display_target);
        return EXIT_FAILURE;
    }
    /* Without a stream size only the kind of monitor counts. */
    const int pick = svb_display_pick(&t, mons, (size_t)n, 0, 0);
    if (pick < 0) {
        printf("[display] target = %s matches no monitor now\n", cfg->display_target);
    } else {
        printf("[display] target = %s -> monitor %d (%s)\n", cfg->display_target, pick,
               mons[pick].gdi_name);
    }
    return EXIT_SUCCESS;
}

static void print_default_config(void)
{
    svb_config c;
    svb_config_defaults(&c);
    printf("; sunshineVRbridge configuration (defaults)\n"
           "[network]\n"
           "bind_address = %s\n"
           "listen_port = %u\n"
           "; loopback port for --recenter/--stop/--status, 0 disables\n"
           "control_port = %u\n"
           "\n"
           "[source]\n"
           "; switch to another client after this much silence\n"
           "timeout_ms = %d\n"
           "; forget a client after this much silence\n"
           "forget_ms = %d\n"
           "sensor_id = %d\n"
           "\n"
           "[orientation]\n"
           "; enu (Android rotation vector, OwoTrack) or y_up\n"
           "world = enu\n"
           "; landscape_left, landscape_right or portrait\n"
           "mount = landscape_left\n"
           "\n"
           "[filter]\n"
           "enabled = false\n"
           "min_cutoff_hz = %.1f\n"
           "beta = %.1f\n"
           "velocity_cutoff_hz = %.0f\n"
           "\n"
           "[prediction]\n"
           "; OpenTrack output only; the driver predicts to its display time\n"
           "horizon_ms = %d\n"
           "max_ms = %d\n"
           "\n"
           "[shared_memory]\n"
           "enabled = true\n"
           "\n"
           "[display]\n"
           "; monitor the driver draws on: auto, virtual, primary, secondary, a number or a name\n"
           "target = auto\n"
           "; switch Windows from Duplicate to Extend when the target monitor is mirrored\n"
           "extend = true\n"
           "\n"
           "[render]\n"
           "; symmetric, asymmetric (the phone's lens FOV) or custom (the angles below)\n"
           "fov = %s\n"
           "fov_outer_deg = %.0f\n"
           "fov_inner_deg = %.0f\n"
           "fov_up_deg = %.0f\n"
           "fov_down_deg = %.0f\n"
           "; render a margin past the lens edge for the phone's reprojection (1.0 - 2.0)\n"
           "overscan = %.2f\n"
           "; keep the top rows of the stream for the pose mark\n"
           "mark_strip = %s\n"
           "\n"
           "[opentrack]\n"
           "enabled = true\n"
           "host = %s\n"
           "port = %u\n"
           "invert_yaw = false\n"
           "invert_pitch = false\n"
           "invert_roll = false\n"
           "\n"
           "[log]\n"
           "; debug, info, warn, error or off\n"
           "level = info\n"
           "file =\n"
           "stats_interval_s = %d\n",
           c.bind_address, (unsigned)c.listen_port, (unsigned)c.control_port, c.source_timeout_ms,
           c.client_forget_ms, c.sensor_id, (double)c.tracker.min_cutoff_hz, (double)c.tracker.beta,
           (double)c.tracker.velocity_cutoff_hz, c.prediction_horizon_ms,
           (int)(c.tracker.max_predict_us / 1000), svb_fov_mode_str(c.fov.mode),
           (double)c.fov.outer_deg, (double)c.fov.inner_deg, (double)c.fov.up_deg,
           (double)c.fov.down_deg, (double)c.fov.overscan, c.mark_strip ? "true" : "false",
           c.opentrack_host, (unsigned)c.opentrack_port, c.stats_interval_s);
}

typedef enum mode { MODE_RUN, MODE_COMMAND } mode;

int main(int argc, char **argv)
{
    const char *config_path = NULL;
    const char *log_level = NULL;
    const char *command = NULL;
    mode m = MODE_RUN;
    bool want_displays = false;
    bool want_prepare = false;
    long port = -1;
    long control_port = -1;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if ((strcmp(a, "--config") == 0 || strcmp(a, "-c") == 0) && i + 1 < argc) {
            config_path = argv[++i];
        } else if (strcmp(a, "--log-level") == 0 && i + 1 < argc) {
            log_level = argv[++i];
        } else if (strcmp(a, "--recenter") == 0) {
            m = MODE_COMMAND;
            command = SVB_CMD_RECENTER;
        } else if (strcmp(a, "--stop") == 0) {
            m = MODE_COMMAND;
            command = SVB_CMD_QUIT;
        } else if (strcmp(a, "--status") == 0) {
            m = MODE_COMMAND;
            command = SVB_CMD_STATUS;
        } else if (strcmp(a, "--list-displays") == 0) {
            want_displays = true;
        } else if (strcmp(a, "--prepare-display") == 0) {
            want_prepare = true;
        } else if ((strcmp(a, "--port") == 0 || strcmp(a, "--control-port") == 0) && i + 1 < argc) {
            char *end = NULL;
            const long v = strtol(argv[++i], &end, 10);
            const bool control = strcmp(a, "--control-port") == 0;
            if (!end || *end != '\0' || v < (control ? 0 : 1) || v > 65535) {
                fprintf(stderr, "invalid %s: %s\n", a, argv[i]);
                return EXIT_FAILURE;
            }
            if (control) {
                control_port = v;
            } else {
                port = v;
            }
        } else if (strcmp(a, "--print-config") == 0) {
            print_default_config();
            return EXIT_SUCCESS;
        } else if (strcmp(a, "--version") == 0) {
            printf("sunshineVRbridge %s\n", SVB_VERSION_STRING);
            return EXIT_SUCCESS;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(stdout);
            return EXIT_SUCCESS;
        } else {
            fprintf(stderr, "unknown argument: %s\n\n", a);
            usage(stderr);
            return EXIT_FAILURE;
        }
    }

    svb_config cfg;
    svb_config_defaults(&cfg);
    if (config_path) {
        char err[256];
        const svb_status st = svb_config_load(&cfg, config_path, err, (int)sizeof err);
        if (st != SVB_OK) {
            fprintf(stderr, "%s: %s\n", config_path, err);
            return EXIT_FAILURE;
        }
    }
    if (port >= 0) {
        cfg.listen_port = (uint16_t)port;
    }
    if (control_port >= 0) {
        cfg.control_port = (uint16_t)control_port;
    }
    if (want_displays) {
        return list_displays(&cfg);
    }
    if (want_prepare) {
        return prepare_display(&cfg);
    }
    if (log_level && !svb_log_level_from_str(log_level, &cfg.log_level)) {
        fprintf(stderr, "invalid log level: %s\n", log_level);
        return EXIT_FAILURE;
    }

    if (svb_net_init() != SVB_OK) {
        fprintf(stderr, "network initialisation failed\n");
        return EXIT_FAILURE;
    }

    int rc = EXIT_SUCCESS;
    if (m == MODE_COMMAND) {
        if (cfg.control_port == 0) {
            fprintf(stderr, "control port is disabled in the configuration\n");
            rc = EXIT_FAILURE;
        } else if (svb_bridge_send_command(cfg.control_port, command) != SVB_OK) {
            rc = EXIT_FAILURE;
        }
        svb_net_cleanup();
        return rc;
    }

    if (!svb_log_open(cfg.log_level, cfg.log_file)) {
        fprintf(stderr, "cannot open log file %s\n", cfg.log_file);
        svb_net_cleanup();
        return EXIT_FAILURE;
    }
    SVB_INFO("sunshineVRbridge %s starting", SVB_VERSION_STRING);
    install_stop_handlers();

#ifdef _WIN32
    timeBeginPeriod(1); /* short socket waits while SteamVR shows frames */
#endif
    svb_bridge bridge;
    if (svb_bridge_init(&bridge, &cfg, &g_stop) != SVB_OK) {
        rc = EXIT_FAILURE;
    } else {
        if (svb_bridge_run(&bridge) != SVB_OK) {
            rc = EXIT_FAILURE;
        }
        svb_bridge_destroy(&bridge);
    }
#ifdef _WIN32
    timeEndPeriod(1);
#endif
    svb_log_close();
    svb_net_cleanup();
    return rc;
}
