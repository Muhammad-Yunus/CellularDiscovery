#include "daemon.h"

#include <ctype.h>
#include <fcntl.h>
#include <limits.h>
#include <microhttpd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    char *body;
    size_t len;
    size_t cap;
    bool too_large;
    bool oom;
} ConnCtx;

typedef struct {
    AppState *app;
    int sent_initial;
} SseCtx;

static void add_security_headers(struct MHD_Response *resp) {
    MHD_add_response_header(resp, "X-Content-Type-Options", "nosniff");
    MHD_add_response_header(resp, "Referrer-Policy", "no-referrer");
}

static enum MHD_Result send_json(struct MHD_Connection *conn, unsigned int status, const char *json, size_t len) {
    if (!json) {
        static const char *fallback = "{\"error\":\"Internal memory error\"}";
        json = fallback;
        len = strlen(fallback);
        status = MHD_HTTP_INTERNAL_SERVER_ERROR;
    }
    struct MHD_Response *resp = MHD_create_response_from_buffer(len, (void *)json, MHD_RESPMEM_MUST_COPY);
    if (!resp) return MHD_NO;
    MHD_add_response_header(resp, "Content-Type", "application/json; charset=utf-8");
    MHD_add_response_header(resp, "Cache-Control", "no-store");
    add_security_headers(resp);
    enum MHD_Result ret = MHD_queue_response(conn, status, resp);
    MHD_destroy_response(resp);
    return ret;
}

static enum MHD_Result send_json_error(struct MHD_Connection *conn, unsigned int status, const char *msg) {
    StrBuf sb;
    sb_init(&sb, 128);
    sb_append(&sb, "{\"error\":");
    sb_append_json_str(&sb, msg);
    sb_append(&sb, "}");
    enum MHD_Result ret = send_json(conn, status, sb.data, sb.len);
    sb_free(&sb);
    return ret;
}

static const char *mime_for_path(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot) return "application/octet-stream";
    if (strcasecmp(dot, ".html") == 0) return "text/html; charset=utf-8";
    if (strcasecmp(dot, ".js") == 0 || strcasecmp(dot, ".mjs") == 0) return "application/javascript; charset=utf-8";
    if (strcasecmp(dot, ".css") == 0) return "text/css; charset=utf-8";
    if (strcasecmp(dot, ".json") == 0) return "application/json; charset=utf-8";
    if (strcasecmp(dot, ".png") == 0) return "image/png";
    if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0) return "image/jpeg";
    if (strcasecmp(dot, ".svg") == 0) return "image/svg+xml";
    if (strcasecmp(dot, ".ico") == 0) return "image/x-icon";
    if (strcasecmp(dot, ".woff2") == 0) return "font/woff2";
    return "application/octet-stream";
}

/* Strictly confined static file server for compiled React dist/ inside ./www */
static enum MHD_Result serve_static_file(AppState *app, struct MHD_Connection *conn, const char *url) {
    char root_real[PATH_MAX];
    if (!realpath(app->cfg.www_dir, root_real)) {
        fprintf(stderr, "[http] WARN: www directory not accessible: %s\n", app->cfg.www_dir);
        fflush(stderr);
        return send_json_error(conn, MHD_HTTP_NOT_FOUND, "www directory not found");
    }
    size_t root_len = strlen(root_real);

    /* Reject null bytes or raw traversal indicators before joining */
    const char *rel = url[0] == '/' ? url + 1 : url;
    if (rel[0] == '\0') rel = "index.html";

    char joined[PATH_MAX];
    if (snprintf(joined, sizeof(joined), "%s/%s", root_real, rel) >= (int)sizeof(joined)) {
        return send_json_error(conn, MHD_HTTP_URI_TOO_LONG, "path too long");
    }

    char resolved[PATH_MAX];
    struct stat st;
    bool ok = realpath(joined, resolved) != NULL &&
              strncmp(resolved, root_real, root_len) == 0 &&
              (resolved[root_len] == '/' || resolved[root_len] == '\0') &&
              stat(resolved, &st) == 0 &&
              S_ISREG(st.st_mode);

    if (!ok) {
        /* SPA fallback to index.html for client-side routes without file extension */
        if (strchr(rel, '.') == NULL) {
            char idx[PATH_MAX];
            snprintf(idx, sizeof(idx), "%s/index.html", root_real);
            if (realpath(idx, resolved) == NULL ||
                strncmp(resolved, root_real, root_len) != 0 ||
                resolved[root_len] != '/' ||
                stat(resolved, &st) != 0 || !S_ISREG(st.st_mode)) {
                return send_json_error(conn, MHD_HTTP_NOT_FOUND, "Frontend build missing in ./www");
            }
        } else {
            return send_json_error(conn, MHD_HTTP_NOT_FOUND, "Asset not found");
        }
    }

    if (st.st_size < 0) {
        return send_json_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "Invalid asset size");
    }
    int fd = open(resolved, O_RDONLY);
    if (fd < 0) return send_json_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "Cannot read asset");

    struct MHD_Response *resp = MHD_create_response_from_fd((size_t)st.st_size, fd);
    if (!resp) {
        close(fd);
        return MHD_NO;
    }
    MHD_add_response_header(resp, "Content-Type", mime_for_path(resolved));
    if (strstr(resolved, "/assets/")) {
        MHD_add_response_header(resp, "Cache-Control", "public, max-age=604800");
    } else {
        MHD_add_response_header(resp, "Cache-Control", "no-cache");
    }
    add_security_headers(resp);
    enum MHD_Result ret = MHD_queue_response(conn, MHD_HTTP_OK, resp);
    MHD_destroy_response(resp);
    return ret;
}

/* ---------------- Server-Sent Events (/api/stream) ---------------- */

static ssize_t sse_reader(void *cls, uint64_t pos, char *buf, size_t max) {
    (void)pos;
    SseCtx *s = (SseCtx *)cls;
    if (!atomic_load(&s->app->running)) return MHD_CONTENT_READER_END_OF_STREAM;

    if (s->sent_initial) {
        /* 1-second hardware telemetry cadence, interruptible on shutdown */
        for (int i = 0; i < 10 && atomic_load(&s->app->running); ++i) {
            usleep(100000);
        }
        if (!atomic_load(&s->app->running)) return MHD_CONTENT_READER_END_OF_STREAM;
    }
    s->sent_initial = 1;

    StrBuf sb;
    sb_init(&sb, 1024);
    sb_append(&sb, "data: ");
    db_status_to_json(s->app, &sb);
    sb_append(&sb, "\n\n");

    if (sb.oom || !sb.data) {
        fprintf(stderr, "[http] ERROR: SSE /api/stream out of memory while building snapshot\n");
        fflush(stderr);
        sb_free(&sb);
        return MHD_CONTENT_READER_END_WITH_ERROR;
    }
    if (sb.len > max) {
        fprintf(stderr, "[http] ERROR: SSE /api/stream payload overflow (%zu > %zu bytes)\n",
                sb.len, max);
        fflush(stderr);
        sb_free(&sb);
        return MHD_CONTENT_READER_END_WITH_ERROR;
    }
    memcpy(buf, sb.data, sb.len);
    size_t written = sb.len;
    sb_free(&sb);
    return (ssize_t)written;
}

static void sse_free(void *cls) {
    free(cls);
}

static enum MHD_Result handle_sse_stream(AppState *app, struct MHD_Connection *conn) {
    SseCtx *s = (SseCtx *)calloc(1, sizeof(SseCtx));
    if (!s) return MHD_NO;
    s->app = app;

    struct MHD_Response *resp =
        MHD_create_response_from_callback(MHD_SIZE_UNKNOWN, 16384, sse_reader, s, sse_free);
    if (!resp) {
        fprintf(stderr, "[http] ERROR: Failed to allocate SSE response object\n");
        fflush(stderr);
        free(s);
        return MHD_NO;
    }
    MHD_add_response_header(resp, "Content-Type", "text/event-stream; charset=utf-8");
    MHD_add_response_header(resp, "Cache-Control", "no-cache");
    MHD_add_response_header(resp, "Connection", "keep-alive");
    MHD_add_response_header(resp, "X-Accel-Buffering", "no");
    add_security_headers(resp);
    enum MHD_Result ret = MHD_queue_response(conn, MHD_HTTP_OK, resp);
    MHD_destroy_response(resp);
    return ret;
}

/* ---------------- Strict Bands Array Sanitizer ---------------- */

static void extract_sanitized_bands_json(const char *json, char *out, size_t out_cap) {
    StrBuf sb;
    sb_init(&sb, 128);
    const char *p = strstr(json, "\"bands\"");
    if (!p) {
        str_copy(out, out_cap, "[\"B3\"]");
        sb_free(&sb);
        return;
    }
    p = strchr(p, '[');
    if (!p) {
        str_copy(out, out_cap, "[\"B3\"]");
        sb_free(&sb);
        return;
    }
    p++;
    sb_append(&sb, "[");
    bool first = true;
    while (*p && *p != ']') {
        while (*p && (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n')) p++;
        if (*p == '"') {
            p++;
            char token[24];
            size_t ti = 0;
            while (*p && *p != '"' && ti + 1 < sizeof(token)) {
                if (isalnum((unsigned char)*p) || *p == '-' || *p == '_') {
                    token[ti++] = *p;
                }
                p++;
            }
            token[ti] = '\0';
            if (*p == '"') p++;
            if (ti > 0) {
                if (!first) sb_append(&sb, ",");
                first = false;
                sb_append_json_str(&sb, token);
            }
        } else {
            p++;
        }
    }
    if (first) sb_append(&sb, "\"B3\"");
    sb_append(&sb, "]");
    str_copy(out, out_cap, sb.data ? sb.data : "[\"B3\"]");
    sb_free(&sb);
}

/* ---------------- REST Route Dispatcher ---------------- */

static bool parse_strict_positive_int(const char *s, int *out) {
    if (!s || !s[0] || !isdigit((unsigned char)s[0])) return false;
    char *endptr = NULL;
    long v = strtol(s, &endptr, 10);
    if (endptr == s || *endptr != '\0' || v <= 0 || v > 2147483647L) return false;
    *out = (int)v;
    return true;
}

static bool is_safe_logo_url(const char *logo) {
    if (!logo || !logo[0]) return false;
    if (logo[0] == '/') return strstr(logo, "..") == NULL;
    if (strncmp(logo, "https://", 8) == 0 || strncmp(logo, "http://", 7) == 0) return true;
    if (strncmp(logo, "data:image/png;base64,", 22) == 0 ||
        strncmp(logo, "data:image/jpeg;base64,", 23) == 0 ||
        strncmp(logo, "data:image/jpg;base64,", 22) == 0 ||
        strncmp(logo, "data:image/webp;base64,", 23) == 0) {
        return true;
    }
    return false;
}

static enum MHD_Result handle_api(AppState *app, struct MHD_Connection *conn,
                                  const char *url, const char *method, const char *body) {
    StrBuf sb;
    sb_init(&sb, 512);
    unsigned int status = MHD_HTTP_OK;

    if (strcmp(url, "/api/stream") == 0 && strcmp(method, "GET") == 0) {
        sb_free(&sb);
        return handle_sse_stream(app, conn);
    }

    if (strcmp(url, "/api/status") == 0 && strcmp(method, "GET") == 0) {
        db_status_to_json(app, &sb);
        if (sb.oom) {
            fprintf(stderr, "[http] ERROR: OOM serializing GET /api/status\n");
            fflush(stderr);
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : MHD_HTTP_OK,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    if (strcmp(url, "/api/missions") == 0) {
        if (strcmp(method, "GET") == 0) {
            db_missions_to_json(app, &sb);
        } else if (strcmp(method, "POST") == 0 && body) {
            char name[128] = {0}, desc[512] = {0};
            double radius_m = 30.0;
            json_get_string(body, "name", name, sizeof(name));
            json_get_string(body, "description", desc, sizeof(desc));
            json_get_double(body, "radius_m", &radius_m);
            if (db_create_mission(app, name, desc, radius_m, &sb) == 0) status = MHD_HTTP_CREATED;
            else { sb_free(&sb); return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid mission payload"); }
        } else {
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_METHOD_NOT_ALLOWED, "Method not allowed");
        }
        if (sb.oom) {
            fprintf(stderr, "[http] ERROR: OOM serializing %s %s\n", method, url);
            fflush(stderr);
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : status,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    /* /api/missions/:id[/towers|/route|/logs|/control] */
    if (strncmp(url, "/api/missions/", 14) == 0) {
        const char *rest = url + 14;
        const char *slash = strchr(rest, '/');
        char id_buf[24] = {0};
        char sub[64] = {0};
        int parts = 0;
        if (slash) {
            size_t id_len = (size_t)(slash - rest);
            if (id_len == 0 || id_len >= sizeof(id_buf)) {
                sb_free(&sb);
                return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid mission ID");
            }
            memcpy(id_buf, rest, id_len);
            id_buf[id_len] = '\0';
            str_copy(sub, sizeof(sub), slash + 1);
            if (!sub[0] || strchr(sub, '/') != NULL) {
                sb_free(&sb);
                return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid mission sub-route");
            }
            parts = 2;
        } else {
            str_copy(id_buf, sizeof(id_buf), rest);
            parts = 1;
        }
        int mid = 0;
        if (!parse_strict_positive_int(id_buf, &mid)) {
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid mission ID");
        }

        if (parts == 1 && strcmp(method, "PUT") == 0 && body) {
            char name[128] = {0}, desc[512] = {0}, st[24] = {0};
            double radius_m = 30.0;
            bool hn = json_get_string(body, "name", name, sizeof(name));
            bool hd = json_get_string(body, "description", desc, sizeof(desc));
            bool hr = json_get_double(body, "radius_m", &radius_m);
            bool hs = json_get_string(body, "status", st, sizeof(st));
            if (db_update_mission(app, mid, name, hn, desc, hd, radius_m, hr, st, hs, &sb) != 0) {
                sb_free(&sb);
                return send_json_error(conn, MHD_HTTP_NOT_FOUND, "Mission not found");
            }
        } else if (parts == 2 && strcmp(sub, "control") == 0 && strcmp(method, "POST") == 0 && body) {
            char action[24] = {0};
            json_get_string(body, "action", action, sizeof(action));
            if (db_control_mission(app, mid, action, &sb) != 0) {
                sb_free(&sb);
                return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid action or mission ID");
            }
        } else if (parts == 2 && strcmp(sub, "towers") == 0) {
            if (strcmp(method, "GET") == 0) {
                db_towers_to_json(app, mid, &sb);
            } else if (strcmp(method, "POST") == 0 && body) {
                char tid[64] = {0}, tname[128] = {0}, notes[256] = {0};
                double lat = 0.0, lon = 0.0, height = 35.0;
                json_get_string(body, "tower_id", tid, sizeof(tid));
                json_get_string(body, "tower_name", tname, sizeof(tname));
                json_get_double(body, "lat", &lat);
                json_get_double(body, "lon", &lon);
                json_get_double(body, "height_m", &height);
                json_get_string(body, "ring_notes", notes, sizeof(notes));
                if (db_add_tower(app, mid, tid, tname, lat, lon, height, notes, &sb) == 0) {
                    status = MHD_HTTP_CREATED;
                } else {
                    sb_free(&sb);
                    return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid tower payload");
                }
            } else {
                sb_free(&sb);
                return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "POST requires JSON body or use GET");
            }
        } else if (parts == 2 && strcmp(sub, "route") == 0 && strcmp(method, "GET") == 0) {
            pthread_mutex_lock(&app->state_lock);
            double slat = app->gps.lat;
            double slon = app->gps.lon;
            pthread_mutex_unlock(&app->state_lock);
            db_route_to_json(app, mid, slat, slon, &sb);
        } else if (parts == 2 && strcmp(sub, "logs") == 0 && strcmp(method, "GET") == 0) {
            db_logs_to_json(app, mid, &sb);
        } else {
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_NOT_FOUND, "Route not found");
        }
        if (sb.oom) {
            fprintf(stderr, "[http] ERROR: OOM serializing %s %s\n", method, url);
            fflush(stderr);
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : status,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    if (strcmp(url, "/api/towers") == 0 && strcmp(method, "GET") == 0) {
        db_towers_to_json(app, 0, &sb);
        if (sb.oom) {
            fprintf(stderr, "[http] ERROR: OOM serializing GET /api/towers\n");
            fflush(stderr);
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : MHD_HTTP_OK,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    if (strcmp(url, "/api/scans") == 0 && strcmp(method, "GET") == 0) {
        const char *mid_q = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "mission_id");
        const char *twr_q = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "tower_id");
        const char *rat_q = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "rat");
        const char *src_q = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "search");
        const char *dr_q  = MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, "date_range");
        db_scans_to_json(app, mid_q, twr_q, rat_q, src_q, dr_q, &sb);
        if (sb.oom) {
            fprintf(stderr, "[http] ERROR: OOM serializing GET /api/scans\n");
            fflush(stderr);
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : MHD_HTTP_OK,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    if (strcmp(url, "/api/bands") == 0) {
        if (strcmp(method, "GET") == 0) {
            db_bands_to_json(app, &sb);
        } else if (strcmp(method, "POST") == 0 && body) {
            char rat[16] = "LTE", bname[24] = {0}, mcc[8] = "510", mnc[8] = "10", opname[128] = {0};
            double dl_freq = 1842.5;
            int es = 0, ee = 0, bw = 20;
            bool enabled = true;
            json_get_string(body, "rat", rat, sizeof(rat));
            json_get_string(body, "band_name", bname, sizeof(bname));
            json_get_double(body, "dl_freq_mhz", &dl_freq);
            json_get_int(body, "earfcn_start", &es);
            json_get_int(body, "earfcn_end", &ee);
            json_get_int(body, "bandwidth_mhz", &bw);
            json_get_string(body, "mcc", mcc, sizeof(mcc));
            json_get_string(body, "mnc", mnc, sizeof(mnc));
            json_get_string(body, "operator_name", opname, sizeof(opname));
            json_get_bool(body, "enabled", &enabled);
            if (db_add_band(app, rat, bname, dl_freq, es, ee, bw, mcc, mnc, opname, enabled, &sb) == 0) {
                status = MHD_HTTP_CREATED;
            } else {
                sb_free(&sb);
                return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid band payload");
            }
        } else {
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_METHOD_NOT_ALLOWED, "Use GET or POST with JSON body");
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : status,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    if (strncmp(url, "/api/bands/", 11) == 0) {
        if (strcmp(method, "PUT") != 0 || !body) {
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Use PUT with JSON body");
        }
        int bid = 0;
        bool enabled = false;
        if (!parse_strict_positive_int(url + 11, &bid) ||
            !json_get_bool(body, "enabled", &enabled) ||
            db_toggle_band(app, bid, enabled, &sb) != 0) {
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid band ID or payload");
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : MHD_HTTP_OK,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    if (strcmp(url, "/api/operators") == 0) {
        if (strcmp(method, "GET") == 0) {
            db_operators_to_json(app, &sb);
        } else if (strcmp(method, "POST") == 0 && body) {
            char name[128] = {0}, sname[64] = {0}, mcc[8] = "510", mnc[8] = {0}, color[16] = "#64748B";
            char *logo = NULL;
            char bands_json[256];
            bool active = true;
            json_get_string(body, "name", name, sizeof(name));
            json_get_string(body, "short_name", sname, sizeof(sname));
            json_get_string(body, "mcc", mcc, sizeof(mcc));
            json_get_string(body, "mnc", mnc, sizeof(mnc));
            json_get_string(body, "color", color, sizeof(color));
            if (strstr(body, "\"logo_url\"") != NULL) {
                logo = (char *)calloc(1, 350000);
                if (!logo) {
                    fprintf(stderr, "[http] ERROR: OOM allocating operator logo buffer (350 KB)\n");
                    fflush(stderr);
                    sb_free(&sb);
                    return send_json_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "Out of memory");
                }
                json_get_string(body, "logo_url", logo, 350000);
            }
            json_get_bool(body, "active", &active);
            extract_sanitized_bands_json(body, bands_json, sizeof(bands_json));

            const char *safe_logo = is_safe_logo_url(logo) ? logo : NULL;
            int rc = db_add_operator(app, name, sname, mcc, mnc, color,
                                     safe_logo, bands_json, active, &sb);
            free(logo);
            if (rc == 0) status = MHD_HTTP_CREATED;
            else {
                sb_free(&sb);
                return send_json_error(conn, MHD_HTTP_BAD_REQUEST, "Invalid or duplicate operator PLMN");
            }
        } else {
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_METHOD_NOT_ALLOWED, "Use GET or POST with JSON body");
        }
        enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : status,
                                      sb.oom ? NULL : sb.data, sb.len);
        sb_free(&sb);
        return r;
    }

    if (strcmp(url, "/api/registry/seed") == 0) {
        if (strcmp(method, "POST") == 0) {
            if (db_seed_regulatory_defaults(app, &sb) == 0) {
                if (sb.oom) {
                    fprintf(stderr, "[http] ERROR: OOM serializing POST /api/registry/seed\n");
                    fflush(stderr);
                }
                enum MHD_Result r = send_json(conn, sb.oom ? MHD_HTTP_INTERNAL_SERVER_ERROR : MHD_HTTP_OK,
                                              sb.oom ? NULL : sb.data, sb.len);
                sb_free(&sb);
                return r;
            }
            fprintf(stderr, "[http] ERROR: POST /api/registry/seed failed\n");
            fflush(stderr);
            sb_free(&sb);
            return send_json_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "Failed to seed regulatory master data");
        }
        sb_free(&sb);
        return send_json_error(conn, MHD_HTTP_METHOD_NOT_ALLOWED, "Use POST /api/registry/seed");
    }

    sb_free(&sb);
    return send_json_error(conn, MHD_HTTP_NOT_FOUND, "API endpoint not found");
}

static enum MHD_Result on_request(void *cls, struct MHD_Connection *conn,
                                  const char *url, const char *method,
                                  const char *version, const char *upload_data,
                                  size_t *upload_data_size, void **con_cls) {
    (void)version;
    AppState *app = (AppState *)cls;

    if (*con_cls == NULL) {
        ConnCtx *ctx = (ConnCtx *)calloc(1, sizeof(ConnCtx));
        if (!ctx) return MHD_NO;
        *con_cls = ctx;
        return MHD_YES;
    }

    ConnCtx *ctx = (ConnCtx *)(*con_cls);
    if (*upload_data_size > 0) {
        if (*upload_data_size > CD_MAX_BODY_BYTES || ctx->len > CD_MAX_BODY_BYTES - *upload_data_size) {
            ctx->too_large = true;
            *upload_data_size = 0;
            return MHD_YES;
        }
        size_t need = ctx->len + *upload_data_size + 1;
        if (need > ctx->cap) {
            size_t ncap = ctx->cap ? ctx->cap * 2 : 1024;
            while (ncap < need) ncap *= 2;
            char *tmp = (char *)realloc(ctx->body, ncap);
            if (!tmp) {
                ctx->oom = true;
                *upload_data_size = 0;
                return MHD_YES;
            }
            ctx->body = tmp;
            ctx->cap = ncap;
        }
        memcpy(ctx->body + ctx->len, upload_data, *upload_data_size);
        ctx->len += *upload_data_size;
        ctx->body[ctx->len] = '\0';
        *upload_data_size = 0;
        return MHD_YES;
    }

    if (ctx->oom) {
        fprintf(stderr, "[http] ERROR: Out of memory buffering request body for %s %s\n", method, url);
        fflush(stderr);
        return send_json_error(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, "Out of memory");
    }

    if (ctx->too_large) {
        fprintf(stderr, "[http] WARN: Rejected oversized payload (>512 KB) for %s %s\n", method, url);
        fflush(stderr);
        return send_json_error(conn, 413, "Payload exceeds 512 KB limit");
    }

    if (strncmp(url, "/api/", 5) == 0) {
        return handle_api(app, conn, url, method, ctx->body);
    }

    if (strcmp(method, "GET") != 0 && strcmp(method, "HEAD") != 0) {
        return send_json_error(conn, MHD_HTTP_METHOD_NOT_ALLOWED, "Method not allowed");
    }

    return serve_static_file(app, conn, url);
}

static void on_request_done(void *cls, struct MHD_Connection *conn, void **con_cls,
                            enum MHD_RequestTerminationCode toe) {
    (void)cls;
    (void)conn;
    (void)toe;
    ConnCtx *ctx = (ConnCtx *)(*con_cls);
    if (ctx) {
        free(ctx->body);
        free(ctx);
        *con_cls = NULL;
    }
}

struct MHD_Daemon *http_server_start(AppState *app) {
    struct MHD_Daemon *d = MHD_start_daemon(
        MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_THREAD_PER_CONNECTION,
        (uint16_t)app->cfg.http_port,
        NULL, NULL,
        &on_request, app,
        MHD_OPTION_NOTIFY_COMPLETED, &on_request_done, NULL,
        MHD_OPTION_CONNECTION_LIMIT, (unsigned int)16, /* conservative for Pi Zero RAM */
        MHD_OPTION_CONNECTION_MEMORY_LIMIT, (size_t)(64 * 1024),
        MHD_OPTION_CONNECTION_TIMEOUT, (unsigned int)60,
        MHD_OPTION_END);
    if (!d) {
        fprintf(stderr, "[http] ERROR: MHD_start_daemon failed on port %d (port busy or insufficient privileges?)\n",
                app->cfg.http_port);
        fflush(stderr);
    }
    return d;
}

void http_server_stop(struct MHD_Daemon *daemon) {
    if (daemon) MHD_stop_daemon(daemon);
}
