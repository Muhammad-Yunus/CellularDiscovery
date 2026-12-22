#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "daemon.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/wait.h>
#include <unistd.h>

#define LTE_WARN_THROTTLE_MS 60000
#define LTE_MAX_BACKOFF_MS   15000

static pthread_mutex_t g_lte_log_lock = PTHREAD_MUTEX_INITIALIZER;
static int64_t g_lte_last_warn_ms = 0;

static void lte_throttled_warn(AppState *app, int mission_id, const char *stage, const char *msg) {
    fprintf(stderr, "[lte] WARN [%s] %s\n", stage, msg);
    fflush(stderr);

    int64_t now = monotonic_ms();
    bool should_db = false;
    pthread_mutex_lock(&g_lte_log_lock);
    if (g_lte_last_warn_ms == 0 || (now - g_lte_last_warn_ms) >= LTE_WARN_THROTTLE_MS) {
        g_lte_last_warn_ms = now;
        should_db = true;
    }
    pthread_mutex_unlock(&g_lte_log_lock);
    if (should_db && mission_id > 0) {
        db_log_event(app, mission_id, "WARN", stage, msg);
    }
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
        int n = snprintf(candidate, sizeof(candidate), "%s/%s", tok, bin);
        if (n > 0 && (size_t)n < sizeof(candidate) && access(candidate, X_OK) == 0) {
            ok = true;
            break;
        }
    }
    free(copy);
    return ok;
}

/* Strip LTE Band prefix ("B3" -> 3) for srsRAN_4G cell_search -b flag */
static int extract_band_number(const char *band_name) {
    if (!band_name) return 3;
    while (*band_name && !isdigit((unsigned char)*band_name)) band_name++;
    int n = atoi(band_name);
    return n > 0 ? n : 3;
}

static bool in_range(double v, double lo, double hi) {
    return isfinite(v) && v >= lo && v <= hi;
}

static bool is_digits_len(const char *s, size_t min_len, size_t max_len) {
    if (!s) return false;
    size_t len = strlen(s);
    if (len < min_len || len > max_len) return false;
    for (size_t i = 0; i < len; ++i) {
        if (!isdigit((unsigned char)s[i])) return false;
    }
    return true;
}

static bool is_valid_cell_id(const char *s) {
    if (!s || !s[0]) return false;
    const char *p = s;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
    size_t len = strlen(p);
    if (len == 0 || len > 16) return false;
    for (size_t i = 0; i < len; ++i) {
        if (!isxdigit((unsigned char)p[i])) return false;
    }
    return true;
}

/*
 * Word-boundary label matcher: matches "LABEL" only when not preceded by
 * [A-Za-z0-9_] and followed by whitespace, ':', or '='. Prevents false positives
 * such as "ECI" matching inside "RECEIVED" or "SPECIFIED".
 */
static const char *find_label_value_start(const char *line, const char *label) {
    if (!line || !label || !label[0]) return NULL;
    size_t l_len = strlen(label);
    const char *p = line;
    while ((p = strstr(p, label)) != NULL) {
        bool left_ok = (p == line) || !(isalnum((unsigned char)p[-1]) || p[-1] == '_');
        const char *after = p + l_len;
        bool right_ok = (*after == '\0' || *after == ' ' || *after == '\t' ||
                         *after == ':' || *after == '=');
        if (left_ok && right_ok) {
            while (*after == ' ' || *after == '\t' || *after == ':' || *after == '=') after++;
            return after;
        }
        p += 1;
    }
    return NULL;
}

/* Parse a decimal/hex/alphanumeric token immediately after a word-bounded label */
static bool parse_token_after_label(const char *line, const char *label, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return false;
    const char *p = find_label_value_start(line, label);
    if (!p) return false;
    size_t i = 0;
    while (*p && (isalnum((unsigned char)*p) || *p == '_') && i + 1 < out_cap) {
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

static bool parse_double_after_label(const char *line, const char *label, double *out) {
    if (!out) return false;
    const char *p = find_label_value_start(line, label);
    if (!p) return false;
    char *endptr = NULL;
    double v = strtod(p, &endptr);
    if (endptr == p || !isfinite(v)) return false;
    *out = v;
    return true;
}

static bool parse_int_after_label(const char *line, const char *label, int *out) {
    if (!out) return false;
    const char *p = find_label_value_start(line, label);
    if (!p) return false;
    char *endptr = NULL;
    long v = strtol(p, &endptr, 10);
    if (endptr == p) return false;
    *out = (int)v;
    return true;
}

static bool is_diagnostic_error_line(const char *line) {
    if (!line || !line[0]) return false;
    return (strcasestr(line, "error") != NULL ||
            strcasestr(line, "fail") != NULL ||
            strcasestr(line, "busy") != NULL ||
            strcasestr(line, "unable") != NULL ||
            strcasestr(line, "cannot") != NULL ||
            strcasestr(line, "invalid") != NULL ||
            strcasestr(line, "not found") != NULL ||
            strcasestr(line, "no device") != NULL ||
            strcasestr(line, "libusb") != NULL ||
            strcasestr(line, "soapy") != NULL ||
            strcasestr(line, "permission") != NULL);
}

/* Re-snapshot GPS at exact decode time so fast drone flight doesn't stamp stale coords */
static void apply_fresh_gps(AppState *app, const TowerRow *nearest, const GpsTelemetry *fallback,
                            ScanInsert *rec) {
    GpsTelemetry fresh;
    pthread_mutex_lock(&app->state_lock);
    fresh = app->gps;
    pthread_mutex_unlock(&app->state_lock);

    const GpsTelemetry *src = fresh.has_valid_fix ? &fresh : fallback;
    if (src->utc_timestamp[0]) {
        str_copy(rec->timestamp_utc, sizeof(rec->timestamp_utc), src->utc_timestamp);
    } else {
        utc_now_iso8601(rec->timestamp_utc, sizeof(rec->timestamp_utc));
    }
    rec->lat = src->lat;
    rec->lon = src->lon;
    rec->altitude_m = src->altitude_msl;
    double d = haversine_distance_m(src->lat, src->lon, nearest->lat, nearest->lon);
    if (isfinite(d) && d >= 0.0) {
        rec->distance_to_tower_m = d;
    }
}

/* Holds a decoded PSS/SSS/MIB cell until an optional SIB1 line arrives on the next line */
typedef struct {
    bool active;
    ScanInsert rec;
} PendingCell;

static void flush_pending_cell(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                               const GpsTelemetry *fallback_gps, const BandRow *band,
                               const RfSourceInfo *rf, PendingCell *pending, int *parsed_cells_out) {
    if (!pending || !pending->active) return;
    pending->active = false;

    ScanInsert *rec = &pending->rec;
    apply_fresh_gps(app, nearest, fallback_gps, rec);

    if (is_digits_len(rec->mcc, 3, 3) && is_digits_len(rec->mnc, 2, 3) &&
        strcmp(rec->mcc, "000") != 0) {
        char mno[96] = {0};
        if (db_lookup_operator_name(app, rec->mcc, rec->mnc, mno, sizeof(mno)) == 0) {
            str_copy(rec->mno, sizeof(rec->mno), mno);
        } else {
            snprintf(rec->mno, sizeof(rec->mno), "PLMN %s-%s", rec->mcc, rec->mnc);
        }
    } else {
        str_copy(rec->mcc, sizeof(rec->mcc), "000");
        str_copy(rec->mnc, sizeof(rec->mnc), "00");
        str_copy(rec->mno, sizeof(rec->mno), "Unresolved (MIB Only)");
    }

    if (db_insert_scan(app, rec) == 0) {
        (*parsed_cells_out)++;
        db_mark_tower_status(app, mission->id, nearest->tower_id, "SCANNING");

        pthread_mutex_lock(&app->state_lock);
        snprintf(app->sdr.last_decoded_cell, sizeof(app->sdr.last_decoded_cell),
                 "%s %s-%s PCI %d (%.1f dBm)", rec->band, rec->mcc, rec->mnc, rec->pci, rec->rsrp);
        pthread_mutex_unlock(&app->state_lock);

        char msg[320];
        if (strcmp(rec->cell_id, "PENDING_SIB1") == 0) {
            snprintf(msg, sizeof(msg),
                     "PSS/SSS/MIB locked %.16s (%.1f MHz / EARFCN %d) PCI %d RSRP %.1f dBm via %.48s — SIB1 not decoded",
                     band->band_name, rec->freq_mhz, rec->earfcn, rec->pci, rec->rsrp,
                     rf ? rf->device_name : "SDR");
            fprintf(stdout, "[lte] %s\n", msg);
            fflush(stdout);
            db_log_event(app, mission->id, "INFO", "SRSRAN", msg);
        } else {
            snprintf(msg, sizeof(msg),
                     "Decoded %.16s %.48s (%.8s-%.8s) Cell %.32s PCI %d RSRP %.1f dBm RSRQ %.1f dB [%.48s]",
                     band->band_name, rec->mno, rec->mcc, rec->mnc, rec->cell_id,
                     rec->pci, rec->rsrp, rec->rsrq, rf ? rf->device_name : "SDR");
            fprintf(stdout, "[lte] %s\n", msg);
            fflush(stdout);
            db_log_event(app, mission->id, "INFO", "DECODE", msg);
        }
    }
}

/*
 * Multi-line parser for real srsRAN_4G cell_search output:
 *   Line A (PSS/SSS/MIB): Found CELL MHz: 1842.5, EARFCN: 1575, PHYID: 214, 100 PRB, ...
 *   Line B (optional SIB1): SIB1 decoded: MCC: 510, MNC: 10, ECI: 0x04A1C20B
 * Also handles single-line combined output cleanly.
 */
static void parse_srsran_line(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                              double dist_m, const GpsTelemetry *gps, const BandRow *band,
                              const RfSourceInfo *rf, const char *line, PendingCell *pending,
                              int *parsed_cells_out, char *last_err, size_t last_err_cap) {
    if (is_diagnostic_error_line(line) && last_err && last_err_cap > 0) {
        str_copy(last_err, last_err_cap, line);
    }

    bool has_cell_header = (find_label_value_start(line, "EARFCN") != NULL ||
                            find_label_value_start(line, "PHYID") != NULL ||
                            find_label_value_start(line, "PCI") != NULL);
    bool has_sib1_fields = (find_label_value_start(line, "MCC") != NULL ||
                            find_label_value_start(line, "MNC") != NULL ||
                            find_label_value_start(line, "ECI") != NULL ||
                            find_label_value_start(line, "Cell ID") != NULL);

    if (has_cell_header) {
        int pci = -1;
        if (!parse_int_after_label(line, "PHYID", &pci) &&
            !parse_int_after_label(line, "PCI", &pci)) {
            return;
        }
        if (pci < 0 || pci > 503) return; /* Invalid 3GPP LTE PCI */

        /* Flush any previous pending cell before starting the next */
        flush_pending_cell(app, mission, nearest, gps, band, rf, pending, parsed_cells_out);

        int earfcn = band->earfcn_start;
        parse_int_after_label(line, "EARFCN", &earfcn);
        if (earfcn < 0 || earfcn > 262143) earfcn = band->earfcn_start;

        double freq_mhz = band->dl_freq_mhz;
        if (!parse_double_after_label(line, "MHz", &freq_mhz) || !in_range(freq_mhz, 300.0, 6000.0)) {
            freq_mhz = band->dl_freq_mhz;
        }

        double raw_v = 0.0;
        double rsrp = -140.0, rsrq = -20.0, rssi = -110.0, snr = 0.0;
        if (parse_double_after_label(line, "RSRP", &raw_v) && in_range(raw_v, -160.0, -10.0)) {
            rsrp = raw_v;
        }
        if (parse_double_after_label(line, "RSRQ", &raw_v) && in_range(raw_v, -40.0, 10.0)) {
            rsrq = raw_v;
        }
        if (parse_double_after_label(line, "RSSI", &raw_v) && in_range(raw_v, -140.0, 0.0)) {
            rssi = raw_v;
        }
        if (parse_double_after_label(line, "SNR", &raw_v) && in_range(raw_v, -30.0, 50.0)) {
            snr = raw_v;
        }

        memset(pending, 0, sizeof(*pending));
        pending->active = true;
        pending->rec.mission_id = mission->id;
        str_copy(pending->rec.tower_id, sizeof(pending->rec.tower_id), nearest->tower_id);
        str_copy(pending->rec.mcc, sizeof(pending->rec.mcc), "000");
        str_copy(pending->rec.mnc, sizeof(pending->rec.mnc), "00");
        str_copy(pending->rec.rat, sizeof(pending->rec.rat), band->rat);
        str_copy(pending->rec.band, sizeof(pending->rec.band), band->band_name);
        pending->rec.freq_mhz = freq_mhz;
        pending->rec.earfcn = earfcn;
        pending->rec.pci = pci;
        str_copy(pending->rec.cell_id, sizeof(pending->rec.cell_id), "PENDING_SIB1");
        pending->rec.rsrp = rsrp;
        pending->rec.rsrq = rsrq;
        pending->rec.rssi = rssi;
        pending->rec.snr = snr;
        pending->rec.distance_to_tower_m = dist_m;
    }

    if (has_sib1_fields && pending->active) {
        char mcc_tok[8] = {0}, mnc_tok[8] = {0}, eci_tok[32] = {0};
        bool updated = false;
        if (parse_token_after_label(line, "MCC", mcc_tok, sizeof(mcc_tok)) &&
            is_digits_len(mcc_tok, 3, 3)) {
            str_copy(pending->rec.mcc, sizeof(pending->rec.mcc), mcc_tok);
            updated = true;
        }
        if (parse_token_after_label(line, "MNC", mnc_tok, sizeof(mnc_tok)) &&
            is_digits_len(mnc_tok, 2, 3)) {
            str_copy(pending->rec.mnc, sizeof(pending->rec.mnc), mnc_tok);
            updated = true;
        }
        if ((parse_token_after_label(line, "ECI", eci_tok, sizeof(eci_tok)) ||
             parse_token_after_label(line, "Cell ID", eci_tok, sizeof(eci_tok))) &&
            is_valid_cell_id(eci_tok)) {
            str_copy(pending->rec.cell_id, sizeof(pending->rec.cell_id), eci_tok);
            updated = true;
        }
        if (updated) {
            flush_pending_cell(app, mission, nearest, gps, band, rf, pending, parsed_cells_out);
        }
    }
}

static void drain_pipe_lines(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                             double dist_m, const GpsTelemetry *gps, const BandRow *band,
                             const RfSourceInfo *rf, int fd, char *line, size_t line_cap,
                             size_t *line_len, PendingCell *pending, int *parsed_cells,
                             char *last_err, size_t last_err_cap, bool *eof_out) {
    char buf[512];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            if (errno == EINTR) continue;
            *eof_out = true;
            return;
        }
        if (n == 0) {
            *eof_out = true;
            return;
        }
        for (ssize_t i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\r') continue;
            if (c == '\n') {
                line[*line_len] = '\0';
                if (*line_len > 0) {
                    parse_srsran_line(app, mission, nearest, dist_m, gps, band, rf,
                                      line, pending, parsed_cells, last_err, last_err_cap);
                }
                *line_len = 0;
            } else if (*line_len + 1 < line_cap) {
                line[(*line_len)++] = c;
            } else {
                *line_len = 0; /* overflow reset */
            }
        }
    }
}

/*
 * Safe fork+execvp runner (ZERO shell invocation) using verified srsRAN_4G
 * lib/examples/cell_search.c CLI flags:
 *   -b <band> -s <earfcn_start> -e <earfcn_end> -g <gain_db> -n <frames>
 *   -d <rf_driver> -a <rf_args>
 *
 * Returns >= 0 (number of decoded cells) on clean exit, or -1 on execution/runtime failure.
 */
static int run_srsran_band_scan(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                                double dist_m, const GpsTelemetry *gps, const BandRow *band,
                                const RfSourceInfo *rf, int earfcn_start, int earfcn_end, int frames) {
    if (earfcn_start < 0 || earfcn_end < earfcn_start) {
        char msg[160];
        snprintf(msg, sizeof(msg), "Skipping invalid EARFCN range %d..%d on %s",
                 earfcn_start, earfcn_end, band->band_name);
        lte_throttled_warn(app, mission->id, "SRSRAN", msg);
        return -1;
    }

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        fprintf(stderr, "[lte] pipe() failed: %s\n", strerror(errno));
        fflush(stderr);
        return -1;
    }

    double gain_db = app->cfg.has_gain_override ? app->cfg.sdr_gain_db : rf->default_gain_db;
    const char *driver = app->cfg.sdr_device[0] ? app->cfg.sdr_device : rf->srsran_driver;
    const char *args   = app->cfg.sdr_args[0]   ? app->cfg.sdr_args   : rf->srsran_args;

    char band_arg[16], es_arg[16], ee_arg[16], gain_arg[16], frames_arg[16];
    int band_num = extract_band_number(band->band_name);
    snprintf(band_arg, sizeof(band_arg), "%d", band_num);
    snprintf(es_arg, sizeof(es_arg), "%d", earfcn_start);
    snprintf(ee_arg, sizeof(ee_arg), "%d", earfcn_end);
    snprintf(gain_arg, sizeof(gain_arg), "%.1f", gain_db);
    snprintf(frames_arg, sizeof(frames_arg), "%d", frames);

    char *argv[18];
    int argc = 0;
    argv[argc++] = app->cfg.sdr_bin;
    argv[argc++] = "-b";
    argv[argc++] = band_arg;
    argv[argc++] = "-s";
    argv[argc++] = es_arg;
    argv[argc++] = "-e";
    argv[argc++] = ee_arg;
    argv[argc++] = "-g";
    argv[argc++] = gain_arg;
    argv[argc++] = "-n";
    argv[argc++] = frames_arg;
    if (driver && driver[0]) {
        argv[argc++] = "-d";
        argv[argc++] = (char *)driver;
    }
    if (args && args[0]) {
        argv[argc++] = "-a";
        argv[argc++] = (char *)args;
    }
    argv[argc] = NULL;

    int64_t start_ms = monotonic_ms();
    fprintf(stdout,
            "[lte] scan start band=%s (-b %s) earfcn=%d..%d sdr=%s driver=%s args=%s gain=%.1fdB frames=%d\n",
            band->band_name, band_arg, earfcn_start, earfcn_end, rf->device_name,
            (driver && driver[0]) ? driver : "-", (args && args[0]) ? args : "-",
            gain_db, frames);
    fflush(stdout);

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "[lte] fork() failed: %s\n", strerror(errno));
        fflush(stderr);
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        /* Own process group so timeout cleanup kills any helper grandchild safely */
        setpgid(0, 0);
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        /* Lower CPU priority so GPS UART & HTTP UI stay responsive on Pi Zero 2 W */
        if (nice(5) == -1) {
            /* Non-fatal if nice cannot be adjusted */
        }
        execvp(argv[0], argv);
        _exit(127);
    }

    close(pipefd[1]);
    fcntl(pipefd[0], F_SETFL, O_NONBLOCK);

    char line[512];
    size_t line_len = 0;
    char last_err[220] = {0};
    PendingCell pending;
    memset(&pending, 0, sizeof(pending));
    int parsed_cells = 0;
    bool timed_out = false;
    bool eof = false;

    while (atomic_load(&app->running) && !eof) {
        if (monotonic_ms() - start_ms > (int64_t)CD_SCAN_TIMEOUT_SEC * 1000LL) {
            timed_out = true;
            kill(-pid, SIGTERM);
            break;
        }

        struct pollfd pfd;
        pfd.fd = pipefd[0];
        pfd.events = POLLIN;
        pfd.revents = 0;
        int rv = poll(&pfd, 1, 250);
        if (rv < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (rv == 0) {
            int status = 0;
            if (waitpid(pid, &status, WNOHANG) == pid) {
                /* Child exited — perform one final drain before leaving loop */
                drain_pipe_lines(app, mission, nearest, dist_m, gps, band, rf, pipefd[0],
                                 line, sizeof(line), &line_len, &pending, &parsed_cells,
                                 last_err, sizeof(last_err), &eof);
                break;
            }
            continue;
        }

        drain_pipe_lines(app, mission, nearest, dist_m, gps, band, rf, pipefd[0],
                         line, sizeof(line), &line_len, &pending, &parsed_cells,
                         last_err, sizeof(last_err), &eof);
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            drain_pipe_lines(app, mission, nearest, dist_m, gps, band, rf, pipefd[0],
                             line, sizeof(line), &line_len, &pending, &parsed_cells,
                             last_err, sizeof(last_err), &eof);
            break;
        }
    }

    if (line_len > 0) {
        line[line_len] = '\0';
        parse_srsran_line(app, mission, nearest, dist_m, gps, band, rf,
                          line, &pending, &parsed_cells, last_err, sizeof(last_err));
    }
    flush_pending_cell(app, mission, nearest, gps, band, rf, &pending, &parsed_cells);
    close(pipefd[0]);

    /* Ensure child process group is reaped cleanly (prevent zombies) */
    int status = 0;
    pid_t wp = waitpid(pid, &status, WNOHANG);
    if (wp == 0) {
        kill(-pid, timed_out ? SIGKILL : SIGTERM);
        usleep(150000);
        wp = waitpid(pid, &status, WNOHANG);
        if (wp == 0) {
            kill(-pid, SIGKILL);
            wp = waitpid(pid, &status, 0);
        }
    }

    int64_t elapsed_ms = monotonic_ms() - start_ms;
    bool exit_error = false;
    if (wp == pid && WIFEXITED(status) && WEXITSTATUS(status) != 0) {
        int code = WEXITSTATUS(status);
        exit_error = true;
        char msg[280];
        if (code == 127) {
            snprintf(msg, sizeof(msg),
                     "Failed to execute srsRAN binary '%s' (exit 127 — check PATH/permissions)",
                     app->cfg.sdr_bin);
        } else if (last_err[0]) {
            snprintf(msg, sizeof(msg),
                     "srsRAN %s earfcn=%d..%d exited with code %d (%.160s)",
                     band->band_name, earfcn_start, earfcn_end, code, last_err);
        } else {
            snprintf(msg, sizeof(msg),
                     "srsRAN %s earfcn=%d..%d exited with code %d",
                     band->band_name, earfcn_start, earfcn_end, code);
        }
        lte_throttled_warn(app, mission->id, "SRSRAN", msg);
    } else if (wp == pid && WIFSIGNALED(status) && !timed_out) {
        exit_error = true;
        char msg[220];
        snprintf(msg, sizeof(msg),
                 "srsRAN %s earfcn=%d..%d killed by signal %d",
                 band->band_name, earfcn_start, earfcn_end, WTERMSIG(status));
        lte_throttled_warn(app, mission->id, "SRSRAN", msg);
    } else if (timed_out) {
        char msg[192];
        snprintf(msg, sizeof(msg),
                 "srsRAN %s EARFCN %d-%d timed out at %ds watchdog (reaped cleanly)",
                 band->band_name, earfcn_start, earfcn_end, CD_SCAN_TIMEOUT_SEC);
        lte_throttled_warn(app, mission->id, "SRSRAN", msg);
    }

    fprintf(stdout,
            "[lte] scan done band=%s earfcn=%d..%d cells=%d elapsed=%lldms timeout=%s err=%s\n",
            band->band_name, earfcn_start, earfcn_end, parsed_cells,
            (long long)elapsed_ms, timed_out ? "yes" : "no", exit_error ? "yes" : "no");
    fflush(stdout);

    if (exit_error && parsed_cells == 0) return -1;
    return parsed_cells;
}

static void sleep_interruptible_ms(AppState *app, int ms) {
    int remaining = ms;
    while (remaining > 0 && atomic_load(&app->running)) {
        int step = remaining > 100 ? 100 : remaining;
        usleep((useconds_t)step * 1000U);
        remaining -= step;
    }
}

void *sdr_thread_main(void *arg) {
    AppState *app = (AppState *)arg;
    size_t band_idx = 0;
    int active_band_id = -1;
    int earfcn_offset = 0;
    int lte_backoff_ms = 0;
    int nr_backoff_ms = 0;
    int64_t lte_next_try_ms = 0;
    int64_t nr_next_try_ms = 0;
    RfSourceKind prev_kind = RF_SOURCE_NONE;
    NrEngineKind prev_nr_kind = NR_ENGINE_NONE;
    /* Transition-only gate tracker so journald stays clean while tracing why scans start/pause */
    int prev_gate = -1; /* 0=no_mission, 1=no_gps, 2=outside, 3=no_engine, 4=no_bands, 5=active */
    bool prev_srsran_ok = true;

    pthread_mutex_lock(&app->state_lock);
    str_copy(app->sdr.device_name, sizeof(app->sdr.device_name), "Probing SDR...");
    str_copy(app->sdr.tuner, sizeof(app->sdr.tuner), "HackRF One / RTL-SDR V3");
    str_copy(app->sdr.gain_mode, sizeof(app->sdr.gain_mode), "MANUAL");
    app->sdr.gain_db = app->cfg.has_gain_override ? app->cfg.sdr_gain_db : 0.0;
    app->sdr.sample_rate_msps = 0.0;
    app->sdr.ppm_correction = app->cfg.ppm_correction;
    str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), "IDLE");
    str_copy(app->sdr.last_decoded_cell, sizeof(app->sdr.last_decoded_cell), "None yet");
    str_copy(app->nr.mode, sizeof(app->nr.mode), nr_mode_name(app->cfg.nr_mode));
    str_copy(app->nr.engine, sizeof(app->nr.engine), "none");
    str_copy(app->nr.device_name, sizeof(app->nr.device_name), "Probing 5G NR...");
    str_copy(app->nr.state, sizeof(app->nr.state), "IDLE");
    str_copy(app->nr.last_decoded_cell, sizeof(app->nr.last_decoded_cell), "None yet");
    pthread_mutex_unlock(&app->state_lock);

    while (atomic_load(&app->running)) {
        RfSourceInfo rf;
        bool sdr_present = rf_source_probe(app->cfg.rf_mode, &rf);
        bool srsran_ok = binary_exists_in_path(app->cfg.sdr_bin);
        bool lte_ready = sdr_present && srsran_ok;
        double active_gain = app->cfg.has_gain_override ? app->cfg.sdr_gain_db : rf.default_gain_db;

        NrEngineInfo nr;
        bool nr_ready = nr_scanner_probe(app, &rf, &nr);

        if (rf.kind != prev_kind) {
            fprintf(stdout,
                    "[rf] Hardware source changed -> %s (%s, bus=%s, driver=%s, args=%s, gain=%.1fdB, sr=%.2fMSPS, sib1=%s, mode=%s)\n",
                    rf.device_name, rf.tuner, rf.usb_bus,
                    rf.srsran_driver[0] ? rf.srsran_driver : "-",
                    rf.srsran_args[0] ? rf.srsran_args : "-",
                    active_gain, rf.sample_rate_msps,
                    rf.supports_full_sib1 ? "full" : "mib_only",
                    rf_mode_name(app->cfg.rf_mode));
            fflush(stdout);
            prev_kind = rf.kind;
            earfcn_offset = 0; /* restart sweep slice cleanly on hot-plug swap */
            lte_backoff_ms = 0;
            lte_next_try_ms = 0;
        }

        if (nr.kind != prev_nr_kind) {
            fprintf(stdout,
                    "[nr] 5G NR engine changed -> %s (engine=%s, transport=%s, mode=%s, nsa=%s, sa=%s)\n",
                    nr.device_name, nr.id, nr.transport,
                    nr_mode_name(app->cfg.nr_mode),
                    nr.supports_nsa ? "yes" : "no",
                    nr.supports_sa ? "yes" : "no");
            fflush(stdout);
            prev_nr_kind = nr.kind;
            nr_backoff_ms = 0;
            nr_next_try_ms = 0;
        }

        if (srsran_ok != prev_srsran_ok) {
            if (!srsran_ok) {
                fprintf(stderr, "[lte] WARN: srsRAN binary '%s' not found/executable in PATH — LTE scan disabled\n",
                        app->cfg.sdr_bin);
                fflush(stderr);
            } else {
                fprintf(stdout, "[lte] srsRAN binary '%s' detected in PATH\n", app->cfg.sdr_bin);
                fflush(stdout);
            }
            prev_srsran_ok = srsran_ok;
        }

        pthread_mutex_lock(&app->state_lock);
        app->sdr.connected = sdr_present;
        app->sdr.srsran_available = srsran_ok;
        str_copy(app->sdr.device_name, sizeof(app->sdr.device_name), rf.device_name);
        str_copy(app->sdr.tuner, sizeof(app->sdr.tuner), rf.tuner);
        str_copy(app->sdr.usb_bus, sizeof(app->sdr.usb_bus), rf.usb_bus);
        app->sdr.gain_db = sdr_present ? active_gain : 0.0;
        app->sdr.sample_rate_msps = rf.sample_rate_msps;
        app->nr.available = nr_ready;
        str_copy(app->nr.engine, sizeof(app->nr.engine), nr.id);
        str_copy(app->nr.device_name, sizeof(app->nr.device_name), nr.device_name);
        str_copy(app->nr.transport, sizeof(app->nr.transport), nr.transport);
        str_copy(app->nr.mode, sizeof(app->nr.mode), nr_mode_name(app->cfg.nr_mode));
        GpsTelemetry gps = app->gps;
        pthread_mutex_unlock(&app->state_lock);

        /* Evaluate active mission + Haversine geofence */
        MissionRow mission;
        if (db_get_active_mission(app, &mission) != 0) {
            if (prev_gate != 0) {
                fprintf(stdout, "[scanner] Waiting: no RUNNING mission\n");
                fflush(stdout);
                prev_gate = 0;
            }
            pthread_mutex_lock(&app->state_lock);
            app->geofence.active_mission_id = 0;
            app->geofence.nearest_tower_id[0] = '\0';
            app->geofence.distance_m = 0.0;
            app->geofence.radius_m = 0.0;
            str_copy(app->geofence.state, sizeof(app->geofence.state), "OUTSIDE");
            app->geofence.recording = false;
            str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), "IDLE");
            str_copy(app->nr.state, sizeof(app->nr.state), "IDLE");
            pthread_mutex_unlock(&app->state_lock);
            sleep_interruptible_ms(app, 1000);
            continue;
        }

        TowerRow *towers = NULL;
        size_t tcount = 0;
        if (db_get_mission_towers_array(app, mission.id, &towers, &tcount) != 0) {
            fprintf(stderr, "[scanner] WARN: OOM loading towers for mission #%d (using partial list=%zu)\n",
                    mission.id, tcount);
            fflush(stderr);
        }

        TowerRow nearest;
        memset(&nearest, 0, sizeof(nearest));
        double min_dist = 1e12;
        bool has_nearest = false;

        if (gps.has_valid_fix && tcount > 0) {
            for (size_t i = 0; i < tcount; ++i) {
                double d = haversine_distance_m(gps.lat, gps.lon, towers[i].lat, towers[i].lon);
                if (isfinite(d) && d < min_dist) {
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
        bool any_ready = lte_ready || nr_ready;
        app->geofence.recording = inside && any_ready;
        pthread_mutex_unlock(&app->state_lock);

        if (!inside || !any_ready) {
            int gate = !gps.has_valid_fix ? 1 : (!inside ? 2 : 3);
            if (gate != prev_gate) {
                if (gate == 1) {
                    fprintf(stdout, "[scanner] Mission #%d armed — waiting for valid GPS fix (sats=%d)\n",
                            mission.id, gps.satellites);
                } else if (gate == 2) {
                    fprintf(stdout, "[scanner] Mission #%d OUTSIDE geofence (nearest=%s, dist=%.1fm > radius=%.1fm, towers=%zu)\n",
                            mission.id, has_nearest ? nearest.tower_id : "-", min_dist, mission.radius_m, tcount);
                } else {
                    fprintf(stdout, "[scanner] Mission #%d INSIDE geofence (%s, %.1fm) — waiting for SDR/NR engine (sdr=%s, srsran=%s, nr=%s)\n",
                            mission.id, nearest.tower_id, min_dist,
                            sdr_present ? rf.id : "none", srsran_ok ? "ok" : "missing",
                            nr_ready ? nr.id : "none");
                }
                fflush(stdout);
                prev_gate = gate;
            }
            pthread_mutex_lock(&app->state_lock);
            str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state),
                     lte_ready ? "SEARCHING" : "IDLE");
            str_copy(app->nr.state, sizeof(app->nr.state),
                     nr_ready ? "SEARCHING" : "IDLE");
            pthread_mutex_unlock(&app->state_lock);
            sleep_interruptible_ms(app, 1000);
            continue;
        }

        /* Unified dual-RAT band sweep: cycles through ALL enabled LTE & NR bands across all Telcos */
        BandRow *bands = NULL;
        size_t bcount = 0;
        if (db_get_enabled_bands(app, NULL, &bands, &bcount) != 0) {
            fprintf(stderr, "[scanner] WARN: OOM loading enabled bands (using partial list=%zu)\n", bcount);
            fflush(stderr);
        }
        if (bcount == 0) {
            if (prev_gate != 4) {
                fprintf(stdout, "[scanner] Mission #%d INSIDE geofence but 0 bands enabled in Registry\n",
                        mission.id);
                fflush(stdout);
                prev_gate = 4;
            }
            free(bands);
            sleep_interruptible_ms(app, 2000);
            continue;
        }

        if (prev_gate != 5) {
            fprintf(stdout, "[scanner] Mission #%d ACTIVE inside geofence (%s, dist=%.1fm <= %.1fm) — sweeping %zu band(s) [lte=%s, nr=%s]\n",
                    mission.id, nearest.tower_id, min_dist, mission.radius_m, bcount,
                    lte_ready ? rf.id : "off", nr_ready ? nr.id : "off");
            fflush(stdout);
            prev_gate = 5;
        }

        int64_t now_ms = monotonic_ms();
        bool found_runnable = false;
        BandRow band;
        memset(&band, 0, sizeof(band));
        for (size_t attempt = 0; attempt < bcount; ++attempt) {
            size_t idx = (band_idx + attempt) % bcount;
            bool is_nr = (strcmp(bands[idx].rat, "NR") == 0);
            bool engine_ok = is_nr ? (nr_ready && now_ms >= nr_next_try_ms)
                                   : (lte_ready && now_ms >= lte_next_try_ms);
            if (engine_ok) {
                band = bands[idx];
                band_idx = idx;
                found_runnable = true;
                break;
            }
        }
        free(bands);

        if (!found_runnable) {
            pthread_mutex_lock(&app->state_lock);
            str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), lte_ready ? "SEARCHING" : "IDLE");
            str_copy(app->nr.state, sizeof(app->nr.state), nr_ready ? "SEARCHING" : "IDLE");
            pthread_mutex_unlock(&app->state_lock);
            sleep_interruptible_ms(app, 1000);
            continue;
        }

        /* Reset EARFCN offset cleanly if active band changed (e.g. live UI toggle) */
        if (band.id != active_band_id) {
            active_band_id = band.id;
            earfcn_offset = 0;
        }

        if (strcmp(band.rat, "NR") == 0) {
            pthread_mutex_lock(&app->state_lock);
            str_copy(app->sdr.current_band, sizeof(app->sdr.current_band), band.band_name);
            app->sdr.current_freq_mhz = band.dl_freq_mhz;
            str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), "DECODING");
            str_copy(app->nr.state, sizeof(app->nr.state), "DECODING");
            pthread_mutex_unlock(&app->state_lock);

            int nr_res = nr_scanner_scan_band(app, &mission, &nearest, min_dist, &gps, &band, &rf, &nr);
            if (nr_res < 0) {
                nr_backoff_ms = nr_backoff_ms ? nr_backoff_ms * 2 : 1000;
                if (nr_backoff_ms > LTE_MAX_BACKOFF_MS) nr_backoff_ms = LTE_MAX_BACKOFF_MS;
                nr_next_try_ms = monotonic_ms() + nr_backoff_ms;
                fprintf(stderr, "[nr] engine error on %s — backing off %dms\n",
                        band.band_name, nr_backoff_ms);
                fflush(stderr);
            } else {
                nr_backoff_ms = 0;
                nr_next_try_ms = 0;
            }

            earfcn_offset = 0;
            active_band_id = -1;
            band_idx++;
            sleep_interruptible_ms(app, 1000);
            continue;
        }

        /* 4G LTE path: srsRAN_4G cell_search bounded slice sweep */
        int slice_step = rf.earfcn_window_step > 0 ? rf.earfcn_window_step : CD_EARFCN_WINDOW_STEP;
        int win_start = band.earfcn_start + earfcn_offset;
        if (win_start > band.earfcn_end || win_start < band.earfcn_start) {
            earfcn_offset = 0;
            win_start = band.earfcn_start;
        }
        int win_end = win_start + slice_step - 1;
        if (win_end > band.earfcn_end) win_end = band.earfcn_end;

        earfcn_offset += slice_step;
        if (band.earfcn_start + earfcn_offset > band.earfcn_end) {
            earfcn_offset = 0;
            active_band_id = -1;
            band_idx++;
        }

        pthread_mutex_lock(&app->state_lock);
        str_copy(app->sdr.current_band, sizeof(app->sdr.current_band), band.band_name);
        app->sdr.current_freq_mhz = band.dl_freq_mhz;
        app->sdr.sample_rate_msps = rf.sample_rate_msps;
        str_copy(app->sdr.decoder_state, sizeof(app->sdr.decoder_state), "DECODING");
        str_copy(app->nr.state, sizeof(app->nr.state), nr_ready ? "SEARCHING" : "IDLE");
        pthread_mutex_unlock(&app->state_lock);

        int found = run_srsran_band_scan(app, &mission, &nearest, min_dist, &gps, &band,
                                         &rf, win_start, win_end, app->cfg.scan_frames);
        if (found < 0) {
            lte_backoff_ms = lte_backoff_ms ? lte_backoff_ms * 2 : 1000;
            if (lte_backoff_ms > LTE_MAX_BACKOFF_MS) lte_backoff_ms = LTE_MAX_BACKOFF_MS;
            lte_next_try_ms = monotonic_ms() + lte_backoff_ms;
            fprintf(stderr, "[lte] engine error on %s — backing off %dms\n",
                    band.band_name, lte_backoff_ms);
            fflush(stderr);
        } else {
            lte_backoff_ms = 0;
            lte_next_try_ms = 0;
            /* Optional secondary higher-frame retry on the same slice if enabled and nothing decoded */
            if (found == 0 && app->cfg.enable_sib1_burst && atomic_load(&app->running)) {
                int retry_frames = app->cfg.scan_frames * 2;
                if (retry_frames > 600) retry_frames = 600;
                run_srsran_band_scan(app, &mission, &nearest, min_dist, &gps, &band,
                                     &rf, win_start, win_end, retry_frames);
            }
        }

        sleep_interruptible_ms(app, 1000);
    }

    return NULL;
}
