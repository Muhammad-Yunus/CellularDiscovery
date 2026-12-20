#ifndef CELLULAR_DISCOVERY_RF_SOURCE_H
#define CELLULAR_DISCOVERY_RF_SOURCE_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    RF_MODE_AUTO   = 0,
    RF_MODE_HACKRF = 1,
    RF_MODE_RTLSDR = 2
} RfSourceMode;

typedef enum {
    RF_SOURCE_NONE   = 0,
    RF_SOURCE_HACKRF = 1,
    RF_SOURCE_RTLSDR = 2
} RfSourceKind;

typedef struct {
    RfSourceKind kind;
    bool present;
    char id[16];            /* "hackrf", "rtlsdr", or "none" */
    char device_name[64];   /* "HackRF One" or "RTL-SDR Blog V3" */
    char tuner[64];         /* "MAX2837 (20 MHz)" or "Rafael Micro R820T2" */
    char usb_bus[64];       /* USB path + VID:PID */
    char srsran_driver[32]; /* "soapy" */
    char srsran_args[128];  /* "driver=hackrf" or "driver=rtlsdr" */
    double default_gain_db; /* HackRF: 32.0 dB, RTL-SDR: 45.0 dB */
    double sample_rate_msps;/* HackRF: 20.0, RTL-SDR: 1.92 */
    int earfcn_window_step; /* HackRF: 100, RTL-SDR: 50 */
    bool supports_full_sib1;
} RfSourceInfo;

/* Modular hardware driver interface (vtable) */
typedef struct {
    RfSourceKind kind;
    const char *id;
    bool (*probe)(RfSourceInfo *out);
} RfDriverOps;

/* Parse CLI mode string ("auto", "hackrf", "rtlsdr"); defaults to RF_MODE_AUTO */
RfSourceMode rf_parse_mode(const char *mode_str);
const char *rf_mode_name(RfSourceMode mode);

/*
 * Probe connected SDR USB hardware according to mode:
 *   - RF_MODE_AUTO:   prefers HackRF One (20 MHz) over RTL-SDR Blog V3 (2.4 MHz)
 *   - RF_MODE_HACKRF: probes HackRF One only
 *   - RF_MODE_RTLSDR: probes RTL-SDR Blog V3 only
 *
 * Returns true if a supported SDR is detected and populates *out with optimal
 * srsRAN_4G SoapySDR driver parameters. Never holds the USB interface open.
 */
bool rf_source_probe(RfSourceMode mode, RfSourceInfo *out);

/* Return a neutral placeholder descriptor when no SDR hardware is connected */
void rf_source_set_none(RfSourceInfo *out);

#endif /* CELLULAR_DISCOVERY_RF_SOURCE_H */
