#include "rf_source.h"
#include "daemon.h"

#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#ifdef HAVE_RTLSDR
#include <rtl-sdr.h>
#endif

/* Zero-dependency sysfs USB VID:PID scanner (never claims or locks the USB handle) */
static bool sysfs_find_usb(const char *target_vid, const char *pid1, const char *pid2,
                           char *usb_bus_out, size_t cap) {
    DIR *dir = opendir("/sys/bus/usb/devices");
    if (!dir) return false;

    struct dirent *ent;
    bool found = false;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char vid_path[320], pid_path[320];
        char vid[16] = {0}, pid[16] = {0};

        int vn = snprintf(vid_path, sizeof(vid_path), "/sys/bus/usb/devices/%s/idVendor", ent->d_name);
        int pn = snprintf(pid_path, sizeof(pid_path), "/sys/bus/usb/devices/%s/idProduct", ent->d_name);
        if (vn <= 0 || (size_t)vn >= sizeof(vid_path) || pn <= 0 || (size_t)pn >= sizeof(pid_path)) {
            continue;
        }

        FILE *fv = fopen(vid_path, "r");
        FILE *fp = fopen(pid_path, "r");
        if (fv && fp) {
            if (fgets(vid, sizeof(vid), fv) && fgets(pid, sizeof(pid), fp)) {
                vid[strcspn(vid, "\r\n")] = '\0';
                pid[strcspn(pid, "\r\n")] = '\0';
                bool pid_match = (pid1 && strcmp(pid, pid1) == 0) ||
                                 (pid2 && strcmp(pid, pid2) == 0);
                if (strcmp(vid, target_vid) == 0 && pid_match) {
                    found = true;
                    if (usb_bus_out && cap > 0) {
                        snprintf(usb_bus_out, cap, "USB %.32s (%.8s:%.8s)", ent->d_name, vid, pid);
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
}

void rf_source_set_none(RfSourceInfo *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->kind = RF_SOURCE_NONE;
    out->present = false;
    str_copy(out->id, sizeof(out->id), "none");
    str_copy(out->device_name, sizeof(out->device_name), "No SDR Detected");
    str_copy(out->tuner, sizeof(out->tuner), "HackRF One / RTL-SDR V3");
    str_copy(out->usb_bus, sizeof(out->usb_bus), "Not detected");
    out->default_gain_db = CD_DEFAULT_SDR_GAIN_DB;
    out->sample_rate_msps = 0.0;
    out->earfcn_window_step = CD_EARFCN_WINDOW_STEP;
    out->supports_full_sib1 = false;
}

/* ---------------- Driver 1: HackRF One (1d50:6089, 20 MHz Wideband) ---------------- */

static bool hackrf_probe(RfSourceInfo *out) {
    char usb_bus[64] = {0};
    if (!sysfs_find_usb("1d50", "6089", NULL, usb_bus, sizeof(usb_bus))) {
        static atomic_bool dfu_warned = false;
        if (sysfs_find_usb("1fc9", "000c", NULL, usb_bus, sizeof(usb_bus))) {
            if (!atomic_exchange(&dfu_warned, true)) {
                fprintf(stderr,
                        "[rf] WARN: HackRF detected in DFU bootloader mode (%s) — reload firmware/replug USB\n",
                        usb_bus);
                fflush(stderr);
            }
        } else {
            atomic_store(&dfu_warned, false);
        }
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->kind = RF_SOURCE_HACKRF;
    out->present = true;
    str_copy(out->id, sizeof(out->id), "hackrf");
    str_copy(out->device_name, sizeof(out->device_name), "HackRF One");
    str_copy(out->tuner, sizeof(out->tuner), "MAX2837 (20 MHz)");
    str_copy(out->usb_bus, sizeof(out->usb_bus), usb_bus);
    str_copy(out->srsran_driver, sizeof(out->srsran_driver), "soapy");
    str_copy(out->srsran_args, sizeof(out->srsran_args), "driver=hackrf");
    out->default_gain_db = 32.0;   /* Safe combined RX LNA+VGA starting gain (0..40 dB range) */
    out->sample_rate_msps = 20.0;  /* Full LTE carrier bandwidth for SIB1 decoding */
    out->earfcn_window_step = 100; /* Larger slice feasible with wideband tuner */
    out->supports_full_sib1 = true;
    return true;
}

/* ---------------- Driver 2: RTL-SDR Blog V3 (0bda:2838 / 2832, ~2.4 MHz) ---------------- */

static bool rtlsdr_probe(RfSourceInfo *out) {
    char usb_bus[64] = {0};
    bool found = false;

#ifdef HAVE_RTLSDR
    uint32_t count = rtlsdr_get_device_count();
    if (count > 0) {
        char mfg[64] = {0}, prod[64] = {0}, serial[64] = {0};
        if (rtlsdr_get_device_usb_strings(0, mfg, prod, serial) != 0) {
            mfg[0] = '\0';
            prod[0] = '\0';
        }
        snprintf(usb_bus, sizeof(usb_bus), "%.30s %.30s",
                 mfg[0] ? mfg : "Realtek", prod[0] ? prod : "RTL2838");
        found = true;
    }
#else
    found = sysfs_find_usb("0bda", "2838", "2832", usb_bus, sizeof(usb_bus));
#endif

    if (!found) return false;

    memset(out, 0, sizeof(*out));
    out->kind = RF_SOURCE_RTLSDR;
    out->present = true;
    str_copy(out->id, sizeof(out->id), "rtlsdr");
    str_copy(out->device_name, sizeof(out->device_name), "RTL-SDR Blog V3");
    str_copy(out->tuner, sizeof(out->tuner), "Rafael Micro R820T2");
    str_copy(out->usb_bus, sizeof(out->usb_bus), usb_bus);
    str_copy(out->srsran_driver, sizeof(out->srsran_driver), "soapy");
    str_copy(out->srsran_args, sizeof(out->srsran_args), "driver=rtlsdr");
    out->default_gain_db = 45.0;   /* R820T2 typical sweet spot for outdoor LTE */
    out->sample_rate_msps = (double)CD_DEFAULT_SAMPLE_RATE / 1e6; /* 1.92 MSPS */
    out->earfcn_window_step = CD_EARFCN_WINDOW_STEP; /* 50 EARFCNs per slice */
    out->supports_full_sib1 = false;
    return true;
}

/* Registered RF hardware drivers in AUTO priority order: HackRF One > RTL-SDR V3 */
static const RfDriverOps g_rf_drivers[] = {
    { RF_SOURCE_HACKRF, "hackrf", hackrf_probe },
    { RF_SOURCE_RTLSDR, "rtlsdr", rtlsdr_probe },
};

static const size_t g_rf_driver_count = sizeof(g_rf_drivers) / sizeof(g_rf_drivers[0]);

RfSourceMode rf_parse_mode(const char *mode_str) {
    if (!mode_str || !mode_str[0]) return RF_MODE_AUTO;
    if (strcasecmp(mode_str, "hackrf") == 0) return RF_MODE_HACKRF;
    if (strcasecmp(mode_str, "rtlsdr") == 0 || strcasecmp(mode_str, "rtl-sdr") == 0) {
        return RF_MODE_RTLSDR;
    }
    return RF_MODE_AUTO;
}

const char *rf_mode_name(RfSourceMode mode) {
    switch (mode) {
        case RF_MODE_HACKRF: return "hackrf";
        case RF_MODE_RTLSDR: return "rtlsdr";
        case RF_MODE_AUTO:
        default:             return "auto";
    }
}

bool rf_source_probe(RfSourceMode mode, RfSourceInfo *out) {
    if (!out) return false;

    for (size_t i = 0; i < g_rf_driver_count; ++i) {
        const RfDriverOps *drv = &g_rf_drivers[i];
        if (mode == RF_MODE_HACKRF && drv->kind != RF_SOURCE_HACKRF) continue;
        if (mode == RF_MODE_RTLSDR && drv->kind != RF_SOURCE_RTLSDR) continue;
        if (drv->probe && drv->probe(out)) {
            return true;
        }
    }

    rf_source_set_none(out);
    return false;
}
