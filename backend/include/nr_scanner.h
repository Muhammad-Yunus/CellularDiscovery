#ifndef CELLULAR_DISCOVERY_NR_SCANNER_H
#define CELLULAR_DISCOVERY_NR_SCANNER_H

#include <stdbool.h>
#include <stddef.h>

/* Forward declarations to avoid circular includes with daemon.h */
struct AppState;
struct MissionRow;
struct TowerRow;
struct GpsTelemetry;
struct BandRow;

typedef enum {
    NR_MODE_AUTO      = 0,
    NR_MODE_MODEM     = 1,
    NR_MODE_FREE5GRAN = 2,
    NR_MODE_OFF       = 3
} NrEngineMode;

typedef enum {
    NR_ENGINE_NONE      = 0,
    NR_ENGINE_MODEM_AT  = 1,
    NR_ENGINE_FREE5GRAN = 2
} NrEngineKind;

typedef struct {
    NrEngineKind kind;
    bool available;
    char id[24];          /* "modem_at", "free5gran", or "none" */
    char device_name[64]; /* e.g. "Quectel RM500Q-GL" or "free5GRAN (HackRF One)" */
    char transport[64];   /* e.g. "/dev/ttyUSB2 @ 115200" or "CLI /path/to/cfg" */
    bool supports_nsa;    /* True for 5G AT modem (EN-DC + SA), false for SA-only SDR */
    bool supports_sa;
} NrEngineInfo;

typedef struct {
    bool available;
    char engine[24];
    char device_name[64];
    char transport[64];
    char mode[16];            /* "auto", "modem", "free5gran", "off" */
    char state[16];           /* "IDLE", "SEARCHING", "DECODING" */
    char last_decoded_cell[96];
} NrTelemetry;

/* Parse CLI mode string ("auto", "modem", "free5gran", "off"); defaults to NR_MODE_AUTO */
NrEngineMode nr_parse_mode(const char *mode_str);
const char *nr_mode_name(NrEngineMode mode);

/*
 * 3GPP TS 38.104 Section 5.4.2.1 global frequency raster:
 * converts NR-ARFCN (0..3279165) to downlink frequency in MHz.
 * Returns 0.0 if out of range.
 */
double nr_arfcn_to_freq_mhz(int nr_arfcn);

/*
 * Probe available 5G NR backend engine according to mode:
 *   - NR_MODE_AUTO:      prefers 5G AT Modem (lightweight NSA+SA for Pi Zero 2 W)
 *                        over free5GRAN passive SA SDR adapter (requires wideband SDR)
 *   - NR_MODE_MODEM:     probes USB serial 5G AT modem only
 *   - NR_MODE_FREE5GRAN: checks free5GRAN binary + wideband SDR (+ optional config)
 *   - NR_MODE_OFF:       always returns false (NR scanning disabled)
 */
bool nr_scanner_probe(struct AppState *app, const RfSourceInfo *rf, NrEngineInfo *out);

/*
 * Execute a single bounded 5G NR scan cycle for an enabled NR band.
 * Inserts real decoded NR cells into SQLite via db_insert_scan().
 * Returns number of decoded NR cells stored, or -1 on non-fatal engine error.
 */
int nr_scanner_scan_band(struct AppState *app,
                         const struct MissionRow *mission,
                         const struct TowerRow *nearest,
                         double dist_m,
                         const struct GpsTelemetry *gps,
                         const struct BandRow *band,
                         const RfSourceInfo *rf,
                         const NrEngineInfo *nr);

/* Return a neutral descriptor when no 5G NR engine is available */
void nr_engine_set_none(NrEngineInfo *out);

#endif /* CELLULAR_DISCOVERY_NR_SCANNER_H */
