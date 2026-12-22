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
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define NR_AT_TIMEOUT_MS      2000
#define NR_AT_MAX_RESP        4096
#define NR_DEDUP_CAP          32
#define NR_DEFAULT_MODEM_BAUD 115200
#define NR_LOG_THROTTLE_MS    60000

/*
 * Candidate USB serial ports for 5G cellular modems (e.g. Quectel RM500Q/RM520N).
 * ttyUSB2/ttyUSB3 are ordered first because Quectel exposes the AT port there
 * (ttyUSB0 = DM/diag, ttyUSB1 = NMEA GPS).
 */
static const char *const g_nr_modem_candidates[] = {
    "/dev/ttyUSB2",
    "/dev/ttyUSB3",
    "/dev/ttyACM0",
    "/dev/ttyUSB0",
    "/dev/ttyUSB1",
    "/dev/ttyUSB4"
};

/* Thread-safe modem probe cache and log throttle state */
static pthread_mutex_t g_nr_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_cached_modem_dev[64] = {0};
static char g_cached_modem_model[64] = {0};
static int64_t g_last_probe_fail_ms = 0;
static int64_t g_last_warn_ms = 0;

/* ---------------- Shared Helpers ---------------- */

static bool nr_in_range(double v, double lo, double hi) {
    return isfinite(v) && v >= lo && v <= hi;
}

static bool nr_binary_exists_in_path(const char *bin) {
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

static speed_t nr_baud_to_speed(int baud) {
    switch (baud) {
        case 9600:   return B9600;
        case 19200:  return B19200;
        case 38400:  return B38400;
        case 57600:  return B57600;
        case 115200: return B115200;
        case 230400: return B230400;
        case 460800: return B460800;
        case 921600: return B921600;
        default:     return B115200;
    }
}

static bool nr_is_digits_only(const char *s, size_t min_len, size_t max_len) {
    if (!s) return false;
    size_t len = strlen(s);
    if (len < min_len || len > max_len) return false;
    for (size_t i = 0; i < len; ++i) {
        if (!isdigit((unsigned char)s[i])) return false;
    }
    return true;
}

static bool nr_is_valid_cell_id(const char *s) {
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

static void nr_throttled_warn(AppState *app, int mission_id, const char *stage, const char *msg) {
    fprintf(stderr, "[nr] WARN [%s] %s\n", stage, msg);
    fflush(stderr);

    int64_t now = monotonic_ms();
    bool should_db = false;
    pthread_mutex_lock(&g_nr_lock);
    if (g_last_warn_ms == 0 || (now - g_last_warn_ms) >= NR_LOG_THROTTLE_MS) {
        g_last_warn_ms = now;
        should_db = true;
    }
    pthread_mutex_unlock(&g_nr_lock);
    if (should_db && mission_id > 0) {
        db_log_event(app, mission_id, "WARN", stage, msg);
    }
}

static void nr_clear_modem_cache(void) {
    pthread_mutex_lock(&g_nr_lock);
    g_cached_modem_dev[0] = '\0';
    g_cached_modem_model[0] = '\0';
    pthread_mutex_unlock(&g_nr_lock);
}

static void nr_get_modem_cache(char *dev_out, size_t dev_cap, char *model_out, size_t model_cap) {
    pthread_mutex_lock(&g_nr_lock);
    if (dev_out && dev_cap > 0) str_copy(dev_out, dev_cap, g_cached_modem_dev);
    if (model_out && model_cap > 0) str_copy(model_out, model_cap, g_cached_modem_model);
    pthread_mutex_unlock(&g_nr_lock);
}

static void nr_set_modem_cache(const char *dev, const char *model) {
    pthread_mutex_lock(&g_nr_lock);
    str_copy(g_cached_modem_dev, sizeof(g_cached_modem_dev), dev ? dev : "");
    str_copy(g_cached_modem_model, sizeof(g_cached_modem_model), model ? model : "");
    g_last_probe_fail_ms = 0;
    pthread_mutex_unlock(&g_nr_lock);
}

NrEngineMode nr_parse_mode(const char *mode_str) {
    if (!mode_str || !mode_str[0]) return NR_MODE_AUTO;
    if (strcasecmp(mode_str, "modem") == 0 || strcasecmp(mode_str, "at") == 0) {
        return NR_MODE_MODEM;
    }
    if (strcasecmp(mode_str, "free5gran") == 0 || strcasecmp(mode_str, "sdr") == 0) {
        return NR_MODE_FREE5GRAN;
    }
    if (strcasecmp(mode_str, "off") == 0 || strcasecmp(mode_str, "none") == 0) {
        return NR_MODE_OFF;
    }
    return NR_MODE_AUTO;
}

const char *nr_mode_name(NrEngineMode mode) {
    switch (mode) {
        case NR_MODE_MODEM:     return "modem";
        case NR_MODE_FREE5GRAN: return "free5gran";
        case NR_MODE_OFF:       return "off";
        case NR_MODE_AUTO:
        default:                return "auto";
    }
}

/*
 * 3GPP TS 38.104 Section 5.4.2.1 global frequency raster:
 *   0       ..  599999: 0.005 * N_REF                   (0 - 3000 MHz)
 *   600000  .. 2016666: 3000.0 + 0.015 * (N - 600000)   (3000 - 24250 MHz)
 *   2016667 .. 3279165: 24250.08 + 0.060 * (N - 2016667) (24.25 - 100 GHz)
 */
double nr_arfcn_to_freq_mhz(int nr_arfcn) {
    if (nr_arfcn < 0 || nr_arfcn > 3279165) return 0.0;
    if (nr_arfcn <= 599999) {
        return 0.005 * (double)nr_arfcn;
    }
    if (nr_arfcn <= 2016666) {
        return 3000.0 + 0.015 * (double)(nr_arfcn - 600000);
    }
    return 24250.08 + 0.060 * (double)(nr_arfcn - 2016667);
}

void nr_engine_set_none(NrEngineInfo *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = NR_ENGINE_NONE;
    out->available = false;
    str_copy(out->id, sizeof(out->id), "none");
    str_copy(out->device_name, sizeof(out->device_name), "No 5G NR Engine");
    str_copy(out->transport, sizeof(out->transport), "Add 5G AT modem or free5GRAN");
    out->supports_nsa = false;
    out->supports_sa = false;
}

static char *nr_trim_field(char *s) {
    if (!s) return "";
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    if (len >= 2 && s[0] == '"' && s[len - 1] == '"') {
        s[len - 1] = '\0';
        s++;
    }
    return s;
}

static int nr_csv_split(char *line, char *fields[], int max_fields) {
    int count = 0;
    char *p = line;
    bool in_quotes = false;
    if (max_fields <= 0) return 0;
    fields[count++] = p;
    while (*p) {
        if (*p == '"') {
            in_quotes = !in_quotes;
        } else if (*p == ',' && !in_quotes) {
            *p = '\0';
            if (count >= max_fields) break;
            fields[count++] = p + 1;
        }
        p++;
    }
    for (int i = 0; i < count; ++i) {
        fields[i] = nr_trim_field(fields[i]);
    }
    return count;
}

static bool nr_parse_int_strict(const char *s, int *out) {
    if (!s || !s[0] || strcmp(s, "-") == 0) return false;
    char *endptr = NULL;
    long v = strtol(s, &endptr, 10);
    if (endptr == s || *endptr != '\0') return false;
    *out = (int)v;
    return true;
}

static bool nr_parse_double_strict(const char *s, double *out) {
    if (!s || !s[0] || strcmp(s, "-") == 0) return false;
    char *endptr = NULL;
    double v = strtod(s, &endptr);
    if (endptr == s || *endptr != '\0' || !isfinite(v)) return false;
    *out = v;
    return true;
}

/* Word-boundary label matcher to avoid substring false positives */
static const char *nr_find_label_value(const char *line, const char *label) {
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

static bool nr_is_diag_error_line(const char *line) {
    if (!line || !line[0]) return false;
    return (strcasestr(line, "error") != NULL ||
            strcasestr(line, "fail") != NULL ||
            strcasestr(line, "busy") != NULL ||
            strcasestr(line, "unable") != NULL ||
            strcasestr(line, "cannot") != NULL ||
            strcasestr(line, "no device") != NULL ||
            strcasestr(line, "soapy") != NULL ||
            strcasestr(line, "uhd") != NULL ||
            strcasestr(line, "permission") != NULL);
}

/* Re-snapshot GPS at commit time so drone flight movement keeps coordinates accurate */
static void nr_apply_fresh_gps(AppState *app, const TowerRow *nearest, const GpsTelemetry *fallback,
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

/* ---------------- Engine 1: 5G AT Modem (Quectel RM500Q / RM520N etc.) ---------------- */

static int nr_open_serial_rw(const char *dev, int baud, bool log_errors) {
    struct stat st;
    if (!dev || !dev[0] || stat(dev, &st) != 0 || !S_ISCHR(st.st_mode)) {
        return -1;
    }

    int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        if (log_errors) {
            fprintf(stderr, "[nr] open(%s) failed: %s\n", dev, strerror(errno));
            fflush(stderr);
        }
        return -1;
    }

    /* Non-blocking advisory lock so we never fight ModemManager or another process */
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (log_errors) {
            fprintf(stderr, "[nr] serial %s busy (locked by another process, e.g. ModemManager): %s\n",
                    dev, strerror(errno));
            fflush(stderr);
        }
        close(fd);
        return -1;
    }

    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        close(fd);
        return -1;
    }

    speed_t sp = nr_baud_to_speed(baud);
    cfsetispeed(&tty, sp);
    cfsetospeed(&tty, sp);

    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8;
    tty.c_cflag |= (CLOCAL | CREAD);
    tty.c_cflag &= ~(PARENB | PARODD | CSTOPB | CRTSCTS);
    tty.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON | IXOFF | IXANY);
    tty.c_lflag = 0; /* raw non-canonical */
    tty.c_oflag = 0;
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 1;

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        close(fd);
        return -1;
    }
    tcflush(fd, TCIOFLUSH);
    return fd;
}

static bool nr_resp_complete(const char *resp, size_t used) {
    if (used >= 4 && strcmp(resp + used - 4, "OK\r\n") == 0) return true;
    if (strstr(resp, "\r\nOK\r\n") != NULL || strstr(resp, "\nOK\r\n") != NULL) return true;
    if (strstr(resp, "\r\nERROR\r\n") != NULL || strstr(resp, "\nERROR\r\n") != NULL) return true;
    if (strstr(resp, "+CME ERROR:") != NULL && strchr(strstr(resp, "+CME ERROR:"), '\n') != NULL) return true;
    if (strstr(resp, "+CMS ERROR:") != NULL && strchr(strstr(resp, "+CMS ERROR:"), '\n') != NULL) return true;
    return false;
}

/* Write a read-only AT command and read until completion token or timeout */
static int nr_at_query(int fd, const char *cmd, char *resp, size_t resp_cap, int timeout_ms) {
    if (fd < 0 || !cmd || !resp || resp_cap < 4) return -1;
    resp[0] = '\0';
    tcflush(fd, TCIFLUSH);

    size_t cmd_len = strlen(cmd);
    size_t written = 0;
    int64_t deadline = monotonic_ms() + timeout_ms;

    while (written < cmd_len) {
        ssize_t w = write(fd, cmd + written, cmd_len - written);
        if (w > 0) {
            written += (size_t)w;
        } else if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            if (monotonic_ms() >= deadline) return -1;
            usleep(10000);
        } else {
            return -1;
        }
    }

    size_t used = 0;
    while (used + 1 < resp_cap) {
        int remaining = (int)(deadline - monotonic_ms());
        if (remaining <= 0) break;

        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int rv = poll(&pfd, 1, remaining > 200 ? 200 : remaining);
        if (rv < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (rv == 0) continue;
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;

        ssize_t n = read(fd, resp + used, resp_cap - used - 1);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            return -1;
        }
        if (n == 0) continue;

        used += (size_t)n;
        resp[used] = '\0';
        if (nr_resp_complete(resp, used)) break;
    }

    return used > 0 ? 0 : -1;
}

static bool nr_modem_identify(const char *dev, int baud, bool log_errors,
                              char *model_out, size_t model_cap) {
    int fd = nr_open_serial_rw(dev, baud, log_errors);
    if (fd < 0) return false;

    char buf[512];
    bool ok = false;
    if (nr_at_query(fd, "AT\r\n", buf, sizeof(buf), 800) == 0 && strstr(buf, "OK") != NULL) {
        ok = true;
        str_copy(model_out, model_cap, "5G AT Modem");
        if (nr_at_query(fd, "ATI\r\n", buf, sizeof(buf), 1000) == 0) {
            char *save = NULL;
            char mfr[32] = {0}, prod[32] = {0};
            for (char *ln = strtok_r(buf, "\r\n", &save); ln; ln = strtok_r(NULL, "\r\n", &save)) {
                char *t = nr_trim_field(ln);
                if (!t[0] || strcmp(t, "ATI") == 0 || strcmp(t, "OK") == 0) continue;
                if (!mfr[0]) {
                    str_copy(mfr, sizeof(mfr), t);
                } else if (!prod[0]) {
                    str_copy(prod, sizeof(prod), t);
                    break;
                }
            }
            if (mfr[0] && prod[0]) {
                snprintf(model_out, model_cap, "%.28s %.28s", mfr, prod);
            } else if (mfr[0]) {
                snprintf(model_out, model_cap, "%.56s", mfr);
            }
        }
    }

    close(fd);
    return ok;
}

static bool nr_probe_modem(const AppState *app, NrEngineInfo *out) {
    int baud = app->cfg.nr_modem_baud > 0 ? app->cfg.nr_modem_baud : NR_DEFAULT_MODEM_BAUD;
    char cached_dev[64] = {0}, cached_model[64] = {0};
    nr_get_modem_cache(cached_dev, sizeof(cached_dev), cached_model, sizeof(cached_model));

    /* Fast path: verify cached modem device is still present */
    if (cached_dev[0] != '\0') {
        struct stat st;
        if (stat(cached_dev, &st) == 0 && S_ISCHR(st.st_mode)) {
            memset(out, 0, sizeof(*out));
            out->kind = NR_ENGINE_MODEM_AT;
            out->available = true;
            str_copy(out->id, sizeof(out->id), "modem_at");
            str_copy(out->device_name, sizeof(out->device_name),
                     cached_model[0] ? cached_model : "5G AT Modem");
            snprintf(out->transport, sizeof(out->transport), "%.44s @ %d", cached_dev, baud);
            out->supports_nsa = true;
            out->supports_sa = true;
            return true;
        }
        fprintf(stdout, "[nr] 5G AT modem disconnected: %s\n", cached_dev);
        fflush(stdout);
        nr_clear_modem_cache();
    }

    /* Rate-limit full serial bus probing when no modem is attached */
    int64_t now = monotonic_ms();
    bool skip_probe = false;
    pthread_mutex_lock(&g_nr_lock);
    if (g_last_probe_fail_ms != 0 && (now - g_last_probe_fail_ms) < 5000) {
        skip_probe = true;
    }
    pthread_mutex_unlock(&g_nr_lock);
    if (skip_probe) return false;

    char found_dev[64] = {0};
    char model[64] = {0};
    if (app->cfg.nr_modem_dev[0] != '\0') {
        if (strcmp(app->cfg.nr_modem_dev, app->cfg.gps_dev) == 0) {
            fprintf(stderr, "[nr] WARN: Refusing -U %s because it conflicts with GPS UART %s\n",
                    app->cfg.nr_modem_dev, app->cfg.gps_dev);
            fflush(stderr);
        } else if (nr_modem_identify(app->cfg.nr_modem_dev, baud, true, model, sizeof(model))) {
            str_copy(found_dev, sizeof(found_dev), app->cfg.nr_modem_dev);
        }
    } else {
        size_t count = sizeof(g_nr_modem_candidates) / sizeof(g_nr_modem_candidates[0]);
        for (size_t i = 0; i < count; ++i) {
            const char *cand = g_nr_modem_candidates[i];
            if (strcmp(cand, app->cfg.gps_dev) == 0) continue; /* never steal GPS UART */
            if (nr_modem_identify(cand, baud, false, model, sizeof(model))) {
                str_copy(found_dev, sizeof(found_dev), cand);
                break;
            }
        }
    }

    if (found_dev[0] == '\0') {
        pthread_mutex_lock(&g_nr_lock);
        g_last_probe_fail_ms = now;
        pthread_mutex_unlock(&g_nr_lock);
        return false;
    }

    nr_set_modem_cache(found_dev, model);
    memset(out, 0, sizeof(*out));
    out->kind = NR_ENGINE_MODEM_AT;
    out->available = true;
    str_copy(out->id, sizeof(out->id), "modem_at");
    str_copy(out->device_name, sizeof(out->device_name), model);
    snprintf(out->transport, sizeof(out->transport), "%.44s @ %d", found_dev, baud);
    out->supports_nsa = true;
    out->supports_sa = true;
    return true;
}

typedef struct {
    int pci;
    int arfcn;
} NrSeenCell;

static bool nr_mark_seen(NrSeenCell *seen, size_t *seen_count, int pci, int arfcn) {
    for (size_t i = 0; i < *seen_count; ++i) {
        if (seen[i].pci == pci && seen[i].arfcn == arfcn) return false;
    }
    if (*seen_count < NR_DEDUP_CAP) {
        seen[*seen_count].pci = pci;
        seen[*seen_count].arfcn = arfcn;
        (*seen_count)++;
    }
    return true;
}

static void nr_commit_scan_record(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                                  const GpsTelemetry *fallback_gps, const NrEngineInfo *nr,
                                  ScanInsert *rec, const char *mode_label, int *saved_out) {
    nr_apply_fresh_gps(app, nearest, fallback_gps, rec);

    if (nr_is_digits_only(rec->mcc, 3, 3) && nr_is_digits_only(rec->mnc, 2, 3) &&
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
        str_copy(rec->mno, sizeof(rec->mno), "Unresolved (SSB Only)");
    }

    if (db_insert_scan(app, rec) != 0) return;
    (*saved_out)++;
    db_mark_tower_status(app, mission->id, nearest->tower_id, "SCANNING");

    pthread_mutex_lock(&app->state_lock);
    snprintf(app->nr.last_decoded_cell, sizeof(app->nr.last_decoded_cell),
             "%s %s-%s PCI %d (%.1f dBm)", rec->band, rec->mcc, rec->mnc, rec->pci, rec->rsrp);
    snprintf(app->sdr.last_decoded_cell, sizeof(app->sdr.last_decoded_cell),
             "%s %s-%s PCI %d (%.1f dBm)", rec->band, rec->mcc, rec->mnc, rec->pci, rec->rsrp);
    pthread_mutex_unlock(&app->state_lock);

    char msg[320];
    snprintf(msg, sizeof(msg),
             "Decoded 5G %s %s %s (%s-%s) Cell %s PCI %d NR-ARFCN %d RSRP %.1f dBm SINR %.1f dB [%s]",
             mode_label, rec->band, rec->mno, rec->mcc, rec->mnc, rec->cell_id,
             rec->pci, rec->earfcn, rec->rsrp, rec->snr, nr->device_name);
    fprintf(stdout, "[nr] %s\n", msg);
    fflush(stdout);
    db_log_event(app, mission->id, "INFO", "NR_DECODE", msg);
}

static void nr_init_scan_base(ScanInsert *rec, const MissionRow *mission, const TowerRow *nearest,
                              double dist_m, const BandRow *band) {
    memset(rec, 0, sizeof(*rec));
    rec->mission_id = mission->id;
    str_copy(rec->tower_id, sizeof(rec->tower_id), nearest->tower_id);
    str_copy(rec->rat, sizeof(rec->rat), "NR");
    str_copy(rec->band, sizeof(rec->band), band->band_name[0] ? band->band_name : "n40");
    str_copy(rec->mcc, sizeof(rec->mcc), "000");
    str_copy(rec->mnc, sizeof(rec->mnc), "00");
    str_copy(rec->cell_id, sizeof(rec->cell_id), "PENDING_SIB1");
    rec->rsrp = -140.0;
    rec->rsrq = -20.0;
    rec->rssi = -110.0;
    rec->snr = 0.0;
    rec->distance_to_tower_m = dist_m;
}

static void nr_parse_qeng_response(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                                   double dist_m, const GpsTelemetry *gps, const BandRow *band,
                                   const NrEngineInfo *nr, char *resp,
                                   NrSeenCell *seen, size_t *seen_count, int *saved_out,
                                   char *modem_state_out, size_t modem_state_cap) {
    char anchor_mcc[8] = {0};
    char anchor_mnc[8] = {0};
    char *save = NULL;

    for (char *ln = strtok_r(resp, "\r\n", &save); ln; ln = strtok_r(NULL, "\r\n", &save)) {
        if (strstr(ln, "+CME ERROR:") || strstr(ln, "+CMS ERROR:")) {
            char msg[192];
            snprintf(msg, sizeof(msg), "5G modem AT error: %.140s", ln);
            nr_throttled_warn(app, mission->id, "NR_MODEM", msg);
            continue;
        }

        char *q = strstr(ln, "+QENG:");
        if (!q) continue;
        q += 6;
        while (*q && isspace((unsigned char)*q)) q++;

        char *f[24];
        int nf = nr_csv_split(q, f, 24);
        if (nf < 2) continue;

        if (strcasecmp(f[0], "servingcell") == 0 && modem_state_out && modem_state_cap > 0) {
            str_copy(modem_state_out, modem_state_cap, f[1]);
        }

        /* Capture LTE anchor PLMN in EN-DC NSA multi-line output */
        if (strcasecmp(f[0], "LTE") == 0 && nf >= 4) {
            if (nr_is_digits_only(f[2], 3, 3) && nr_is_digits_only(f[3], 2, 3)) {
                str_copy(anchor_mcc, sizeof(anchor_mcc), f[2]);
                str_copy(anchor_mnc, sizeof(anchor_mnc), f[3]);
            }
            continue;
        }

        /* Case A: +QENG: "servingcell",<state>,"NR5G-SA",<duplex>,<MCC>,<MNC>,<cellID>,<PCI>,<TAC>,<ARFCN>,<band>,<bw>,<RSRP>,<RSRQ>,<SINR>,... */
        if (strcasecmp(f[0], "servingcell") == 0 && nf >= 15 && strcasecmp(f[2], "NR5G-SA") == 0) {
            int pci = -1, arfcn = -1, band_num = 0;
            double rsrp = 0.0, rsrq = -20.0, sinr = 0.0;
            if (!nr_parse_int_strict(f[7], &pci) || pci < 0 || pci > 1007) continue;
            if (!nr_parse_int_strict(f[9], &arfcn) || arfcn < 0 || arfcn > 3279165) continue;
            if (!nr_parse_double_strict(f[12], &rsrp) || !nr_in_range(rsrp, -160.0, -10.0)) continue; /* reject -32768 sentinel */
            if (!nr_parse_double_strict(f[13], &rsrq) || !nr_in_range(rsrq, -40.0, 10.0)) rsrq = -20.0;
            if (!nr_parse_double_strict(f[14], &sinr) || !nr_in_range(sinr, -30.0, 50.0)) sinr = 0.0;
            nr_parse_int_strict(f[10], &band_num);

            if (!nr_mark_seen(seen, seen_count, pci, arfcn)) continue;

            ScanInsert rec;
            nr_init_scan_base(&rec, mission, nearest, dist_m, band);
            if (nr_is_digits_only(f[4], 3, 3)) str_copy(rec.mcc, sizeof(rec.mcc), f[4]);
            if (nr_is_digits_only(f[5], 2, 3)) str_copy(rec.mnc, sizeof(rec.mnc), f[5]);
            if (nr_is_valid_cell_id(f[6])) str_copy(rec.cell_id, sizeof(rec.cell_id), f[6]);
            if (band_num > 0) snprintf(rec.band, sizeof(rec.band), "n%d", band_num);
            rec.earfcn = arfcn;
            rec.freq_mhz = nr_arfcn_to_freq_mhz(arfcn);
            if (rec.freq_mhz <= 0.0) rec.freq_mhz = band->dl_freq_mhz;
            rec.pci = pci;
            rec.rsrp = rsrp;
            rec.rsrq = rsrq;
            rec.rssi = nr_in_range(rsrp + 15.0, -140.0, 0.0) ? (rsrp + 15.0) : -110.0;
            rec.snr  = sinr;

            nr_commit_scan_record(app, mission, nearest, gps, nr, &rec, "NR-SA", saved_out);
            continue;
        }

        /* Case B: +QENG: "NR5G-NSA",<MCC>,<MNC>,<PCI>,<RSRP>,<SINR>,<RSRQ>,<ARFCN>,<band>,<bw>,<scs> */
        if (strcasecmp(f[0], "NR5G-NSA") == 0 && nf >= 8) {
            int pci = -1, arfcn = -1, band_num = 0;
            double rsrp = 0.0, sinr = 0.0, rsrq = -20.0;
            if (!nr_parse_int_strict(f[3], &pci) || pci < 0 || pci > 1007) continue;
            if (!nr_parse_double_strict(f[4], &rsrp) || !nr_in_range(rsrp, -160.0, -10.0)) continue; /* reject sentinel */
            if (!nr_parse_double_strict(f[5], &sinr) || !nr_in_range(sinr, -30.0, 50.0)) sinr = 0.0;
            if (!nr_parse_double_strict(f[6], &rsrq) || !nr_in_range(rsrq, -40.0, 10.0)) rsrq = -20.0;
            if (!nr_parse_int_strict(f[7], &arfcn) || arfcn < 0 || arfcn > 3279165) continue;
            if (nf >= 9) nr_parse_int_strict(f[8], &band_num);

            if (!nr_mark_seen(seen, seen_count, pci, arfcn)) continue;

            ScanInsert rec;
            nr_init_scan_base(&rec, mission, nearest, dist_m, band);
            if (nr_is_digits_only(f[1], 3, 3) && nr_is_digits_only(f[2], 2, 3)) {
                str_copy(rec.mcc, sizeof(rec.mcc), f[1]);
                str_copy(rec.mnc, sizeof(rec.mnc), f[2]);
            } else if (anchor_mcc[0] && anchor_mnc[0]) {
                str_copy(rec.mcc, sizeof(rec.mcc), anchor_mcc);
                str_copy(rec.mnc, sizeof(rec.mnc), anchor_mnc);
            }
            str_copy(rec.cell_id, sizeof(rec.cell_id), "NSA_ENDC");
            if (band_num > 0) snprintf(rec.band, sizeof(rec.band), "n%d", band_num);
            rec.earfcn = arfcn;
            rec.freq_mhz = nr_arfcn_to_freq_mhz(arfcn);
            if (rec.freq_mhz <= 0.0) rec.freq_mhz = band->dl_freq_mhz;
            rec.pci = pci;
            rec.rsrp = rsrp;
            rec.rsrq = rsrq;
            rec.rssi = nr_in_range(rsrp + 15.0, -140.0, 0.0) ? (rsrp + 15.0) : -110.0;
            rec.snr  = sinr;

            nr_commit_scan_record(app, mission, nearest, gps, nr, &rec, "NR-NSA", saved_out);
            continue;
        }

        /* Case C: +QENG: "neighbourcell","NR5G",<ARFCN>,<PCI>,<RSRP>,<RSRQ>,<SINR> */
        if (strcasecmp(f[0], "neighbourcell") == 0 && nf >= 6 &&
            (strcasecmp(f[1], "NR5G") == 0 || strcasecmp(f[1], "NR5G-SA") == 0 ||
             strcasecmp(f[1], "NR5G-NSA") == 0)) {
            int arfcn = -1, pci = -1;
            double rsrp = 0.0, rsrq = -20.0, sinr = 0.0;
            if (!nr_parse_int_strict(f[2], &arfcn) || arfcn < 0 || arfcn > 3279165) continue;
            if (!nr_parse_int_strict(f[3], &pci) || pci < 0 || pci > 1007) continue;
            if (!nr_parse_double_strict(f[4], &rsrp) || !nr_in_range(rsrp, -160.0, -10.0)) continue;
            if (!nr_parse_double_strict(f[5], &rsrq) || !nr_in_range(rsrq, -40.0, 10.0)) rsrq = -20.0;
            if (nf >= 7) {
                if (!nr_parse_double_strict(f[6], &sinr) || !nr_in_range(sinr, -30.0, 50.0)) sinr = 0.0;
            }

            if (!nr_mark_seen(seen, seen_count, pci, arfcn)) continue;

            ScanInsert rec;
            nr_init_scan_base(&rec, mission, nearest, dist_m, band);
            if (anchor_mcc[0] && anchor_mnc[0]) {
                str_copy(rec.mcc, sizeof(rec.mcc), anchor_mcc);
                str_copy(rec.mnc, sizeof(rec.mnc), anchor_mnc);
            }
            str_copy(rec.cell_id, sizeof(rec.cell_id), "NEIGHBOUR");
            rec.earfcn = arfcn;
            rec.freq_mhz = nr_arfcn_to_freq_mhz(arfcn);
            if (rec.freq_mhz <= 0.0) rec.freq_mhz = band->dl_freq_mhz;
            rec.pci = pci;
            rec.rsrp = rsrp;
            rec.rsrq = rsrq;
            rec.rssi = nr_in_range(rsrp + 15.0, -140.0, 0.0) ? (rsrp + 15.0) : -110.0;
            rec.snr  = sinr;

            nr_commit_scan_record(app, mission, nearest, gps, nr, &rec, "NR-NBR", saved_out);
        }
    }
}

static int nr_scan_via_modem_at(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                                double dist_m, const GpsTelemetry *gps, const BandRow *band,
                                const NrEngineInfo *nr) {
    char dev[64] = {0};
    nr_get_modem_cache(dev, sizeof(dev), NULL, 0);
    if (!dev[0]) return -1;

    int baud = app->cfg.nr_modem_baud > 0 ? app->cfg.nr_modem_baud : NR_DEFAULT_MODEM_BAUD;
    int64_t start_ms = monotonic_ms();
    int fd = nr_open_serial_rw(dev, baud, true);
    if (fd < 0) {
        nr_clear_modem_cache();
        return -1;
    }

    char resp[NR_AT_MAX_RESP];
    char modem_state[32] = "UNKNOWN";
    NrSeenCell seen[NR_DEDUP_CAP];
    size_t seen_count = 0;
    int saved = 0;

    if (nr_at_query(fd, "AT+QENG=\"servingcell\"\r\n", resp, sizeof(resp), NR_AT_TIMEOUT_MS) == 0) {
        nr_parse_qeng_response(app, mission, nearest, dist_m, gps, band, nr,
                               resp, seen, &seen_count, &saved, modem_state, sizeof(modem_state));
    } else {
        close(fd);
        nr_throttled_warn(app, mission->id, "NR_MODEM",
                          "AT+QENG=\"servingcell\" timed out / no response — resetting modem probe");
        nr_clear_modem_cache();
        return -1;
    }

    if (atomic_load(&app->running) &&
        nr_at_query(fd, "AT+QENG=\"neighbourcell\"\r\n", resp, sizeof(resp), NR_AT_TIMEOUT_MS) == 0) {
        nr_parse_qeng_response(app, mission, nearest, dist_m, gps, band, nr,
                               resp, seen, &seen_count, &saved, NULL, 0);
    }

    close(fd);
    int64_t elapsed_ms = monotonic_ms() - start_ms;
    fprintf(stdout,
            "[nr] modem poll done dev=%s band=%s state=%s cells=%d elapsed=%lldms\n",
            dev, band->band_name, modem_state, saved, (long long)elapsed_ms);
    fflush(stdout);
    return saved;
}

/* ---------------- Engine 2: Optional free5GRAN Passive SA SDR Adapter ---------------- */

static bool nr_probe_free5gran(const AppState *app, const RfSourceInfo *rf, NrEngineInfo *out) {
    static int prev_f5g_reason = 0; /* 0=ok/unwarned, 1=no_wideband_sdr, 2=no_bin, 3=no_cfg */
    bool explicit_mode = (app->cfg.nr_mode == NR_MODE_FREE5GRAN);

    if (!rf || !rf->present || !rf->supports_full_sib1) {
        /* 5G NR SSB/SIB1 requires a wideband SDR (e.g. HackRF One), never RTL-SDR V3 */
        if (explicit_mode && prev_f5g_reason != 1) {
            fprintf(stderr, "[nr] WARN: free5GRAN mode requires wideband SDR (HackRF One), current SDR='%s'\n",
                    (rf && rf->present) ? rf->device_name : "none");
            fflush(stderr);
            prev_f5g_reason = 1;
        }
        return false;
    }
    const char *bin = app->cfg.nr_sdr_bin[0] ? app->cfg.nr_sdr_bin : "free5GRAN";
    if (!nr_binary_exists_in_path(bin)) {
        if (explicit_mode && prev_f5g_reason != 2) {
            fprintf(stderr, "[nr] WARN: free5GRAN binary '%s' not found/executable in PATH\n", bin);
            fflush(stderr);
            prev_f5g_reason = 2;
        }
        return false;
    }

    /* free5GRAN requires a user-supplied libconfig file path (-C) to avoid guessed config keys */
    if (!app->cfg.nr_cfg_path[0] || access(app->cfg.nr_cfg_path, R_OK) != 0) {
        if (explicit_mode && prev_f5g_reason != 3) {
            fprintf(stderr, "[nr] WARN: free5GRAN requires readable config via -C <path> (current='%s')\n",
                    app->cfg.nr_cfg_path[0] ? app->cfg.nr_cfg_path : "-");
            fflush(stderr);
            prev_f5g_reason = 3;
        }
        return false;
    }
    prev_f5g_reason = 0;

    memset(out, 0, sizeof(*out));
    out->kind = NR_ENGINE_FREE5GRAN;
    out->available = true;
    str_copy(out->id, sizeof(out->id), "free5gran");
    snprintf(out->device_name, sizeof(out->device_name), "free5GRAN (%.28s)", rf->device_name);
    snprintf(out->transport, sizeof(out->transport), "%.60s", app->cfg.nr_cfg_path);
    out->supports_nsa = false;
    out->supports_sa = true;
    return true;
}

static bool nr_parse_token_label(const char *line, const char *label, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return false;
    const char *p = nr_find_label_value(line, label);
    if (!p) return false;
    size_t i = 0;
    while (*p && (isalnum((unsigned char)*p) || *p == '_') && i + 1 < out_cap) {
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

static bool nr_parse_double_label(const char *line, const char *label, double *out) {
    if (!out) return false;
    const char *p = nr_find_label_value(line, label);
    if (!p) return false;
    char *endptr = NULL;
    double v = strtod(p, &endptr);
    if (endptr == p || !isfinite(v)) return false;
    *out = v;
    return true;
}

static bool nr_parse_int_label(const char *line, const char *label, int *out) {
    if (!out) return false;
    const char *p = nr_find_label_value(line, label);
    if (!p) return false;
    char *endptr = NULL;
    long v = strtol(p, &endptr, 10);
    if (endptr == p) return false;
    *out = (int)v;
    return true;
}

typedef struct {
    bool active;
    ScanInsert rec;
} NrPendingCell;

static void nr_flush_pending(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                             const GpsTelemetry *fallback_gps, const NrEngineInfo *nr,
                             NrPendingCell *pending, int *saved_out) {
    if (!pending || !pending->active) return;
    pending->active = false;
    nr_commit_scan_record(app, mission, nearest, fallback_gps, nr, &pending->rec, "NR-SA", saved_out);
}

static void nr_parse_free5gran_line(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                                    double dist_m, const GpsTelemetry *gps, const BandRow *band,
                                    const NrEngineInfo *nr, const char *line,
                                    NrPendingCell *pending, int *saved_out,
                                    char *last_err, size_t last_err_cap) {
    if (nr_is_diag_error_line(line) && last_err && last_err_cap > 0) {
        str_copy(last_err, last_err_cap, line);
    }

    int pci = -1;
    if (nr_parse_int_label(line, "PCI", &pci) && pci >= 0 && pci <= 1007) {
        nr_flush_pending(app, mission, nearest, gps, nr, pending, saved_out);

        int arfcn = band->earfcn_start;
        if (!nr_parse_int_label(line, "NR-ARFCN", &arfcn) &&
            !nr_parse_int_label(line, "DL_ARFCN", &arfcn) &&
            !nr_parse_int_label(line, "ARFCN", &arfcn)) {
            arfcn = band->earfcn_start;
        }
        if (arfcn < 0 || arfcn > 3279165) arfcn = band->earfcn_start;

        double raw_v = 0.0;
        double rsrp = -140.0, rsrq = -20.0, snr = 0.0;
        if (nr_parse_double_label(line, "RSRP", &raw_v) && nr_in_range(raw_v, -160.0, -10.0)) rsrp = raw_v;
        if (nr_parse_double_label(line, "RSRQ", &raw_v) && nr_in_range(raw_v, -40.0, 10.0)) rsrq = raw_v;
        if ((nr_parse_double_label(line, "SINR", &raw_v) || nr_parse_double_label(line, "SNR", &raw_v)) &&
            nr_in_range(raw_v, -30.0, 50.0)) {
            snr = raw_v;
        }

        memset(pending, 0, sizeof(*pending));
        pending->active = true;
        nr_init_scan_base(&pending->rec, mission, nearest, dist_m, band);
        pending->rec.pci = pci;
        pending->rec.earfcn = arfcn;
        pending->rec.freq_mhz = nr_arfcn_to_freq_mhz(arfcn);
        if (pending->rec.freq_mhz <= 0.0) pending->rec.freq_mhz = band->dl_freq_mhz;
        pending->rec.rsrp = rsrp;
        pending->rec.rsrq = rsrq;
        pending->rec.rssi = nr_in_range(rsrp + 15.0, -140.0, 0.0) ? (rsrp + 15.0) : -110.0;
        pending->rec.snr = snr;
    }

    if (pending->active) {
        char mcc[8] = {0}, mnc[8] = {0}, cid[32] = {0};
        bool updated = false;
        if (nr_parse_token_label(line, "MCC", mcc, sizeof(mcc)) && nr_is_digits_only(mcc, 3, 3)) {
            str_copy(pending->rec.mcc, sizeof(pending->rec.mcc), mcc);
            updated = true;
        }
        if (nr_parse_token_label(line, "MNC", mnc, sizeof(mnc)) && nr_is_digits_only(mnc, 2, 3)) {
            str_copy(pending->rec.mnc, sizeof(pending->rec.mnc), mnc);
            updated = true;
        }
        if ((nr_parse_token_label(line, "GCI", cid, sizeof(cid)) ||
             nr_parse_token_label(line, "Cell ID", cid, sizeof(cid)) ||
             nr_parse_token_label(line, "CID", cid, sizeof(cid))) &&
            nr_is_valid_cell_id(cid)) {
            str_copy(pending->rec.cell_id, sizeof(pending->rec.cell_id), cid);
            updated = true;
        }
        if (updated && strcmp(pending->rec.mcc, "000") != 0 &&
            strcmp(pending->rec.cell_id, "PENDING_SIB1") != 0) {
            nr_flush_pending(app, mission, nearest, gps, nr, pending, saved_out);
        }
    }
}

static void nr_drain_pipe(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                          double dist_m, const GpsTelemetry *gps, const BandRow *band,
                          const NrEngineInfo *nr, int fd, char *line, size_t line_cap,
                          size_t *line_len, NrPendingCell *pending, int *saved,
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
                    nr_parse_free5gran_line(app, mission, nearest, dist_m, gps, band, nr,
                                            line, pending, saved, last_err, last_err_cap);
                }
                *line_len = 0;
            } else if (*line_len + 1 < line_cap) {
                line[(*line_len)++] = c;
            } else {
                *line_len = 0;
            }
        }
    }
}

static int nr_scan_via_free5gran(AppState *app, const MissionRow *mission, const TowerRow *nearest,
                                 double dist_m, const GpsTelemetry *gps, const BandRow *band,
                                 const NrEngineInfo *nr) {
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        fprintf(stderr, "[nr] pipe() failed: %s\n", strerror(errno));
        fflush(stderr);
        return -1;
    }

    const char *bin = app->cfg.nr_sdr_bin[0] ? app->cfg.nr_sdr_bin : "free5GRAN";
    char *argv[3];
    argv[0] = (char *)bin;
    argv[1] = app->cfg.nr_cfg_path;
    argv[2] = NULL;

    int64_t start_ms = monotonic_ms();
    fprintf(stdout, "[nr] free5GRAN start band=%s bin=%s cfg=%s\n",
            band->band_name, bin, app->cfg.nr_cfg_path);
    fflush(stdout);

    pid_t pid = fork();
    if (pid < 0) {
        fprintf(stderr, "[nr] fork() failed: %s\n", strerror(errno));
        fflush(stderr);
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }
    if (pid == 0) {
        setpgid(0, 0);
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        if (nice(5) == -1) {
            /* Non-fatal */
        }
        execvp(argv[0], argv);
        _exit(127);
    }

    close(pipefd[1]);
    fcntl(pipefd[0], F_SETFL, O_NONBLOCK);

    char line[512];
    size_t line_len = 0;
    char last_err[220] = {0};
    NrPendingCell pending;
    memset(&pending, 0, sizeof(pending));
    int saved = 0;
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
                nr_drain_pipe(app, mission, nearest, dist_m, gps, band, nr, pipefd[0],
                              line, sizeof(line), &line_len, &pending, &saved,
                              last_err, sizeof(last_err), &eof);
                break;
            }
            continue;
        }

        nr_drain_pipe(app, mission, nearest, dist_m, gps, band, nr, pipefd[0],
                      line, sizeof(line), &line_len, &pending, &saved,
                      last_err, sizeof(last_err), &eof);
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            nr_drain_pipe(app, mission, nearest, dist_m, gps, band, nr, pipefd[0],
                          line, sizeof(line), &line_len, &pending, &saved,
                          last_err, sizeof(last_err), &eof);
            break;
        }
    }

    if (line_len > 0) {
        line[line_len] = '\0';
        nr_parse_free5gran_line(app, mission, nearest, dist_m, gps, band, nr,
                                line, &pending, &saved, last_err, sizeof(last_err));
    }
    nr_flush_pending(app, mission, nearest, gps, nr, &pending, &saved);
    close(pipefd[0]);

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
            snprintf(msg, sizeof(msg), "Failed to execute free5GRAN binary '%s' (exit 127)", bin);
        } else if (last_err[0]) {
            snprintf(msg, sizeof(msg), "free5GRAN %s exited code %d (%.160s)",
                     band->band_name, code, last_err);
        } else {
            snprintf(msg, sizeof(msg), "free5GRAN %s exited code %d", band->band_name, code);
        }
        nr_throttled_warn(app, mission->id, "NR_SDR", msg);
    } else if (wp == pid && WIFSIGNALED(status) && !timed_out) {
        exit_error = true;
        char msg[220];
        snprintf(msg, sizeof(msg), "free5GRAN %s killed by signal %d",
                 band->band_name, WTERMSIG(status));
        nr_throttled_warn(app, mission->id, "NR_SDR", msg);
    } else if (timed_out) {
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "free5GRAN %s scan timed out at %ds watchdog (reaped cleanly)",
                 band->band_name, CD_SCAN_TIMEOUT_SEC);
        nr_throttled_warn(app, mission->id, "NR_SDR", msg);
    }

    fprintf(stdout,
            "[nr] free5GRAN done band=%s cells=%d elapsed=%lldms timeout=%s err=%s\n",
            band->band_name, saved, (long long)elapsed_ms,
            timed_out ? "yes" : "no", exit_error ? "yes" : "no");
    fflush(stdout);

    if (exit_error && saved == 0) return -1;
    return saved;
}

/* ---------------- Public Dispatch API ---------------- */

bool nr_scanner_probe(AppState *app, const RfSourceInfo *rf, NrEngineInfo *out) {
    if (!app || !out) return false;
    NrEngineMode mode = app->cfg.nr_mode;

    if (mode == NR_MODE_OFF) {
        nr_engine_set_none(out);
        return false;
    }

    if (mode == NR_MODE_AUTO || mode == NR_MODE_MODEM) {
        if (nr_probe_modem(app, out)) return true;
        if (mode == NR_MODE_MODEM) {
            nr_engine_set_none(out);
            return false;
        }
    }

    if (mode == NR_MODE_AUTO || mode == NR_MODE_FREE5GRAN) {
        if (nr_probe_free5gran(app, rf, out)) return true;
    }

    nr_engine_set_none(out);
    return false;
}

int nr_scanner_scan_band(AppState *app,
                         const MissionRow *mission,
                         const TowerRow *nearest,
                         double dist_m,
                         const GpsTelemetry *gps,
                         const BandRow *band,
                         const RfSourceInfo *rf,
                         const NrEngineInfo *nr) {
    (void)rf;
    if (!app || !mission || !nearest || !gps || !band || !nr || !nr->available) {
        return -1;
    }

    switch (nr->kind) {
        case NR_ENGINE_MODEM_AT:
            return nr_scan_via_modem_at(app, mission, nearest, dist_m, gps, band, nr);
        case NR_ENGINE_FREE5GRAN:
            return nr_scan_via_free5gran(app, mission, nearest, dist_m, gps, band, nr);
        case NR_ENGINE_NONE:
        default:
            nr_throttled_warn(app, mission->id, "NR",
                              "5G NR band enabled but no NR engine detected (attach 5G AT modem or configure free5GRAN)");
            return -1;
    }
}
