# Cellular Discovery — Pure C Backend Daemon (`cellular_discovery_d`)

Single native C11 binary targeting **Raspberry Pi Zero (armv6l, 512 MB RAM)** with:
- **HTTP + SSE server**: `libmicrohttpd` (~2–4 MB RSS, built-in thread safety, `realpath()`-confined static serving for compiled React `dist/` inside `./www`).
- **Database**: `sqlite3` in WAL mode with `pthread_mutex_t` serialization and 100% parameterized prepared statements.
- **GPS thread**: POSIX `termios` reader on `/dev/ttyAMA0` (u-blox NEO-M8N) with automatic baud-rate probing (`9600 → 115200 → 38400 → 57600`) and strict NMEA-0183 checksum validation (`GGA` + `RMC`).
- **RF scanner thread**: Safe `fork()`/`execvp()` runner (no shell) driving **srsRAN 4G `cell_search`** on **RTL-SDR Blog V3** over USB OTG, gated by Haversine geofence distance.

## Why `libmicrohttpd`?
- Packaged natively in Raspberry Pi OS (`libmicrohttpd-dev`), minimal memory footprint, clean `MHD_create_response_from_callback` SSE streaming, and LGPL licensing without dual-license constraints.

## Crucial RF Engineering Reality: RTL-SDR V3 (≈2 MHz) vs 4G LTE on Pi Zero
- **Why 1.92 MSPS works for PSS / SSS / PBCH (MIB):** Regardless of whether an Indonesian LTE carrier is 5, 10, 15, or 20 MHz wide, **PSS, SSS, and MIB sit strictly inside the center 6 Resource Blocks (1.08 MHz)** around the EARFCN center frequency. At `1.92 MSPS` (FFT 128 × 15 kHz), the RTL-SDR V3 reliably captures these without USB 2.0 OOM/sample drops, yielding **EARFCN, DL freq, PCI, RSRP, RSRQ, RSSI, SNR**.
- **Hard limit on SIB1 (MCC, MNC, Cell ID):** SIB1 is scheduled dynamically on PDSCH. On 10–20 MHz carriers (B1, B3, B8, B40 in Indonesia), SIB1 often falls outside the center 1.08 MHz passband of a 2 MHz dongle.
  - **Implemented 2-stage strategy:**
    1. Stage 1 runs stable `1.92 MSPS` `srsran_cell_search` (`nice +5`, 25s watchdog timeout). Valid PSS/SSS/MIB metrics are always recorded honestly; if SIB1 is outside passband, `cell_id` is stored as `PENDING_SIB1` (never fabricated).
    2. Optional Stage 2 (`-S` flag) performs a bounded `2.40 MSPS` burst retry.
  - **Recommended hardware upgrade for guaranteed 100% SIB1:**
    - Wideband SDR: **Airspy Mini (6 MHz)**, **PlutoSDR**, or **HackRF One (20 MHz)**; OR
    - Companion LTE modem (e.g., **Quectel EC25 / EG25-G**) queried via AT commands for true baseband-decoded MCC/MNC/ECI/TAC/RSRP/RSRQ with near-zero Pi Zero CPU load.
  - **5G NR limitation:** RTL-SDR V3 cannot decode wide 5G NR SSBs (~7.2–20 MHz @ 30 kHz SCS), so the daemon's active RF loop scans enabled `LTE` bands only.

## Raspberry Pi Zero Preparation
```bash
sudo apt update
sudo apt install -y build-essential libmicrohttpd-dev libsqlite3-dev librtlsdr-dev pkg-config

# 1. Blacklist kernel DVB-T driver so librtlsdr/srsRAN can claim USB OTG
echo "blacklist dvb_usb_rtl28xxu" | sudo tee /etc/modprobe.d/blacklist-rtlsdr.conf

# 2. Enable UART0 (/dev/ttyAMA0) for u-blox NEO-M8N, disable serial login console
#    Add `enable_uart=1` and `dtoverlay=disable-bt` to /boot/firmware/config.txt
#    Remove `console=serial0,115200` from /boot/firmware/cmdline.txt

# 3. Ensure srsran_cell_search (from srsRAN_4G) is installed and in PATH
#    (e.g. build srsRAN_4G with -DENABLE_GUI=OFF -DENABLE_SRSUE=OFF -DENABLE_SRSENB=OFF)
```

## Build & Deploy
```bash
# Build frontend (from repository root)
npm run build

# Build native C daemon (on Raspberry Pi Zero)
cd backend
make
sudo make install
sudo make install-www
sudo systemctl enable --now cellular_discovery_d.service
```
