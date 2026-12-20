#include "daemon.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef HAVE_RTLSDR
#include <rtl-sdr.h>
#endif

/* Detect RTL-SDR Blog V3 (Realtek 0bda:2838 / 0bda:2832) without holding the USB handle open */
static bool detect_rtlsdr_usb(char *usb_bus_out, size_t cap) {
    if (usb_bus_out && cap > 0) usb_bus_out[0] = '\0';

#ifdef HAVE_RTLSDR
    uint32_t count = rtlsdr_get_device_count();
    if (count > 0) {
        char mfg[64] = {0}, prod[64] = {0}, serial[64] = {0};
        rtlsdr_get_device_usb_strings(0, mfg, prod, serial);
        if (usb_bus_out && cap > 0) {
            snprintf(usb_bus_out, cap, "%s %s", mfg[0] ? mfg : "Realtek", prod[0] ? prod : "RTL2838");
        }
        return true;
    }
    return false;
#else
    DIR *dir = opendir("/sys/bus/usb/devices");
    if (!dir) return false;
    struct dirent *ent;
    bool found = false;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char vid_path[320], pid_path[320], vid[16] = {0}, pid[16] = {0};
        snprintf(vid_path, sizeof(vid_path), "/sys/bus/usb/devices/%s/idVendor", ent->d_name);
        snprintf(pid_path, sizeof(pid_path), "/sys/bus/usb/devices/%s/idProduct", ent->d_name);
        FILE *fv = fopen(vid_path, "r");
        FILE *fp = fopen(pid_path, "r");
        if (fv && fp) {
            if (fgets(vid, sizeof(vid), fv) && fgets(pid, sizeof(pid), fp)) {
                vid[strcspn(vid, "\r\n")] = '\0';
                pid[strcspn(pid, "\r\n")] = '\0';
                if (strcmp(vid, "0bda") == 0 &&
                    (strcmp(pid, "2838") == 0 || strcmp(pid, "2832") == 0)) {
                    found = true;
                    if (usb_bus_out && cap > 0) {
                        snprintf(usb_bus_out, cap, "USB %s (%s:%s)", ent->d_name, vid, pid);
                    }
                }
            }
        }
        if (fv) fclose(fv);
        if (fp) fclose(fp);
        if (found) break;
    }
    closedir(dir);
    return found;
#endif
}

static bool binary_exists_in_path(const char *bin) {
    if (!bin || !bin[0]) return false;
    if (strchr(bin, '/')) return access(bin, X_OK) == 0;
    const char *path = getenv("PATH");
    if (!path) return false;
    char *copy = strdup(path);
    if (!copy) return false;
    bool ok = false;
    char *saveptr = NULL;
    for (char *tok = strtok_r(copy, ":", &saveptr); tok; tok = strtok_r(NULL, ":", &saveptr)) {
        char candidate[512];
        snprintf(candidate, sizeof(candidate), "%s/%s", tok, bin);
        if (access(candidate, X_OK) == 0) {
            ok = true;
            break;
        }
    }
    free(copy);
    return ok;
}

/* Strip LTE Band prefix ("B3" -> "3") for srsRAN -b flag */
static int extract_band_number(const char *band_name) {
    if (!band_name) return 3;
    while (*band_name && !isdigit((unsigned char)*band_name)) band_name++;
    int n = atoi(band_name);
    return n > 0 ? n : 3;
}

/* Parse key=value or srsRAN 4G cell_search output lines */
static void parse_srsran_line(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                              double dist_m, const GpsTelemetry *gps, const BandRow *band,
                              const char *line, int *parsed_cells_out) {
    /*
     * Handles real srsRAN 4G cell_search output styles, e.g.:
     *   Found CELL MHz: 1842.5, EARFCN: 1575, PHYID: 214, 100 PRB, 2 ports, PSS power: -24.1 dBm, RSRP: -78.4 dBm, RSRQ: -8.2 dB, SNR: 18.6 dB
     *   SIB1 decoded: MCC: 510, MNC: 10, ECI: 0x04A1C20B
     */
    const char *p_earfcn = strstr(line, "EARFCN");
    const char *p_pci = strstr(line, "PHYID");
    if (!p_pci) p_pci = strstr(line, "PCI");
    if (!p_earfcn && !p_pci) return;

    int earfcn = band->earfcn_start;
    int pci = -1;
    double freq_mhz = band->dl_freq_mhz;
    double rsrp = -140.0;
    double rsrq = -20.0;
    double rssi = -110.0;
    double snr = 0.0;
    char mcc[8] = "000";
    char mnc[8] = "00";
    char cell_id[32] = "PENDING_SIB1";

    const char *pmhz = strstr(line, "MHz:");
    if (pmhz) sscanf(pmhz + 4, " %lf", &freq_mhz);
    if (p_earfcn) sscanf(p_earfcn, "EARFCN%*[:= ]%d", &earfcn);
    if (p_pci) {
        if (sscanf(p_pci, "PHYID%*[:= ]%d", &pci) != 1) {
            sscanf(p_pci, "PCI%*[:= ]%d", &pci);
        }
    }
    if (pci < 0 || pci > 503) return; /* Invalid LTE PCI */

    const char *prsrp = strstr(line, "RSRP");
    if (prsrp) sscanf(prsrp, "RSRP%*[:= ]%lf", &rsrp);
    const char *prsrq = strstr(line, "RSRQ");
    if (prsrq) sscanf(prsrq, "RSRQ%*[:= ]%lf", &rsrq);
    const char *prssi = strstr(line, "RSSI");
    if (prssi) sscanf(prssi, "RSSI%*[:= ]%lf", &rssi);
    const char *psnr = strstr(line, "SNR");
    if (psnr) sscanf(psnr, "SNR%*[:= ]%lf", &snr);

    const char *pmcc = strstr(line, "MCC");
    if (pmcc) sscanf(pmcc, "MCC%*[:= ]%7[0-9]", mcc);
    const char *pmnc = strstr(line, "MNC");
    if (pmnc) sscanf(pmnc, "MNC%*[:= ]%7[0-9]", mnc);
    const char *peci = strstr(line, "ECI");
    if (!peci) peci = strstr(line, "Cell ID");
    if (peci) sscanf(peci, "%*[^:=][: =]%31[0-9a-fA-FxX]", cell_id);

    char mno[96] = "Unknown PLMN";
    if (strcmp(mcc, "000") != 0) {
        if (db_lookup_operator_name(app, mcc, mnc, mno, sizeof(mno)) != 0) {
            snprintf(mno, sizeof(mno), "PLMN %s-%s", mcc, mnc);
        }
    } else {
        str_copy(mno, sizeof(mno), "Unresolved (MIB Only)");
    }

    ScanInsert rec;
    memset(&rec, 0, sizeof(rec));
    rec.mission_id = mission->id;
    str_copy(rec.tower_id, sizeof(rec.tower_id), nearest->tower_id);
    if (gps->utc_timestamp[0]) {
        str_copy(rec.timestamp_utc, sizeof(rec.timestamp_utc), gps->utc_timestamp);
    } else {
        utc_now_iso8601(rec.timestamp_utc, sizeof(rec.timestamp_utc));
    }
    str_copy(rec.mno, sizeof(rec.mno), mno);
    str_copy(rec.mcc, sizeof(rec.mcc), mcc);
    str_copy(rec.mnc, sizeof(rec.mnc), mnc);
    str_copy(rec.rat, sizeof(rec.rat), band->rat);
    str_copy(rec.band, sizeof(rec.band), band->band_name);
    rec.freq_mhz = freq_mhz;
    rec.earfcn = earfcn;
    rec.pci = pci;
    str_copy(rec.cell_id, sizeof(rec.cell_id), cell_id);
    rec.rsrp = rsrp;
    rec.rsrq = rsrq;
    rec.rssi = rssi;
    rec.snr = snr;
    rec.lat = gps->lat;
    rec.lon = gps->lon;
    rec.altitude_m = gps->altitude_msl;
    rec.distance_to_tower_m = dist_m;

    if (db_insert_scan(app, &rec) == 0) {
        (*parsed_cells_out)++;
        db_mark_tower_status(app, mission->id, nearest->tower_id, "SCANNING");

        pthread_mutex_lock(&app->state_lock);
        snprintf(app->sdr.last_decoded_cell, sizeof(app->sdr.last_decoded_cell),
                 "%s-%s PCI %d (%.1f dBm)", rec.mcc, rec.mnc, rec.pci, rec.rsrp);
        pthread_mutex_unlock(&app->state_lock);

        char msg[256];
        if (strcmp(cell_id, "PENDING_SIB1") == 0) {
            snprintf(msg, sizeof(msg),
                     "PSS/SSS/MIB locked %s (%.1f MHz / EARFCN %d) PCI %d RSRP %.1f dBm — SIB1 outside 1.92 MSPS passband",
                     band->band_name, freq_mhz, earfcn, pci, rsrp);
            db_log_event(app, mission->id, "WARN", "SRSRAN", msg);
        } else {
            snprintf(msg, sizeof(msg),
                     "Decoded %s %s (%s-%s) Cell %s PCI %d RSRP %.1f dBm RSRQ %.1f dB",
                     band->band_name, mno, mcc, mnc, cell_id, pci, rsrp, rsrq);
            db_log_event(app, mission->id, "INFO", "DECODE", msg);
        }
    }
}

/*
 * Safe fork+execvp runner (ZERO shell invocation) with strict timeout watchdog
 * for srsRAN 4G cell_search at constrained Pi Zero sample rate (1.92 MSPS).
 */
static int run_srsran_band_scan(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                                double dist_m, const GpsTelemetry *gps, const BandRow *band,
                                int sample_rate_hz) {
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;

    char band_arg[16], sr_arg[24], ppm_arg[16];
    snprintf(band_arg, sizeof(band_arg), "%d", extract_band_number(band->band_name));
    snprintf(sr_arg, sizeof(sr_arg), "%d", sample_rate_hz);
    snprintf(ppm_arg, sizeof(ppm_arg), "%d", app->cfg.ppm_correction);

    /* Explicit argv[] — never concatenated into a shell command */
    char *argv[] = {
        app->cfg.sdr_bin,
        "-b", band_arg,
        "-g", "auto",
        "-p", ppm_arg,
        "-s", sr_arg,
        NULL
    };

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        /* Lower scheduling priority so GPS UART thread and HTTP UI stay responsive on single-core Pi Zero */
        if (nice(5) == -1) {
            /* Non-fatal if scheduling priority cannot be lowered */
        }
        execvp(argv[0], argv);
        _exit(127);
    }

    close(pipefd[1]);
    fcntl(pipefd[0], F_SETFL, O_NONBLOCK);

    char line[512];
    size_t line_len = 0;
    int64_t start_ms = monotonic_ms();
    int parsed_cells = 0;
    bool timed_out = false;

    while (app->running) {
        if (monotonic_ms() - start_ms > (int64_t)CD_SCAN_TIMEOUT_SEC * 1000LL) {
            timed_out = true;
            kill(pid, SIGTERM);
            break;
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(pipefd[0], &rfds);
        struct timeval tv = { 0, 250000 };
        int rv = select(pipefd[0] + 1, &rfds, NULL, NULL, &tv);
        if (rv < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (rv == 0) {
            int status = 0;
            if (waitpid(pid, &status, WNOHANG) == pid) break;
            continue;
        }

        char buf[512];
        ssize_t n = read(pipefd[0], buf, sizeof(buf));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            break;
        }
        if (n == 0) break;

        for (ssize_t i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\r') continue;
            if (c == '\n') {
                line[line_len] = '\0';
                if (line_len > 0) {
                    parse_srsran_line(app, mission, nearest, dist_m, gps, band, line, &parsed_cells);
                }
                line_len = 0;
            } else if (line_len + 1 < sizeof(line)) {
                line[line_len++] = c;
            }
        }
    }

    close(pipefd[0]);

    /* Ensure child is reaped cleanly (prevent zombies) */
    int status = 0;
    if (waitpid(pid, &status, WNOHANG) == 0) {
        kill(pid, timed_out ? SIGKILL : SIGTERM);
        usleep(150000);
        if (waitpid(pid, &status, WNOHANG) == 0) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
        }
    }
    return parsed_cells;
}

void *sdr_thread_main(void *arg) {
    AppState *app = (AppState *)arg;
    size_t band_idx = 0;

    pthread_mutex_lock(&app->state_lock);
    str_copy(app->sdr.device_name, sizeof(app->sdr.device_name), "RTL-SDR Blog V3");
    str_copy(app->sdr.tuner, sizeof(app->sdr.tuner), "Rafael Micro R820T2");
    str_copy(app->sdr.gain_mode, sizeof(app->sdr.gain_mode), "AUTO");
    app->sdr.sample_rate_msps = (double)CD_DEFAULT_SAMPLE_RATE / 1e6;
    app->sdr.ppm_correction = app->cfg.ppm_correction;
    str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), "IDLE");
    str_copy(app->sdr.last_decoded_cell, sizeof(app->sdr.last_decoded_cell), "None yet");
    pthread_mutex_unlock(&app->state_lock);

    while (app->running) {
        char usb_bus[64] = {0};
        bool sdr_present = detect_rtlsdr_usb(usb_bus, sizeof(usb_bus));
        bool srsran_ok = binary_exists_in_path(app->cfg.sdr_bin);

        pthread_mutex_lock(&app->state_lock);
        app->sdr.connected = sdr_present;
        app->sdr.srsran_available = srsran_ok;
        str_copy(app->sdr.usb_bus, sizeof(app->sdr.usb_bus),
                 sdr_present ? usb_bus : "Not detected");
        GpsTelemetry gps = app->gps;
        pthread_mutex_unlock(&app->state_lock);

        /* Evaluate active mission + Haversine geofence */
        MissionRow mission;
        if (db_get_active_mission(app, &mission) != 0) {
            pthread_mutex_lock(&app->state_lock);
            app->geofence.active_mission_id = 0;
            app->geofence.nearest_tower_id[0] = '\0';
            app->geofence.distance_m = 0.0;
            app->geofence.radius_m = 0.0;
            str_copy(app->geofence.state, sizeof(app->geofence.state), "OUTSIDE");
            app->geofence.recording = false;
            str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), "IDLE");
            pthread_mutex_unlock(&app->state_lock);
            sleep(1);
            continue;
        }

        TowerRow *towers = NULL;
        size_t tcount = 0;
        db_get_mission_towers_array(app, mission.id, &towers, &tcount);

        TowerRow nearest;
        memset(&nearest, 0, sizeof(nearest));
        double min_dist = 1e12;
        bool has_nearest = false;

        if (gps.has_valid_fix && tcount > 0) {
            for (size_t i = 0; i < tcount; ++i) {
                double d = haversine_distance_m(gps.lat, gps.lon, towers[i].lat, towers[i].lon);
                if (d < min_dist) {
                    min_dist = d;
                    nearest = towers[i];
                    has_nearest = true;
                }
            }
        }
        free(towers);

        bool inside = has_nearest && (min_dist <= mission.radius_m);

        pthread_mutex_lock(&app->state_lock);
        app->geofence.active_mission_id = mission.id;
        str_copy(app->geofence.nearest_tower_id, sizeof(app->geofence.nearest_tower_id),
                 has_nearest ? nearest.tower_id : "");
        app->geofence.distance_m = has_nearest ? min_dist : 0.0;
        app->geofence.radius_m = mission.radius_m;
        str_copy(app->geofence.state, sizeof(app->geofence.state), inside ? "INSIDE" : "OUTSIDE");
        app->geofence.recording = inside && sdr_present && srsran_ok;
        pthread_mutex_unlock(&app->state_lock);

        if (!inside || !sdr_present || !srsran_ok) {
            pthread_mutex_lock(&app->state_lock);
            str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state),
                     (sdr_present && srsran_ok) ? "SEARCHING" : "IDLE");
            pthread_mutex_unlock(&app->state_lock);
            sleep(1);
            continue;
        }

        /* Active 4G LTE band sweep (RTL-SDR V3 2 MHz limit cannot decode wide 5G NR SSB) */
        BandRow *bands = NULL;
        size_t bcount = 0;
        db_get_enabled_bands(app, "LTE", &bands, &bcount);
        if (bcount == 0) {
            free(bands);
            sleep(2);
            continue;
        }

        BandRow band = bands[band_idx % bcount];
        band_idx++;
        free(bands);

        pthread_mutex_lock(&app->state_lock);
        str_copy(app->sdr.current_band, sizeof(app->sdr.current_band), band.band_name);
        app->sdr.current_freq_mhz = band.dl_freq_mhz;
        app->sdr.sample_rate_msps = (double)CD_DEFAULT_SAMPLE_RATE / 1e6;
        str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), "DECODING");
        pthread_mutex_unlock(&app->state_lock);

        /* Stage 1: Stable 1.92 MSPS PSS/SSS/MIB (+ opportunistic SIB1) scan */
        int found = run_srsran_band_scan(app, &mission, &nearest, min_dist, &gps, &band,
                                         CD_DEFAULT_SAMPLE_RATE);

        /* Stage 2: Optional 2.40 MSPS burst retry for wider SIB1 PDSCH if enabled & nothing decoded */
        if (found == 0 && app->cfg.enable_sib1_burst && app->running) {
            pthread_mutex_lock(&app->state_lock);
            app->sdr.sample_rate_msps = (double)CD_SIB1_BURST_RATE / 1e6;
            pthread_mutex_unlock(&app->state_lock);
            run_srsran_band_scan(app, &mission, &nearest, min_dist, &gps, &band,
                                 CD_SIB1_BURST_RATE);
        }

        sleep(1);
    }

    return NULL;
}
