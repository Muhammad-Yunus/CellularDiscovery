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
            "  -P <ppm>       RTL-SDR PPM correction (default: 2)\n"
            "  -S             Enable Stage-2 2.40 MSPS SIB1 burst retry\n",
            prog, CD_DEFAULT_PORT, CD_DEFAULT_WWW_DIR, CD_DEFAULT_DB_PATH,
            CD_DEFAULT_GPS_DEV, CD_DEFAULT_SDR_BIN);
}

int main(int argc, char **argv) {
    AppState app;
    memset(&app, 0, sizeof(app));
    app.running = 1;
    str_copy(app.cfg.www_dir, sizeof(app.cfg.www_dir), CD_DEFAULT_WWW_DIR);
    str_copy(app.cfg.db_path, sizeof(app.cfg.db_path), CD_DEFAULT_DB_PATH);
    str_copy(app.cfg.gps_dev, sizeof(app.cfg.gps_dev), CD_DEFAULT_GPS_DEV);
    app.cfg.gps_baud = CD_DEFAULT_GPS_BAUD;
    str_copy(app.cfg.sdr_bin, sizeof(app.cfg.sdr_bin), CD_DEFAULT_SDR_BIN);
    app.cfg.http_port = CD_DEFAULT_PORT;
    app.cfg.ppm_correction = 2;
    app.cfg.enable_sib1_burst = false;

    int opt;
    while ((opt = getopt(argc, argv, "p:w:d:g:b:s:P:Sh")) != -1) {
        switch (opt) {
            case 'p': app.cfg.http_port = atoi(optarg); break;
            case 'w': str_copy(app.cfg.www_dir, sizeof(app.cfg.www_dir), optarg); break;
            case 'd': str_copy(app.cfg.db_path, sizeof(app.cfg.db_path), optarg); break;
            case 'g': str_copy(app.cfg.gps_dev, sizeof(app.cfg.gps_dev), optarg); break;
            case 'b': app.cfg.gps_baud = atoi(optarg); break;
            case 's': str_copy(app.cfg.sdr_bin, sizeof(app.cfg.sdr_bin), optarg); break;
            case 'P': app.cfg.ppm_correction = atoi(optarg); break;
            case 'S': app.cfg.enable_sib1_burst = true; break;
            case 'h':
            default:
                print_usage(argv[0]);
                return opt == 'h' ? 0 : 1;
        }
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

    fprintf(stdout,
            "[main] cellular_discovery_d starting on port %d (www=%s, db=%s, gps=%s, sdr=%s)\n",
            app.cfg.http_port, app.cfg.www_dir, app.cfg.db_path,
            app.cfg.gps_dev, app.cfg.sdr_bin);
    fflush(stdout);

    pthread_create(&app.gps_thread, NULL, gps_thread_main, &app);
    pthread_create(&app.sdr_thread, NULL, sdr_thread_main, &app);
    pthread_create(&app.health_thread, NULL, health_thread_main, &app);

    struct MHD_Daemon *httpd = http_server_start(&app);
    if (!httpd) {
        fprintf(stderr, "[main] Failed to start libmicrohttpd on port %d\n", app.cfg.http_port);
        app.running = 0;
        pthread_join(app.gps_thread, NULL);
        pthread_join(app.sdr_thread, NULL);
        pthread_join(app.health_thread, NULL);
        db_close(&app);
        return 1;
    }

    while (!g_stop_requested) {
        usleep(200000);
    }

    fprintf(stdout, "[main] Shutdown signal received — draining threads & SQLite WAL...\n");
    app.running = 0;
    http_server_stop(httpd);
    pthread_join(app.gps_thread, NULL);
    pthread_join(app.sdr_thread, NULL);
    pthread_join(app.health_thread, NULL);
    db_close(&app);

    pthread_mutex_destroy(&app.state_lock);
    pthread_mutex_destroy(&app.db_lock);
    return 0;
}
