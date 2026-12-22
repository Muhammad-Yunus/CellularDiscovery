#include "daemon.h"

#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static bool parse_int_arg(const char *s, int *out) {
    if (!s || !s[0] || !out) return false;
    errno = 0;
    char *endptr = NULL;
    long v = strtol(s, &endptr, 10);
    if (errno != 0 || endptr == s || *endptr != '\0' || v < INT_MIN || v > INT_MAX) {
        return false;
    }
    *out = (int)v;
    return true;
}

static bool parse_double_arg(const char *s, double *out) {
    if (!s || !s[0] || !out) return false;
    errno = 0;
    char *endptr = NULL;
    double v = strtod(s, &endptr);
    if (errno != 0 || endptr == s || *endptr != '\0' || !isfinite(v)) {
        return false;
    }
    *out = v;
    return true;
}

static bool is_valid_gps_baud(int baud) {
    return baud == 0 || baud == 4800 || baud == 9600 || baud == 19200 ||
           baud == 38400 || baud == 57600 || baud == 115200;
}

static bool is_valid_modem_baud(int baud) {
    return baud == 9600 || baud == 19200 || baud == 38400 || baud == 57600 ||
           baud == 115200 || baud == 230400 || baud == 460800 || baud == 921600;
}

static volatile sig_atomic_t g_stop_requested = 0;

static void handle_signal(int sig) {
    (void)sig;
    g_stop_requested = 1;
}

static void print_usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [options]\n"
            "  -p <port>      HTTP listen port (default: %d)\n"
            "  -w <www_dir>   Static React build directory (default: %s)\n"
            "  -d <db_path>   SQLite3 database path (default: %s)\n"
            "  -g <gps_dev>   u-blox NEO-M8N UART device (default: %s)\n"
            "  -b <baud>      UART baud rate, 0=auto-probe (default: 0)\n"
            "  -s <sdr_bin>   srsRAN 4G cell_search binary (default: %s)\n"
            "  -M <mode>      RF source mode: auto|hackrf|rtlsdr (default: auto)\n"
            "  -D <driver>    Optional explicit srsRAN -d driver override\n"
            "  -A <args>      Optional explicit srsRAN -a args override\n"
            "  -G <gain_db>   Override RF gain in dB (auto-tuned per SDR when omitted)\n"
            "  -N <frames>    Capture frames per EARFCN slice -n (default: %d)\n"
            "  -P <ppm>       Reported RTL-SDR PPM calibration metadata (default: 2)\n"
            "  -S             Enable wider secondary slice retry when no cell decoded\n"
            "  -R <nr_mode>   5G NR engine mode: auto|modem|free5gran|off (default: auto)\n"
            "  -U <modem_dev> Optional explicit 5G AT modem device (e.g. /dev/ttyUSB2)\n"
            "  -B <baud>      5G AT modem baud rate (default: 115200)\n"
            "  -F <nr_bin>    Optional free5GRAN binary name/path (default: free5GRAN)\n"
            "  -C <nr_cfg>    Optional free5GRAN libconfig file path\n",
            prog, CD_DEFAULT_PORT, CD_DEFAULT_WWW_DIR, CD_DEFAULT_DB_PATH,
            CD_DEFAULT_GPS_DEV, CD_DEFAULT_SDR_BIN, CD_DEFAULT_SCAN_FRAMES);
}

int main(int argc, char **argv) {
    AppState app;
    memset(&app, 0, sizeof(app));
    atomic_init(&app.running, 1);
    str_copy(app.cfg.www_dir, sizeof(app.cfg.www_dir), CD_DEFAULT_WWW_DIR);
    str_copy(app.cfg.db_path, sizeof(app.cfg.db_path), CD_DEFAULT_DB_PATH);
    str_copy(app.cfg.gps_dev, sizeof(app.cfg.gps_dev), CD_DEFAULT_GPS_DEV);
    app.cfg.gps_baud = CD_DEFAULT_GPS_BAUD;
    str_copy(app.cfg.sdr_bin, sizeof(app.cfg.sdr_bin), CD_DEFAULT_SDR_BIN);
    app.cfg.rf_mode = RF_MODE_AUTO;
    app.cfg.sdr_gain_db = CD_DEFAULT_SDR_GAIN_DB;
    app.cfg.has_gain_override = false;
    app.cfg.scan_frames = CD_DEFAULT_SCAN_FRAMES;
    app.cfg.http_port = CD_DEFAULT_PORT;
    app.cfg.ppm_correction = 2;
    app.cfg.enable_sib1_burst = false;
    app.cfg.nr_mode = NR_MODE_AUTO;
    app.cfg.nr_modem_baud = 115200;
    str_copy(app.cfg.nr_sdr_bin, sizeof(app.cfg.nr_sdr_bin), "free5GRAN");

    int opt;
    while ((opt = getopt(argc, argv, "p:w:d:g:b:s:M:D:A:G:N:P:SR:U:B:F:C:h")) != -1) {
        switch (opt) {
            case 'p':
                if (!parse_int_arg(optarg, &app.cfg.http_port)) {
                    fprintf(stderr, "[main] Invalid port value: '%s'\n", optarg);
                    return 1;
                }
                break;
            case 'w': str_copy(app.cfg.www_dir, sizeof(app.cfg.www_dir), optarg); break;
            case 'd': str_copy(app.cfg.db_path, sizeof(app.cfg.db_path), optarg); break;
            case 'g': str_copy(app.cfg.gps_dev, sizeof(app.cfg.gps_dev), optarg); break;
            case 'b':
                if (!parse_int_arg(optarg, &app.cfg.gps_baud) || !is_valid_gps_baud(app.cfg.gps_baud)) {
                    fprintf(stderr, "[main] WARN: Unsupported GPS baud '%s' — using auto-probe (0)\n", optarg);
                    app.cfg.gps_baud = CD_DEFAULT_GPS_BAUD;
                }
                break;
            case 's': str_copy(app.cfg.sdr_bin, sizeof(app.cfg.sdr_bin), optarg); break;
            case 'M':
                if (strcasecmp(optarg, "auto") != 0 && strcasecmp(optarg, "hackrf") != 0 &&
                    strcasecmp(optarg, "rtlsdr") != 0 && strcasecmp(optarg, "rtl-sdr") != 0) {
                    fprintf(stderr, "[main] WARN: Unknown RF mode '%s' — defaulting to 'auto'\n", optarg);
                }
                app.cfg.rf_mode = rf_parse_mode(optarg);
                break;
            case 'D': str_copy(app.cfg.sdr_device, sizeof(app.cfg.sdr_device), optarg); break;
            case 'A': str_copy(app.cfg.sdr_args, sizeof(app.cfg.sdr_args), optarg); break;
            case 'G': {
                double g = 0.0;
                if (!parse_double_arg(optarg, &g) || g < 0.0 || g > 90.0) {
                    fprintf(stderr, "[main] WARN: Invalid RF gain '%s' (must be 0..90 dB) — using auto-tuned per-SDR gain\n", optarg);
                    app.cfg.has_gain_override = false;
                    app.cfg.sdr_gain_db = CD_DEFAULT_SDR_GAIN_DB;
                } else {
                    app.cfg.sdr_gain_db = g;
                    app.cfg.has_gain_override = true;
                }
                break;
            }
            case 'N':
                if (!parse_int_arg(optarg, &app.cfg.scan_frames) ||
                    app.cfg.scan_frames < 20 || app.cfg.scan_frames > 2000) {
                    fprintf(stderr, "[main] WARN: Invalid scan frames '%s' (must be 20..2000) — using %d\n",
                            optarg, CD_DEFAULT_SCAN_FRAMES);
                    app.cfg.scan_frames = CD_DEFAULT_SCAN_FRAMES;
                }
                break;
            case 'P':
                if (!parse_int_arg(optarg, &app.cfg.ppm_correction) ||
                    app.cfg.ppm_correction < -100 || app.cfg.ppm_correction > 100) {
                    fprintf(stderr, "[main] WARN: Invalid PPM correction '%s' — using 2\n", optarg);
                    app.cfg.ppm_correction = 2;
                }
                break;
            case 'S': app.cfg.enable_sib1_burst = true; break;
            case 'R':
                if (strcasecmp(optarg, "auto") != 0 && strcasecmp(optarg, "modem") != 0 &&
                    strcasecmp(optarg, "at") != 0 && strcasecmp(optarg, "free5gran") != 0 &&
                    strcasecmp(optarg, "sdr") != 0 && strcasecmp(optarg, "off") != 0 &&
                    strcasecmp(optarg, "none") != 0) {
                    fprintf(stderr, "[main] WARN: Unknown 5G NR mode '%s' — defaulting to 'auto'\n", optarg);
                }
                app.cfg.nr_mode = nr_parse_mode(optarg);
                break;
            case 'U': str_copy(app.cfg.nr_modem_dev, sizeof(app.cfg.nr_modem_dev), optarg); break;
            case 'B':
                if (!parse_int_arg(optarg, &app.cfg.nr_modem_baud) || !is_valid_modem_baud(app.cfg.nr_modem_baud)) {
                    fprintf(stderr, "[main] WARN: Unsupported 5G modem baud '%s' — using 115200\n", optarg);
                    app.cfg.nr_modem_baud = 115200;
                }
                break;
            case 'F': str_copy(app.cfg.nr_sdr_bin, sizeof(app.cfg.nr_sdr_bin), optarg); break;
            case 'C': str_copy(app.cfg.nr_cfg_path, sizeof(app.cfg.nr_cfg_path), optarg); break;
            case 'h':
            default:
                print_usage(argv[0]);
                return opt == 'h' ? 0 : 1;
        }
    }

    if (app.cfg.http_port <= 0 || app.cfg.http_port > 65535) {
        fprintf(stderr, "[main] Invalid port: %d (must be 1..65535)\n", app.cfg.http_port);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    pthread_mutex_init(&app.db_lock, NULL);
    pthread_mutex_init(&app.state_lock, NULL);

    if (db_open_and_init(&app) != 0) {
        fprintf(stderr, "[main] Database initialization failed\n");
        pthread_mutex_destroy(&app.state_lock);
        pthread_mutex_destroy(&app.db_lock);
        return 1;
    }

    char gain_buf[24];
    if (app.cfg.has_gain_override) {
        snprintf(gain_buf, sizeof(gain_buf), "%.1fdB", app.cfg.sdr_gain_db);
    } else {
        str_copy(gain_buf, sizeof(gain_buf), "auto");
    }

    fprintf(stdout,
            "[main] cellular_discovery_d starting port=%d www=%s db=%s gps=%s(baud=%d) "
            "sdr=%s rf_mode=%s gain=%s frames=%d ppm=%d sib1_retry=%s "
            "nr_mode=%s nr_dev=%s(baud=%d) nr_bin=%s nr_cfg=%s\n",
            app.cfg.http_port, app.cfg.www_dir, app.cfg.db_path,
            app.cfg.gps_dev, app.cfg.gps_baud,
            app.cfg.sdr_bin, rf_mode_name(app.cfg.rf_mode), gain_buf,
            app.cfg.scan_frames, app.cfg.ppm_correction,
            app.cfg.enable_sib1_burst ? "on" : "off",
            nr_mode_name(app.cfg.nr_mode),
            app.cfg.nr_modem_dev[0] ? app.cfg.nr_modem_dev : "auto",
            app.cfg.nr_modem_baud,
            app.cfg.nr_sdr_bin,
            app.cfg.nr_cfg_path[0] ? app.cfg.nr_cfg_path : "-");
    fflush(stdout);

    bool gps_started = (pthread_create(&app.gps_thread, NULL, gps_thread_main, &app) == 0);
    bool sdr_started = (pthread_create(&app.sdr_thread, NULL, sdr_thread_main, &app) == 0);
    bool hlt_started = (pthread_create(&app.health_thread, NULL, health_thread_main, &app) == 0);
    if (!gps_started || !sdr_started || !hlt_started) {
        fprintf(stderr, "[main] Failed to spawn worker threads\n");
        atomic_store(&app.running, 0);
        if (gps_started) pthread_join(app.gps_thread, NULL);
        if (sdr_started) pthread_join(app.sdr_thread, NULL);
        if (hlt_started) pthread_join(app.health_thread, NULL);
        db_close(&app);
        pthread_mutex_destroy(&app.state_lock);
        pthread_mutex_destroy(&app.db_lock);
        return 1;
    }

    struct MHD_Daemon *httpd = http_server_start(&app);
    if (!httpd) {
        fprintf(stderr, "[main] Failed to start libmicrohttpd on port %d\n", app.cfg.http_port);
        atomic_store(&app.running, 0);
        pthread_join(app.gps_thread, NULL);
        pthread_join(app.sdr_thread, NULL);
        pthread_join(app.health_thread, NULL);
        db_close(&app);
        pthread_mutex_destroy(&app.state_lock);
        pthread_mutex_destroy(&app.db_lock);
        return 1;
    }

    while (!g_stop_requested) {
        usleep(200000);
    }

    fprintf(stdout, "[main] Shutdown signal received — draining threads & SQLite WAL...\n");
    fflush(stdout);
    atomic_store(&app.running, 0);
    http_server_stop(httpd);
    pthread_join(app.gps_thread, NULL);
    pthread_join(app.sdr_thread, NULL);
    pthread_join(app.health_thread, NULL);
    db_close(&app);

    pthread_mutex_destroy(&app.state_lock);
    pthread_mutex_destroy(&app.db_lock);
    return 0;
}
