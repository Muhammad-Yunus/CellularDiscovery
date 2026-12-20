#include "daemon.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void str_copy(char *dst, size_t dst_cap, const char *src) {
    if (!dst || dst_cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_cap) len = dst_cap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

double haversine_distance_m(double lat1, double lon1, double lat2, double lon2) {
    const double deg_to_rad = 3.14159265358979323846 / 180.0;
    double dlat = (lat2 - lat1) * deg_to_rad;
    double dlon = (lon2 - lon1) * deg_to_rad;
    double rlat1 = lat1 * deg_to_rad;
    double rlat2 = lat2 * deg_to_rad;
    double a = sin(dlat / 2.0) * sin(dlat / 2.0) +
               cos(rlat1) * cos(rlat2) * sin(dlon / 2.0) * sin(dlon / 2.0);
    double c = 2.0 * atan2(sqrt(a), sqrt(1.0 - a < 0.0 ? 0.0 : 1.0 - a));
    return CD_EARTH_RADIUS_M * c;
}

void utc_now_iso8601(char *buf, size_t cap) {
    time_t now = time(NULL);
    struct tm tm_utc;
    gmtime_r(&now, &tm_utc);
    strftime(buf, cap, "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
}

int64_t monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
}

/* ---------------- Dynamic Safe String Buffer ---------------- */

void sb_init(StrBuf *sb, size_t initial_cap) {
    if (initial_cap < 128) initial_cap = 128;
    sb->data = (char *)malloc(initial_cap);
    sb->len = 0;
    sb->cap = sb->data ? initial_cap : 0;
    sb->oom = (sb->data == NULL);
    if (sb->data) sb->data[0] = '\0';
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
    sb->oom = false;
}

static bool sb_reserve(StrBuf *sb, size_t extra) {
    if (sb->oom) return false;
    size_t needed = sb->len + extra + 1;
    if (needed <= sb->cap) return true;
    size_t new_cap = sb->cap ? sb->cap * 2 : 256;
    while (new_cap < needed) {
        if (new_cap > (16U * 1024U * 1024U)) {
            sb->oom = true;
            return false;
        }
        new_cap *= 2;
    }
    char *tmp = (char *)realloc(sb->data, new_cap);
    if (!tmp) {
        sb->oom = true;
        return false;
    }
    sb->data = tmp;
    sb->cap = new_cap;
    return true;
}

void sb_append_raw(StrBuf *sb, const char *s, size_t n) {
    if (!s || n == 0) return;
    if (!sb_reserve(sb, n)) return;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void sb_append(StrBuf *sb, const char *s) {
    if (!s) return;
    sb_append_raw(sb, s, strlen(s));
}

void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    if (sb->oom) return;
    va_list ap, ap_copy;
    va_start(ap, fmt);
    va_copy(ap_copy, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap_copy);
        return;
    }
    if (!sb_reserve(sb, (size_t)n)) {
        va_end(ap_copy);
        return;
    }
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap_copy);
    va_end(ap_copy);
    sb->len += (size_t)n;
}

void sb_append_json_str(StrBuf *sb, const char *s) {
    sb_append_raw(sb, "\"", 1);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
            switch (*p) {
                case '"':  sb_append_raw(sb, "\\\"", 2); break;
                case '\\': sb_append_raw(sb, "\\\\", 2); break;
                case '\b': sb_append_raw(sb, "\\b", 2);  break;
                case '\f': sb_append_raw(sb, "\\f", 2);  break;
                case '\n': sb_append_raw(sb, "\\n", 2);  break;
                case '\r': sb_append_raw(sb, "\\r", 2);  break;
                case '\t': sb_append_raw(sb, "\\t", 2);  break;
                default:
                    if (*p < 0x20) {
                        sb_appendf(sb, "\\u%04x", (unsigned int)*p);
                    } else {
                        sb_append_raw(sb, (const char *)p, 1);
                    }
                    break;
            }
        }
    }
    sb_append_raw(sb, "\"", 1);
}

/* ---------------- Strict Minimal JSON Field Parser ---------------- */

static const char *find_json_value(const char *json, const char *key) {
    if (!json || !key) return NULL;
    char needle[96];
    int n = snprintf(needle, sizeof(needle), "\"%s\"", key);
    if (n <= 0 || (size_t)n >= sizeof(needle)) return NULL;

    const char *p = json;
    bool in_str = false;
    bool esc = false;
    while (*p) {
        if (in_str) {
            if (esc) {
                esc = false;
            } else if (*p == '\\') {
                esc = true;
            } else if (*p == '"') {
                in_str = false;
            }
            p++;
            continue;
        }
        if (*p == '"') {
            if (strncmp(p, needle, (size_t)n) == 0) {
                const char *after = p + n;
                while (*after && isspace((unsigned char)*after)) after++;
                if (*after == ':') {
                    after++;
                    while (*after && isspace((unsigned char)*after)) after++;
                    return after;
                }
            }
            in_str = true;
        }
        p++;
    }
    return NULL;
}

bool json_get_string(const char *json, const char *key, char *out, size_t out_cap) {
    if (!out || out_cap == 0) return false;
    const char *v = find_json_value(json, key);
    if (!v || *v != '"') return false;
    v++;
    size_t i = 0;
    while (*v && *v != '"' && i + 1 < out_cap) {
        if (*v == '\\' && v[1] != '\0') {
            v++;
            switch (*v) {
                case 'n': out[i++] = '\n'; break;
                case 'r': out[i++] = '\r'; break;
                case 't': out[i++] = '\t'; break;
                case '"': out[i++] = '"';  break;
                case '\\': out[i++] = '\\'; break;
                case '/': out[i++] = '/';  break;
                default: out[i++] = *v;    break;
            }
            v++;
        } else {
            out[i++] = *v++;
        }
    }
    out[i] = '\0';
    return true;
}

bool json_get_double(const char *json, const char *key, double *out) {
    if (!out) return false;
    const char *v = find_json_value(json, key);
    if (!v) return false;
    char *endptr = NULL;
    double val = strtod(v, &endptr);
    if (endptr == v || !isfinite(val)) return false;
    *out = val;
    return true;
}

bool json_get_int(const char *json, const char *key, int *out) {
    double d = 0.0;
    if (!json_get_double(json, key, &d)) return false;
    *out = (int)d;
    return true;
}

bool json_get_bool(const char *json, const char *key, bool *out) {
    if (!out) return false;
    const char *v = find_json_value(json, key);
    if (!v) return false;
    if (strncmp(v, "true", 4) == 0) {
        *out = true;
        return true;
    }
    if (strncmp(v, "false", 5) == 0) {
        *out = false;
        return true;
    }
    return false;
}
