#ifndef CELLULAR_DISCOVERY_DAEMON_H
#define CELLULAR_DISCOVERY_DAEMON_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sqlite3.h>
#include "rf_source.h"
#include "nr_scanner.h"

#define CD_DEFAULT_PORT        8080
#define CD_DEFAULT_WWW_DIR     "./www"
#define CD_DEFAULT_DB_PATH     "./cellular_discovery.db"
#define CD_DEFAULT_GPS_DEV     "/dev/ttyAMA0"
#define CD_DEFAULT_GPS_BAUD    0       /* 0 = auto-probe 9600, 115200, 38400, 57600 */
#define CD_DEFAULT_SDR_BIN     "srsran_cell_search"
#define CD_DEFAULT_SDR_GAIN_DB 45.0    /* numeric RF gain (dB) required by srsRAN_4G cell_search -g */
#define CD_DEFAULT_SCAN_FRAMES 200     /* bounded frames per EARFCN slice for Pi Zero responsiveness */
#define CD_EARFCN_WINDOW_STEP  50      /* scan wide bands in bounded slices to avoid 25s watchdog timeouts */
#define CD_MAX_BODY_BYTES      (512 * 1024) /* 512 KB cap for Pi Zero 512MB safety */
#define CD_MAX_MISSION_LOGS    2000    /* cap rows per mission to protect Pi Zero SD card */
#define CD_WAL_CHECKPOINT_SEC  60      /* passive WAL checkpoint cadence */
#define CD_EARTH_RADIUS_M      6371000.0
#define CD_DEFAULT_SAMPLE_RATE 1920000 /* 1.92 MSPS: exact 128-FFT LTE centering over 6 PRBs */
#define CD_SIB1_BURST_RATE     2400000 /* 2.40 MSPS: opportunistic SIB1 burst if USB allows */
#define CD_SCAN_TIMEOUT_SEC    25

/* ---------------- Data Structures ---------------- */

typedef struct GpsTelemetry {
    char serial_port[64];
    int baud_rate;
    char fix_type[16];     /* "NO FIX", "2D FIX", "3D FIX" */
    int satellites;
    double hdop;
    double lat;
    double lon;
    double altitude_msl;
    double speed_mps;
    double heading_deg;
    char utc_timestamp[32];
    char nmea_gga[128];
    char nmea_rmc[128];
    int64_t last_fix_ms;
    bool port_open;
    bool has_valid_fix;
} GpsTelemetry;

typedef struct {
    bool connected;
    char device_name[64];
    char tuner[64];
    char gain_mode[16];    /* "AUTO" or "MANUAL" */
    double gain_db;
    double sample_rate_msps;
    char current_band[16];
    double current_freq_mhz;
    char decoder_state[16]; /* "IDLE", "SEARCHING", "DECODING" */
    char last_decoded_cell[96];
    char usb_bus[64];
    int ppm_correction;
    bool srsran_available;
} SdrTelemetry;

typedef struct {
    char hostname[64];
    char daemon_name[32];
    int cpu_load_pct;
    int ram_used_mb;
    int ram_total_mb;
    double disk_used_gb;
    double disk_total_gb;
    double sqlite_db_mb;
    double soc_temp_c;
    uint64_t uptime_sec;
    char kernel[64];
} PiHealthTelemetry;

typedef struct {
    int active_mission_id; /* 0 if none */
    char nearest_tower_id[64];
    double distance_m;
    double radius_m;
    char state[16];        /* "INSIDE" or "OUTSIDE" */
    bool recording;
} GeofenceState;

typedef struct {
    char www_dir[256];
    char db_path[256];
    char gps_dev[64];
    int gps_baud;          /* 0 = auto-probe */
    char sdr_bin[128];
    RfSourceMode rf_mode;  /* auto (HackRF > RTL-SDR), hackrf, or rtlsdr */
    char sdr_device[32];   /* optional explicit srsRAN -d driver override */
    char sdr_args[128];    /* optional explicit srsRAN -a args override */
    double sdr_gain_db;    /* explicit gain in dB when has_gain_override=true */
    bool has_gain_override;
    int scan_frames;       /* -n frame count per EARFCN slice */
    int http_port;
    int ppm_correction;
    bool enable_sib1_burst;
    /* Modular 5G NR engine configuration */
    NrEngineMode nr_mode;   /* auto (modem > free5gran), modem, free5gran, off */
    char nr_modem_dev[64];  /* optional explicit USB serial AT device (e.g. /dev/ttyUSB2) */
    int nr_modem_baud;      /* AT modem baud rate (default 115200) */
    char nr_sdr_bin[128];   /* optional free5GRAN binary name/path */
    char nr_cfg_path[256];  /* optional free5GRAN libconfig file path (-C) */
} DaemonConfig;

typedef struct MissionRow {
    int id;
    char name[128];
    char description[512];
    double radius_m;
    char status[24];
    char created_at[32];
    char updated_at[32];
    char drone_name[64];
} MissionRow;

typedef struct TowerRow {
    int id;
    int mission_id;
    char tower_id[64];
    char tower_name[128];
    double lat;
    double lon;
    double height_m;
    char ring_notes[256];
    int sequence_order;
    char status[24];
} TowerRow;

typedef struct BandRow {
    int id;
    char rat[8];           /* "LTE" or "NR" */
    char band_name[16];
    double dl_freq_mhz;
    int earfcn_start;
    int earfcn_end;
    int bandwidth_mhz;
    char mcc[8];
    char mnc[8];
    char operator_name[128];
    int enabled;
} BandRow;

typedef struct {
    int mission_id;
    char tower_id[64];
    char timestamp_utc[32];
    char mno[96];
    char mcc[8];
    char mnc[8];
    char rat[8];
    char band[16];
    double freq_mhz;
    int earfcn;
    int pci;
    char cell_id[32];
    double rsrp;
    double rsrq;
    double rssi;
    double snr;
    double lat;
    double lon;
    double altitude_m;
    double distance_to_tower_m;
} ScanInsert;

typedef struct AppState {
    atomic_int running;
    DaemonConfig cfg;

    sqlite3 *db;
    pthread_mutex_t db_lock;

    pthread_mutex_t state_lock;
    GpsTelemetry gps;
    SdrTelemetry sdr;
    NrTelemetry nr;
    PiHealthTelemetry pi;
    GeofenceState geofence;

    pthread_t gps_thread;
    pthread_t sdr_thread;
    pthread_t health_thread;
} AppState;

/* ---------------- Utility / JSON ---------------- */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    bool oom;
} StrBuf;

void sb_init(StrBuf *sb, size_t initial_cap);
void sb_free(StrBuf *sb);
void sb_append_raw(StrBuf *sb, const char *s, size_t n);
void sb_append(StrBuf *sb, const char *s);
void sb_appendf(StrBuf *sb, const char *fmt, ...);
void sb_append_json_str(StrBuf *sb, const char *s);

bool json_get_string(const char *json, const char *key, char *out, size_t out_cap);
bool json_get_double(const char *json, const char *key, double *out);
bool json_get_int(const char *json, const char *key, int *out);
bool json_get_bool(const char *json, const char *key, bool *out);

double haversine_distance_m(double lat1, double lon1, double lat2, double lon2);
void utc_now_iso8601(char *buf, size_t cap);
int64_t monotonic_ms(void);
void str_copy(char *dst, size_t dst_cap, const char *src);

/* ---------------- Database (db.c) ---------------- */

int db_open_and_init(AppState *app);
void db_close(AppState *app);
int db_log_event(AppState *app, int mission_id, const char *level, const char *stage, const char *msg);
int db_get_active_mission(AppState *app, MissionRow *out);
int db_get_mission_towers_array(AppState *app, int mission_id, TowerRow **out_rows, size_t *out_count);
int db_get_enabled_bands(AppState *app, const char *rat, BandRow **out_rows, size_t *out_count);
int db_insert_scan(AppState *app, const ScanInsert *scan);
int db_lookup_operator_name(AppState *app, const char *mcc, const char *mnc, char *out_name, size_t out_cap);
int db_mark_tower_status(AppState *app, int mission_id, const char *tower_id, const char *status);
void db_checkpoint_wal(AppState *app);

/* JSON query builders */
void db_status_to_json(AppState *app, StrBuf *sb);
void db_missions_to_json(AppState *app, StrBuf *sb);
void db_towers_to_json(AppState *app, int mission_id_filter, StrBuf *sb);
void db_route_to_json(AppState *app, int mission_id, double start_lat, double start_lon, StrBuf *sb);
void db_logs_to_json(AppState *app, int mission_id, StrBuf *sb);
void db_scans_to_json(AppState *app, const char *mission_id_str, const char *tower_id,
                      const char *rat, const char *search, const char *date_range, StrBuf *sb);
void db_bands_to_json(AppState *app, StrBuf *sb);
void db_operators_to_json(AppState *app, StrBuf *sb);

/* Mutations (strictly parameterized) */
int db_create_mission(AppState *app, const char *name, const char *desc, double radius_m, StrBuf *out_json);
int db_update_mission(AppState *app, int id, const char *name, bool has_name,
                      const char *desc, bool has_desc, double radius_m, bool has_radius,
                      const char *status, bool has_status, StrBuf *out_json);
int db_control_mission(AppState *app, int id, const char *action, StrBuf *out_json);
int db_add_tower(AppState *app, int mission_id, const char *tower_id, const char *tower_name,
                 double lat, double lon, double height_m, const char *ring_notes, StrBuf *out_json);
int db_toggle_band(AppState *app, int band_id, bool enabled, StrBuf *out_json);
int db_add_band(AppState *app, const char *rat, const char *band_name, double dl_freq_mhz,
                int earfcn_start, int earfcn_end, int bandwidth_mhz,
                const char *mcc, const char *mnc, const char *operator_name,
                bool enabled, StrBuf *out_json);
int db_add_operator(AppState *app, const char *name, const char *short_name,
                    const char *mcc, const char *mnc, const char *color,
                    const char *logo_url, const char *bands_json, bool active,
                    StrBuf *out_json);
int db_seed_regulatory_defaults(AppState *app, StrBuf *out_json);

/* ---------------- Threads ---------------- */

void *gps_thread_main(void *arg);
void *sdr_thread_main(void *arg);
void *health_thread_main(void *arg);

/* ---------------- HTTP/SSE Server ---------------- */

struct MHD_Daemon *http_server_start(AppState *app);
void http_server_stop(struct MHD_Daemon *daemon);

#endif /* CELLULAR_DISCOVERY_DAEMON_H */
