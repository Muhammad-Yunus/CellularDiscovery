#include "daemon.h"

#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
            case 'p': app.cfg.http_port = atoi(optarg); break;
            case 'w': str_copy(app.cfg.www_dir, sizeof(app.cfg.www_dir), optarg); break;
            case 'd': str_copy(app.cfg.db_path, sizeof(app.cfg.db_path), optarg); break;
            case 'g': str_copy(app.cfg.gps_dev, sizeof(app.cfg.gps_dev), optarg); break;
            case 'b': app.cfg.gps_baud = atoi(optarg); break;
            case 's': str_copy(app.cfg.sdr_bin, sizeof(app.cfg.sdr_bin), optarg); break;
            case 'M': app.cfg.rf_mode = rf_parse_mode(optarg); break;
            case 'D': str_copy(app.cfg.sdr_device, sizeof(app.cfg.sdr_device), optarg); break;
            case 'A': str_copy(app.cfg.sdr_args, sizeof(app.cfg.sdr_args), optarg); break;
            case 'G':
                app.cfg.sdr_gain_db = atof(optarg);
                app.cfg.has_gain_override = true;
                break;
            case 'N': app.cfg.scan_frames = atoi(optarg); break;
            case 'P': app.cfg.ppm_correction = atoi(optarg); break;
            case 'S': app.cfg.enable_sib1_burst = true; break;
            case 'R': app.cfg.nr_mode = nr_parse_mode(optarg); break;
            case 'U': str_copy(app.cfg.nr_modem_dev, sizeof(app.cfg.nr_modem_dev), optarg); break;
            case 'B': app.cfg.nr_modem_baud = atoi(optarg); break;
            case 'F': str_copy(app.cfg.nr_sdr_bin, sizeof(app.cfg.nr_sdr_bin), optarg); break;
            case 'C': str_copy(app.cfg.nr_cfg_path, sizeof(app.cfg.nr_cfg_path), optarg); break;
            case 'h':
            default:
                print_usage(argv[0]);
                return opt == 'h' ? 0 : 1;
        }
    }

    if (app.cfg.has_gain_override && (app.cfg.sdr_gain_db < 0.0 || app.cfg.sdr_gain_db > 90.0)) {
        app.cfg.has_gain_override = false;
        app.cfg.sdr_gain_db = CD_DEFAULT_SDR_GAIN_DB;
    }
    if (app.cfg.scan_frames < 20 || app.cfg.scan_frames > 2000) {
        app.cfg.scan_frames = CD_DEFAULT_SCAN_FRAMES;
    }

    if (app.cfg.http_port <= 0 || app.cfg.http_port > 65535) {
        fprintf(stderr, "[main] Invalid port: %d\n", app.cfg.http_port);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    pthread_mutex_init(&app.db_lock, NULL);
    pthread_mutex_init(&app.state_lock, NULL);

    if (db_open_and_init(&app) != 0) {
        fprintf(stderr, "[main] Database initialization failed\n");
        return 1;
    }

    if (app.cfg.nr_modem_baud <= 0) {
        app.cfg.nr_modem_baud = 115200;
    }

    fprintf(stdout,
            "[main] cellular_discovery_d starting on port %d (www=%s, db=%s, gps=%s, sdr=%s, rf_mode=%s, nr_mode=%s)\n",
            app.cfg.http_port, app.cfg.www_dir, app.cfg.db_path,
            app.cfg.gps_dev, app.cfg.sdr_bin, rf_mode_name(app.cfg.rf_mode),
            nr_mode_name(app.cfg.nr_mode));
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
