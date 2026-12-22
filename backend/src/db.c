#include "daemon.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *col_str(sqlite3_stmt *stmt, int col) {
    const unsigned char *t = sqlite3_column_text(stmt, col);
    return t ? (const char *)t : "";
}

static int exec_sql_static(sqlite3 *db, const char *sql) {
    char *errmsg = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &errmsg);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "[db] SQL error: %s\n", errmsg ? errmsg : sqlite3_errmsg(db));
        sqlite3_free(errmsg);
    }
    return rc;
}

static void seed_regulatory_master_if_empty(sqlite3 *db) {
    /* Real Indonesian Kominfo MCC 510 PLMN registry (idempotent master seed on DB creation) */
    const char *ops_sql =
        "INSERT OR IGNORE INTO operators_master (name, short_name, mcc, mnc, color, logo_url, bands_json, active) VALUES"
        "('Telkomsel','Telkomsel','510','10','#EF4444','/assets/operators/telkomsel.png','[\"B1\",\"B3\",\"B8\",\"B40\",\"n40\"]',1),"
        "('Indosat Ooredoo Hutchison','Indosat','510','01','#F59E0B','/assets/operators/indosat.png','[\"B1\",\"B3\",\"B8\",\"n3\"]',1),"
        "('XL Axiata','XL Axiata','510','11','#0EA5E9','/assets/operators/xl.png','[\"B1\",\"B3\",\"B8\",\"n3\"]',1),"
        "('Smartfren','Smartfren','510','09','#E11D48','/assets/operators/smartfren.png','[\"B5\",\"B40\"]',1),"
        "('Tri (3 Indonesia)','Tri','510','89','#EC4899','/assets/operators/tri.png','[\"B1\",\"B3\"]',1),"
        "('AXIS','AXIS','510','08','#7C3AED','/assets/operators/axis.png','[\"B1\",\"B3\"]',1);";
    exec_sql_static(db, ops_sql);

    /* Migrate legacy ignored /assets/aistudio/ logo URLs on upgraded databases */
    const char *migrate_logos_sql =
        "UPDATE operators_master SET logo_url='/assets/operators/telkomsel.png' WHERE logo_url='/assets/aistudio/logo_telkomsel_86fc195f.png';"
        "UPDATE operators_master SET logo_url='/assets/operators/indosat.png' WHERE logo_url='/assets/aistudio/logo_indosat_21e8f26a.png';"
        "UPDATE operators_master SET logo_url='/assets/operators/xl.png' WHERE logo_url='/assets/aistudio/logo_xl_ab26eb22.png';"
        "UPDATE operators_master SET logo_url='/assets/operators/smartfren.png' WHERE logo_url='/assets/aistudio/logo_smartfrend_4964fdc1.png';"
        "UPDATE operators_master SET logo_url='/assets/operators/tri.png' WHERE logo_url='/assets/aistudio/logo_tri_e41bf844.png';"
        "UPDATE operators_master SET logo_url='/assets/operators/axis.png' WHERE logo_url='/assets/aistudio/logo_axis_b5af49b8.png';";
    exec_sql_static(db, migrate_logos_sql);

    /* Real Indonesian Kominfo / 3GPP 4G LTE & 5G NR band allocations (idempotent master seed) */
    const char *bands_sql =
        "INSERT OR IGNORE INTO bands_master (rat, band_name, dl_freq_mhz, earfcn_start, earfcn_end, bandwidth_mhz, mcc, mnc, operator_name, enabled) VALUES"
        "('LTE','B1',2140.0,0,599,20,'510','10','Telkomsel / IOH (Indosat & Tri) / XL & AXIS',1),"
        "('LTE','B3',1842.5,1200,1949,20,'510','01','Telkomsel / IOH (Indosat & Tri) / XL & AXIS',1),"
        "('LTE','B5',874.0,2400,2649,10,'510','09','Smartfren',1),"
        "('LTE','B8',942.5,3450,3799,10,'510','11','Telkomsel / Indosat / XL Axiata',1),"
        "('LTE','B40',2350.0,38650,39649,20,'510','10','Telkomsel / Smartfren',1),"
        "('NR','n40',2350.0,460000,480000,40,'510','10','Telkomsel 5G',0),"
        "('NR','n3',1842.5,361000,376000,20,'510','01','Indosat / XL 5G DSS',0);";
    exec_sql_static(db, bands_sql);
}

int db_open_and_init(AppState *app) {
    pthread_mutex_lock(&app->db_lock);

    if (sqlite3_open_v2(app->cfg.db_path, &app->db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        NULL) != SQLITE_OK) {
        fprintf(stderr, "[db] Failed to open %s: %s\n",
                app->cfg.db_path, app->db ? sqlite3_errmsg(app->db) : "out of memory");
        if (app->db) {
            sqlite3_close(app->db);
            app->db = NULL;
        }
        pthread_mutex_unlock(&app->db_lock);
        return -1;
    }

    sqlite3_busy_timeout(app->db, 5000);
    exec_sql_static(app->db, "PRAGMA journal_mode=WAL;");
    exec_sql_static(app->db, "PRAGMA synchronous=NORMAL;");
    exec_sql_static(app->db, "PRAGMA foreign_keys=ON;");
    exec_sql_static(app->db, "PRAGMA cache_size=-4000;");          /* 4 MB cap for 512 MB Pi Zero */
    exec_sql_static(app->db, "PRAGMA journal_size_limit=8388608;"); /* 8 MB WAL cap for SD safety */

    const char *schema_sql =
        "CREATE TABLE IF NOT EXISTS missions ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  name TEXT NOT NULL,"
        "  description TEXT NOT NULL DEFAULT '',"
        "  radius_m REAL NOT NULL DEFAULT 30.0,"
        "  status TEXT NOT NULL DEFAULT 'PLANNING',"
        "  drone_name TEXT NOT NULL DEFAULT 'Passive RF',"
        "  created_at TEXT NOT NULL,"
        "  updated_at TEXT NOT NULL"
        ");"
        "CREATE TABLE IF NOT EXISTS towers ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  mission_id INTEGER NOT NULL,"
        "  tower_id TEXT NOT NULL,"
        "  tower_name TEXT NOT NULL,"
        "  lat REAL NOT NULL,"
        "  lon REAL NOT NULL,"
        "  height_m REAL NOT NULL DEFAULT 35.0,"
        "  ring_notes TEXT NOT NULL DEFAULT '',"
        "  sequence_order INTEGER NOT NULL DEFAULT 1,"
        "  status TEXT NOT NULL DEFAULT 'PENDING',"
        "  FOREIGN KEY (mission_id) REFERENCES missions(id) ON DELETE CASCADE"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_towers_mission ON towers(mission_id);"
        "CREATE TABLE IF NOT EXISTS scans ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  mission_id INTEGER NOT NULL,"
        "  tower_id TEXT NOT NULL,"
        "  timestamp_utc TEXT NOT NULL,"
        "  mno TEXT NOT NULL,"
        "  mcc TEXT NOT NULL,"
        "  mnc TEXT NOT NULL,"
        "  rat TEXT NOT NULL,"
        "  band TEXT NOT NULL,"
        "  freq_mhz REAL NOT NULL,"
        "  earfcn INTEGER NOT NULL,"
        "  pci INTEGER NOT NULL,"
        "  cell_id TEXT NOT NULL,"
        "  rsrp REAL NOT NULL,"
        "  rsrq REAL NOT NULL,"
        "  rssi REAL NOT NULL,"
        "  snr REAL NOT NULL,"
        "  lat REAL NOT NULL,"
        "  lon REAL NOT NULL,"
        "  altitude_m REAL NOT NULL,"
        "  distance_to_tower_m REAL NOT NULL,"
        "  FOREIGN KEY (mission_id) REFERENCES missions(id) ON DELETE CASCADE"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_scans_mission ON scans(mission_id);"
        "CREATE INDEX IF NOT EXISTS idx_scans_tower ON scans(tower_id);"
        "CREATE INDEX IF NOT EXISTS idx_scans_ts ON scans(timestamp_utc DESC);"
        "CREATE TABLE IF NOT EXISTS mission_logs ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  mission_id INTEGER NOT NULL,"
        "  level TEXT NOT NULL,"
        "  stage TEXT NOT NULL,"
        "  message TEXT NOT NULL,"
        "  created_at TEXT NOT NULL,"
        "  FOREIGN KEY (mission_id) REFERENCES missions(id) ON DELETE CASCADE"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_logs_mission ON mission_logs(mission_id, created_at DESC);"
        "CREATE TABLE IF NOT EXISTS bands_master ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  rat TEXT NOT NULL,"
        "  band_name TEXT NOT NULL,"
        "  dl_freq_mhz REAL NOT NULL,"
        "  earfcn_start INTEGER NOT NULL,"
        "  earfcn_end INTEGER NOT NULL,"
        "  bandwidth_mhz INTEGER NOT NULL,"
        "  mcc TEXT NOT NULL DEFAULT '510',"
        "  mnc TEXT NOT NULL DEFAULT '10',"
        "  operator_name TEXT NOT NULL DEFAULT '',"
        "  enabled INTEGER NOT NULL DEFAULT 1,"
        "  UNIQUE(rat, band_name)"
        ");"
        "CREATE TABLE IF NOT EXISTS operators_master ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  name TEXT NOT NULL,"
        "  short_name TEXT NOT NULL,"
        "  mcc TEXT NOT NULL,"
        "  mnc TEXT NOT NULL,"
        "  color TEXT NOT NULL DEFAULT '#64748B',"
        "  logo_url TEXT,"
        "  bands_json TEXT NOT NULL DEFAULT '[\"B3\"]',"
        "  active INTEGER NOT NULL DEFAULT 1,"
        "  UNIQUE(mcc, mnc)"
        ");";

    if (exec_sql_static(app->db, schema_sql) != SQLITE_OK) {
        sqlite3_close(app->db);
        app->db = NULL;
        pthread_mutex_unlock(&app->db_lock);
        return -1;
    }

    seed_regulatory_master_if_empty(app->db);
    pthread_mutex_unlock(&app->db_lock);
    return 0;
}

void db_close(AppState *app) {
    pthread_mutex_lock(&app->db_lock);
    if (app->db) {
        sqlite3_wal_checkpoint_v2(app->db, NULL, SQLITE_CHECKPOINT_TRUNCATE, NULL, NULL);
        sqlite3_close(app->db);
        app->db = NULL;
    }
    pthread_mutex_unlock(&app->db_lock);
}

int db_log_event(AppState *app, int mission_id, const char *level, const char *stage, const char *msg) {
    if (mission_id <= 0) return 0;
    char now[32];
    utc_now_iso8601(now, sizeof(now));

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO mission_logs (mission_id, level, stage, message, created_at) VALUES (?, ?, ?, ?, ?);";
    int rc = sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, mission_id);
        sqlite3_bind_text(stmt, 2, level ? level : "INFO", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, stage ? stage : "SYS", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, msg ? msg : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, now, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    /* Bound log growth per mission so long drone flights cannot fill Pi Zero SD card */
    if (rc == SQLITE_DONE) {
        sqlite3_stmt *ps = NULL;
        const char *prune_sql =
            "DELETE FROM mission_logs WHERE mission_id = ? AND id NOT IN ("
            "  SELECT id FROM mission_logs WHERE mission_id = ? ORDER BY id DESC LIMIT ?"
            ");";
        if (sqlite3_prepare_v2(app->db, prune_sql, -1, &ps, NULL) == SQLITE_OK) {
            sqlite3_bind_int(ps, 1, mission_id);
            sqlite3_bind_int(ps, 2, mission_id);
            sqlite3_bind_int(ps, 3, CD_MAX_MISSION_LOGS);
            sqlite3_step(ps);
            sqlite3_finalize(ps);
        }
    } else {
        fprintf(stderr, "[db] Failed to insert mission_log: %s\n", sqlite3_errmsg(app->db));
    }
    pthread_mutex_unlock(&app->db_lock);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_get_active_mission(AppState *app, MissionRow *out) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    int found = -1;

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT id, name, description, radius_m, status, created_at, updated_at, drone_name "
        "FROM missions WHERE status = 'RUNNING' ORDER BY updated_at DESC LIMIT 1;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            out->id = sqlite3_column_int(stmt, 0);
            str_copy(out->name, sizeof(out->name), col_str(stmt, 1));
            str_copy(out->description, sizeof(out->description), col_str(stmt, 2));
            out->radius_m = sqlite3_column_double(stmt, 3);
            str_copy(out->status, sizeof(out->status), col_str(stmt, 4));
            str_copy(out->created_at, sizeof(out->created_at), col_str(stmt, 5));
            str_copy(out->updated_at, sizeof(out->updated_at), col_str(stmt, 6));
            str_copy(out->drone_name, sizeof(out->drone_name), col_str(stmt, 7));
            found = 0;
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    return found;
}

int db_get_mission_towers_array(AppState *app, int mission_id, TowerRow **out_rows, size_t *out_count) {
    *out_rows = NULL;
    *out_count = 0;
    TowerRow *arr = NULL;
    size_t len = 0, cap = 0;

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT id, mission_id, tower_id, tower_name, lat, lon, height_m, ring_notes, sequence_order, status "
        "FROM towers WHERE mission_id = ? ORDER BY sequence_order ASC, id ASC;";
    bool oom = false;
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, mission_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (len == cap) {
                size_t ncap = cap ? cap * 2 : 8;
                TowerRow *tmp = (TowerRow *)realloc(arr, ncap * sizeof(TowerRow));
                if (!tmp) {
                    oom = true;
                    break;
                }
                arr = tmp;
                cap = ncap;
            }
            TowerRow *r = &arr[len++];
            memset(r, 0, sizeof(*r));
            r->id = sqlite3_column_int(stmt, 0);
            r->mission_id = sqlite3_column_int(stmt, 1);
            str_copy(r->tower_id, sizeof(r->tower_id), col_str(stmt, 2));
            str_copy(r->tower_name, sizeof(r->tower_name), col_str(stmt, 3));
            r->lat = sqlite3_column_double(stmt, 4);
            r->lon = sqlite3_column_double(stmt, 5);
            r->height_m = sqlite3_column_double(stmt, 6);
            str_copy(r->ring_notes, sizeof(r->ring_notes), col_str(stmt, 7));
            r->sequence_order = sqlite3_column_int(stmt, 8);
            str_copy(r->status, sizeof(r->status), col_str(stmt, 9));
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_get_mission_towers_array prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    pthread_mutex_unlock(&app->db_lock);

    *out_rows = arr;
    *out_count = len;
    return oom ? -1 : 0;
}

int db_get_enabled_bands(AppState *app, const char *rat, BandRow **out_rows, size_t *out_count) {
    *out_rows = NULL;
    *out_count = 0;
    BandRow *arr = NULL;
    size_t len = 0, cap = 0;

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql = rat
        ? "SELECT id, rat, band_name, dl_freq_mhz, earfcn_start, earfcn_end, bandwidth_mhz, mcc, mnc, operator_name, enabled "
          "FROM bands_master WHERE enabled = 1 AND rat = ? ORDER BY id ASC;"
        : "SELECT id, rat, band_name, dl_freq_mhz, earfcn_start, earfcn_end, bandwidth_mhz, mcc, mnc, operator_name, enabled "
          "FROM bands_master WHERE enabled = 1 ORDER BY id ASC;";
    bool oom = false;
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (rat) sqlite3_bind_text(stmt, 1, rat, -1, SQLITE_TRANSIENT);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (len == cap) {
                size_t ncap = cap ? cap * 2 : 8;
                BandRow *tmp = (BandRow *)realloc(arr, ncap * sizeof(BandRow));
                if (!tmp) {
                    oom = true;
                    break;
                }
                arr = tmp;
                cap = ncap;
            }
            BandRow *b = &arr[len++];
            memset(b, 0, sizeof(*b));
            b->id = sqlite3_column_int(stmt, 0);
            str_copy(b->rat, sizeof(b->rat), col_str(stmt, 1));
            str_copy(b->band_name, sizeof(b->band_name), col_str(stmt, 2));
            b->dl_freq_mhz = sqlite3_column_double(stmt, 3);
            b->earfcn_start = sqlite3_column_int(stmt, 4);
            b->earfcn_end = sqlite3_column_int(stmt, 5);
            b->bandwidth_mhz = sqlite3_column_int(stmt, 6);
            str_copy(b->mcc, sizeof(b->mcc), col_str(stmt, 7));
            str_copy(b->mnc, sizeof(b->mnc), col_str(stmt, 8));
            str_copy(b->operator_name, sizeof(b->operator_name), col_str(stmt, 9));
            b->enabled = sqlite3_column_int(stmt, 10);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_get_enabled_bands prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    pthread_mutex_unlock(&app->db_lock);

    *out_rows = arr;
    *out_count = len;
    return oom ? -1 : 0;
}

int db_lookup_operator_name(AppState *app, const char *mcc, const char *mnc, char *out_name, size_t out_cap) {
    if (!mcc || !mnc || !out_name || out_cap == 0) return -1;
    out_name[0] = '\0';
    int found = -1;

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql = "SELECT name FROM operators_master WHERE mcc = ? AND mnc = ? LIMIT 1;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, mcc, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, mnc, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            str_copy(out_name, out_cap, col_str(stmt, 0));
            found = 0;
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    return found;
}

int db_insert_scan(AppState *app, const ScanInsert *s) {
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO scans (mission_id, tower_id, timestamp_utc, mno, mcc, mnc, rat, band, freq_mhz, "
        "earfcn, pci, cell_id, rsrp, rsrq, rssi, snr, lat, lon, altitude_m, distance_to_tower_m) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    int rc = sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, s->mission_id);
        sqlite3_bind_text(stmt, 2, s->tower_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, s->timestamp_utc, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, s->mno, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, s->mcc, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 6, s->mnc, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 7, s->rat, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 8, s->band, -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 9, s->freq_mhz);
        sqlite3_bind_int(stmt, 10, s->earfcn);
        sqlite3_bind_int(stmt, 11, s->pci);
        sqlite3_bind_text(stmt, 12, s->cell_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 13, s->rsrp);
        sqlite3_bind_double(stmt, 14, s->rsrq);
        sqlite3_bind_double(stmt, 15, s->rssi);
        sqlite3_bind_double(stmt, 16, s->snr);
        sqlite3_bind_double(stmt, 17, s->lat);
        sqlite3_bind_double(stmt, 18, s->lon);
        sqlite3_bind_double(stmt, 19, s->altitude_m);
        sqlite3_bind_double(stmt, 20, s->distance_to_tower_m);
        rc = sqlite3_step(stmt);
        if (rc != SQLITE_DONE) {
            fprintf(stderr, "[db] WARN: db_insert_scan step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_insert_scan prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    pthread_mutex_unlock(&app->db_lock);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_mark_tower_status(AppState *app, int mission_id, const char *tower_id, const char *status) {
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql = "UPDATE towers SET status = ? WHERE mission_id = ? AND tower_id = ?;";
    int rc = sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, status, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 2, mission_id);
        sqlite3_bind_text(stmt, 3, tower_id, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    return rc == SQLITE_DONE ? 0 : -1;
}

void db_checkpoint_wal(AppState *app) {
    pthread_mutex_lock(&app->db_lock);
    if (app->db) {
        int log_frames = 0, ckpt_frames = 0;
        int rc = sqlite3_wal_checkpoint_v2(app->db, NULL, SQLITE_CHECKPOINT_PASSIVE, &log_frames, &ckpt_frames);
        if (rc != SQLITE_OK && rc != SQLITE_BUSY) {
            fprintf(stderr, "[db] WARN: WAL checkpoint returned rc=%d: %s\n", rc, sqlite3_errmsg(app->db));
            fflush(stderr);
        }
    }
    pthread_mutex_unlock(&app->db_lock);
}

/* ---------------- JSON Serializers ---------------- */

void db_status_to_json(AppState *app, StrBuf *sb) {
    GpsTelemetry gps;
    SdrTelemetry sdr;
    NrTelemetry nr;
    PiHealthTelemetry pi;
    GeofenceState gf;
    char now[32];

    pthread_mutex_lock(&app->state_lock);
    gps = app->gps;
    sdr = app->sdr;
    nr = app->nr;
    pi = app->pi;
    gf = app->geofence;
    pthread_mutex_unlock(&app->state_lock);
    utc_now_iso8601(now, sizeof(now));

    sb_append(sb, "{\"gps\":{\"serial_port\":");
    sb_append_json_str(sb, gps.serial_port);
    sb_appendf(sb, ",\"baud_rate\":%d,\"fix_type\":", gps.baud_rate);
    sb_append_json_str(sb, gps.fix_type);
    sb_appendf(sb, ",\"satellites\":%d,\"hdop\":%.2f,\"lat\":%.6f,\"lon\":%.6f,"
                   "\"altitude_msl\":%.1f,\"speed_mps\":%.2f,\"heading_deg\":%.1f,"
                   "\"utc_timestamp\":",
               gps.satellites, gps.hdop, gps.lat, gps.lon,
               gps.altitude_msl, gps.speed_mps, gps.heading_deg);
    sb_append_json_str(sb, gps.utc_timestamp[0] ? gps.utc_timestamp : now);
    sb_append(sb, ",\"nmea_gga\":");
    sb_append_json_str(sb, gps.nmea_gga);
    sb_append(sb, ",\"nmea_rmc\":");
    sb_append_json_str(sb, gps.nmea_rmc);
    sb_append(sb, "},\"sdr\":{");
    sb_appendf(sb, "\"connected\":%s,\"device_name\":", sdr.connected ? "true" : "false");
    sb_append_json_str(sb, sdr.device_name);
    sb_append(sb, ",\"tuner\":");
    sb_append_json_str(sb, sdr.tuner);
    sb_append(sb, ",\"gain_mode\":");
    sb_append_json_str(sb, sdr.gain_mode);
    sb_appendf(sb, ",\"gain_db\":%.1f,\"sample_rate_msps\":%.3f,\"current_band\":",
               sdr.gain_db, sdr.sample_rate_msps);
    sb_append_json_str(sb, sdr.current_band);
    sb_appendf(sb, ",\"current_freq_mhz\":%.3f,\"decoder_state\":", sdr.current_freq_mhz);
    sb_append_json_str(sb, sdr.decoder_state);
    sb_append(sb, ",\"last_decoded_cell\":");
    sb_append_json_str(sb, sdr.last_decoded_cell);
    sb_append(sb, ",\"usb_bus\":");
    sb_append_json_str(sb, sdr.usb_bus);
    sb_appendf(sb, ",\"ppm_correction\":%d},\"nr\":{\"available\":%s,\"engine\":",
               sdr.ppm_correction, nr.available ? "true" : "false");
    sb_append_json_str(sb, nr.engine[0] ? nr.engine : "none");
    sb_append(sb, ",\"device_name\":");
    sb_append_json_str(sb, nr.device_name);
    sb_append(sb, ",\"transport\":");
    sb_append_json_str(sb, nr.transport);
    sb_append(sb, ",\"mode\":");
    sb_append_json_str(sb, nr.mode[0] ? nr.mode : "auto");
    sb_append(sb, ",\"state\":");
    sb_append_json_str(sb, nr.state[0] ? nr.state : "IDLE");
    sb_append(sb, ",\"last_decoded_cell\":");
    sb_append_json_str(sb, nr.last_decoded_cell);
    sb_append(sb, "},\"pi\":{\"hostname\":");
    sb_append_json_str(sb, pi.hostname);
    sb_append(sb, ",\"daemon_name\":");
    sb_append_json_str(sb, pi.daemon_name);
    sb_appendf(sb, ",\"cpu_load_pct\":%d,\"ram_used_mb\":%d,\"ram_total_mb\":%d,"
                   "\"disk_used_gb\":%.1f,\"disk_total_gb\":%.1f,\"sqlite_db_mb\":%.2f,"
                   "\"soc_temp_c\":%.1f,\"uptime_sec\":%llu,\"kernel\":",
               pi.cpu_load_pct, pi.ram_used_mb, pi.ram_total_mb,
               pi.disk_used_gb, pi.disk_total_gb, pi.sqlite_db_mb,
               pi.soc_temp_c, (unsigned long long)pi.uptime_sec);
    sb_append_json_str(sb, pi.kernel);
    sb_append(sb, "},\"geofence\":{\"active_mission_id\":");
    if (gf.active_mission_id > 0) sb_appendf(sb, "%d", gf.active_mission_id);
    else sb_append(sb, "null");
    sb_append(sb, ",\"nearest_tower_id\":");
    if (gf.nearest_tower_id[0]) sb_append_json_str(sb, gf.nearest_tower_id);
    else sb_append(sb, "null");
    sb_appendf(sb, ",\"distance_m\":%.1f,\"radius_m\":%.1f,\"state\":",
               gf.distance_m, gf.radius_m);
    sb_append_json_str(sb, gf.state[0] ? gf.state : "OUTSIDE");
    sb_appendf(sb, ",\"recording\":%s},\"stream_connected\":true,\"timestamp_utc\":",
               gf.recording ? "true" : "false");
    sb_append_json_str(sb, now);
    sb_append(sb, "}");
}

static void append_mission_row_json(sqlite3_stmt *stmt, StrBuf *sb) {
    sb_appendf(sb, "{\"id\":%d,\"name\":", sqlite3_column_int(stmt, 0));
    sb_append_json_str(sb, col_str(stmt, 1));
    sb_append(sb, ",\"description\":");
    sb_append_json_str(sb, col_str(stmt, 2));
    sb_appendf(sb, ",\"radius_m\":%.1f,\"status\":", sqlite3_column_double(stmt, 3));
    sb_append_json_str(sb, col_str(stmt, 4));
    sb_append(sb, ",\"created_at\":");
    sb_append_json_str(sb, col_str(stmt, 5));
    sb_append(sb, ",\"updated_at\":");
    sb_append_json_str(sb, col_str(stmt, 6));
    sb_append(sb, ",\"drone_name\":");
    sb_append_json_str(sb, col_str(stmt, 7));
    sb_append(sb, "}");
}

void db_missions_to_json(AppState *app, StrBuf *sb) {
    sb_append(sb, "[");
    bool first = true;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT id, name, description, radius_m, status, created_at, updated_at, drone_name "
        "FROM missions ORDER BY id DESC;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first) sb_append(sb, ",");
            first = false;
            append_mission_row_json(stmt, sb);
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    sb_append(sb, "]");
}

void db_towers_to_json(AppState *app, int mission_id_filter, StrBuf *sb) {
    sb_append(sb, "[");
    bool first = true;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql = mission_id_filter > 0
        ? "SELECT id, mission_id, tower_id, tower_name, lat, lon, height_m, ring_notes, sequence_order, status "
          "FROM towers WHERE mission_id = ? ORDER BY sequence_order ASC, id ASC;"
        : "SELECT id, mission_id, tower_id, tower_name, lat, lon, height_m, ring_notes, sequence_order, status "
          "FROM towers ORDER BY mission_id DESC, sequence_order ASC, id ASC;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        if (mission_id_filter > 0) sqlite3_bind_int(stmt, 1, mission_id_filter);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first) sb_append(sb, ",");
            first = false;
            sb_appendf(sb, "{\"id\":%d,\"mission_id\":%d,\"tower_id\":",
                       sqlite3_column_int(stmt, 0), sqlite3_column_int(stmt, 1));
            sb_append_json_str(sb, col_str(stmt, 2));
            sb_append(sb, ",\"tower_name\":");
            sb_append_json_str(sb, col_str(stmt, 3));
            sb_appendf(sb, ",\"lat\":%.6f,\"lon\":%.6f,\"height_m\":%.1f,\"ring_notes\":",
                       sqlite3_column_double(stmt, 4), sqlite3_column_double(stmt, 5),
                       sqlite3_column_double(stmt, 6));
            sb_append_json_str(sb, col_str(stmt, 7));
            sb_appendf(sb, ",\"sequence_order\":%d,\"status\":", sqlite3_column_int(stmt, 8));
            sb_append_json_str(sb, col_str(stmt, 9));
            sb_append(sb, "}");
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    sb_append(sb, "]");
}

void db_route_to_json(AppState *app, int mission_id, double start_lat, double start_lon, StrBuf *sb) {
    TowerRow *rows = NULL;
    size_t count = 0;
    db_get_mission_towers_array(app, mission_id, &rows, &count);

    bool *visited = count ? (bool *)calloc(count, sizeof(bool)) : NULL;
    if (count > 0 && !visited) {
        free(rows);
        sb_append(sb, "[]");
        return;
    }
    double cur_lat = start_lat;
    double cur_lon = start_lon;
    double cumulative = 0.0;

    sb_append(sb, "[");
    for (size_t step = 0; step < count; ++step) {
        size_t best_idx = 0;
        double best_dist = 1e18;
        bool found = false;
        for (size_t i = 0; i < count; ++i) {
            if (visited[i]) continue;
            double d = haversine_distance_m(cur_lat, cur_lon, rows[i].lat, rows[i].lon);
            if (d < best_dist) {
                best_dist = d;
                best_idx = i;
                found = true;
            }
        }
        if (!found) break;
        visited[best_idx] = true;
        cumulative += best_dist;
        TowerRow *t = &rows[best_idx];

        if (step > 0) sb_append(sb, ",");
        sb_appendf(sb, "{\"id\":%d,\"mission_id\":%d,\"tower_id\":", t->id, t->mission_id);
        sb_append_json_str(sb, t->tower_id);
        sb_append(sb, ",\"tower_name\":");
        sb_append_json_str(sb, t->tower_name);
        sb_appendf(sb, ",\"lat\":%.6f,\"lon\":%.6f,\"height_m\":%.1f,\"ring_notes\":",
                   t->lat, t->lon, t->height_m);
        sb_append_json_str(sb, t->ring_notes);
        sb_appendf(sb, ",\"sequence_order\":%d,\"status\":", t->sequence_order);
        sb_append_json_str(sb, t->status);
        sb_appendf(sb, ",\"computed_order\":%zu,\"distance_from_prev_m\":%.1f,"
                       "\"cumulative_distance_m\":%.1f}",
                   step + 1, best_dist, cumulative);

        cur_lat = t->lat;
        cur_lon = t->lon;
    }
    sb_append(sb, "]");

    free(visited);
    free(rows);
}

void db_logs_to_json(AppState *app, int mission_id, StrBuf *sb) {
    sb_append(sb, "[");
    bool first = true;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT id, mission_id, level, stage, message, created_at "
        "FROM mission_logs WHERE mission_id = ? ORDER BY id DESC LIMIT 300;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, mission_id);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first) sb_append(sb, ",");
            first = false;
            sb_appendf(sb, "{\"id\":%d,\"mission_id\":%d,\"level\":",
                       sqlite3_column_int(stmt, 0), sqlite3_column_int(stmt, 1));
            sb_append_json_str(sb, col_str(stmt, 2));
            sb_append(sb, ",\"stage\":");
            sb_append_json_str(sb, col_str(stmt, 3));
            sb_append(sb, ",\"message\":");
            sb_append_json_str(sb, col_str(stmt, 4));
            sb_append(sb, ",\"created_at\":");
            sb_append_json_str(sb, col_str(stmt, 5));
            sb_append(sb, "}");
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    sb_append(sb, "]");
}

void db_scans_to_json(AppState *app, const char *mission_id_str, const char *tower_id,
                      const char *rat, const char *search, const char *date_range, StrBuf *sb) {
    int mid = (mission_id_str && mission_id_str[0] && strcmp(mission_id_str, "all") != 0)
                  ? atoi(mission_id_str)
                  : 0;
    bool use_tower = (tower_id && tower_id[0] && strcmp(tower_id, "all") != 0);
    bool use_rat = (rat && rat[0] && strcmp(rat, "ALL") != 0);
    bool use_search = (search && search[0]);
    char like_pat[256] = {0};
    if (use_search) {
        size_t j = 0;
        like_pat[j++] = '%';
        for (size_t i = 0; search[i] && j + 3 < sizeof(like_pat); ++i) {
            if (search[i] == '%' || search[i] == '_' || search[i] == '\\') {
                like_pat[j++] = '\\';
            }
            like_pat[j++] = search[i];
        }
        like_pat[j++] = '%';
        like_pat[j] = '\0';
    }
    int days_back = 0;
    if (date_range) {
        if (strcmp(date_range, "24h") == 0) days_back = 1;
        else if (strcmp(date_range, "7d") == 0) days_back = 7;
        else if (strcmp(date_range, "30d") == 0) days_back = 30;
    }

    sb_append(sb, "[");
    bool first = true;

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT id, mission_id, tower_id, timestamp_utc, mno, mcc, mnc, rat, band, freq_mhz, "
        "earfcn, pci, cell_id, rsrp, rsrq, rssi, snr, lat, lon, altitude_m, distance_to_tower_m "
        "FROM scans WHERE 1=1 "
        "AND (?1 = 0 OR mission_id = ?1) "
        "AND (?2 = 0 OR tower_id = ?3) "
        "AND (?4 = 0 OR rat = ?5) "
        "AND (?6 = 0 OR (mno LIKE ?7 ESCAPE '\\' OR (mcc || '-' || mnc) LIKE ?7 ESCAPE '\\' OR tower_id LIKE ?7 ESCAPE '\\' OR cell_id LIKE ?7 ESCAPE '\\' OR band LIKE ?7 ESCAPE '\\')) "
        "AND (?8 = 0 OR timestamp_utc >= strftime('%Y-%m-%dT%H:%M:%SZ', 'now', ?9)) "
        "ORDER BY timestamp_utc DESC, id DESC LIMIT 1000;";

    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        char offset_str[24];
        snprintf(offset_str, sizeof(offset_str), "-%d days", days_back);
        sqlite3_bind_int(stmt, 1, mid);
        sqlite3_bind_int(stmt, 2, use_tower ? 1 : 0);
        sqlite3_bind_text(stmt, 3, use_tower ? tower_id : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 4, use_rat ? 1 : 0);
        sqlite3_bind_text(stmt, 5, use_rat ? rat : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 6, use_search ? 1 : 0);
        sqlite3_bind_text(stmt, 7, use_search ? like_pat : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 8, days_back > 0 ? 1 : 0);
        sqlite3_bind_text(stmt, 9, offset_str, -1, SQLITE_TRANSIENT);

        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first) sb_append(sb, ",");
            first = false;
            sb_appendf(sb, "{\"id\":%d,\"mission_id\":%d,\"tower_id\":",
                       sqlite3_column_int(stmt, 0), sqlite3_column_int(stmt, 1));
            sb_append_json_str(sb, col_str(stmt, 2));
            sb_append(sb, ",\"timestamp_utc\":");
            sb_append_json_str(sb, col_str(stmt, 3));
            sb_append(sb, ",\"mno\":");
            sb_append_json_str(sb, col_str(stmt, 4));
            sb_append(sb, ",\"mcc\":");
            sb_append_json_str(sb, col_str(stmt, 5));
            sb_append(sb, ",\"mnc\":");
            sb_append_json_str(sb, col_str(stmt, 6));
            sb_append(sb, ",\"rat\":");
            sb_append_json_str(sb, col_str(stmt, 7));
            sb_append(sb, ",\"band\":");
            sb_append_json_str(sb, col_str(stmt, 8));
            sb_appendf(sb, ",\"freq_mhz\":%.3f,\"earfcn\":%d,\"pci\":%d,\"cell_id\":",
                       sqlite3_column_double(stmt, 9), sqlite3_column_int(stmt, 10),
                       sqlite3_column_int(stmt, 11));
            sb_append_json_str(sb, col_str(stmt, 12));
            sb_appendf(sb, ",\"rsrp\":%.1f,\"rsrq\":%.1f,\"rssi\":%.1f,\"snr\":%.1f,"
                           "\"lat\":%.6f,\"lon\":%.6f,\"altitude_m\":%.1f,\"distance_to_tower_m\":%.1f}",
                       sqlite3_column_double(stmt, 13), sqlite3_column_double(stmt, 14),
                       sqlite3_column_double(stmt, 15), sqlite3_column_double(stmt, 16),
                       sqlite3_column_double(stmt, 17), sqlite3_column_double(stmt, 18),
                       sqlite3_column_double(stmt, 19), sqlite3_column_double(stmt, 20));
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    sb_append(sb, "]");
}

void db_bands_to_json(AppState *app, StrBuf *sb) {
    sb_append(sb, "[");
    bool first = true;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT id, rat, band_name, dl_freq_mhz, earfcn_start, earfcn_end, bandwidth_mhz, "
        "mcc, mnc, operator_name, enabled FROM bands_master ORDER BY id ASC;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first) sb_append(sb, ",");
            first = false;
            sb_appendf(sb, "{\"id\":%d,\"rat\":", sqlite3_column_int(stmt, 0));
            sb_append_json_str(sb, col_str(stmt, 1));
            sb_append(sb, ",\"band_name\":");
            sb_append_json_str(sb, col_str(stmt, 2));
            sb_appendf(sb, ",\"dl_freq_mhz\":%.3f,\"earfcn_start\":%d,\"earfcn_end\":%d,"
                           "\"bandwidth_mhz\":%d,\"mcc\":",
                       sqlite3_column_double(stmt, 3), sqlite3_column_int(stmt, 4),
                       sqlite3_column_int(stmt, 5), sqlite3_column_int(stmt, 6));
            sb_append_json_str(sb, col_str(stmt, 7));
            sb_append(sb, ",\"mnc\":");
            sb_append_json_str(sb, col_str(stmt, 8));
            sb_append(sb, ",\"operator_name\":");
            sb_append_json_str(sb, col_str(stmt, 9));
            sb_appendf(sb, ",\"enabled\":%s}", sqlite3_column_int(stmt, 10) ? "true" : "false");
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    sb_append(sb, "]");
}

void db_operators_to_json(AppState *app, StrBuf *sb) {
    sb_append(sb, "[");
    bool first = true;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    /* Real site counts calculated dynamically from SQLite scans table */
    const char *sql =
        "SELECT o.id, o.name, o.short_name, o.mcc, o.mnc, o.color, COALESCE(o.logo_url,''), "
        "o.bands_json, o.active, "
        "(SELECT COUNT(DISTINCT s.tower_id) FROM scans s WHERE s.mcc = o.mcc AND s.mnc = o.mnc) "
        "FROM operators_master o ORDER BY o.id ASC;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (!first) sb_append(sb, ",");
            first = false;
            sb_appendf(sb, "{\"id\":%d,\"name\":", sqlite3_column_int(stmt, 0));
            sb_append_json_str(sb, col_str(stmt, 1));
            sb_append(sb, ",\"short_name\":");
            sb_append_json_str(sb, col_str(stmt, 2));
            sb_append(sb, ",\"mcc\":");
            sb_append_json_str(sb, col_str(stmt, 3));
            sb_append(sb, ",\"mnc\":");
            sb_append_json_str(sb, col_str(stmt, 4));
            sb_append(sb, ",\"color\":");
            sb_append_json_str(sb, col_str(stmt, 5));
            const char *logo = col_str(stmt, 6);
            if (logo[0]) {
                sb_append(sb, ",\"logo_url\":");
                sb_append_json_str(sb, logo);
            }
            const char *bjson = col_str(stmt, 7);
            sb_append(sb, ",\"bands\":");
            sb_append(sb, (bjson[0] == '[') ? bjson : "[]");
            sb_appendf(sb, ",\"sites_count\":%d,\"active\":%s}",
                       sqlite3_column_int(stmt, 9),
                       sqlite3_column_int(stmt, 8) ? "true" : "false");
        }
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);
    sb_append(sb, "]");
}

/* ---------------- Mutations ---------------- */

int db_create_mission(AppState *app, const char *name, const char *desc, double radius_m, StrBuf *out_json) {
    if (!name || !name[0]) return -1;
    if (!isfinite(radius_m)) radius_m = 30.0;
    if (radius_m < 5.0) radius_m = 5.0;
    if (radius_m > 500.0) radius_m = 500.0;
    char now[32];
    utc_now_iso8601(now, sizeof(now));

    int new_id = -1;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO missions (name, description, radius_m, status, drone_name, created_at, updated_at) "
        "VALUES (?, ?, ?, 'PLANNING', 'Passive RF', ?, ?);";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, desc ? desc : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 3, radius_m);
        sqlite3_bind_text(stmt, 4, now, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, now, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_DONE) {
            new_id = (int)sqlite3_last_insert_rowid(app->db);
        } else {
            fprintf(stderr, "[db] WARN: db_create_mission step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_create_mission prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    if (new_id > 0 && out_json) {
        const char *q = "SELECT id, name, description, radius_m, status, created_at, updated_at, drone_name FROM missions WHERE id = ?;";
        if (sqlite3_prepare_v2(app->db, q, -1, &stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, new_id);
            if (sqlite3_step(stmt) == SQLITE_ROW) append_mission_row_json(stmt, out_json);
            sqlite3_finalize(stmt);
        }
    }
    pthread_mutex_unlock(&app->db_lock);

    if (new_id > 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "Created mission #%d (%s) with %.1fm geofence radius", new_id, name, radius_m);
        db_log_event(app, new_id, "INFO", "MISSION", msg);
    }
    return new_id > 0 ? 0 : -1;
}

int db_update_mission(AppState *app, int id, const char *name, bool has_name,
                      const char *desc, bool has_desc, double radius_m, bool has_radius,
                      const char *status, bool has_status, StrBuf *out_json) {
    char now[32];
    utc_now_iso8601(now, sizeof(now));
    if (has_radius) {
        if (!isfinite(radius_m)) radius_m = 30.0;
        if (radius_m < 5.0) radius_m = 5.0;
        if (radius_m > 500.0) radius_m = 500.0;
    }

    int changes = 0;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "UPDATE missions SET "
        "name = CASE WHEN ?1 = 1 THEN ?2 ELSE name END, "
        "description = CASE WHEN ?3 = 1 THEN ?4 ELSE description END, "
        "radius_m = CASE WHEN ?5 = 1 THEN ?6 ELSE radius_m END, "
        "status = CASE WHEN ?7 = 1 THEN ?8 ELSE status END, "
        "updated_at = ?9 WHERE id = ?10;";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, has_name ? 1 : 0);
        sqlite3_bind_text(stmt, 2, has_name && name ? name : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 3, has_desc ? 1 : 0);
        sqlite3_bind_text(stmt, 4, has_desc && desc ? desc : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 5, has_radius ? 1 : 0);
        sqlite3_bind_double(stmt, 6, radius_m);
        sqlite3_bind_int(stmt, 7, has_status ? 1 : 0);
        sqlite3_bind_text(stmt, 8, has_status && status ? status : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 9, now, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 10, id);
        if (sqlite3_step(stmt) == SQLITE_DONE) changes = sqlite3_changes(app->db);
        else {
            fprintf(stderr, "[db] WARN: db_update_mission step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_update_mission prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    if (changes > 0 && out_json) {
        const char *q = "SELECT id, name, description, radius_m, status, created_at, updated_at, drone_name FROM missions WHERE id = ?;";
        if (sqlite3_prepare_v2(app->db, q, -1, &stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, id);
            if (sqlite3_step(stmt) == SQLITE_ROW) append_mission_row_json(stmt, out_json);
            sqlite3_finalize(stmt);
        }
    }
    pthread_mutex_unlock(&app->db_lock);
    return changes > 0 ? 0 : -1;
}

int db_control_mission(AppState *app, int id, const char *action, StrBuf *out_json) {
    const char *next_status = NULL;
    const char *level = "INFO";
    const char *msg = NULL;

    if (strcmp(action, "start") == 0) {
        next_status = "RUNNING";
        msg = "Mission state -> RUNNING. Haversine geofence and modular RF/5G scanners armed.";
    } else if (strcmp(action, "pause") == 0) {
        next_status = "PAUSED";
        msg = "Mission state -> PAUSED. Holding current waypoint, RF/5G scanning paused.";
    } else if (strcmp(action, "stop") == 0) {
        next_status = "STOPPED";
        level = "WARN";
        msg = "Mission state -> STOPPED. Checkpointed SQLite WAL journal and idled RF/5G scanners.";
    } else {
        return -1;
    }

    char now[32];
    utc_now_iso8601(now, sizeof(now));

    int ok = -1;
    pthread_mutex_lock(&app->db_lock);
    if (strcmp(action, "start") == 0) {
        /* Pause any other running mission first so single RF dongle isn't contended */
        sqlite3_stmt *ps = NULL;
        if (sqlite3_prepare_v2(app->db,
                "UPDATE missions SET status = 'PAUSED', updated_at = ? WHERE id != ? AND status = 'RUNNING';",
                -1, &ps, NULL) == SQLITE_OK) {
            sqlite3_bind_text(ps, 1, now, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(ps, 2, id);
            sqlite3_step(ps);
            sqlite3_finalize(ps);
        }
    }

    sqlite3_stmt *us = NULL;
    if (sqlite3_prepare_v2(app->db,
            "UPDATE missions SET status = ?, updated_at = ? WHERE id = ?;",
            -1, &us, NULL) == SQLITE_OK) {
        sqlite3_bind_text(us, 1, next_status, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(us, 2, now, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(us, 3, id);
        int rc = sqlite3_step(us);
        if (rc == SQLITE_DONE && sqlite3_changes(app->db) > 0) ok = 0;
        else if (rc != SQLITE_DONE) {
            fprintf(stderr, "[db] WARN: db_control_mission step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(us);
    } else {
        fprintf(stderr, "[db] WARN: db_control_mission prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }

    if (ok == 0 && out_json) {
        sb_append(out_json, "{\"mission\":");
        sqlite3_stmt *qs = NULL;
        if (sqlite3_prepare_v2(app->db,
                "SELECT id, name, description, radius_m, status, created_at, updated_at, drone_name FROM missions WHERE id = ?;",
                -1, &qs, NULL) == SQLITE_OK) {
            sqlite3_bind_int(qs, 1, id);
            if (sqlite3_step(qs) == SQLITE_ROW) append_mission_row_json(qs, out_json);
            else sb_append(out_json, "null");
            sqlite3_finalize(qs);
        }
        sb_append(out_json, ",\"log\":{\"id\":0,\"mission_id\":");
        sb_appendf(out_json, "%d,\"level\":", id);
        sb_append_json_str(out_json, level);
        sb_append(out_json, ",\"stage\":\"CONTROL\",\"message\":");
        sb_append_json_str(out_json, msg);
        sb_append(out_json, ",\"created_at\":");
        sb_append_json_str(out_json, now);
        sb_append(out_json, "}}");
    }
    pthread_mutex_unlock(&app->db_lock);

    if (ok == 0) db_log_event(app, id, level, "CONTROL", msg);
    return ok;
}

int db_add_tower(AppState *app, int mission_id, const char *tower_id, const char *tower_name,
                 double lat, double lon, double height_m, const char *ring_notes, StrBuf *out_json) {
    if (mission_id <= 0 || !tower_id || !tower_id[0] || !tower_name || !tower_name[0]) return -1;
    if (!isfinite(lat) || !isfinite(lon) || lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return -1;
    }
    if (!isfinite(height_m) || height_m <= 0.0) height_m = 35.0;
    char tid_upper[64];
    size_t i = 0;
    for (; tower_id[i] && i + 1 < sizeof(tid_upper); ++i) {
        tid_upper[i] = (char)toupper((unsigned char)tower_id[i]);
    }
    tid_upper[i] = '\0';

    int new_id = -1;
    int next_seq = 1;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *cs = NULL;
    if (sqlite3_prepare_v2(app->db, "SELECT COALESCE(MAX(sequence_order), 0) + 1 FROM towers WHERE mission_id = ?;",
                           -1, &cs, NULL) == SQLITE_OK) {
        sqlite3_bind_int(cs, 1, mission_id);
        if (sqlite3_step(cs) == SQLITE_ROW) next_seq = sqlite3_column_int(cs, 0);
        sqlite3_finalize(cs);
    }

    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO towers (mission_id, tower_id, tower_name, lat, lon, height_m, ring_notes, sequence_order, status) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, 'PENDING');";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, mission_id);
        sqlite3_bind_text(stmt, 2, tid_upper, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, tower_name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 4, lat);
        sqlite3_bind_double(stmt, 5, lon);
        sqlite3_bind_double(stmt, 6, height_m > 0 ? height_m : 35.0);
        sqlite3_bind_text(stmt, 7, ring_notes ? ring_notes : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 8, next_seq);
        int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE) new_id = (int)sqlite3_last_insert_rowid(app->db);
        else {
            fprintf(stderr, "[db] WARN: db_add_tower step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_add_tower prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    pthread_mutex_unlock(&app->db_lock);

    if (new_id > 0) {
        if (out_json) {
            sb_appendf(out_json, "{\"id\":%d,\"mission_id\":%d,\"tower_id\":", new_id, mission_id);
            sb_append_json_str(out_json, tid_upper);
            sb_append(out_json, ",\"tower_name\":");
            sb_append_json_str(out_json, tower_name);
            sb_appendf(out_json, ",\"lat\":%.6f,\"lon\":%.6f,\"height_m\":%.1f,\"ring_notes\":",
                       lat, lon, height_m > 0 ? height_m : 35.0);
            sb_append_json_str(out_json, ring_notes ? ring_notes : "");
            sb_appendf(out_json, ",\"sequence_order\":%d,\"status\":\"PENDING\"}", next_seq);
        }
        char msg[256];
        snprintf(msg, sizeof(msg), "Added tower %s (%.5f, %.5f) — route recalculated", tid_upper, lat, lon);
        db_log_event(app, mission_id, "INFO", "TOWER", msg);
        return 0;
    }
    return -1;
}

int db_toggle_band(AppState *app, int band_id, bool enabled, StrBuf *out_json) {
    int ok = -1;
    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(app->db, "UPDATE bands_master SET enabled = ? WHERE id = ?;", -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, enabled ? 1 : 0);
        sqlite3_bind_int(stmt, 2, band_id);
        int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE && sqlite3_changes(app->db) > 0) ok = 0;
        else if (rc != SQLITE_DONE) {
            fprintf(stderr, "[db] WARN: db_toggle_band step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_toggle_band prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    if (ok == 0 && out_json) {
        const char *q =
            "SELECT id, rat, band_name, dl_freq_mhz, earfcn_start, earfcn_end, bandwidth_mhz, "
            "mcc, mnc, operator_name, enabled FROM bands_master WHERE id = ?;";
        if (sqlite3_prepare_v2(app->db, q, -1, &stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_int(stmt, 1, band_id);
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                sb_appendf(out_json, "{\"id\":%d,\"rat\":", sqlite3_column_int(stmt, 0));
                sb_append_json_str(out_json, col_str(stmt, 1));
                sb_append(out_json, ",\"band_name\":");
                sb_append_json_str(out_json, col_str(stmt, 2));
                sb_appendf(out_json, ",\"dl_freq_mhz\":%.3f,\"earfcn_start\":%d,\"earfcn_end\":%d,"
                                     "\"bandwidth_mhz\":%d,\"mcc\":",
                           sqlite3_column_double(stmt, 3), sqlite3_column_int(stmt, 4),
                           sqlite3_column_int(stmt, 5), sqlite3_column_int(stmt, 6));
                sb_append_json_str(out_json, col_str(stmt, 7));
                sb_append(out_json, ",\"mnc\":");
                sb_append_json_str(out_json, col_str(stmt, 8));
                sb_append(out_json, ",\"operator_name\":");
                sb_append_json_str(out_json, col_str(stmt, 9));
                sb_appendf(out_json, ",\"enabled\":%s}", sqlite3_column_int(stmt, 10) ? "true" : "false");
            }
            sqlite3_finalize(stmt);
        }
    }
    pthread_mutex_unlock(&app->db_lock);
    return ok;
}

int db_add_band(AppState *app, const char *rat, const char *band_name, double dl_freq_mhz,
                int earfcn_start, int earfcn_end, int bandwidth_mhz,
                const char *mcc, const char *mnc, const char *operator_name,
                bool enabled, StrBuf *out_json) {
    if (!band_name || !band_name[0]) return -1;
    if (!isfinite(dl_freq_mhz) || dl_freq_mhz <= 0.0) return -1;
    if (earfcn_start < 0 || earfcn_end < earfcn_start) return -1;
    const char *safe_rat = (rat && strcmp(rat, "NR") == 0) ? "NR" : "LTE";
    int new_id = -1;

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO bands_master (rat, band_name, dl_freq_mhz, earfcn_start, earfcn_end, "
        "bandwidth_mhz, mcc, mnc, operator_name, enabled) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, safe_rat, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, band_name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 3, dl_freq_mhz);
        sqlite3_bind_int(stmt, 4, earfcn_start);
        sqlite3_bind_int(stmt, 5, earfcn_end);
        sqlite3_bind_int(stmt, 6, bandwidth_mhz > 0 ? bandwidth_mhz : 20);
        sqlite3_bind_text(stmt, 7, mcc && mcc[0] ? mcc : "510", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 8, mnc && mnc[0] ? mnc : "10", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 9, operator_name ? operator_name : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 10, enabled ? 1 : 0);
        int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE) new_id = (int)sqlite3_last_insert_rowid(app->db);
        else {
            fprintf(stderr, "[db] WARN: db_add_band step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_add_band prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    pthread_mutex_unlock(&app->db_lock);

    if (new_id > 0 && out_json) {
        sb_appendf(out_json, "{\"id\":%d,\"rat\":", new_id);
        sb_append_json_str(out_json, safe_rat);
        sb_append(out_json, ",\"band_name\":");
        sb_append_json_str(out_json, band_name);
        sb_appendf(out_json, ",\"dl_freq_mhz\":%.3f,\"earfcn_start\":%d,\"earfcn_end\":%d,"
                             "\"bandwidth_mhz\":%d,\"mcc\":",
                   dl_freq_mhz, earfcn_start, earfcn_end, bandwidth_mhz > 0 ? bandwidth_mhz : 20);
        sb_append_json_str(out_json, mcc && mcc[0] ? mcc : "510");
        sb_append(out_json, ",\"mnc\":");
        sb_append_json_str(out_json, mnc && mnc[0] ? mnc : "10");
        sb_append(out_json, ",\"operator_name\":");
        sb_append_json_str(out_json, operator_name ? operator_name : "");
        sb_appendf(out_json, ",\"enabled\":%s}", enabled ? "true" : "false");
        return 0;
    }
    return -1;
}

static bool is_digits_len(const char *s, size_t min_len, size_t max_len) {
    if (!s) return false;
    size_t n = 0;
    for (; s[n]; ++n) {
        if (!isdigit((unsigned char)s[n])) return false;
    }
    return n >= min_len && n <= max_len;
}

int db_add_operator(AppState *app, const char *name, const char *short_name,
                    const char *mcc, const char *mnc, const char *color,
                    const char *logo_url, const char *bands_json, bool active,
                    StrBuf *out_json) {
    if (!name || !name[0] || !is_digits_len(mcc, 3, 3) || !is_digits_len(mnc, 2, 3)) return -1;
    const char *safe_bands = (bands_json && bands_json[0] == '[') ? bands_json : "[\"B3\"]";
    int new_id = -1;

    pthread_mutex_lock(&app->db_lock);
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO operators_master (name, short_name, mcc, mnc, color, logo_url, bands_json, active) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?);";
    if (sqlite3_prepare_v2(app->db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, short_name && short_name[0] ? short_name : name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, mcc, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, mnc, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, color && color[0] ? color : "#64748B", -1, SQLITE_TRANSIENT);
        if (logo_url && logo_url[0]) {
            sqlite3_bind_text(stmt, 6, logo_url, -1, SQLITE_TRANSIENT);
        } else {
            sqlite3_bind_null(stmt, 6);
        }
        sqlite3_bind_text(stmt, 7, safe_bands, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 8, active ? 1 : 0);
        int rc = sqlite3_step(stmt);
        if (rc == SQLITE_DONE) new_id = (int)sqlite3_last_insert_rowid(app->db);
        else {
            fprintf(stderr, "[db] WARN: db_add_operator step failed: %s\n", sqlite3_errmsg(app->db));
            fflush(stderr);
        }
        sqlite3_finalize(stmt);
    } else {
        fprintf(stderr, "[db] WARN: db_add_operator prepare failed: %s\n", sqlite3_errmsg(app->db));
        fflush(stderr);
    }
    pthread_mutex_unlock(&app->db_lock);

    if (new_id > 0 && out_json) {
        sb_appendf(out_json, "{\"id\":%d,\"name\":", new_id);
        sb_append_json_str(out_json, name);
        sb_append(out_json, ",\"short_name\":");
        sb_append_json_str(out_json, short_name && short_name[0] ? short_name : name);
        sb_append(out_json, ",\"mcc\":");
        sb_append_json_str(out_json, mcc);
        sb_append(out_json, ",\"mnc\":");
        sb_append_json_str(out_json, mnc);
        sb_append(out_json, ",\"color\":");
        sb_append_json_str(out_json, color && color[0] ? color : "#64748B");
        if (logo_url && logo_url[0]) {
            sb_append(out_json, ",\"logo_url\":");
            sb_append_json_str(out_json, logo_url);
        }
        sb_append(out_json, ",\"bands\":");
        sb_append(out_json, safe_bands);
        sb_appendf(out_json, ",\"sites_count\":0,\"active\":%s}", active ? "true" : "false");
        return 0;
    }
    return -1;
}

int db_seed_regulatory_defaults(AppState *app, StrBuf *out_json) {
    int op_total = 0;
    int band_total = 0;

    pthread_mutex_lock(&app->db_lock);
    if (!app->db) {
        pthread_mutex_unlock(&app->db_lock);
        return -1;
    }

    int before = sqlite3_total_changes(app->db);
    seed_regulatory_master_if_empty(app->db);
    int after = sqlite3_total_changes(app->db);
    int total_inserted = (after >= before) ? (after - before) : 0;

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(app->db, "SELECT COUNT(*) FROM operators_master;", -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) op_total = sqlite3_column_int(stmt, 0);
        sqlite3_finalize(stmt);
    }
    if (sqlite3_prepare_v2(app->db, "SELECT COUNT(*) FROM bands_master;", -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) band_total = sqlite3_column_int(stmt, 0);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(&app->db_lock);

    if (out_json) {
        sb_appendf(out_json,
                   "{\"seeded\":true,\"inserted\":%d,\"operators_count\":%d,\"bands_count\":%d}",
                   total_inserted, op_total, band_total);
    }
    return 0;
}
