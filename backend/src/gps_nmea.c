#include "daemon.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static speed_t baud_to_speed(int baud) {
    switch (baud) {
        case 4800:   return B4800;
        case 9600:   return B9600;
        case 19200:  return B19200;
        case 38400:  return B38400;
        case 57600:  return B57600;
        case 115200: return B115200;
        default:     return B9600;
    }
}

static int open_uart(const char *dev, int baud) {
    int fd = open(dev, O_RDONLY | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return -1;

    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        close(fd);
        return -1;
    }

    speed_t sp = baud_to_speed(baud);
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
    tcflush(fd, TCIFLUSH);
    return fd;
}

static bool nmea_verify_checksum(const char *line) {
    if (!line || line[0] != '$') return false;
    unsigned char calc = 0;
    const char *p = line + 1;
    while (*p && *p != '*') {
        calc ^= (unsigned char)(*p++);
    }
    if (*p != '*' || !isxdigit((unsigned char)p[1]) || !isxdigit((unsigned char)p[2])) {
        return false;
    }
    unsigned int expected = 0;
    if (sscanf(p + 1, "%2x", &expected) != 1) return false;
    return calc == (unsigned char)expected;
}

/* Split NMEA line in-place (before '*') into comma-separated fields */
static int nmea_split(char *line, char *fields[], int max_fields) {
    char *star = strchr(line, '*');
    if (star) *star = '\0';
    int count = 0;
    char *p = line;
    while (count < max_fields) {
        fields[count++] = p;
        char *comma = strchr(p, ',');
        if (!comma) break;
        *comma = '\0';
        p = comma + 1;
    }
    return count;
}

static bool parse_dm_coord(const char *val, const char *hemi, double *out) {
    if (!val || !val[0] || !hemi || !hemi[0]) return false;
    double raw = strtod(val, NULL);
    if (!isfinite(raw)) return false;
    int deg = (int)(raw / 100.0);
    double mins = raw - (double)deg * 100.0;
    double dec = (double)deg + mins / 60.0;
    if (hemi[0] == 'S' || hemi[0] == 'W') dec = -dec;
    if (dec < -180.0 || dec > 180.0) return false;
    *out = dec;
    return true;
}

static void handle_gga(AppState *app, const char *raw_line, char *fields[], int nfields) {
    if (nfields < 10) return;
    int fix_quality = atoi(fields[6]);
    int sats = atoi(fields[7]);
    double hdop = fields[8][0] ? strtod(fields[8], NULL) : 99.9;
    double alt = fields[9][0] ? strtod(fields[9], NULL) : 0.0;
    double lat = 0.0, lon = 0.0;
    bool ok_lat = parse_dm_coord(fields[2], fields[3], &lat);
    bool ok_lon = parse_dm_coord(fields[4], fields[5], &lon);

    pthread_mutex_lock(&app->state_lock);
    str_copy(app->gps.nmea_gga, sizeof(app->gps.nmea_gga), raw_line);
    app->gps.satellites = sats;
    app->gps.hdop = isfinite(hdop) ? hdop : 99.9;

    if (fix_quality > 0 && ok_lat && ok_lon) {
        app->gps.lat = lat;
        app->gps.lon = lon;
        app->gps.altitude_msl = isfinite(alt) ? alt : 0.0;
        app->gps.has_valid_fix = true;
        app->gps.last_fix_ms = monotonic_ms();
        str_copy(app->gps.fix_type, sizeof(app->gps.fix_type),
                 (sats >= 4) ? "3D FIX" : "2D FIX");
    } else {
        app->gps.has_valid_fix = false;
        str_copy(app->gps.fix_type, sizeof(app->gps.fix_type), "NO FIX");
    }
    pthread_mutex_unlock(&app->state_lock);
}

static void handle_rmc(AppState *app, const char *raw_line, char *fields[], int nfields) {
    if (nfields < 10) return;
    bool active = (fields[2][0] == 'A');
    double knots = fields[7][0] ? strtod(fields[7], NULL) : 0.0;
    double course = fields[8][0] ? strtod(fields[8], NULL) : 0.0;
    double lat = 0.0, lon = 0.0;
    bool ok_lat = parse_dm_coord(fields[3], fields[4], &lat);
    bool ok_lon = parse_dm_coord(fields[5], fields[6], &lon);

    /* Build full UTC ISO-8601 timestamp from hhmmss + ddmmyy */
    char iso[32] = {0};
    if (strlen(fields[1]) >= 6 && strlen(fields[9]) == 6) {
        int hh = 0, mm = 0, ss = 0, dd = 0, mo = 0, yy = 0;
        if (sscanf(fields[1], "%2d%2d%2d", &hh, &mm, &ss) == 3 &&
            sscanf(fields[9], "%2d%2d%2d", &dd, &mo, &yy) == 3 &&
            mo >= 1 && mo <= 12 && dd >= 1 && dd <= 31) {
            snprintf(iso, sizeof(iso), "20%02d-%02d-%02dT%02d:%02d:%02dZ",
                     yy, mo, dd, hh, mm, ss);
        }
    }

    pthread_mutex_lock(&app->state_lock);
    str_copy(app->gps.nmea_rmc, sizeof(app->gps.nmea_rmc), raw_line);
    if (iso[0]) {
        str_copy(app->gps.utc_timestamp, sizeof(app->gps.utc_timestamp), iso);
    }
    if (active && ok_lat && ok_lon) {
        app->gps.lat = lat;
        app->gps.lon = lon;
        app->gps.speed_mps = isfinite(knots) ? knots * 0.514444 : 0.0;
        app->gps.heading_deg = isfinite(course) ? course : 0.0;
        app->gps.has_valid_fix = true;
        app->gps.last_fix_ms = monotonic_ms();
        if (strcmp(app->gps.fix_type, "NO FIX") == 0) {
            str_copy(app->gps.fix_type, sizeof(app->gps.fix_type),
                     app->gps.satellites >= 4 ? "3D FIX" : "2D FIX");
        }
    }
    pthread_mutex_unlock(&app->state_lock);
}

static bool process_nmea_line(AppState *app, const char *raw) {
    if (!nmea_verify_checksum(raw)) return false;
    char copy[256];
    str_copy(copy, sizeof(copy), raw);
    char *fields[24];
    int nfields = nmea_split(copy, fields, 24);
    if (nfields < 1) return false;

    const char *id = fields[0];
    if (strlen(id) >= 6 && strcmp(id + 3, "GGA") == 0) {
        handle_gga(app, raw, fields, nfields);
        return true;
    }
    if (strlen(id) >= 6 && strcmp(id + 3, "RMC") == 0) {
        handle_rmc(app, raw, fields, nfields);
        return true;
    }
    return true;
}

void *gps_thread_main(void *arg) {
    AppState *app = (AppState *)arg;
    /* u-blox NEO-M8N factory default is 9600; probe higher configured bauds automatically */
    const int probe_bauds[] = { 9600, 115200, 38400, 57600 };
    const size_t num_probe = sizeof(probe_bauds) / sizeof(probe_bauds[0]);
    size_t probe_idx = 0;

    pthread_mutex_lock(&app->state_lock);
    str_copy(app->gps.serial_port, sizeof(app->gps.serial_port), app->cfg.gps_dev);
    str_copy(app->gps.fix_type, sizeof(app->gps.fix_type), "NO FIX");
    app->gps.hdop = 99.9;
    app->gps.baud_rate = app->cfg.gps_baud > 0 ? app->cfg.gps_baud : 9600;
    pthread_mutex_unlock(&app->state_lock);

    while (app->running) {
        int baud = app->cfg.gps_baud > 0 ? app->cfg.gps_baud : probe_bauds[probe_idx % num_probe];
        int fd = open_uart(app->cfg.gps_dev, baud);
        if (fd < 0) {
            pthread_mutex_lock(&app->state_lock);
            app->gps.port_open = false;
            app->gps.has_valid_fix = false;
            str_copy(app->gps.fix_type, sizeof(app->gps.fix_type), "NO FIX");
            pthread_mutex_unlock(&app->state_lock);
            sleep(2);
            continue;
        }

        pthread_mutex_lock(&app->state_lock);
        app->gps.port_open = true;
        app->gps.baud_rate = baud;
        pthread_mutex_unlock(&app->state_lock);

        char line[256];
        size_t line_len = 0;
        bool seen_valid_nmea = false;
        int64_t opened_ms = monotonic_ms();

        while (app->running) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(fd, &rfds);
            struct timeval tv = { 1, 0 };
            int rv = select(fd + 1, &rfds, NULL, NULL, &tv);

            if (rv < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (rv == 0) {
                /* Stale fix check: if no valid fix update for > 6s, drop back to NO FIX */
                pthread_mutex_lock(&app->state_lock);
                if (app->gps.has_valid_fix && (monotonic_ms() - app->gps.last_fix_ms > 6000)) {
                    app->gps.has_valid_fix = false;
                    str_copy(app->gps.fix_type, sizeof(app->gps.fix_type), "NO FIX");
                }
                pthread_mutex_unlock(&app->state_lock);

                /* Auto-baud switch if no valid NMEA sentence received within 3.5s */
                if (app->cfg.gps_baud == 0 && !seen_valid_nmea &&
                    (monotonic_ms() - opened_ms > 3500)) {
                    probe_idx++;
                    break;
                }
                continue;
            }

            char buf[256];
            ssize_t n = read(fd, buf, sizeof(buf));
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
                    if (line_len > 6 && line[0] == '$') {
                        if (process_nmea_line(app, line)) {
                            seen_valid_nmea = true;
                        }
                    }
                    line_len = 0;
                } else if (line_len + 1 < sizeof(line)) {
                    if (line_len == 0 && c != '$') continue; /* sync to sentence start */
                    line[line_len++] = c;
                } else {
                    line_len = 0; /* overflow reset */
                }
            }
        }

        close(fd);
    }

    return NULL;
}
